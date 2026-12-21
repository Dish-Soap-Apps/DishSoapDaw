#pragma once

#include "AmpSim.h"
#include "core/PluginUI.h"
#include "dsp/Biquad.h"
#include <map>
#include <cmath>
#include <complex>

namespace dishsoap
{
    // The amp's faceplate: a row of knobs (Drive in amber, the rest aqua), a
    // Cabinet + Mic selector strip, and two graphs drawn from the settings:
    // the frequency response of everything in the amp that shapes tone (on
    // Hz and dB scales), and the curve the preamp and power stage bend a
    // signal through, with the gate, sag and power read-outs under it.
    class AmpEditor : public juce::AudioProcessorEditor,
                      private juce::Timer
    {
    public:
        explicit AmpEditor (AmpSimProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            lnfAmber.arc = pui::warn;
            setLookAndFeel (&lnf);
            setTitle ("Dish Soap Amp");
            setDescription ("Four-channel guitar amplifier with boost, bias, sag, cabinet and room controls");

            addKnob ("input", "Input", &lnf);
            addKnob ("tight", "Tightness", &lnfAmber);
            addKnob ("gatehold", "Gate hold", &lnf);
            addKnob ("gaterelease", "Gate release", &lnf);
            addKnob ("cablow", "Low cut", &lnf);
            addKnob ("cabhigh", "High cut", &lnf);
            addKnob ("micblend", "Mic blend", &lnf);
            addKnob ("cabgain", "Cabinet level", &lnf);

            addKnob ("gate",      "Gate",     &lnf);
            addKnob ("drive",     "Drive",    &lnfAmber);
            addKnob ("boost",     "Boost",    &lnfAmber);
            addKnob ("bias",      "Bias",     &lnfAmber);
            addKnob ("sag",       "Sag",      &lnfAmber);
            addKnob ("master",    "Master",   &lnfAmber);
            addKnob ("power",     "Power",    &lnfAmber);
            addKnob ("bass",      "Bass",     &lnf);
            addKnob ("mid",       "Mid",      &lnf);
            addKnob ("treble",    "Treble",   &lnf);
            addKnob ("presence",  "Presence", &lnf);
            addKnob ("resonance", "Resonance", &lnf);
            addKnob ("reverb",    "Reverb",   &lnf);
            addKnob ("room",      "Room",     &lnf);
            addKnob ("level",     "Level",    &lnf);

            setupCombo (channelBox, "channel", channelAttach);
            setupCombo (cabBox, "cabinet", cabAttach);
            setupCombo (micBox, "mic",     micAttach);
            setupCombo (gateModeBox, "gatemode", gateModeAttach);
            setupCombo (cabSourceBox, "cabsource", cabSourceAttach);
            loadIR.setButtonText ("LOAD FILE...");
            loadIR.setTitle ("Load a cabinet impulse response");
            loadIR.setTooltip ("Load a cabinet impulse response: a mono or stereo WAV, AIFF or FLAC up to one second long. "
                               "Set Cabinet source to User IR to hear it. The audio is saved with presets.");
            loadIR.onClick = [this]
            {
                chooser = std::make_unique<juce::FileChooser> ("Load cabinet impulse response", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
                juce::Component::SafePointer<AmpEditor> safe (this);
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                    [safe] (const juce::FileChooser& chosen)
                    {
                        if (safe == nullptr || chosen.getResult() == juce::File()) return;
                        const auto result = safe->proc.loadCabinetIR (chosen.getResult());
                        safe->irStatus.setText (result.wasOk() ? safe->proc.getCabinetIRName() : result.getErrorMessage(),
                                               juce::dontSendNotification);
                        safe->irStatus.setTooltip (result.wasOk() ? "Cabinet IR is embedded in project/preset state." : result.getErrorMessage());
                    });
            };
            addAndMakeVisible (loadIR);
            irStatus.setText (proc.getCabinetIRName().isEmpty() ? noIrText : proc.getCabinetIRName(),
                              juce::dontSendNotification);
            irStatus.setFont (juce::FontOptions (10.0f));
            irStatus.setColour (juce::Label::textColourId, pui::dim);
            addAndMakeVisible (irStatus);

            static const juce::Colour pedalColours[] {
                juce::Colour (0xff50C8E8), juce::Colour (0xffFFB84D),
                juce::Colour (0xffD66B7D), juce::Colour (0xff8AD16D)
            };
            for (int slot = 0; slot < AmpSimProcessor::pedalSlotCount; ++slot)
            {
                pedalLnfs[(size_t) slot].arc = pedalColours[slot];
                const auto prefix = "pedal" + juce::String (slot + 1);
                setupCombo (pedalTypeBoxes[(size_t) slot], prefix + "type",
                            pedalTypeAttachments[(size_t) slot]);
                setupCombo (pedalWhereBoxes[(size_t) slot], prefix + "where",
                            pedalWhereAttachments[(size_t) slot]);
                addKnob (prefix + "amount", "Amount", &pedalLnfs[(size_t) slot]);
                addKnob (prefix + "tone", "Tone / Rate", &pedalLnfs[(size_t) slot]);
                addKnob (prefix + "mix", "Mix", &pedalLnfs[(size_t) slot]);
                addKnob (prefix + "level", "Level", &pedalLnfs[(size_t) slot]);
                auto& footswitch = pedalSwitches[(size_t) slot];
                footswitch.setClickingTogglesState (true);
                footswitch.setButtonText ("ON");
                footswitch.setTitle ("Pedal " + juce::String (slot + 1) + " enabled");
                footswitch.setTooltip ("Bypass this pedal while retaining its model and settings.");
                footswitch.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff24262a));
                footswitch.setColour (juce::TextButton::buttonOnColourId, pedalColours[slot].darker (.6f));
                addAndMakeVisible (footswitch);
                pedalSwitchAttachments[(size_t) slot] = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                    state, prefix + "enabled", footswitch);

