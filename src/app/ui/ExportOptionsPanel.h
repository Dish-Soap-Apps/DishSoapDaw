#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>
#include "../io/ExportPreset.h"
#include "../settings/AppSettings.h"
#include "theme/Tokens.h"
#include "ActionButton.h"

namespace dishsoap
{
    // The export options sheet (shown in a FloatingWindow before the file
    // chooser): range (whole song / loop region), format, tail handling and
    // normalize. One panel serves both mix and stem export — stems hide mix-only
    // normalization and companion-copy controls.
    class ExportOptionsPanel : public juce::Component
    {
    public:
        std::function<void (const ExportParams&)> onConfirm;
        std::function<void (const ExportParams&)> onQueue;
        std::function<void()> onCancel;

        ExportOptionsPanel (AppSettings& appSettings, bool hasLoopRegion,
                            bool forStems, bool hasSelection = false)
            : settings (appSettings), stems (forStems)
        {
            namespace c = theme::colour;

            auto setupRow = [this] (juce::Label& label, const char* text, juce::ComboBox& box)
            {
                addAndMakeVisible (label);
                label.setText (text, juce::dontSendNotification);
                label.setColour (juce::Label::textColourId, theme::colour::dim);
                label.setFont (theme::type::body());
                addAndMakeVisible (box);
            };

            setupRow (presetLabel, "Preset", presetBox);
            addAndMakeVisible (savePresetButton);
            addAndMakeVisible (deletePresetButton);
            savePresetButton.setTooltip ("Save the current export settings as a reusable preset");
            deletePresetButton.setTooltip ("Delete the selected user preset");

            setupRow (rangeLabel, "Range", rangeBox);
            rangeBox.addItem ("Whole song", 1);
            rangeBox.addItem ("Loop region", 2);
            rangeBox.addItem ("Selected clips", 3);
            rangeBox.setItemEnabled (2, hasLoopRegion);
            rangeBox.setItemEnabled (3, hasSelection);
            rangeBox.setSelectedId (1, juce::dontSendNotification);

            setupRow (formatLabel, "Format", formatBox);
            formatBox.addItem ("WAV 24-bit", 1);
            formatBox.addItem ("WAV 16-bit (dithered)", 2);
            formatBox.addItem ("FLAC 24-bit (lossless)", 3);
            // Ogg Vorbis rather than MP3: JUCE already ships the codec, it is
            // BSD-licensed (no patent question for an AGPLv3 project) and it
            // sounds better per bitrate. Two quality points rather than a
            // slider - "good enough to send" and "as good as lossy gets".
            formatBox.addItem ("Ogg Vorbis (smaller, ~160 kbps)", 4);
            formatBox.addItem ("Ogg Vorbis (best quality)", 5);
            formatBox.setSelectedId (1, juce::dontSendNotification);

            // One render, two files. Greyed against itself below, so you cannot
            // ask for a copy in the format you are already exporting.
            setupRow (companionLabel, "Also write", companionBox);
            companionBox.addItem ("Nothing", 1);
            companionBox.addItem ("An Ogg Vorbis copy", 2);
            companionBox.addItem ("A FLAC copy", 3);
            companionBox.addItem ("A 16-bit WAV copy", 4);
            companionBox.setSelectedId (1, juce::dontSendNotification);
            companionBox.setTooltip ("A second file from the same render, beside the first - "
                                     "a master to keep and a copy to send, in one pass.");
            companionLabel.setVisible (! stems);
            companionBox.setVisible (! stems);

            setupRow (rateLabel, "Rate", rateBox);
            rateBox.addItem ("Same as audio device", 1);
            rateBox.addItem ("44.1 kHz", 2);
            rateBox.addItem ("48 kHz", 3);
            rateBox.addItem ("88.2 kHz", 4);
            rateBox.addItem ("96 kHz", 5);
            rateBox.setSelectedId (1, juce::dontSendNotification);
            rateBox.setTooltip ("Render through the live engine, then convert with windowed-sinc resampling.");

            setupRow (stemGroupLabel, "Stems", stemGroupBox);
            stemGroupBox.addItem ("Tracks", 1);
            stemGroupBox.addItem ("Buses and returns", 2);
            stemGroupBox.addItem ("Tracks + buses/returns", 3);
            stemGroupBox.setTooltip ("Tracks are those with clips, plus instruments that play without "
                                     "them, such as a Beats pattern. An instrument track with no clips "
                                     "and no sound is left out.");
            stemGroupBox.setSelectedId (1, juce::dontSendNotification);
            stemGroupLabel.setVisible (stems);
            stemGroupBox.setVisible (stems);

            addAndMakeVisible (stemNameLabel);
            stemNameLabel.setText ("Names", juce::dontSendNotification);
            stemNameLabel.setColour (juce::Label::textColourId, theme::colour::dim);
            stemNameLabel.setFont (theme::type::body());
            addAndMakeVisible (stemNameEditor);
            stemNameEditor.setText ("{index} {track}", false);
            stemNameEditor.setTooltip ("Filename tokens: {project}, {track}, {index}, {kind}");
            stemNameLabel.setVisible (stems);
            stemNameEditor.setVisible (stems);

            refreshCompanionOptions();

            setupRow (tailLabel, "Tail", tailBox);
            tailBox.addItem ("Auto (wait for decays to fall silent)", 1);
            tailBox.addItem ("Fixed 3 seconds", 2);
            tailBox.addItem ("None (cut at the last clip)", 3);
            tailBox.setSelectedId (1, juce::dontSendNotification);

            // Dither only means anything at 16-bit; it is offered rather than
            // forced because material already at 16-bit, or headed for further
            // processing, should not have noise added to it twice.
            setupRow (ditherLabel, "Dither", ditherBox);
            ditherBox.addItem ("Off", 1);
            ditherBox.addItem ("Flat (TPDF)", 2);
            ditherBox.addItem ("Noise-shaped", 3);
            ditherBox.setSelectedId (2, juce::dontSendNotification);
            ditherBox.setTooltip ("16-bit only. Dither replaces quantisation distortion with a "
                                  "little noise. Noise-shaped pushes most of that noise above "
                                  "10 kHz where you cannot hear it - best for a final master, "
                                  "but use Flat if the file will be processed again.");

            addAndMakeVisible (normalizeToggle);
            normalizeToggle.setColour (juce::ToggleButton::textColourId, c::text);
            normalizeToggle.setVisible (! stems);

            addAndMakeVisible (exportButton);
            exportButton.onClick = [this]
            {
                if (onConfirm) onConfirm (currentParams());
            };

            addAndMakeVisible (queueButton);
            queueButton.setTooltip ("Choose a destination and add this export to the batch queue");
            queueButton.onClick = [this]
            {
                if (onQueue) onQueue (currentParams());
            };

            addAndMakeVisible (cancelButton);
            cancelButton.onClick = [this] { if (onCancel) onCancel(); };

            loadPresets();
            wirePresetControls();

            // Presets add one full row; keep every control at a comfortable hit size.
            setSize (420, 380);
        }

