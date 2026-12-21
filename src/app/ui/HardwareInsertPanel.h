#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <vector>
#include "theme/Tokens.h"
#include "../engine/PlaybackEngine.h"
#include "../model/ProjectModel.h"

namespace dishsoap
{
    // Floating panel for per-track external hardware I/O:
    //  - MIDI tracks: External Hardware MIDI Output device + channel routing.
    //  - Audio/MIDI/Bus/Return tracks: Latency-compensated Hardware Audio Insert
    //    (send output, return input, mono/stereo mode, send/return trim, wet/dry
    //    mix, manual latency override, and automatic round-trip Ping measurement).
    class HardwareInsertPanel final : public juce::Component,
                                      private juce::ValueTree::Listener,
                                      private juce::Timer
    {
    public:
        struct ChannelChoice
        {
            int physicalChannel = -1;
            int compactChannel  = -1;
            int numChannels     = 2;
            juce::String label;
            bool reserved       = false;
        };

        HardwareInsertPanel (ProjectModel& m,
                             PlaybackEngine& eng,
                             juce::ValueTree t,
                             std::vector<ChannelChoice> stereoOutChoices,
                             std::vector<ChannelChoice> monoOutChoices,
                             std::vector<ChannelChoice> stereoInChoices,
                             std::vector<ChannelChoice> monoInChoices,
                             double sr)
            : model (m),
              engine (eng),
              track (std::move (t)),
              stereoOuts (std::move (stereoOutChoices)),
              monoOuts   (std::move (monoOutChoices)),
              stereoIns  (std::move (stereoInChoices)),
              monoIns    (std::move (monoInChoices)),
              sampleRate (sr > 0.0 ? sr : 44100.0)
        {
            namespace c = theme::colour;
            isMidiTrack = track.isValid() && track[ids::kind].toString() == "midi";

            auto setupLabel = [this] (juce::Label& l, const juce::String& text, bool section = false)
            {
                addAndMakeVisible (l);
                l.setText (text, juce::dontSendNotification);
                l.setFont (section ? theme::type::caption() : theme::type::body());
                l.setColour (juce::Label::textColourId, section ? theme::colour::dim : theme::colour::text);
                l.setJustificationType (juce::Justification::centredLeft);
            };

            auto setupReadout = [this] (juce::Label& l)
            {
                addAndMakeVisible (l);
                l.setFont (theme::type::mono (12.0f));
                l.setColour (juce::Label::textColourId, theme::colour::text);
                l.setJustificationType (juce::Justification::centredRight);
            };

            // ── External MIDI Output (MIDI tracks only) ───────────────────────
            if (isMidiTrack)
            {
                setupLabel (midiSectionLabel, "EXTERNAL MIDI OUTPUT", true);
                setupLabel (midiDeviceLabel, "MIDI Device");
                setupLabel (midiChannelLabel, "MIDI Channel");

                addAndMakeVisible (midiDeviceBox);
                midiDevices = juce::MidiOutput::getAvailableDevices();
                populateMidiDeviceBox();
                midiDeviceBox.onChange = [this] { commitMidiOutput(); };

                addAndMakeVisible (midiChannelBox);
                midiChannelBox.addItem ("Original (1-16)", 1);
                for (int ch = 1; ch <= 16; ++ch)
                    midiChannelBox.addItem ("Channel " + juce::String (ch), ch + 1);
                midiChannelBox.onChange = [this] { commitMidiOutput(); };
            }

            // ── Hardware Audio Insert ─────────────────────────────────────────
            setupLabel (audioSectionLabel, "HARDWARE AUDIO INSERT", true);

            addAndMakeVisible (enableToggle);
            enableToggle.setButtonText ("Enable hardware insert");
            enableToggle.onClick = [this] { commitHardwareInsert(); };

            setupLabel (modeLabel, "Format");
            addAndMakeVisible (modeBox);
            modeBox.addItem ("Stereo (pair)", 2);
            modeBox.addItem ("Mono (single)", 1);
            modeBox.onChange = [this]
            {
                if (syncing) return;
                const int width = modeBox.getSelectedId() == 1 ? 1 : 2;
                populateAudioChannelBoxes (width, -1, -1);
                commitHardwareInsert();
            };

            setupLabel (sendOutLabel, "Send Output");
            addAndMakeVisible (sendOutBox);
            sendOutBox.onChange = [this] { commitHardwareInsert(); };

            setupLabel (returnInLabel, "Return Input");
            addAndMakeVisible (returnInBox);
            returnInBox.onChange = [this] { commitHardwareInsert(); };

            setupLabel (sendGainLabel, "Send Trim");
            addAndMakeVisible (sendGainSlider);
            sendGainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            sendGainSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            sendGainSlider.setRange (-24.0, 12.0, 0.1);
            sendGainSlider.setDoubleClickReturnValue (true, 0.0);
            sendGainSlider.onDragStart = [this] { model.undo.beginNewTransaction ("Hardware Send Trim"); };
            sendGainSlider.onValueChange = [this] { commitHardwareInsert (false); };
            setupReadout (sendGainReadout);

            setupLabel (returnGainLabel, "Return Trim");
            addAndMakeVisible (returnGainSlider);
            returnGainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            returnGainSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            returnGainSlider.setRange (-24.0, 12.0, 0.1);
            returnGainSlider.setDoubleClickReturnValue (true, 0.0);
            returnGainSlider.onDragStart = [this] { model.undo.beginNewTransaction ("Hardware Return Trim"); };
            returnGainSlider.onValueChange = [this] { commitHardwareInsert (false); };
            setupReadout (returnGainReadout);

            setupLabel (mixLabel, "Wet / Dry Mix");
            addAndMakeVisible (mixSlider);
            mixSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            mixSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            mixSlider.setRange (0.0, 100.0, 0.5);
            mixSlider.setDoubleClickReturnValue (true, 100.0);
            mixSlider.onDragStart = [this] { model.undo.beginNewTransaction ("Hardware Mix"); };
            mixSlider.onValueChange = [this] { commitHardwareInsert (false); };
            setupReadout (mixReadout);

            setupLabel (latencyLabel, "Latency (PDC)");
            addAndMakeVisible (latencySlider);
            latencySlider.setSliderStyle (juce::Slider::LinearHorizontal);
            latencySlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 24);
            latencySlider.setRange (0.0, (double) ProjectModel::maxHardwareInsertLatencySamples, 1.0);
            latencySlider.setDoubleClickReturnValue (true, 0.0);
            latencySlider.setTextValueSuffix (" smp");
            latencySlider.onDragStart = [this] { model.undo.beginNewTransaction ("Hardware Insert Latency"); };
            latencySlider.onValueChange = [this] { commitHardwareInsert (false); };
            setupReadout (latencyMsReadout);

            addAndMakeVisible (pingButton);
            pingButton.setButtonText ("Ping");
            pingButton.setTooltip ("Emit a short test impulse on the selected Send Output "
                                   "and measure exact round-trip latency on the Return Input.");
            pingButton.setColour (juce::TextButton::buttonColourId, c::accent);
            pingButton.setColour (juce::TextButton::textColourOffId, c::accentInk);
            pingButton.onClick = [this] { runPing(); };

            addAndMakeVisible (statusLabel);
            statusLabel.setFont (theme::type::caption());
            statusLabel.setColour (juce::Label::textColourId, c::dim);
            statusLabel.setJustificationType (juce::Justification::centredLeft);

            model.state.addListener (this);
            syncFromModel();
            setSize (440, isMidiTrack ? 470 : 372);
        }