                auto configureMove = [this, slot] (juce::TextButton& button, bool left)
                {
                    button.setButtonText (left ? juce::String::fromUTF8 ("\xE2\x86\x90")
                                               : juce::String::fromUTF8 ("\xE2\x86\x92"));
                    button.setTitle ((left ? "Move pedal left from slot " : "Move pedal right from slot ")
                                     + juce::String (slot + 1));
                    button.setColour (juce::TextButton::buttonColourId, pui::panelHi);
                    button.setColour (juce::TextButton::textColourOffId, pui::text);
                    button.onClick = [this, slot, left]
                    {
                        proc.swapPedals (slot, slot + (left ? -1 : 1));
                    };
                    addAndMakeVisible (button);
                };
                configureMove (pedalLeft[(size_t) slot], true);
                configureMove (pedalRight[(size_t) slot], false);
                pedalLeft[(size_t) slot].setEnabled (slot > 0);
                pedalRight[(size_t) slot].setEnabled (slot + 1 < AmpSimProcessor::pedalSlotCount);
            }

            showUnits();
            explainInactiveControls();
            lastIrName = proc.getCabinetIRName();
            setResizable (true, false);
            setResizeLimits (960, 780, 1600, 1100);
            setSize (1180, 856);
            timerCallback();
            startTimerHz (24);
        }

        ~AmpEditor() override
        {
            stopTimer();
            for (auto& entry : knobs) entry.second.slider->setLookAndFeel (nullptr);
            setLookAndFeel (nullptr);
        }
        void timerCallback() override
        {
            const auto name = proc.getCabinetIRName();
            if (name != lastIrName)
            {
                lastIrName = name;
                irStatus.setText (name.isEmpty() ? noIrText : name, juce::dontSendNotification);
            }
            nameKnobsForPedals();
            for (int slot = 0; slot < AmpSimProcessor::pedalSlotCount; ++slot)
            {
                auto& pedal = pedalSwitches[(size_t) slot];
                const bool hasModel = raw (("pedal" + juce::String (slot + 1) + "type").toRawUTF8()) > .5f;
                pui::setActive (pedal, hasModel);
                pedal.setButtonText (! hasModel ? "EMPTY" : pedal.getToggleState() ? "ON" : "BYPASSED");
            }
            dimInactiveControls();
            // The input peak marker on the drive curve falls back gently.
            shownInputPeak = juce::jmax (proc.uiInputPeak.load (std::memory_order_relaxed),
                                         shownInputPeak * 0.85f);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());

            g.setColour (warn); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);  g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (17.0f).withStyle ("Bold"));
            g.drawText ("Amp", 38, 0, 300, 38, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.5f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 GUITAR AMP"),
                        0, 0, getWidth() - 16, 38, juce::Justification::centredRight);

            card (g, faceplate.toFloat());
            card (g, strip.toFloat());
            card (g, pedalboard.toFloat());
            card (g, toneCard.toFloat());
            card (g, driveCard.toFloat());
            header (g, faceplate, "AMP HEAD");
            header (g, pedalboard, juce::String::fromUTF8 ("PEDALS  \xE2\x80\xA2  SIGNAL ORDER: AMP FRONT PEDALS \xE2\x86\x92 PREAMP \xE2\x86\x92 FX LOOP PEDALS \xE2\x86\x92 POWER AMP \xE2\x86\x92 CABINET"));
            header (g, toneCard, "MODELED TONE RESPONSE");
            header (g, driveCard, "DRIVE CURVE");

            static const juce::Colour pedalColours[] {
                juce::Colour (0xff287C95), juce::Colour (0xff9A6426),
                juce::Colour (0xff8B3E51), juce::Colour (0xff4E7F42)
            };
            for (int slotIndex = 0; slotIndex < AmpSimProcessor::pedalSlotCount; ++slotIndex)
            {
                const auto bounds = pedalBounds[(size_t) slotIndex].toFloat();
                const auto colour = pedalColours[slotIndex];
                g.setColour (colour.darker (0.38f));
                g.fillRoundedRectangle (bounds, 7.0f);
                g.setColour (colour.brighter (0.25f).withAlpha (0.78f));
                g.drawRoundedRectangle (bounds, 7.0f, 1.2f);
                g.setColour (pui::text);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ("PEDAL " + juce::String (slotIndex + 1),
                            juce::Rectangle<float> (bounds.getX() + 8.0f, bounds.getY() + 5.0f,
                                                    58.0f, 14.0f),
                            juce::Justification::centredLeft);
                // What each of the pedal's two drop-downs chooses.
                g.setColour (pui::text.withAlpha (0.78f));
                g.setFont (juce::FontOptions (10.0f));
                const auto& typeBox = pedalTypeBoxes[(size_t) slotIndex].getBounds();
                const auto& whereBox = pedalWhereBoxes[(size_t) slotIndex].getBounds();
                g.drawText ("Pedal type", typeBox.getX() + 2, typeBox.getY() - 15, typeBox.getWidth(), 13,
                            juce::Justification::centredLeft);
                g.drawText ("Placement", whereBox.getX() + 2, whereBox.getY() - 15, whereBox.getWidth(), 13,
                            juce::Justification::centredLeft);
                const auto prefix = "pedal" + juce::String (slotIndex + 1);
                const bool active = raw ((prefix + "type").toRawUTF8()) > 0.5f
                    && raw ((prefix + "enabled").toRawUTF8()) > .5f;
                g.setColour (active ? juce::Colour (0xffB8FF70) : juce::Colour (0xff20242B));
                g.fillEllipse (bounds.getRight() - 18.0f, bounds.getY() + 7.0f, 7.0f, 7.0f);
            }

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("CHANNEL", channelLabel, juce::Justification::centredLeft);
            g.drawText ("CABINET", cabLabel, juce::Justification::centredLeft);
            g.drawText ("MIC", micLabel, juce::Justification::centredLeft);
            g.drawText ("CABINET SOURCE", cabSourceLabel, juce::Justification::centredLeft);
            // The gate mode's caption sits over its box, beside the Gate dial,
            // like a knob's name.
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Gate mode", gateModeLabel, juce::Justification::centred);

            paintTone  (g, toneCard.reduced (12).withTrimmedTop (12));
            paintDrive (g, driveCard.reduced (12).withTrimmedTop (12));
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (38);
            body.reduce (12, 10);

            // The amp head keeps its two knob rows (the gate mode's drop-down
            // sits in the top one, beside the Gate dial it belongs to); the
            // strip is one row of full-size drop-downs; each pedal is a row of
            // captioned drop-downs, its knobs and a row of buttons. The
            // curves take what is left.
            const int control = pui::knobgrid::control;
            const int headHeight = juce::jlimit (215, 280, (int) ((float) body.getHeight() * .29f));
            // The strip is one row when the window is wide enough, else two.
            const bool stripInOneRow = body.getWidth() >= 1120;
            const int boardHeight = juce::jlimit (stripInOneRow ? 258 : 240, 300, (int) ((float) body.getHeight() * .325f));
            faceplate = body.removeFromTop (headHeight); body.removeFromTop (8);
            strip     = body.removeFromTop (10 + (stripInOneRow ? control : 2 * control + 8) + 8);
            body.removeFromTop (8);
            pedalboard = body.removeFromTop (boardHeight); body.removeFromTop (8);
            toneCard  = body.removeFromLeft ((int) ((float) body.getWidth() * 0.58f));
            body.removeFromLeft (10);
            driveCard = body;

            auto fp = faceplate.reduced (10); fp.removeFromTop (18);
            auto topRow = fp.removeFromTop (fp.getHeight() / 2);
            auto bottomRow = fp;
            const std::array<juce::String, 11> topOrder {
                "input", "gate", "gatehold", "gaterelease", "drive", "tight", "boost", "bias", "sag", "master", "power" };
            const std::array<juce::String, 12> bottomOrder {
                "bass", "mid", "treble", "presence", "resonance", "cablow", "cabhigh", "micblend", "cabgain", "reverb", "room", "level" };
            // The gate mode takes a wider cell straight after the Gate dial.
            constexpr int gateModeWidth = 140;
            {
                auto row = topRow;
                const int width = (row.getWidth() - gateModeWidth) / (int) topOrder.size();
                for (const auto& id : topOrder)
                {
                    placeKnob (knobs[id], row.removeFromLeft (width));
                    if (id == "gate")
                    {
                        auto cell = row.removeFromLeft (gateModeWidth).reduced (6, 0);
                        const auto& gateKnob = knobs["gate"];
                        gateModeLabel = cell.withY (gateKnob.labelArea.getY()).withHeight (gateKnob.labelArea.getHeight());
                        gateModeBox.setBounds (cell.getX(), gateModeLabel.getBottom() + 4, cell.getWidth(), control);
                    }
                }
            }
            {
                auto row = bottomRow;
                const int width = row.getWidth() / (int) bottomOrder.size();
                for (const auto& id : bottomOrder)
                    placeKnob (knobs[id], row.removeFromLeft (width));
            }

            // One row: the channel, then the cabinet, its mic and where the
            // cabinet sound comes from (the model, or a loaded file).
            auto si = strip.reduced (12, 0).withSizeKeepingCentre (strip.getWidth() - 24,
                                                                   stripInOneRow ? control : 2 * control + 8);
            auto secondRow = stripInOneRow ? juce::Rectangle<int>() : si.removeFromBottom (control);
            si = si.removeFromTop (control);
            channelLabel = si.removeFromLeft (58);
            channelBox.setBounds (si.removeFromLeft (112));
            si.removeFromLeft (24);
            cabLabel = si.removeFromLeft (60);
            cabBox.setBounds (si.removeFromLeft (100));
            si.removeFromLeft (24);
            micLabel = si.removeFromLeft (32);
            micBox.setBounds (si.removeFromLeft (100));
            if (! stripInOneRow)
                si = secondRow;
            else
                si.removeFromLeft (24);
            cabSourceLabel = si.removeFromLeft (104);
            cabSourceBox.setBounds (si.removeFromLeft (120));
            si.removeFromLeft (10);
            loadIR.setBounds (si.removeFromLeft (118));
            si.removeFromLeft (10);
            irStatus.setBounds (si);

            auto board = pedalboard.reduced (10, 8);
            board.removeFromTop (16);
            const int pedalWidth = (board.getWidth() - 24) / AmpSimProcessor::pedalSlotCount;
            for (int slotIndex = 0; slotIndex < AmpSimProcessor::pedalSlotCount; ++slotIndex)
            {
                auto pedal = board.removeFromLeft (pedalWidth);
                pedalBounds[(size_t) slotIndex] = pedal;
                if (slotIndex + 1 < AmpSimProcessor::pedalSlotCount) board.removeFromLeft (8);
                auto inside = pedal.reduced (8, 6);
                inside.removeFromTop (16);
                inside.removeFromTop (14);                 // the two drop-downs' captions (paint)
                auto selectors = inside.removeFromTop (control);
                pedalTypeBoxes[(size_t) slotIndex].setBounds (
                    selectors.removeFromLeft ((int) ((float) selectors.getWidth() * 0.61f)));
                selectors.removeFromLeft (5);
                pedalWhereBoxes[(size_t) slotIndex].setBounds (selectors);
                inside.removeFromTop (4);
                auto movement = inside.removeFromBottom (control);
                inside.removeFromBottom (4);
                pedalLeft[(size_t) slotIndex].setBounds (movement.removeFromLeft (40).reduced (2, 0));
                pedalRight[(size_t) slotIndex].setBounds (movement.removeFromRight (40).reduced (2, 0));
                pedalSwitches[(size_t) slotIndex].setBounds (movement.reduced (6, 0));
                auto knobRow = inside;
                const auto prefix = "pedal" + juce::String (slotIndex + 1);
                const std::array<juce::String, 4> knobIds {
                    prefix + "amount", prefix + "tone", prefix + "mix", prefix + "level"
                };
                const int width = knobRow.getWidth() / (int) knobIds.size();
                for (const auto& id : knobIds)
                    placeKnob (knobs[id], knobRow.removeFromLeft (width));
            }
        }

    private:
        // ── Tone response ─────────────────────────────────────────────────────
        // What the amp does to each frequency of a quiet signal, from the
        // settings: the channel's own filters, Tightness, Boost's bass cut,
        // the tone stack as the channel voices it, Resonance and Presence,
        // the modeled cabinet with its two blended mics, Cab Level, and the
        // Low and High Cuts. A loaded cabinet IR replaces the modeled cabinet
        // in the sound, so it is left out of the curve and the graph says so.
        // Gains that only make everything louder (Drive, Master, Level) and
        // the pedals, room and reverb are not part of it.
        static constexpr int tonePoints = 200;
        static constexpr float toneLowHz = 20.0f, toneHighHz = 20000.0f;
        static constexpr float toneBottomDb = -30.0f, toneTopDb = 18.0f;

        static float toneFrequency (int point) noexcept
        {
            return toneLowHz * std::pow (toneHighHz / toneLowHz, (float) point / (float) (tonePoints - 1));
        }

        // Tightness and Boost each blend a high-passed copy of the signal
        // with the signal itself, so the blend needs the high-pass's phase as
        // well as its size: dsp::Biquad's high-pass (the cookbook one, at
        // 0.707) worked out here as a complex response at one frequency.
        static std::complex<double> highpassResponse (double frequency, double cutoff, double rate) noexcept
        {
            const double w0 = juce::MathConstants<double>::twoPi * cutoff / rate;
            const double cosw = std::cos (w0), alpha = std::sin (w0) / (2.0 * 0.707);
            const double b0 = (1.0 + cosw) * 0.5, b1 = -(1.0 + cosw), a0 = 1.0 + alpha;
            const double w = juce::MathConstants<double>::twoPi * frequency / rate;
            const auto z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
            return (b0 + b1 * z1 + b0 * z2) / (a0 - 2.0 * cosw * z1 + (1.0 - alpha) * z2);
        }

        // The modeled cabinet's two mic impulses as frequency responses.
        // Worked out again only when the cabinet, mic or sample rate changes.
        void refreshCabinetResponse (int cabinet, int mic, double rate)
        {
            if (cabinet == cabinetShown && mic == micShown && std::abs (rate - cabinetRateShown) < 0.5)
                return;
            cabinetShown = cabinet; micShown = mic; cabinetRateShown = rate;
            std::array<float, AmpSimProcessor::cabinetKernelSize> first {}, second {};
            AmpSimProcessor::makeCabinetKernel (cabinet - 1, mic, rate, first);
            AmpSimProcessor::makeCabinetKernel (cabinet - 1, (mic + 1) % 3, rate, second);
            for (int point = 0; point < tonePoints; ++point)
            {
                const double w = juce::MathConstants<double>::twoPi * (double) toneFrequency (point) / rate;
                const auto step = std::polar (1.0, -w);
                std::complex<double> turn (1.0, 0.0), a, b;
                for (int tap = 0; tap < AmpSimProcessor::cabinetKernelSize; ++tap)
                {
                    a += (double) first[(size_t) tap] * turn;
                    b += (double) second[(size_t) tap] * turn;
                    turn *= step;
                }
                micResponse[(size_t) point] = a;
                secondMicResponse[(size_t) point] = b;
            }
        }

        void paintTone (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto keyRow = area.removeFromTop (16);
            area.removeFromTop (3);
            auto hzRow = area.removeFromBottom (13);
            auto scale = area.removeFromLeft (30);
            auto r = area.toFloat();
            if (r.getWidth() < 40.0f || r.getHeight() < 24.0f) return;
            displayPanel (g, r);

            double s = proc.getSampleRate(); if (s <= 0.0) s = 48000.0;
            double os = proc.uiOversampledRate.load (std::memory_order_relaxed);
            if (os <= 0.0) os = s * 4.0;

            const int channel = juce::jlimit (0, 3, (int) raw ("channel"));
            const int cab = juce::jlimit (0, 3, (int) raw ("cabinet"));
            const int mic = juce::jlimit (0, 2, (int) raw ("mic"));
            const auto irName = proc.getCabinetIRName();
            const bool userIr = raw ("cabsource") > 0.5f && irName.isNotEmpty();
            const bool modeledCab = ! userIr && cab > 0;

            // The same numbers the amp uses for each channel (AmpSimProcessor::processChunk).
            static constexpr float inputCutoffs[]    { 55.0f, 70.0f, 95.0f, 58.0f };
            static constexpr float interHp1Cutoffs[] { 28.0f, 75.0f, 115.0f, 42.0f };
            static constexpr float interHp2Cutoffs[] { 22.0f, 60.0f,  90.0f, 35.0f };
            static constexpr float interCutoffs[]    { 10500.0f, 6400.0f, 5800.0f, 4800.0f };
            static constexpr float midFrequencies[]  { 520.0f, 720.0f, 780.0f, 540.0f };
            const float driveNorm = juce::jlimit (0.0f, 1.0f, raw ("drive") / 40.0f);
            const float bass = raw ("bass"), midDb = raw ("mid"), treble = raw ("treble");
            const float tight = raw ("tight"), boost = raw ("boost");
            const float cabLow = raw ("cablow"), cabHigh = raw ("cabhigh");
            const double cabLevel = juce::Decibels::decibelsToGain ((double) raw ("cabgain"));
            const double micBlend = raw ("micblend");

            // At the preamp's oversampled rate.
            dsp::Biquad inHp, brightCap, interHp1, interHp2, interLp, lastLp, dcBlock, lo, md, hi, pr, rs;
            inHp.makeHighpass    (os, inputCutoffs[channel], 0.707f);
            brightCap.makeHighShelf (os, channel == 0 ? 3100.0f : 2400.0f,
                                     channel == 0 ? (2.0f * (1.0f - driveNorm))
                                                  : (channel == 1 ? (3.2f * (1.0f - driveNorm)) : 0.0f));
            interHp1.makeHighpass (os, interHp1Cutoffs[channel], 0.707f);
            interHp2.makeHighpass (os, interHp2Cutoffs[channel], 0.707f);
            interLp.makeLowpass  (os, interCutoffs[channel], 0.707f);
            lastLp.makeLowpass   (os, interCutoffs[channel] * 0.92f, 0.707f);
            dcBlock.makeHighpass (os, 18.0f, 0.707f);
            lo.makeLowShelf  (os, channel == 2 ? 105.0f : 120.0f, bass - midDb * 0.14f + treble * 0.035f);
            md.makePeak      (os, midFrequencies[channel], channel == 2 ? 0.82f : 0.68f,
                              midDb - bass * 0.10f - treble * 0.07f);
            hi.makeHighShelf (os, channel == 0 ? 2850.0f : 3200.0f, treble - midDb * 0.09f + bass * 0.025f);
            pr.makeHighShelf (os, 3500.0f, raw ("presence"));
            rs.makePeak      (os, 100.0f, 1.2f, raw ("resonance"));

            // At the host's rate: the cabinet, the two cuts and the output's DC filter.
            dsp::Biquad chp, clp, scoop, cpres, lowCut, highCut, finalDc;
            if (modeledCab)
            {
                const auto v = AmpSimProcessor::voiceFor (cab, mic);
                chp.makeHighpass (s, v.hp, 0.707f);
                clp.makeLowpass  (s, v.lp, 0.707f);
                scoop.makePeak   (s, v.scoopF, 1.0f, v.scoopDb);
                cpres.makePeak   (s, v.presF, 1.2f, v.presDb);
                refreshCabinetResponse (cab, mic, s);
            }
            const bool lowCutOn = cabLow > 20.05f, highCutOn = cabHigh < 19999.0f;
            lowCut.makeHighpass (s, cabLow, 0.707f);
            highCut.makeLowpass (s, std::min ((float) s * 0.45f, cabHigh), 0.707f);
            finalDc.makeHighpass (s, 12.0f, 0.707f);

            const float logLo = std::log (toneLowHz), logHi = std::log (toneHighHz);
            auto X = [&] (float hz) { return r.getX() + (std::log (hz) - logLo) / (logHi - logLo) * r.getWidth(); };
            auto Y = [&] (float db) { return r.getBottom() - (db - toneBottomDb) / (toneTopDb - toneBottomDb) * r.getHeight(); };

            // The scales: Hz along the bottom, dB up the side.
            g.setFont (juce::FontOptions (10.0f));
            for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
            {
                const bool decade = hz == 100.0f || hz == 1000.0f || hz == 10000.0f;
                g.setColour (line.withAlpha (decade ? 0.58f : 0.26f));
                g.drawVerticalLine ((int) X (hz), r.getY() + 1.0f, r.getBottom() - 1.0f);
                if (decade)
                {
                    g.setColour (faint);
                    g.drawText (hz < 1000.0f ? "100 Hz" : (hz < 10000.0f ? "1 kHz" : "10 kHz"),
                                (int) X (hz) - 30, hzRow.getY(), 60, hzRow.getHeight(), juce::Justification::centred);
                }
            }
            g.setColour (faint);
            g.drawText ("20 Hz", (int) r.getX(), hzRow.getY(), 44, hzRow.getHeight(), juce::Justification::centredLeft);
            for (int db = 12; db >= -24; db -= 12)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.42f));
                g.drawHorizontalLine ((int) Y ((float) db), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText ((db > 0 ? "+" : "") + juce::String (db), scale.getX(), (int) Y ((float) db) - 6,
                            scale.getWidth() - 4, 12, juce::Justification::centredRight);
            }

            // The curve.
            juce::Path p;
            bool started = false;
            float lastX = r.getX();
            for (int point = 0; point < tonePoints; ++point)
            {
                const double freq = toneFrequency (point);
                if (freq > s * 0.49) break;
                double gain = inHp.magnitude (freq, os);
                gain *= std::abs (1.0 + (highpassResponse (freq, 220.0, os) - 1.0) * (double) (tight * 0.88f));
                if (boost > 0.0001f)
                    gain *= std::abs (1.0 + (highpassResponse (freq, 720.0, os) - 1.0) * (double) (boost * 0.98f));
                const double inter = interLp.magnitude (freq, os);
                if (channel == 0 || channel == 1)
                    gain *= brightCap.magnitude (freq, os);
                gain *= interHp1.magnitude (freq, os) * interHp2.magnitude (freq, os);
                gain *= inter * inter * lastLp.magnitude (freq, os) * dcBlock.magnitude (freq, os);
                gain *= lo.magnitude (freq, os) * md.magnitude (freq, os) * hi.magnitude (freq, os);
                gain *= rs.magnitude (freq, os) * pr.magnitude (freq, os);
                if (modeledCab)
                {
                    const double hp = chp.magnitude (freq, s), lp = clp.magnitude (freq, s);
                    gain *= hp * hp * lp * lp * scoop.magnitude (freq, s) * cpres.magnitude (freq, s);
                    const auto& a = micResponse[(size_t) point];
                    gain *= std::abs (a + (secondMicResponse[(size_t) point] - a) * micBlend);
                }
                gain *= cabLevel;
                if (lowCutOn)  gain *= lowCut.magnitude (freq, s);
                if (highCutOn) gain *= highCut.magnitude (freq, s);
                gain *= finalDc.magnitude (freq, s);

                const float db = juce::jlimit (toneBottomDb - 6.0f, toneTopDb + 6.0f,
                                               (float) (20.0 * std::log10 (juce::jmax (1.0e-6, gain))));
                const float px = X ((float) freq), py = Y (db);
                if (! started) { p.startNewSubPath (px, py); started = true; } else p.lineTo (px, py);
                lastX = px;
            }
            if (started)
            {
                g.saveState();
                g.reduceClipRegion (area.reduced (1));
                auto fill = p;
                fill.lineTo (lastX, r.getBottom()); fill.lineTo (r.getX(), r.getBottom()); fill.closeSubPath();
                g.setColour (warn.withAlpha (0.14f)); g.fillPath (fill);
                g.setColour (warn.withAlpha (0.25f)); g.strokePath (p, juce::PathStrokeType (4.0f));
                g.setColour (warn);                   g.strokePath (p, juce::PathStrokeType (2.0f));
                g.restoreState();
            }

            // A loaded IR is the cabinet: say so where the cabinet would show.
            if (userIr)
            {
                g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
                const auto shortName = irName.length() > 26 ? irName.substring (0, 25) + "..." : irName;
                const juce::String note = "Cabinet is your IR \"" + shortName + "\": its response is not drawn";
                const int wanted = juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), note) + 16;
                const auto tab = juce::Rectangle<int> (juce::jmin (wanted, area.getWidth() - 12), 16)
                                     .withCentre ({ area.getCentreX(), area.getY() + 14 });
                g.setColour (bg0.withAlpha (0.88f));
                g.fillRoundedRectangle (tab.toFloat(), 3.0f);
                g.setColour (text);
                g.drawText (note, tab.reduced (6, 0), juce::Justification::centred);
            }

            // What the curve is, and what it leaves out.
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", keyRow.removeFromLeft (30).withTrimmedRight (4), juce::Justification::centredRight);
            legendKey (g, keyRow, warn, modeledCab ? "Channel, tone stack, cabinet and cuts"
                                                   : (userIr ? "Channel, tone stack and cuts"
                                                             : "Channel, tone stack and cuts (cabinet off)"));
            const juce::Font captionFont (juce::FontOptions (10.0f));
            for (const char* caption : { "Quiet-signal response. Pedals, room and reverb are not drawn.",
                                         "Pedals, room, reverb not drawn" })
                if (juce::GlyphArrangement::getStringWidthInt (captionFont, caption) <= keyRow.getWidth())
                {
                    g.setColour (faint); g.setFont (captionFont);
                    g.drawText (caption, keyRow, juce::Justification::centredRight);
                    break;
                }
        }

        // ── Drive curve ───────────────────────────────────────────────────────
        // The height a sample comes out at for each height it goes in at,
        // through Input, Boost, Drive, the channel's three stages, Master and
        // the power stage, with the tone filters left out. Both axes run from
        // -1 to +1, full scale. The grey dots are the input's current peak.
        // Under it, what the gate, Sag and Power are taking off right now.
        void paintDrive (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto keyRow = area.removeFromTop (16);
            area.removeFromTop (3);
            auto lowerStatus = area.removeFromBottom (14);
            auto upperStatus = area.removeFromBottom (14);
            area.removeFromBottom (3);
            auto r = area.toFloat();
            if (r.getWidth() < 40.0f || r.getHeight() < 24.0f) return;
            displayPanel (g, r);

            const float inGain = juce::Decibels::decibelsToGain (raw ("input"));
            const float drive = juce::Decibels::decibelsToGain (raw ("drive"));
            const int channel = juce::jlimit (0, 3, (int) raw ("channel"));
            const float bias = raw ("bias");
            const float boost = raw ("boost");
            const float master = raw ("master");
            const float power = raw ("power");
            static constexpr float firstStage[]  { 0.72f, 1.02f, 1.24f, 1.72f };
            static constexpr float secondStage[] { 0.56f, 0.88f, 1.12f, 1.36f };
            static constexpr float thirdStage[]  { 0.34f, 0.66f, 0.96f, 1.18f };
            static constexpr float baseBias[]    { 0.06f, 0.16f, 0.10f, 0.24f };
            static constexpr float stageAsym[]   { 0.18f, 0.42f, 0.32f, 0.58f };
            const float offset = baseBias[channel] + bias * 0.24f;
            const float intoPreamp = inGain * (1.0f + boost * 1.65f) * drive;
            auto shape = [&] (float v)
            {
                const float first = AmpSimProcessor::triodeShape (
                    v * intoPreamp, firstStage[channel], offset, stageAsym[channel]);
                const float second = AmpSimProcessor::triodeShape (
                    first, secondStage[channel], -offset * 0.35f, stageAsym[channel] * 0.75f);
                const float thirdOffset = offset * (channel == 2 ? 0.20f : 0.38f);
                float y = AmpSimProcessor::triodeShape (
                    second, thirdStage[channel], thirdOffset, stageAsym[channel] * 0.85f);
                if (channel == 2)
                    y = AmpSimProcessor::triodeShape (y, 1.06f, -0.05f, 0.22f);
                y *= (0.18f + master * 1.82f) * std::min (1.0f, master / .08f);
                const float powerGain = 0.92f + power * 3.1f;
                const float upper = std::tanh (y * powerGain + 0.022f) - std::tanh (0.022f);
                const float lower = std::tanh (y * powerGain * 0.965f - 0.016f)
                                  - std::tanh (-0.016f);
                return y + (upper * 0.515f + lower * 0.485f - y) * power;
            };
            auto X = [&] (float v) { return r.getCentreX() + v * r.getWidth() * 0.46f; };
            auto Y = [&] (float v) { return r.getCentreY() - v * r.getHeight() * 0.46f; };

            // The axes, with a tick at full scale each way.
            g.setColour (line.withAlpha (0.7f));
            g.drawVerticalLine ((int) r.getCentreX(), r.getY() + 1.0f, r.getBottom() - 1.0f);
            g.drawHorizontalLine ((int) r.getCentreY(), r.getX() + 1.0f, r.getRight() - 1.0f);
            for (float end : { -1.0f, 1.0f })
            {
                g.drawVerticalLine ((int) X (end), r.getCentreY() - 3.0f, r.getCentreY() + 4.0f);
                g.drawHorizontalLine ((int) Y (end), r.getCentreX() - 3.0f, r.getCentreX() + 4.0f);
            }

            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            // No drive at all would be this straight line.
            g.setColour (dim.withAlpha (0.45f));
            g.drawLine (X (-1.0f), Y (-1.0f), X (1.0f), Y (1.0f), 1.0f);

            juce::Path p;
            for (int i = 0; i <= 160; ++i)
            {
                const float v = -1.0f + 2.0f * (float) i / 160.0f;
                const float y = juce::jlimit (-1.4f, 1.4f, shape (v));
                if (i == 0) p.startNewSubPath (X (v), Y (y)); else p.lineTo (X (v), Y (y));
            }
            g.setColour (accent.withAlpha (0.25f)); g.strokePath (p, juce::PathStrokeType (5.0f));
            g.setColour (accent);                   g.strokePath (p, juce::PathStrokeType (2.2f));

            // How far along the curve the playing reaches right now.
            const bool playing = shownInputPeak > 0.001f;
            if (playing)
            {
                const float reach = juce::jmin (1.0f, shownInputPeak / inGain);
                for (float v : { -reach, reach })
                {
                    const float dx = X (v), dy = Y (juce::jlimit (-1.4f, 1.4f, shape (v)));
                    g.setColour (bg0);     g.fillEllipse (dx - 5.0f, dy - 5.0f, 10.0f, 10.0f);
                    g.setColour (before);  g.fillEllipse (dx - 3.5f, dy - 3.5f, 7.0f, 7.0f);
                }
            }
            g.restoreState();

            // Axis names sit in the two corners the curve never crosses.
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("Signal out \xE2\x86\x91"), (int) r.getX() + 6, (int) r.getY() + 3,
                        juce::jmax (10, (int) r.getWidth() / 2 - 12), 12, juce::Justification::centredLeft);
            g.drawText (juce::String::fromUTF8 ("Signal in \xE2\x86\x92"), (int) r.getCentreX() + 6, (int) r.getBottom() - 15,
                        juce::jmax (10, (int) r.getWidth() / 2 - 12), 12, juce::Justification::centredRight);
            g.drawText ("+1", (int) X (1.0f) - 22, (int) r.getCentreY() + 4, 24, 12, juce::Justification::centredRight);
            g.drawText ("-1", (int) X (-1.0f) - 2, (int) r.getCentreY() - 16, 24, 12, juce::Justification::centredLeft);
            g.drawText ("+1", (int) r.getCentreX() - 29, (int) Y (1.0f) + 1, 24, 12, juce::Justification::centredRight);
            g.drawText ("-1", (int) r.getCentreX() + 6, (int) Y (-1.0f) - 13, 24, 12, juce::Justification::centredLeft);

            // The key.
            legendKey (g, keyRow, accent, "Preamp and power stage");
            legendKey (g, keyRow, dim.withAlpha (0.6f), "Clean (1:1)");
            legendKey (g, keyRow, before, "Input peak now");

            // What is being taken off right now, each named after its control.
            // Never "-0.0": nothing taken off reads as a plain 0.0.
            const auto takesOff = [] (float fractionRemoved)
            {
                const float db = -juce::Decibels::gainToDecibels (
                    juce::jlimit (0.001f, 1.0f, 1.0f - fractionRemoved), -60.0f);
                return db < 0.05f ? 0.0f : db;
            };
            const auto status = [&] (juce::Rectangle<int> where, const juce::String& words, bool active,
                                     juce::Justification side)
            {
                g.setColour (active ? takenOff : dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (words, where, side);
            };
            const float peakDb = juce::Decibels::gainToDecibels (shownInputPeak, -100.0f);
            const float gateGain = proc.uiGateGain.load (std::memory_order_relaxed);
            const float gateDb = -juce::Decibels::gainToDecibels (juce::jlimit (0.0f, 1.0f, gateGain), -80.0f);
            const float sagDb = takesOff (proc.uiSagReduction.load (std::memory_order_relaxed));
            const float powerDb = takesOff (proc.uiPowerReduction.load (std::memory_order_relaxed));
            const bool gateOn = raw ("gate") > -79.95f;

            auto upperLeft = upperStatus.removeFromLeft (upperStatus.getWidth() / 2);
            auto lowerLeft = lowerStatus.removeFromLeft (lowerStatus.getWidth() / 2);
            status (upperLeft, playing ? "Input peak " + juce::String (peakDb, 1) + " dB" : juce::String ("Input: silent"),
                    false, juce::Justification::centredLeft);
            status (upperStatus, ! gateOn ? juce::String ("Gate: off")
                                 : gateDb < 0.1f ? juce::String ("Gate: open")
                                 : gateDb >= 59.9f ? juce::String ("Gate: closed")
                                 : "Gate takes off " + juce::String (gateDb, 1) + " dB",
                    gateOn && gateDb >= 0.1f, juce::Justification::centredRight);
            status (lowerLeft, "Sag takes off " + juce::String (sagDb, 1) + " dB",
                    sagDb >= 0.1f, juce::Justification::centredLeft);
            status (lowerStatus, "Power takes off " + juce::String (powerDb, 1) + " dB",
                    powerDb >= 0.1f, juce::Justification::centredRight);
        }

        // ── helpers ───────────────────────────────────────────────────────────
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

        // A knob in its cell: the name, the dial right under it and the
        // read-out right under that, the group centred in the cell with at
        // least the grid's row gap left over.
        struct Knob;
        static void placeKnob (Knob& knob, juce::Rectangle<int> cell)
        {
            using namespace pui::knobgrid;
            const int dialRoom = juce::jlimit (dial, 72, juce::jmin (cell.getWidth() - 8,
                                                                     cell.getHeight() - label - value - rowGap));
            const int blockHeight = label + dialRoom + value;
            auto block = cell.withY (cell.getY() + juce::jmax (0, (cell.getHeight() - blockHeight) / 2))
                             .withHeight (blockHeight);
            knob.labelArea = block.removeFromTop (label);
            knob.slider->setBounds (block.reduced (1, 0));
        }

        // What a pedal's first two knobs do depends on the pedal (AmpSim.cpp,
        // the pedal switch): the names follow the pedal chosen in each slot.
        struct PedalKnobNames { const char* amount; const char* amountTip; const char* tone; const char* toneTip; };
        static PedalKnobNames pedalKnobNames (int type) noexcept
        {
            switch (type)
            {
                case 1:  return { "Sustain", "How hard the compressor squeezes: lower threshold and higher ratio together.",
                                  "Release", "How quickly the compressor lets go." };
                case 2:  return { "Boost", "How much louder the pedal makes the signal.",
                                  "Treble", "How much of the boost goes to the highs rather than the whole sound." };
                case 3:
                case 4:  return { "Drive", "How hard the pedal clips the signal.",
                                  "Tone", "Dark to bright." };
                case 5:  return { "Fuzz", "How much fuzz.",
                                  "Tone", "Dark to bright; also how lopsided the fuzz is." };
                case 6:  return { "Position", "Where the wah pedal is rocked: heel (low) to toe (high).",
                                  "Resonance", "How sharp and vocal the wah peak is." };
                case 7:
                case 8:  return { "Depth", "How far the sweep moves.",
                                  "Rate", "How fast the sweep moves." };
                case 9:  return { "Time", "How long until each echo.",
                                  "Feedback", "How many echoes come back; more also makes them brighter." };
                default: return { "Amount", "The pedal's main control.",
                                  "Tone", "The pedal's tone or speed control." };
            }
        }

        void nameKnobsForPedals()
        {
            for (int slot = 0; slot < AmpSimProcessor::pedalSlotCount; ++slot)
            {
                const int type = juce::roundToInt (raw (("pedal" + juce::String (slot + 1) + "type").toRawUTF8()));
                if (type == pedalTypeShown[(size_t) slot])
                    continue;
                pedalTypeShown[(size_t) slot] = type;
                const auto names = pedalKnobNames (type);
                const auto prefix = "pedal" + juce::String (slot + 1);
                const juce::String needsPedal (" Works when this pedal has a model and is switched on.");
                auto& amount = knobs[prefix + "amount"];
                amount.label = names.amount;
                amount.slider->setTitle (names.amount);
                amount.slider->setTooltip (juce::String (names.amount) + ": " + names.amountTip + needsPedal);
                amount.slider->updateText();
                auto& tone = knobs[prefix + "tone"];
                tone.label = names.tone;
                tone.slider->setTitle (names.tone);
                tone.slider->setTooltip (juce::String (names.tone) + ": " + names.toneTip + needsPedal);
                tone.slider->updateText();
            }
        }

        // Every read-out says what its number is. Called once the knobs have
        // their attachments, which install the plain-number text.
        void showUnits()
        {
            for (const char* id : { "input", "drive", "bass", "mid", "treble", "presence",
                                    "resonance", "cabgain", "level" })
                pui::showUnit (*knobs[id].slider, " dB");
            for (const char* id : { "gatehold", "gaterelease" })
                pui::showUnit (*knobs[id].slider, " ms");
            for (const char* id : { "tight", "boost", "bias", "sag", "master", "power",
                                    "micblend", "reverb", "room" })
                pui::showAsPercent (*knobs[id].slider);
            for (int slot = 1; slot <= AmpSimProcessor::pedalSlotCount; ++slot)
            {
                const auto prefix = "pedal" + juce::String (slot);
                for (const char* suffix : { "amount", "tone", "mix" })
                    pui::showAsPercent (*knobs[prefix + suffix].slider);
                pui::showUnit (*knobs[prefix + "level"].slider, " dB");

                // Where a pedal's knob is a time or a speed, the read-out says
                // so, with the numbers the pedal uses (AmpSim.cpp): the delay
                // time, the compressor's release, the chorus and phaser rates.
                const auto typeId = prefix + "type";
                auto& amount = *knobs[prefix + "amount"].slider;
                amount.textFromValueFunction = [this, typeId] (double value)
                {
                    if (juce::roundToInt (raw (typeId.toRawUTF8())) == 9)
                        return juce::String (juce::roundToInt ((0.075 + value * 0.62) * 1000.0)) + " ms";
                    return juce::String (juce::roundToInt (value * 100.0)) + "%";
                };
                amount.valueFromTextFunction = [this, typeId] (const juce::String& typed)
                {
                    const double number = typed.retainCharacters ("-0123456789.").getDoubleValue();
                    if (juce::roundToInt (raw (typeId.toRawUTF8())) == 9)
                        return juce::jlimit (0.0, 1.0, (number / 1000.0 - 0.075) / 0.62);
                    return number / 100.0;
                };
                auto& tone = *knobs[prefix + "tone"].slider;
                tone.textFromValueFunction = [this, typeId] (double value)
                {
                    switch (juce::roundToInt (raw (typeId.toRawUTF8())))
                    {
                        case 1:  return juce::String (juce::roundToInt ((0.055 + value * 0.28) * 1000.0)) + " ms";
                        case 7:  return juce::String (0.12 + value * 3.2, 2) + " Hz";
                        case 8:  return juce::String (0.08 + value * 2.4, 2) + " Hz";
                        default: return juce::String (juce::roundToInt (value * 100.0)) + "%";
                    }
                };
                tone.valueFromTextFunction = [this, typeId] (const juce::String& typed)
                {
                    const double number = typed.retainCharacters ("-0123456789.").getDoubleValue();
                    switch (juce::roundToInt (raw (typeId.toRawUTF8())))
                    {
                        case 1:  return juce::jlimit (0.0, 1.0, (number / 1000.0 - 0.055) / 0.28);
                        case 7:  return juce::jlimit (0.0, 1.0, (number - 0.12) / 3.2);
                        case 8:  return juce::jlimit (0.0, 1.0, (number - 0.08) / 2.4);
                        default: return number / 100.0;
                    }
                };
                amount.updateText();
                tone.updateText();
            }

            // The gate is a threshold in dB, and its bottom stop switches it off.
            auto& gate = *knobs["gate"].slider;
            gate.textFromValueFunction = [] (double value)
            {
                return value <= -79.95 ? juce::String ("Off") : juce::String (value, 1) + " dB";
            };
            gate.valueFromTextFunction = [] (const juce::String& typed)
            {
                return typed.trim().equalsIgnoreCase ("off")
                    ? -80.0 : typed.retainCharacters ("-0123456789.").getDoubleValue();
            };
            gate.updateText();

            // The two cabinet cuts are left out of the signal at their end
            // stops (below 20.05 Hz, from 19999 Hz up), so those read "Off".
            showCut (*knobs["cablow"].slider,  [] (double value) { return value <= 20.05; },   20.0);
            showCut (*knobs["cabhigh"].slider, [] (double value) { return value >= 19999.0; }, 20000.0);
        }

        template <typename IsOff>
        static void showCut (juce::Slider& slider, IsOff isOff, double offValue)
        {
            slider.textFromValueFunction = [isOff] (double value)
            {
                if (isOff (value))
                    return juce::String ("Off");
                if (value < 1000.0)
                    return juce::String (juce::roundToInt (value)) + " Hz";
                return juce::String (value / 1000.0, value < 10000.0 ? 2 : 1) + " kHz";
            };
            slider.valueFromTextFunction = [offValue] (const juce::String& typed)
            {
                if (typed.trim().equalsIgnoreCase ("off"))
                    return offValue;
                const double number = typed.retainCharacters ("0123456789.").getDoubleValue();
                return typed.containsIgnoreCase ("k") ? number * 1000.0 : number;
            };
            slider.updateText();
        }

        // What each control that can go dead is waiting for.
        void explainInactiveControls()
        {
            auto addTo = [] (juce::Slider& slider, const juce::String& when)
            {
                slider.setTooltip (slider.getTooltip() + " " + when);
            };
            const juce::String tightOnly ("Works when the Gate is on and the gate mode is Tight Metal.");
            addTo (*knobs["gatehold"].slider, tightOnly);
            addTo (*knobs["gaterelease"].slider, tightOnly);
            addTo (*knobs["micblend"].slider,
                   "Works with a modeled cabinet: Cabinet not Off, Cabinet Source on Modeled.");
            gateModeBox.setTooltip ("Gate mode: Natural is a gentle fixed expander; Tight Metal is a fast gate set by Gate hold "
                                    "and Gate release. Works when the Gate dial is above Off.");
            cabSourceBox.setTooltip ("Cabinet source: the modeled cabinet chosen under Cabinet, or a loaded cabinet "
                                     "impulse response (User IR).");
            micBox.setTooltip ("Mic. Works with a modeled cabinet: Cabinet not Off, Cabinet Source on Modeled.");
            cabBox.setTooltip ("Cabinet. Works when Cabinet Source is Modeled, or no cabinet IR is loaded.");
            for (int slot = 1; slot <= AmpSimProcessor::pedalSlotCount; ++slot)
            {
                const auto prefix = "pedal" + juce::String (slot);
                const juce::String needsPedal ("Works when this pedal has a model and is switched on.");
                for (const char* suffix : { "mix", "level" })
                    addTo (*knobs[prefix + suffix].slider, needsPedal);
                auto& where = pedalWhereBoxes[(size_t) (slot - 1)];
                where.setTooltip ("Placement: Amp Front puts the pedal before the preamp, FX Loop between the "
                                  "preamp and the power amp. " + needsPedal);
                pedalTypeBoxes[(size_t) (slot - 1)].setTooltip ("Pedal type: which pedal is in this slot. "
                                                                 "The names of its first two knobs follow it.");
            }
        }

        // Fades the controls the amp is not reading right now (timerCallback).
        void dimInactiveControls()
        {
            // Gate at its bottom stop is off; Hold and Release belong to the
            // Tight Metal gate only (the Natural gate is a fixed expander).
            const bool gateOn = raw ("gate") > -79.95f;
            const bool tightGate = gateOn && raw ("gatemode") > 0.5f;
            pui::setActive (gateModeBox, gateOn);
            pui::setActive (*knobs["gatehold"].slider, tightGate);
            pui::setActive (*knobs["gaterelease"].slider, tightGate);

            // A loaded IR chosen as the source replaces the modeled cabinet
            // whole; with the cabinet Off there are no mics to choose or blend.
            const bool userIr = raw ("cabsource") > 0.5f && proc.getCabinetIRName().isNotEmpty();
            const bool modeledCab = ! userIr && raw ("cabinet") > 0.5f;
            pui::setActive (cabBox, ! userIr);
            pui::setActive (micBox, modeledCab);
            pui::setActive (*knobs["micblend"].slider, modeledCab);

            // An empty or bypassed pedal passes its input straight through.
            for (int slot = 1; slot <= AmpSimProcessor::pedalSlotCount; ++slot)
            {
                const auto prefix = "pedal" + juce::String (slot);
                const bool working = raw ((prefix + "type").toRawUTF8()) > 0.5f
                    && raw ((prefix + "enabled").toRawUTF8()) > 0.5f;
                for (const char* suffix : { "amount", "tone", "mix", "level" })
                    pui::setActive (*knobs[prefix + suffix].slider, working);
                pui::setActive (pedalWhereBoxes[(size_t) (slot - 1)], working);
            }
        }

        void header (juce::Graphics& g, juce::Rectangle<int> cardR, const juce::String& t)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (t, cardR.getX() + 12, cardR.getY() + 7, cardR.getWidth() - 24, 12,
                        juce::Justification::centredLeft);
        }

        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label, juce::LookAndFeel* knobLnf)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                       juce::Slider::TextBoxBelow);
            k.slider->setLookAndFeel (knobLnf);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, pui::knobgrid::value);
            k.slider->setTitle (label);
            k.slider->setTooltip (label + " - double-click to reset; drag or type a value.");
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        void setupCombo (juce::ComboBox& box, const juce::String& id,
                         std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>& att)
        {
            if (auto* cp = dynamic_cast<juce::AudioParameterChoice*> (state.getParameter (id)))
            {
                box.addItemList (cp->choices, 1);
                box.setTitle (cp->getName (100));
                box.setTooltip (cp->getName (100));
            }
            box.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            box.setColour (juce::ComboBox::textColourId, pui::text);
            box.setColour (juce::ComboBox::outlineColourId, pui::line);
            box.setColour (juce::ComboBox::arrowColourId, pui::accent);
            addAndMakeVisible (box);
            att = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, id, box);
        }

        AmpSimProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf, lnfAmber;
        std::array<pui::ArcKnobLNF, AmpSimProcessor::pedalSlotCount> pedalLnfs;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox channelBox, cabBox, micBox, gateModeBox, cabSourceBox;
        juce::TextButton loadIR;
        juce::Label irStatus;
        juce::String lastIrName;
        std::unique_ptr<juce::FileChooser> chooser;
        std::array<juce::TextButton, AmpSimProcessor::pedalSlotCount> pedalSwitches;
        std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>, AmpSimProcessor::pedalSlotCount> pedalSwitchAttachments;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> gateModeAttach, cabSourceAttach;
        std::array<juce::ComboBox, AmpSimProcessor::pedalSlotCount> pedalTypeBoxes, pedalWhereBoxes;
        std::array<juce::TextButton, AmpSimProcessor::pedalSlotCount> pedalLeft, pedalRight;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>
            channelAttach, cabAttach, micAttach;
        std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>,
                   AmpSimProcessor::pedalSlotCount> pedalTypeAttachments, pedalWhereAttachments;
        juce::Rectangle<int> faceplate, strip, pedalboard, toneCard, driveCard;
        std::array<juce::Rectangle<int>, AmpSimProcessor::pedalSlotCount> pedalBounds;
        juce::Rectangle<int> channelLabel, cabLabel, micLabel, cabSourceLabel, gateModeLabel;
        // The pedal type each slot's knob names were last set for.
        std::array<int, AmpSimProcessor::pedalSlotCount> pedalTypeShown { -1, -1, -1, -1 };
        static inline const juce::String noIrText { "No file loaded: modeled cabinet in use" };

        // The modeled cabinet's two mics as frequency responses, for the tone
        // curve, and which cabinet, mic and rate they were worked out for.
        std::array<std::complex<double>, tonePoints> micResponse {}, secondMicResponse {};
        int cabinetShown = -1, micShown = -1;
        double cabinetRateShown = 0.0;
        float shownInputPeak = 0.0f;       // the input peak marker, with a gentle fall

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AmpEditor)
    };
}