        // Start from these settings instead of the defaults (a request from a
        // connected agent); the user can still change everything.
        void prefill (const ExportParams& p) { applyParams (p); }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto r = getLocalBounds().reduced (sp::lg);

            auto row = [&r] (int h = 28)
            {
                auto line = r.removeFromTop (h);
                r.removeFromTop (theme::space::sm);
                return line;
            };
            auto layoutRow = [&row] (juce::Label& label, juce::ComboBox& box)
            {
                auto line = row();
                label.setBounds (line.removeFromLeft (70));
                box.setBounds (line);
            };
            {
                auto line = row();
                presetLabel.setBounds (line.removeFromLeft (70));
                deletePresetButton.setBounds (line.removeFromRight (58));
                line.removeFromRight (sp::xs);
                savePresetButton.setBounds (line.removeFromRight (52));
                line.removeFromRight (sp::xs);
                presetBox.setBounds (line);
            }
            layoutRow (rangeLabel,  rangeBox);
            layoutRow (formatLabel, formatBox);
            if (! stems)
                layoutRow (companionLabel, companionBox);
            layoutRow (rateLabel,   rateBox);
            if (stems)
            {
                layoutRow (stemGroupLabel, stemGroupBox);
                auto line = row();
                stemNameLabel.setBounds (line.removeFromLeft (70));
                stemNameEditor.setBounds (line);
            }
            layoutRow (tailLabel,   tailBox);
            if (! stems)
                normalizeToggle.setBounds (row());
            layoutRow (ditherLabel, ditherBox);

            auto buttons = getLocalBounds().reduced (sp::lg).removeFromBottom (30);
            exportButton.setBounds (buttons.removeFromRight (104));
            buttons.removeFromRight (sp::sm);
            queueButton.setBounds (buttons.removeFromRight (114));
            buttons.removeFromRight (sp::sm);
            cancelButton.setBounds (buttons.removeFromRight (76));
        }