        ~HardwareInsertPanel() override
        {
            stopTimer();
            if (pinging)
                engine.cancelHardwarePing();
            model.state.removeListener (this);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (theme::colour::surface);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (16);
            constexpr int rowH = 26;
            constexpr int gap = 8;
            constexpr int labelW = 104;
            constexpr int readoutW = 68;

            auto placeRow = [&] (juce::Label& lbl, juce::Component& ctrl, juce::Label* readout = nullptr)
            {
                auto row = r.removeFromTop (rowH);
                lbl.setBounds (row.removeFromLeft (labelW));
                row.removeFromLeft (8);
                if (readout != nullptr)
                {
                    readout->setBounds (row.removeFromRight (readoutW));
                    row.removeFromRight (8);
                }
                ctrl.setBounds (row);
                r.removeFromTop (gap);
            };

            if (isMidiTrack)
            {
                midiSectionLabel.setBounds (r.removeFromTop (16));
                r.removeFromTop (6);
                placeRow (midiDeviceLabel, midiDeviceBox);
                placeRow (midiChannelLabel, midiChannelBox);
                r.removeFromTop (6);
            }

            audioSectionLabel.setBounds (r.removeFromTop (16));
            r.removeFromTop (6);

            enableToggle.setBounds (r.removeFromTop (rowH));
            r.removeFromTop (gap);

            placeRow (modeLabel, modeBox);
            placeRow (sendOutLabel, sendOutBox);
            placeRow (returnInLabel, returnInBox);
            placeRow (sendGainLabel, sendGainSlider, &sendGainReadout);
            placeRow (returnGainLabel, returnGainSlider, &returnGainReadout);
            placeRow (mixLabel, mixSlider, &mixReadout);

            auto latRow = r.removeFromTop (rowH);
            latencyLabel.setBounds (latRow.removeFromLeft (labelW));
            latRow.removeFromLeft (8);
            pingButton.setBounds (latRow.removeFromRight (66));
            latRow.removeFromRight (8);
            latencyMsReadout.setBounds (latRow.removeFromRight (64));
            latRow.removeFromRight (6);
            latencySlider.setBounds (latRow);
            r.removeFromTop (6);

            statusLabel.setBounds (r.removeFromTop (20));
        }

    private:
        void populateMidiDeviceBox()
        {
            midiDeviceBox.clear (juce::dontSendNotification);
            midiDeviceBox.addItem ("None", 1);
            for (int i = 0; i < midiDevices.size(); ++i)
                midiDeviceBox.addItem (midiDevices[i].name, i + 2);

            const auto saved = ProjectModel::getTrackMidiOutDevice (track);
            if (saved.isNotEmpty())
            {
                bool found = false;
                for (int i = 0; i < midiDevices.size(); ++i)
                    if (midiDevices[i].identifier == saved) { found = true; break; }
                if (! found)
                    midiDeviceBox.addItem (saved + " (disconnected)", 1000);
            }
        }

        const std::vector<ChannelChoice>& outChoicesFor (int width) const noexcept
        {
            return width == 1 ? monoOuts : stereoOuts;
        }

        const std::vector<ChannelChoice>& inChoicesFor (int width) const noexcept
        {
            return width == 1 ? monoIns : stereoIns;
        }

        void populateAudioChannelBoxes (int width, int selectedOutPhysical, int selectedInPhysical)
        {
            sendOutBox.clear (juce::dontSendNotification);
            sendOutBox.addItem ("None", 1);
            const auto& outs = outChoicesFor (width);
            int outSelectId = 1;
            for (size_t i = 0; i < outs.size(); ++i)
            {
                const int itemId = (int) i + 2;
                if (outs[i].reserved)
                    sendOutBox.addItem (outs[i].label, itemId);
                else
                    sendOutBox.addItem (outs[i].label, itemId);
                sendOutBox.setItemEnabled (itemId, ! outs[i].reserved);
                if (outs[i].physicalChannel == selectedOutPhysical)
                    outSelectId = itemId;
            }
            if (selectedOutPhysical >= 0 && outSelectId == 1)
            {
                const auto missingLabel = width == 1
                    ? "Output " + juce::String (selectedOutPhysical + 1) + " (unavailable)"
                    : "Outputs " + juce::String (selectedOutPhysical + 1) + "/"
                        + juce::String (selectedOutPhysical + 2) + " (unavailable)";
                sendOutBox.addItem (missingLabel, 1000);
                outSelectId = 1000;
            }
            sendOutBox.setSelectedId (outSelectId, juce::dontSendNotification);

            returnInBox.clear (juce::dontSendNotification);
            returnInBox.addItem ("None", 1);
            const auto& ins = inChoicesFor (width);
            int inSelectId = 1;
            for (size_t i = 0; i < ins.size(); ++i)
            {
                const int itemId = (int) i + 2;
                returnInBox.addItem (ins[i].label, itemId);
                if (ins[i].physicalChannel == selectedInPhysical)
                    inSelectId = itemId;
            }
            if (selectedInPhysical >= 0 && inSelectId == 1)
            {
                const auto missingLabel = width == 1
                    ? "Input " + juce::String (selectedInPhysical + 1) + " (unavailable)"
                    : "Inputs " + juce::String (selectedInPhysical + 1) + "/"
                        + juce::String (selectedInPhysical + 2) + " (unavailable)";
                returnInBox.addItem (missingLabel, 1000);
                inSelectId = 1000;
            }
            returnInBox.setSelectedId (inSelectId, juce::dontSendNotification);
        }