    private:
        ExportParams currentParams() const
        {
            ExportParams p;
            p.useLoopRegion = rangeBox.getSelectedId() == 2;
            p.useSelection  = rangeBox.getSelectedId() == 3;
            const int fmt = formatBox.getSelectedId();
            p.bitDepth      = fmt == 2 ? 16 : 24;
            p.flac          = fmt == 3;
            p.ogg           = fmt == 4 || fmt == 5;
            p.oggQuality    = fmt == 5 ? 10 : 6;
            p.normalize     = ! stems && normalizeToggle.getToggleState();
            p.dither        = ditherBox.getSelectedId() - 1;
            p.companion     = stems ? 0 : companionBox.getSelectedId() - 1;
            p.stemGroup     = stems ? stemGroupBox.getSelectedId() - 1 : 0;
            p.stemNameTemplate = stems ? stemNameEditor.getText().trim()
                                       : juce::String ("{index} {track}");
            p.tail          = tailBox.getSelectedId() == 1 ? TailMode::autoDetect
                            : tailBox.getSelectedId() == 2 ? TailMode::fixedThree
                                                           : TailMode::none;
            static constexpr double rates[] { 0.0, 0.0, 44100.0, 48000.0, 88200.0, 96000.0 };
            p.outRate = rates[juce::jlimit (1, 5, rateBox.getSelectedId())];
            return p;
        }

        void applyParams (const ExportParams& p)
        {
            applyingPreset = true;
            const int wantedRange = p.useSelection ? 3 : p.useLoopRegion ? 2 : 1;
            rangeBox.setSelectedId (rangeBox.isItemEnabled (wantedRange) ? wantedRange : 1,
                                    juce::dontSendNotification);
            formatBox.setSelectedId (p.ogg ? (p.oggQuality >= 9 ? 5 : 4)
                                           : p.flac ? 3 : p.bitDepth == 16 ? 2 : 1,
                                     juce::dontSendNotification);
            refreshCompanionOptions();
            companionBox.setSelectedId (juce::jlimit (1, 4, p.companion + 1),
                                        juce::dontSendNotification);
            if (! companionBox.isItemEnabled (companionBox.getSelectedId()))
                companionBox.setSelectedId (1, juce::dontSendNotification);
            const int rateId = p.outRate == 44100.0 ? 2 : p.outRate == 48000.0 ? 3
                             : p.outRate == 88200.0 ? 4 : p.outRate == 96000.0 ? 5 : 1;
            rateBox.setSelectedId (rateId, juce::dontSendNotification);
            tailBox.setSelectedId (p.tail == TailMode::autoDetect ? 1
                                   : p.tail == TailMode::fixedThree ? 2 : 3,
                                   juce::dontSendNotification);
            ditherBox.setSelectedId (juce::jlimit (1, 3, p.dither + 1),
                                     juce::dontSendNotification);
            normalizeToggle.setToggleState (! stems && p.normalize, juce::dontSendNotification);
            stemGroupBox.setSelectedId (juce::jlimit (1, 3, p.stemGroup + 1),
                                        juce::dontSendNotification);
            stemNameEditor.setText (p.stemNameTemplate.isNotEmpty()
                                        ? p.stemNameTemplate : juce::String ("{index} {track}"),
                                    false);
            applyingPreset = false;
        }

        void loadPresets (const juce::String& selectName = {})
        {
            allPresets = deserializeExportPresets (settings.getExportPresetsXml());
            visiblePresets.clear();
            presetBox.clear (juce::dontSendNotification);
            presetBox.addItem ("Custom", 1);
            for (const auto& preset : allPresets)
                if (preset.forStems == stems)
                {
                    presetBox.addItem (preset.name, 100 + (int) visiblePresets.size());
                    visiblePresets.push_back (preset);
                }

            int selected = 1;
            for (size_t i = 0; i < visiblePresets.size(); ++i)
                if (visiblePresets[i].name == selectName)
                    selected = 100 + (int) i;
            presetBox.setSelectedId (selected, juce::dontSendNotification);
            deletePresetButton.setEnabled (selected >= 100);
        }

        void savePreset (juce::String name)
        {
            name = name.trim();
            if (name.isEmpty())
                return;
            bool replaced = false;
            for (auto& preset : allPresets)
                if (preset.forStems == stems && preset.name.equalsIgnoreCase (name))
                {
                    preset.name = name;
                    preset.params = currentParams();
                    replaced = true;
                    break;
                }
            if (! replaced)
                allPresets.push_back ({ name, stems, currentParams() });
            settings.setExportPresetsXml (serializeExportPresets (allPresets));
            loadPresets (name);
        }

        void promptSavePreset()
        {
            auto window = std::make_shared<juce::AlertWindow> (
                "Save export preset", juce::String(), juce::MessageBoxIconType::NoIcon);
            const auto selectedName = presetBox.getSelectedId() >= 100
                                    ? presetBox.getText() : juce::String ("My Export");
            window->addTextEditor ("name", selectedName, "Name");
            window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
            window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            applyAlertActionRole (*window, "Save", ActionRole::primary);
            applyAlertActionRole (*window, "Cancel", ActionRole::quiet);
            juce::Component::SafePointer<ExportOptionsPanel> safe (this);
            window->enterModalState (true, juce::ModalCallbackFunction::create (
                [safe, window] (int result)
                {
                    if (result == 1 && safe != nullptr)
                        safe->savePreset (window->getTextEditorContents ("name"));
                }), false);
        }