        void syncFromModel()
        {
            if (! track.isValid()) return;
            syncing = true;

            if (isMidiTrack)
            {
                const auto savedDev = ProjectModel::getTrackMidiOutDevice (track);
                int devId = 1;
                if (savedDev.isNotEmpty())
                {
                    devId = 1000;
                    for (int i = 0; i < midiDevices.size(); ++i)
                        if (midiDevices[i].identifier == savedDev)
                        {
                            devId = i + 2;
                            break;
                        }
                }
                midiDeviceBox.setSelectedId (devId, juce::dontSendNotification);
                const int ch = ProjectModel::getTrackMidiOutChannel (track);
                midiChannelBox.setSelectedId (ch + 1, juce::dontSendNotification);
                midiChannelBox.setEnabled (savedDev.isNotEmpty());
            }

            const auto cfg = ProjectModel::getTrackHardwareInsert (track);
            modeBox.setSelectedId (cfg.numChannels == 1 ? 1 : 2, juce::dontSendNotification);
            populateAudioChannelBoxes (cfg.numChannels, cfg.outChannel, cfg.inChannel);
            enableToggle.setToggleState (cfg.enabled, juce::dontSendNotification);
            enableToggle.setEnabled (cfg.isConfigured());
            sendGainSlider.setValue (cfg.sendDb, juce::dontSendNotification);
            returnGainSlider.setValue (cfg.returnDb, juce::dontSendNotification);
            mixSlider.setValue (cfg.mix * 100.0f, juce::dontSendNotification);
            latencySlider.setValue ((double) cfg.latencySamples, juce::dontSendNotification);
            updateReadouts (cfg);

            syncing = false;
        }

        void updateReadouts (const ProjectModel::HardwareInsertConfig& cfg)
        {
            auto fmtDb = [] (float db)
            {
                return (db > 0.05f ? "+" : "") + juce::String (db, 1) + " dB";
            };
            sendGainReadout.setText (fmtDb (cfg.sendDb), juce::dontSendNotification);
            returnGainReadout.setText (fmtDb (cfg.returnDb), juce::dontSendNotification);
            mixReadout.setText (juce::String (juce::roundToInt (cfg.mix * 100.0f)) + "%",
                                juce::dontSendNotification);
            const double ms = (double) cfg.latencySamples * 1000.0 / sampleRate;
            latencyMsReadout.setText (juce::String (ms, 2) + " ms", juce::dontSendNotification);
        }

        void commitMidiOutput()
        {
            if (syncing || ! track.isValid() || ! isMidiTrack)
                return;
            const int sel = midiDeviceBox.getSelectedId();
            juce::String identifier;
            if (sel >= 2 && sel - 2 < midiDevices.size())
                identifier = midiDevices[sel - 2].identifier;
            else if (sel == 1000)
                identifier = ProjectModel::getTrackMidiOutDevice (track);

            const int channel = juce::jlimit (0, 16, midiChannelBox.getSelectedId() - 1);
            model.undo.beginNewTransaction ("External MIDI Output");
            model.setTrackMidiOutput (track, identifier, channel);
            midiChannelBox.setEnabled (identifier.isNotEmpty());
        }

        int selectedPhysicalOut (int width) const noexcept
        {
            const int id = sendOutBox.getSelectedId();
            const auto& outs = outChoicesFor (width);
            if (id >= 2 && id - 2 < (int) outs.size())
                return outs[(size_t) (id - 2)].physicalChannel;
            if (id == 1000)
                return ProjectModel::getTrackHardwareInsert (track).outChannel;
            return -1;
        }

        int selectedPhysicalIn (int width) const noexcept
        {
            const int id = returnInBox.getSelectedId();
            const auto& ins = inChoicesFor (width);
            if (id >= 2 && id - 2 < (int) ins.size())
                return ins[(size_t) (id - 2)].physicalChannel;
            if (id == 1000)
                return ProjectModel::getTrackHardwareInsert (track).inChannel;
            return -1;
        }

        void commitHardwareInsert (bool beginTransaction = true)
        {
            if (syncing || ! track.isValid())
                return;

            ProjectModel::HardwareInsertConfig cfg;
            cfg.numChannels = modeBox.getSelectedId() == 1 ? 1 : 2;
            cfg.outChannel = selectedPhysicalOut (cfg.numChannels);
            cfg.inChannel  = selectedPhysicalIn  (cfg.numChannels);
            cfg.enabled = enableToggle.getToggleState() && cfg.isConfigured();
            cfg.sendDb = (float) sendGainSlider.getValue();
            cfg.returnDb = (float) returnGainSlider.getValue();
            cfg.mix = (float) mixSlider.getValue() / 100.0f;
            cfg.latencySamples = juce::roundToInt (latencySlider.getValue());

            enableToggle.setEnabled (cfg.isConfigured());
            if (! cfg.isConfigured())
                enableToggle.setToggleState (false, juce::dontSendNotification);
            updateReadouts (cfg);

            if (beginTransaction)
                model.undo.beginNewTransaction ("Hardware Insert");
            model.setTrackHardwareInsert (track, cfg);
        }

        void runPing()
        {
            const int width = modeBox.getSelectedId() == 1 ? 1 : 2;
            const auto& outs = outChoicesFor (width);
            const auto& ins  = inChoicesFor  (width);
            const int outId = sendOutBox.getSelectedId();
            const int inId  = returnInBox.getSelectedId();

            int compactOut = -1;
            if (outId >= 2 && outId - 2 < (int) outs.size() && ! outs[(size_t) (outId - 2)].reserved)
                compactOut = outs[(size_t) (outId - 2)].compactChannel;

            int compactIn = -1;
            if (inId >= 2 && inId - 2 < (int) ins.size())
                compactIn = ins[(size_t) (inId - 2)].compactChannel;

            if (compactOut < 0 || compactIn < 0)
            {
                statusLabel.setColour (juce::Label::textColourId, theme::colour::warning);
                statusLabel.setText ("Select an active Send Output and Return Input first.",
                                     juce::dontSendNotification);
                return;
            }

            pinging = true;
            pingButton.setEnabled (false);
            pingButton.setButtonText ("Pinging...");
            statusLabel.setColour (juce::Label::textColourId, theme::colour::dim);
            statusLabel.setText ("Measuring round-trip hardware latency...",
                                 juce::dontSendNotification);
            engine.startHardwarePing (compactOut, compactIn);
            startTimerHz (30);
        }

        void timerCallback() override
        {
            const auto result = engine.getHardwarePingResult();
            if (result.state == PlaybackEngine::HardwarePingResult::State::running)
                return;

            stopTimer();
            pinging = false;
            pingButton.setEnabled (true);
            pingButton.setButtonText ("Ping");

            if (result.state == PlaybackEngine::HardwarePingResult::State::complete)
            {
                const int samples = juce::jlimit (0, ProjectModel::maxHardwareInsertLatencySamples,
                                                  result.latencySamples);
                model.undo.beginNewTransaction ("Hardware Insert Ping");
                model.setTrackHardwareInsertLatency (track, samples);
                const double ms = (double) samples * 1000.0 / sampleRate;
                statusLabel.setColour (juce::Label::textColourId, theme::colour::good);
                statusLabel.setText ("Measured " + juce::String (samples) + " smp ("
                                     + juce::String (ms, 2) + " ms)",
                                     juce::dontSendNotification);
            }
            else
            {
                statusLabel.setColour (juce::Label::textColourId, theme::colour::warning);
                statusLabel.setText ("No return detected - check outboard cables & levels.",
                                     juce::dontSendNotification);
            }
        }

        void valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier& id) override
        {
            if (v != track || syncing)
                return;
            if (id == ids::midiOutDevice || id == ids::midiOutChannel
                || id == ids::hwInsertOn || id == ids::hwInsertOutChannel
                || id == ids::hwInsertInChannel || id == ids::hwInsertChannels
                || id == ids::hwInsertSendDb || id == ids::hwInsertReturnDb
                || id == ids::hwInsertMix || id == ids::hwInsertLatency)
                syncFromModel();
        }

        ProjectModel& model;
        PlaybackEngine& engine;
        juce::ValueTree track;
        std::vector<ChannelChoice> stereoOuts, monoOuts, stereoIns, monoIns;
        double sampleRate = 44100.0;
        bool isMidiTrack = false;
        bool syncing = false;
        bool pinging = false;

        juce::Array<juce::MidiDeviceInfo> midiDevices;
        juce::Label midiSectionLabel, midiDeviceLabel, midiChannelLabel;
        juce::ComboBox midiDeviceBox, midiChannelBox;

        juce::Label audioSectionLabel, modeLabel, sendOutLabel, returnInLabel,
                    sendGainLabel, returnGainLabel, mixLabel, latencyLabel;
        juce::Label sendGainReadout, returnGainReadout, mixReadout, latencyMsReadout, statusLabel;
        juce::ToggleButton enableToggle;
        juce::ComboBox modeBox, sendOutBox, returnInBox;
        juce::Slider sendGainSlider, returnGainSlider, mixSlider, latencySlider;
        juce::TextButton pingButton;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HardwareInsertPanel)
    };
}