        void deleteSelectedPreset()
        {
            const int index = presetBox.getSelectedId() - 100;
            if (! juce::isPositiveAndBelow (index, (int) visiblePresets.size()))
                return;
            const auto target = visiblePresets[(size_t) index].name;
            allPresets.erase (std::remove_if (allPresets.begin(), allPresets.end(),
                [&] (const ExportPreset& preset)
                {
                    return preset.forStems == stems && preset.name == target;
                }), allPresets.end());
            settings.setExportPresetsXml (serializeExportPresets (allPresets));
            loadPresets();
        }

        void promptDeleteSelectedPreset()
        {
            const int index = presetBox.getSelectedId() - 100;
            if (! juce::isPositiveAndBelow (index, (int) visiblePresets.size()))
                return;

            const auto name = visiblePresets[(size_t) index].name;
            auto window = std::make_shared<juce::AlertWindow> (
                "Delete export preset",
                "Delete \"" + name + "\"? This cannot be undone.",
                juce::MessageBoxIconType::QuestionIcon);
            window->addButton ("Delete", 1);
            window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            applyAlertActionRole (*window, "Delete", ActionRole::danger);
            applyAlertActionRole (*window, "Cancel", ActionRole::quiet);
            juce::Component::SafePointer<ExportOptionsPanel> safe (this);
            window->enterModalState (true, juce::ModalCallbackFunction::create (
                [safe, window] (int result)
                {
                    if (result == 1 && safe != nullptr)
                        safe->deleteSelectedPreset();
                }), false);
        }

        void markCustom()
        {
            if (applyingPreset)
                return;
            presetBox.setSelectedId (1, juce::dontSendNotification);
            deletePresetButton.setEnabled (false);
        }

        void wirePresetControls()
        {
            presetBox.onChange = [this]
            {
                const int index = presetBox.getSelectedId() - 100;
                if (juce::isPositiveAndBelow (index, (int) visiblePresets.size()))
                    applyParams (visiblePresets[(size_t) index].params);
                deletePresetButton.setEnabled (index >= 0);
            };
            savePresetButton.onClick = [this] { promptSavePreset(); };
            deletePresetButton.onClick = [this] { promptDeleteSelectedPreset(); };
            rangeBox.onChange = [this] { markCustom(); };
            formatBox.onChange = [this] { refreshCompanionOptions(); markCustom(); };
            companionBox.onChange = [this] { markCustom(); };
            rateBox.onChange = [this] { markCustom(); };
            stemGroupBox.onChange = [this] { markCustom(); };
            stemNameEditor.onTextChange = [this] { markCustom(); };
            tailBox.onChange = [this] { markCustom(); };
            ditherBox.onChange = [this] { markCustom(); };
            normalizeToggle.onClick = [this] { markCustom(); };
        }

        // Grey out the companion that matches what is already being exported -
        // "a FLAC copy of a FLAC" is not a choice, it is a mistake waiting.
        void refreshCompanionOptions()
        {
            const int fmt = formatBox.getSelectedId();
            companionBox.setItemEnabled (2, ! (fmt == 4 || fmt == 5));   // ogg
            companionBox.setItemEnabled (3, fmt != 3);                   // flac
            companionBox.setItemEnabled (4, fmt != 2);                   // wav16
            if (! companionBox.isItemEnabled (companionBox.getSelectedId()))
                companionBox.setSelectedId (1, juce::dontSendNotification);
        }

        AppSettings& settings;
        bool stems;
        bool applyingPreset = false;
        std::vector<ExportPreset> allPresets, visiblePresets;
        juce::Label presetLabel, rangeLabel, formatLabel, rateLabel, tailLabel, companionLabel,
                    ditherLabel, stemGroupLabel, stemNameLabel;
        juce::ComboBox presetBox, rangeBox, formatBox, rateBox, tailBox, companionBox, ditherBox,
                       stemGroupBox;
        juce::TextEditor stemNameEditor;
        ActionButton savePresetButton { "Save", ActionRole::secondary };
        ActionButton deletePresetButton { "Delete", ActionRole::quietDanger };
        juce::ToggleButton normalizeToggle { "Normalize to -1 dBTP" };
        ActionButton exportButton { "Export Now...", ActionRole::primary };
        ActionButton queueButton { "Add to Queue...", ActionRole::secondary };
        ActionButton cancelButton { "Cancel", ActionRole::quiet };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportOptionsPanel)
    };
}
