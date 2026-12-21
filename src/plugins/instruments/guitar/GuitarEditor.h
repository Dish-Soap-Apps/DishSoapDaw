#pragma once

#include "Guitar.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace dishsoap
{
    class GuitarEditor final : public juce::AudioProcessorEditor,
                               private juce::Timer
    {
    public:
        explicit GuitarEditor (GuitarProcessor& processorToUse)
            : AudioProcessorEditor (processorToUse), guitar (processorToUse),
              parameters (processorToUse.apvts), fretboard (processorToUse, parameters)
        {
            setLookAndFeel (&look);
            setTitle ("Dish Soap Guitar");
            setDescription ("Physical-model guitar instrument with live fretboard feedback");

            for (const auto& spec : std::array<std::pair<const char*, const char*>, 7> {{
                     { "mode", "PERFORMANCE" }, { "direction", "STROKE" },
                     { "articulation", "ARTICULATION" }, { "legato", "LEGATO" },
                     { "tuning", "TUNING" }, { "pickupvoice", "PICKUP VOICE" },
                     { "chord", "CHORD" } }})
                performanceControls.push_back (addChoice (spec.first, spec.second));

            addKnobGroup (playControls, {
                { "strum", "Strum" }, { "humanize", "Humanize" },
                { "double", "Double track" }, { "width", "Width" } }, pui::accent);
            addKnobGroup (toneControls, {
                { "pickpos", "Pick position" }, { "pickhard", "Pick hardness" },
                { "palmtight", "Palm pressure" }, { "palmpos", "Palm position" },
                { "pickup", "Pickup position" }, { "pickupamt", "Pickup colour" },
                { "brightness", "Brightness" } }, pui::accent2);
            addKnobGroup (bodyControls, {
                { "body", "Body" }, { "bodysize", "Body size" },
                { "material", "Material" }, { "coupling", "Sympathetic" } },
                juce::Colour (0xffFFB86C));
            addKnobGroup (advancedControls, {
                { "decay", "Decay" }, { "release", "Release" },
                { "stiffness", "String stiffness" }, { "slidetime", "Slide time" },
                { "doublefeel", "Double variation" },
                { "bendrange", "Bend range" },
                { "level", "Output" },
                { "bloom", "Pluck bloom" },
                { "fretnoise", "Fret & slide" },
                { "shimmer", "Shimmer" },
                { "vibrato", "Vibrato" } }, pui::accent);

            addAndMakeVisible (fretboard);
            advancedButton.setButtonText ("Advanced  +");
            advancedButton.setComponentID ("guitar-advanced");
            advancedButton.setClickingTogglesState (true);
            advancedButton.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            advancedButton.setColour (juce::TextButton::buttonOnColourId, pui::accent.withAlpha (0.28f));
            advancedButton.setColour (juce::TextButton::textColourOffId, pui::dim);
            advancedButton.setColour (juce::TextButton::textColourOnId, pui::text);
            advancedButton.onClick = [this]
            {
                advancedVisible = advancedButton.getToggleState();
                advancedButton.setButtonText (advancedVisible ? juce::String::fromUTF8 ("Advanced  \xe2\x88\x92")
                                                             : juce::String ("Advanced  +"));
                for (auto* control : advancedControls)
                    control->setVisible (advancedVisible);
                setSize (editorWidth, advancedVisible ? expandedHeight : compactHeight);
            };
            addAndMakeVisible (advancedButton);
            for (auto* control : advancedControls)
                control->setVisible (false);

            setResizable (false, false);
            setSize (editorWidth, compactHeight);
            updateActive();
            startTimerHz (10);
        }

        ~GuitarEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void timerCallback() override { updateActive(); }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());

            g.setGradientFill ({ pui::accent2, 16.0f, 18.0f,
                                 pui::accent, 34.0f, 36.0f, false });
            g.fillEllipse (16.0f, 17.0f, 18.0f, 18.0f);
            g.setColour (pui::bg0);
            g.fillEllipse (21.5f, 22.5f, 7.0f, 7.0f);
            g.setColour (pui::text);
            g.setFont (juce::FontOptions (20.0f).withStyle ("Bold"));
            g.drawText ("Guitar", 44, 0, 260, headerHeight, juce::Justification::centredLeft);
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            g.drawText (juce::String::fromUTF8 (
                            "PHYSICAL MODEL  \xE2\x80\xA2  SIX STRING  \xE2\x80\xA2  SAMPLE FREE"),
                        290, 0, getWidth() - 450, headerHeight,
                        juce::Justification::centredRight);

            pui::card (g, performanceBounds.toFloat());
            drawSectionTitle (g, performanceBounds, "PLAY STYLE", pui::accent);
            for (const auto& section : sectionBounds)
                pui::card (g, section.bounds.toFloat());
            drawSectionTitle (g, sectionBounds[0].bounds, "STRUM, DOUBLE AND WIDTH", pui::accent);
            drawSectionTitle (g, sectionBounds[1].bounds, "PICK, PALM AND PICKUP", pui::accent2);
            drawSectionTitle (g, sectionBounds[2].bounds, "BODY AND RESONANCE", juce::Colour (0xffFFB86C));

            if (advancedVisible)
            {
                pui::card (g, advancedBounds.toFloat());
                drawSectionTitle (g, advancedBounds, "STRING RESPONSE AND OUTPUT", pui::accent);
                g.setColour (pui::faint);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (juce::String::fromUTF8 ("Detailed response controls \xe2\x80\x94 the main playing surface stays unchanged"),
                            advancedBounds.getX() + 150, advancedBounds.getY() + 8,
                            advancedBounds.getWidth() - 170, 14,
                            juce::Justification::centredRight);
            }
        }

        void resized() override
        {
            auto area = getLocalBounds();
            auto header = area.removeFromTop (headerHeight);
            advancedButton.setBounds (header.removeFromRight (118).reduced (10, 7));

            area.reduce (12, 8);
            performanceBounds = area.removeFromTop (88);
            auto performanceInner = performanceBounds.reduced (12, 8);
            performanceInner.removeFromTop (18);
            layoutRow (performanceControls, performanceInner, 8);

            area.removeFromTop (10);
            auto fretboardArea = area.removeFromTop (246);
            fretboard.setBounds (fretboardArea);

            area.removeFromTop (10);
            auto primary = area.removeFromTop (primaryHeight);
            const int cardWidth = (primary.getWidth() - 20) / 3;
            sectionBounds[0].bounds = primary.removeFromLeft (cardWidth);
            primary.removeFromLeft (10);
            sectionBounds[1].bounds = primary.removeFromLeft (cardWidth);
            primary.removeFromLeft (10);
            sectionBounds[2].bounds = primary;
            // Under each card's title, its knobs: name, dial, read-out.
            auto knobArea = [] (juce::Rectangle<int> card)
            {
                return card.withTrimmedTop (cardTitleHeight).withTrimmedBottom (6).reduced (8, 0);
            };
            layoutKnobs (playControls, knobArea (sectionBounds[0].bounds));
            layoutKnobGrid (toneControls, knobArea (sectionBounds[1].bounds), 4);
            layoutKnobs (bodyControls, knobArea (sectionBounds[2].bounds));

            if (advancedVisible)
            {
                area.removeFromTop (10);
                advancedBounds = area.removeFromTop (advancedHeight);
                layoutKnobGrid (advancedControls, knobArea (advancedBounds).reduced (4, 0), 6);
            }
            else
                advancedBounds = {};
        }

    private:
        class KnobControl final : public juce::Component
        {
        public:
            KnobControl (juce::AudioProcessorValueTreeState& parameterState, const char* id,
                         juce::String labelText, juce::Colour colour)
                : parameterId (id), label (std::move (labelText))
            {
                look.arc = colour;
                slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
                slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, valueHeight);
                slider.setComponentID (juce::String ("guitar-") + id);
                slider.setTitle (parameterState.getParameter (id)->getName (100));
                if (juce::String (id) == "doublefeel")
                    slider.setTooltip ("Varies the second performance's timing, dynamics and pick attack. Requires Double above zero; zero retains the original fixed-offset behaviour. Offline renders remain repeatable.");
                else if (juce::String (id) == "strum")
                    slider.setTooltip ("Time to sweep across the strings of a chord. Applies when Performance is Strum or Chug; Direct plays all the strings together.");
                else if (juce::String (id) == "humanize")
                    slider.setTooltip ("Loosens the timing between strings in a strum and between doubled takes. Applies when a chord is being strummed (Strum or Chug with Strum above zero) or Double is above zero.");
                else if (juce::String (id) == "pickup")
                    slider.setTooltip ("Move from bridge toward neck. Position changes the string's harmonic colour and follows live knob changes smoothly. Applies when Colour is above zero.");
                else if (juce::String (id) == "pickupamt")
                    slider.setTooltip ("Strength of the pickup-position colour. Pickup Voice separately selects the electrical response profile.");
                else if (juce::String (id) == "brightness")
                    slider.setTooltip ("String brightness. Changes follow ringing notes smoothly; Mod Wheel and pressure add expression on top.");
                else if (juce::String (id) == "palmtight" || juce::String (id) == "palmpos")
                    slider.setTooltip ("Palm contact on muted strings. Live changes are smoothed; pressure also responds to MIDI channel pressure. Applies when the articulation is Palm Mute or Performance is Chug.");
                else if (juce::String (id) == "width")
                    slider.setTooltip ("Stereo string spread and separation of doubled takes. Zero is centred mono; a single take keeps string spread without the double's left offset. Live changes are smoothed.");
                else if (juce::String (id) == "level")
                    slider.setTooltip ("Clean output into your amp. Level changes use a short ramp to avoid abrupt gain steps.");
                else if (juce::String (id) == "release")
                    slider.setTooltip ("Damping after key or sustain-pedal release. Very low notes begin damping immediately, without waiting for a complete string cycle.");
                else if (juce::String (id) == "body")
                    slider.setTooltip ("Body resonance mix. Live changes ramp over 10 ms; zero keeps a dry output while the resonators continue to decay.");
                else if (juce::String (id) == "bodysize" || juce::String (id) == "material")
                    slider.setTooltip ("Shape the body's resonant modes. Live changes transition over 10 ms without resetting a ringing body. Applies when Body is above zero.");
                else if (juce::String (id) == "coupling")
                    slider.setTooltip ("Sympathetic energy shared between strings. Live changes ramp over 10 ms; turning this down stops new coupling, not existing string tails.");
                else if (juce::String (id) == "bloom")
                    slider.setTooltip ("Velocity- and gauge-scaled string-tension pitch sharpness on hard attacks, settling back to true pitch within ~40 ms.");
                else if (juce::String (id) == "fretnoise")
                    slider.setTooltip ("Subtle fret rattle on hard low-string strikes plus bandpassed wound-string finger squeak on legato slides.");
                else if (juce::String (id) == "shimmer")
                    slider.setTooltip ("Coupled two-plane string beating for organic sustain and movement on held chords.");
                else if (juce::String (id) == "vibrato")
                    slider.setTooltip ("Expressive 5.55 Hz finger vibrato depth; MIDI Mod Wheel (CC1) adds vibrato on top.");
                slider.setLookAndFeel (&look);
                slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
                slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    parameterState, id, slider);
                showUnits();
                addAndMakeVisible (slider);
                setTitle (label);
            }

            ~KnobControl() override { slider.setLookAndFeel (nullptr); }

            const juce::String& getParameterId() const noexcept { return parameterId; }

            // Fades the dial while the current settings leave it unused.
            void setActive (bool active) { pui::setActive (slider, active); }

            // A knob is its name, its dial and its read-out, stacked.
            static constexpr int labelHeight = 15, valueHeight = 16;

            void paint (juce::Graphics& g) override
            {
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (label, 0, 0, getWidth(), labelHeight, juce::Justification::centred);
            }

            void resized() override { slider.setBounds (getLocalBounds().withTrimmedTop (labelHeight - 1)); }

        private:
            // What the read-out's number is, as the processor uses it. Called
            // once the attachment exists, since that installs the plain number.
            void showUnits()
            {
                if (parameterId == "level")                                   pui::showUnit (slider, " dB");
                else if (parameterId == "strum" || parameterId == "slidetime") pui::showUnit (slider, " ms");
                else if (parameterId == "decay" || parameterId == "release")  pui::showUnit (slider, " s");
                else if (parameterId == "bendrange")                          pui::showUnit (slider, " st");
                else if (parameterId == "palmpos")
                {
                    // A place along the string, 2.5% to 24% of its length
                    // from the bridge, so it keeps a decimal.
                    slider.textFromValueFunction = [] (double value) { return juce::String (value * 100.0, 1) + "%"; };
                    slider.valueFromTextFunction = [] (const juce::String& text)
                    {
                        return text.retainCharacters ("-0123456789.").getDoubleValue() / 100.0;
                    };
                    slider.updateText();
                }
                else                                                          pui::showAsPercent (slider);
            }

            juce::String parameterId, label;
            pui::ArcKnobLNF look;
            juce::Slider slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
        };

        class ChoiceControl final : public juce::Component
        {
        public:
            ChoiceControl (juce::AudioProcessorValueTreeState& parameterState, const char* id,
                           juce::String labelText)
                : parameterId (id), label (std::move (labelText))
            {
                box.setComponentID (juce::String ("guitar-") + id);
                box.setTitle (parameterState.getParameter (id)->getName (100));
                if (juce::String (id) == "pickupvoice")
                    box.setTooltip ("Classic retains the original linear response. Humbucker adds a warm 2.75 kHz RLC resonant hump; Single Coil adds a glassy 4.45 kHz resonant chime peak.");
                else if (juce::String (id) == "articulation")
                    box.setTooltip ("Base articulation in Direct and Strum modes. Chug always uses Palm Mute; the live fretboard reports the effective articulation, including keyswitches.");
                if (juce::String (id) == "tuning")
                {
                    box.setComponentID ("guitar-tuning");
                    box.setTitle ("Guitar tuning");
                    box.setTooltip ("Changes open-string range, not MIDI note pitches. Low tunings use a separate host override so existing tuning automation stays unchanged.");
                    for (int i = 0; i < (int) dsp::guitarTuningNames.size(); ++i)
                        box.addItem (dsp::guitarTuningNames[(size_t) i], i + 1);
                    originalTuning = std::make_unique<juce::ParameterAttachment> (
                        *parameterState.getParameter ("tuning"), [this] (float value)
                        {
                            originalChoice = (int) std::lround (value);
                            refreshTuning();
                        }, nullptr);
                    lowTuning = std::make_unique<juce::ParameterAttachment> (
                        *parameterState.getParameter ("lowtuning"), [this] (float value)
                        {
                            lowChoice = (int) std::lround (value);
                            refreshTuning();
                        }, nullptr);
                    box.onChange = [this]
                    {
                        const int selected = box.getSelectedItemIndex();
                        if (selected < 0) return;
                        if (selected < 4)
                        {
                            originalTuning->setValueAsCompleteGesture ((float) selected);
                            lowTuning->setValueAsCompleteGesture (0.0f);
                        }
                        else
                            lowTuning->setValueAsCompleteGesture ((float) (selected - 3));
                    };
                    originalTuning->sendInitialUpdate();
                    lowTuning->sendInitialUpdate();
                }
                else
                {
                    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (parameterState.getParameter (id)))
                        box.addItemList (choice->choices, 1);
                    attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                        parameterState, id, box);
                }
                box.setColour (juce::ComboBox::backgroundColourId, pui::bg1.withAlpha (0.78f));
                box.setColour (juce::ComboBox::textColourId, pui::text);
                box.setColour (juce::ComboBox::outlineColourId, pui::line);
                box.setColour (juce::ComboBox::arrowColourId, pui::accent2);
                addAndMakeVisible (box);
                setTitle (label);
            }

            void paint (juce::Graphics& g) override
            {
                g.setColour (pui::faint);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (label, 2, 0, getWidth() - 4, 14, juce::Justification::centredLeft);
            }

            void resized() override { box.setBounds (getLocalBounds().withTrimmedTop (17)); }

            const juce::String& getParameterId() const noexcept { return parameterId; }

            // Fades the drop-down while the current settings leave it unused.
            void setActive (bool active) { pui::setActive (box, active); }

        private:
            void refreshTuning()
            {
                // Use attachment values: APVTS's raw atomic may update after this listener.
                box.setSelectedItemIndex (dsp::guitarTuningIndex (originalChoice, lowChoice),
                                           juce::dontSendNotification);
            }

            juce::String parameterId, label;
            juce::ComboBox box;
            int originalChoice = 0, lowChoice = 0;
            std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
            std::unique_ptr<juce::ParameterAttachment> originalTuning, lowTuning;
        };

        class FretboardView final : public juce::Component, private juce::Timer
        {
        public:
            FretboardView (GuitarProcessor& processorToUse,
                           juce::AudioProcessorValueTreeState& stateToUse)
                : processor (processorToUse), state (stateToUse),
                  seenStroke (processorToUse.uiStrokeCount.load (std::memory_order_relaxed))
            {
                setTitle ("Live guitar fretboard");
                setDescription ("Shows ringing strings, fretted notes, legato gesture, the last stroke's direction, pickup position and output level in decibels");
                setAccessible (true);
                startTimerHz (30);
            }

            // The neck is drawn to the string's own scale: the nut is the left
            // edge and the bridge the right, so a fret, and the pickup, sit at
            // their real fraction of the string.
            void paint (juce::Graphics& g) override
            {
                const auto outer = getLocalBounds().toFloat();
                pui::displayPanel (g, outer, 7.0f);
                auto content = outer.reduced (13.0f, 12.0f);

                auto meterArea = content.removeFromRight (66.0f);
                content.removeFromRight (10.0f);
                auto status = content.removeFromTop (22.0f);
                auto keyRow = content.removeFromBottom (16.0f).toNearestInt();
                content.removeFromBottom (4.0f);
                content.removeFromLeft (20.0f);          // room for the open strings' names
                const auto neck = content.reduced (0.0f, 5.0f);
                keyRow.removeFromLeft (20);

                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ("LIVE FRETBOARD", status.removeFromLeft (130.0f),
                            juce::Justification::centredLeft);
                const auto mode = (int) state.getRawParameterValue ("mode")->load();
                const auto articulation = processor.uiEffectiveArticulation.load (
                    std::memory_order_relaxed);
                const auto gesture = processor.uiLegatoGesture.load (std::memory_order_relaxed);
                const auto inputNotes = processor.uiInputNoteCount.load (std::memory_order_relaxed);
                const auto voicedNotes = processor.uiVoicedNoteCount.load (std::memory_order_relaxed);
                static const char* modes[] { "DIRECT", "STRUM", "CHUG" };
                static const char* arts[] { "SUSTAIN", "PALM MUTE", "DEAD NOTE", "HARMONIC" };
                static const char* gestures[] { "HAMMER-ON", "PULL-OFF", "SLIDE" };
                g.setColour (pui::accent2.withAlpha (0.9f));
                const auto separator = juce::String::fromUTF8 ("  \xe2\x80\xa2  ");
                auto statusText = juce::String (modes[juce::jlimit (0, 2, mode)]) + separator
                                + arts[juce::jlimit (0, 3, articulation)];
                if (gesture >= 0)
                    statusText += separator + juce::String (gestures[juce::jlimit (0, 2, gesture)]);
                if (inputNotes > 6)
                    statusText += separator + juce::String (voicedNotes) + " OF "
                                + juce::String (inputNotes) + " NOTES PLAYED";
                g.drawText (statusText,
                            status, juce::Justification::centredRight);

                juce::ColourGradient wood (juce::Colour (0xff352B2B), neck.getX(), neck.getY(),
                                            juce::Colour (0xff171A22), neck.getRight(), neck.getBottom(), false);
                g.setGradientFill (wood);
                g.fillRoundedRectangle (neck, 7.0f);
                g.setColour (juce::Colour (0xff8D6A50).withAlpha (0.22f));
                for (int grain = 0; grain < 13; ++grain)
                {
                    const float y = neck.getY() + ((float) grain + 0.5f) * neck.getHeight() / 13.0f;
                    g.drawHorizontalLine ((int) y, neck.getX() + 2.0f, neck.getRight() - 2.0f);
                }

                auto fretX = [&neck] (int fret)
                {
                    return neck.getX() + neck.getWidth()
                        * (1.0f - std::pow (2.0f, -(float) fret / 12.0f));
                };
                auto stringY = [&neck] (int string)
                {
                    return neck.getY() + 11.0f
                        + (float) juce::jlimit (0, 5, string) / 5.0f * (neck.getHeight() - 22.0f);
                };
                g.setColour (juce::Colour (0xffD9DFE9).withAlpha (0.34f));
                g.fillRect (fretX (0), neck.getY(), 3.0f, neck.getHeight());
                for (int fret = 1; fret <= 24; ++fret)
                {
                    const float x = fretX (fret);
                    g.setColour (juce::Colours::white.withAlpha (fret % 12 == 0 ? 0.34f : 0.15f));
                    g.fillRect (x, neck.getY() + 1.0f, 1.0f, neck.getHeight() - 2.0f);
                }
                for (const int fret : { 3, 5, 7, 9, 12, 15, 17, 19, 21, 24 })
                {
                    const float x0 = fretX (fret - 1), x1 = fretX (fret);
                    g.setColour (juce::Colours::white.withAlpha (0.12f));
                    const float y = fret == 12 || fret == 24
                        ? neck.getCentreY() - 7.0f : neck.getCentreY();
                    g.fillEllipse ((x0 + x1) * 0.5f - 2.2f, y - 2.2f, 4.4f, 4.4f);
                    if (fret == 12 || fret == 24)
                        g.fillEllipse ((x0 + x1) * 0.5f - 2.2f, y + 11.8f, 4.4f, 4.4f);
                }

                // The pickup, where it reads the string: the Pickup dial is a
                // fraction of the string's length from the bridge. Faded while
                // Colour is at zero, because then its position is not heard.
                const float pickup = juce::jlimit (0.03f, 0.48f, state.getRawParameterValue ("pickup")->load());
                const float pickupX = neck.getRight() - pickup * neck.getWidth();
                const int pickupVoice = juce::jlimit (0, 2, (int) state.getRawParameterValue ("pickupvoice")->load());
                const bool pickupHeard = state.getRawParameterValue ("pickupamt")->load() > 0.0005f;
                const int coils = pickupVoice == 1 ? 2 : 1;
                const auto pickupColour = juce::Colour (0xffD9DFE9).withMultipliedAlpha (pickupHeard ? 1.0f : 0.4f);
                const float coilsWidth = (float) coils * 16.0f + (float) (coils - 1) * 2.0f;
                g.saveState();
                g.reduceClipRegion (neck.toNearestInt());
                for (int coil = 0; coil < coils; ++coil)
                {
                    const float x = pickupX - coilsWidth * 0.5f + (float) coil * 18.0f;
                    g.setColour (pickupColour.withMultipliedAlpha (0.13f));
                    g.fillRoundedRectangle (x, neck.getY() + 5.0f, 16.0f,
                                            neck.getHeight() - 10.0f, 4.0f);
                    g.setColour (pickupColour.withMultipliedAlpha (0.72f));
                    g.drawRoundedRectangle (x, neck.getY() + 5.0f, 16.0f,
                                            neck.getHeight() - 10.0f, 4.0f, 1.0f);
                    if (pickupVoice != 0)
                        for (int pole = 0; pole < 6; ++pole)
                            g.fillEllipse (x + 6.0f, stringY (pole) - 2.0f, 4.0f, 4.0f);
                }
                g.restoreState();

                const int tuning = dsp::guitarTuningIndex (
                    (int) state.getRawParameterValue ("tuning")->load(),
                    (int) state.getRawParameterValue ("lowtuning")->load());
                float ringing = 0.0f;
                for (int string = 0; string < 6; ++string)
                {
                    const float phase = (float) string / 5.0f;
                    const float y = stringY (string);
                    const float thickness = 2.4f - phase * 1.25f;
                    const float rawEnergy = processor.uiStringEnergy[(size_t) string].load (std::memory_order_relaxed);
                    ringing += rawEnergy;
                    const float energy = juce::jlimit (0.0f, 1.0f, rawEnergy * 4.5f);
                    g.setColour (juce::Colours::black.withAlpha (0.46f));
                    g.fillRect (neck.getX(), y + 1.2f, neck.getWidth(), thickness);
                    g.setGradientFill ({ pui::accent2.withAlpha (0.36f + energy * 0.55f),
                                         neck.getX(), y, juce::Colours::white.withAlpha (0.54f + energy * 0.35f),
                                         neck.getRight(), y, false });
                    g.fillRect (neck.getX(), y, neck.getWidth(), thickness);

                    const int fret = processor.uiFret[(size_t) string].load (std::memory_order_relaxed);
                    if (fret >= 0 && fret <= 24 && energy > 0.006f)
                    {
                        const float x0 = fret == 0 ? neck.getX() + 4.0f : fretX (fret - 1);
                        const float x1 = fret == 0 ? neck.getX() + 20.0f : fretX (fret);
                        const float x = (x0 + x1) * 0.5f;
                        const float radius = 7.0f + energy * 3.0f;
                        g.setColour (pui::accent.withAlpha (0.16f + energy * 0.26f));
                        g.fillEllipse (x - radius * 1.6f, y - radius * 1.6f,
                                       radius * 3.2f, radius * 3.2f);
                        g.setGradientFill ({ pui::accent2, x - radius, y - radius,
                                             pui::accent, x + radius, y + radius, false });
                        g.fillEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f);
                        g.setColour (pui::text);
                        g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                        g.drawText (juce::String (fret), (int) x - 12, (int) y - 7, 24, 14,
                                    juce::Justification::centred);
                    }
                    g.setColour (pui::dim);
                    g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                    g.drawText (juce::MidiMessage::getMidiNoteName (
                                    dsp::guitarTunings[(size_t) tuning][(size_t) string], tuning != 2, false, 3),
                                (int) neck.getX() - 22, (int) y - 7, 18, 14,
                                juce::Justification::centredRight);
                }

                // The last stroke across the strings, as the processor played
                // it: an arrow from the first string struck to the last, drawn
                // where the pick meets the strings (Pick Pos, a fraction of the
                // string from the bridge), and for a strum a bar travelling the
                // same way. The arrow stays, dimmer, while the strings ring and
                // goes when they stop.
                const bool isRinging = ringing > 0.012f;
                const float fade = juce::jlimit (0.0f, 1.0f, 1.0f - strokeAge / 0.7f);
                const float strokeAlpha = isRinging ? juce::jmax (0.35f, fade) : fade;
                if (strokeStrings >= 2 && strokeAlpha > 0.01f)
                {
                    const float y0 = stringY (strokeFirst), y1 = stringY (strokeLast);
                    const float along = y1 >= y0 ? 1.0f : -1.0f;
                    const float pickAt = juce::jlimit (0.05f, 0.95f, state.getRawParameterValue ("pickpos")->load());
                    const float x = juce::jlimit (neck.getX() + 8.0f, neck.getRight() - 8.0f,
                                                  neck.getRight() - pickAt * neck.getWidth());
                    g.setColour (pui::setPoint.withAlpha (strokeAlpha));
                    g.drawArrow ({ x, y0 - along * 6.0f, x, y1 + along * 8.0f }, 2.6f, 11.0f, 10.0f);
                    if (strokeMilliseconds >= 1.0f && fade > 0.0f)
                    {
                        // Slowed so it can be seen: never quicker than a quarter second.
                        const float shown = juce::jmax (0.25f, strokeMilliseconds * 0.001f);
                        const float y = y0 + (y1 - y0) * juce::jlimit (0.0f, 1.0f, strokeAge / shown);
                        g.setColour (pui::setPoint.withAlpha (0.7f * fade));
                        g.fillRoundedRectangle (neck.getX(), y - 1.2f, neck.getWidth(), 2.4f, 1.2f);
                    }
                }

                // What each mark is.
                static const char* const voices[] { "Classic", "Humbucker", "Single Coil" };
                pui::legendKey (g, keyRow, pui::accent2, "String (brighter while it rings)");
                pui::legendKey (g, keyRow, pui::accent, "Fretted note and its fret");
                pui::legendKey (g, keyRow, pickupColour, juce::String ("Pickup: ") + voices[pickupVoice]);
                juce::String strokeText ("Stroke across strings: none yet");
                if (strokeStrings >= 2)
                    strokeText = juce::String ("Last stroke: ") + (strokeDown ? "down" : "up")
                               + (strokeMilliseconds >= 1.0f
                                      ? ", " + juce::String (juce::roundToInt (strokeMilliseconds)) + " ms"
                                      : juce::String (", strings together"));
                pui::legendKey (g, keyRow, pui::setPoint, strokeText);

                // Output level of each side, in decibels below full scale.
                pui::displayPanel (g, meterArea, 4.0f);
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ("OUTPUT", meterArea.removeFromTop (18.0f), juce::Justification::centred);
                const auto letters = meterArea.removeFromBottom (16.0f);
                auto lanes = meterArea.reduced (4.0f, 7.0f);
                const auto scale = lanes.removeFromLeft (31.0f);
                static constexpr float floorDb = -60.0f;
                const auto levelY = [&lanes] (float db)
                {
                    return lanes.getY() + juce::jlimit (floorDb, 0.0f, db) / floorDb * lanes.getHeight();
                };
                const float laneWidth = (lanes.getWidth() - 3.0f) * 0.5f;
                for (int channel = 0; channel < 2; ++channel)
                {
                    const float db = juce::Decibels::gainToDecibels (
                        processor.uiOutputEnergy[(size_t) channel].load (std::memory_order_relaxed), -100.0f);
                    const auto lane = juce::Rectangle<float> (lanes.getX() + (float) channel * (laneWidth + 3.0f),
                                                              lanes.getY(), laneWidth, lanes.getHeight());
                    g.setColour (pui::panelHi);
                    g.fillRoundedRectangle (lane, 2.0f);
                    if (db > floorDb)
                    {
                        g.setColour (pui::accent2);
                        g.fillRoundedRectangle (lane.withTop (levelY (db)), 2.0f);
                    }
                    g.setColour (pui::dim);
                    g.drawText (channel == 0 ? "L" : "R",
                                juce::Rectangle<float> (lane.getX() - 2.0f, letters.getY(), laneWidth + 4.0f,
                                                        letters.getHeight()),
                                juce::Justification::centred);
                }
                g.setFont (juce::FontOptions (10.0f));
                for (int db = 0; db >= -48; db -= 12)
                {
                    const float y = levelY ((float) db);
                    g.setColour (pui::bg0.withAlpha (0.6f));
                    g.fillRect (lanes.getX(), y - 0.5f, lanes.getWidth(), 1.0f);
                    g.setColour (pui::dim);
                    g.drawText (db == 0 ? juce::String ("0 dB") : juce::String (db),
                                juce::Rectangle<float> (scale.getX(), y - 6.0f, scale.getWidth() - 3.0f, 12.0f),
                                juce::Justification::centredRight);
                }
            }

        private:
            // Takes each new stroke from the processor. A single picked note is
            // not a stroke across strings (and may be a hammer-on, with no pick
            // at all), so it leaves the last stroke showing.
            void timerCallback() override
            {
                const auto count = processor.uiStrokeCount.load (std::memory_order_relaxed);
                if (count != seenStroke)
                {
                    seenStroke = count;
                    const int strings = processor.uiStrokeStrings.load (std::memory_order_relaxed);
                    if (strings >= 2)
                    {
                        strokeStrings = strings;
                        strokeDown = processor.uiStrokeDown.load (std::memory_order_relaxed) != 0;
                        strokeFirst = processor.uiStrokeFirstString.load (std::memory_order_relaxed);
                        strokeLast = processor.uiStrokeLastString.load (std::memory_order_relaxed);
                        strokeMilliseconds = processor.uiStrokeMilliseconds.load (std::memory_order_relaxed);
                        strokeAge = 0.0f;
                    }
                }
                else
                    strokeAge = juce::jmin (10.0f, strokeAge + 1.0f / 30.0f);
                repaint();
            }

            GuitarProcessor& processor;
            juce::AudioProcessorValueTreeState& state;
            std::uint32_t seenStroke = 0;
            int strokeStrings = 0, strokeFirst = 0, strokeLast = 5;
            bool strokeDown = true;
            float strokeMilliseconds = 0.0f, strokeAge = 10.0f;
        };

        ChoiceControl* addChoice (const char* id, const char* label)
        {
            auto control = std::make_unique<ChoiceControl> (parameters, id, label);
            auto* raw = control.get();
            addAndMakeVisible (*control);
            choices.push_back (std::move (control));
            return raw;
        }

        void addKnobGroup (std::vector<KnobControl*>& group,
                           std::initializer_list<std::pair<const char*, const char*>> specs,
                           juce::Colour colour)
        {
            for (const auto& [id, label] : specs)
            {
                auto control = std::make_unique<KnobControl> (parameters, id, label, colour);
                auto* raw = control.get();
                addAndMakeVisible (*control);
                knobs.push_back (std::move (control));
                group.push_back (raw);
            }
        }

        // Fades the controls the processor is not using right now.
        void updateActive()
        {
            auto value = [this] (const char* id) { return parameters.getRawParameterValue (id)->load(); };
            auto setKnob = [this] (const char* id, bool active)
            {
                for (auto& knob : knobs)
                    if (knob->getParameterId() == id) knob->setActive (active);
            };
            const int mode = (int) value ("mode");                 // Direct, Strum, Chug
            const bool doubled = value ("double") > 0.001f;
            // Direct plays a chord's strings together: no sweep to time.
            setKnob ("strum", mode != 0);
            // Humanize loosens a strum's spacing and the doubled take.
            setKnob ("humanize", (mode != 0 && value ("strum") > 0.0f) || doubled);
            setKnob ("doublefeel", doubled);
            // The palm is only on the strings for a palm mute: Chug always, or
            // the Palm Mute articulation, chosen here or by a keyswitch.
            const bool palmMuting = mode == 2 || (int) value ("articulation") == 1
                || guitar.uiEffectiveArticulation.load (std::memory_order_relaxed) == 1;
            setKnob ("palmtight", palmMuting);
            setKnob ("palmpos", palmMuting);
            setKnob ("pickup", value ("pickupamt") > 0.0005f);
            const bool bodyHeard = value ("body") > 0.0005f;
            setKnob ("bodysize", bodyHeard);
            setKnob ("material", bodyHeard);
            // Chug always plays palm mutes, whatever Articulation says.
            for (auto& choice : choices)
                if (choice->getParameterId() == "articulation") choice->setActive (mode != 2);
        }

        template <typename Control>
        static void layoutRow (const std::vector<Control*>& controls,
                               juce::Rectangle<int> bounds, int gap)
        {
            if (controls.empty()) return;
            const int width = (bounds.getWidth() - gap * ((int) controls.size() - 1))
                            / (int) controls.size();
            for (auto* control : controls)
            {
                control->setBounds (bounds.removeFromLeft (width));
                bounds.removeFromLeft (gap);
            }
        }

        // One row of knobs, each exactly as tall as its name, its dial and its
        // read-out, so the value sits right under the dial; the row is
        // centred in the room it is given.
        static void layoutKnobs (const std::vector<KnobControl*>& controls,
                                 juce::Rectangle<int> bounds)
        {
            if (controls.empty()) return;
            const int count = (int) controls.size();
            const int cellWidth = (bounds.getWidth() - 2 * (count - 1)) / count;
            const int chrome = KnobControl::labelHeight - 1 + KnobControl::valueHeight;
            const int dial = juce::jlimit (pui::knobgrid::dial, 66,
                                           juce::jmin (cellWidth - 6, bounds.getHeight() - chrome));
            layoutRow (controls, bounds.withSizeKeepingCentre (bounds.getWidth(),
                                                               juce::jmin (bounds.getHeight(), chrome + dial)), 2);
        }

        static void layoutKnobGrid (const std::vector<KnobControl*>& controls,
                                    juce::Rectangle<int> bounds, int columns)
        {
            if (controls.empty()) return;
            columns = juce::jlimit (1, (int) controls.size(), columns);
            const int rows = ((int) controls.size() + columns - 1) / columns;
            const int rowHeight = bounds.getHeight() / rows;
            int offset = 0;
            for (int row = 0; row < rows; ++row)
            {
                const int count = juce::jmin (columns, (int) controls.size() - offset);
                std::vector<KnobControl*> rowControls;
                rowControls.reserve ((size_t) count);
                for (int column = 0; column < count; ++column)
                    rowControls.push_back (controls[(size_t) (offset + column)]);
                // A shorter last row is centred under the full ones.
                const int rowWidth = count == columns ? bounds.getWidth()
                                                      : bounds.getWidth() * count / columns;
                layoutKnobs (rowControls,
                             bounds.withY (bounds.getY() + row * rowHeight)
                                   .withHeight (rowHeight)
                                   .withSizeKeepingCentre (rowWidth, rowHeight));
                offset += count;
            }
        }

        static void drawSectionTitle (juce::Graphics& g, juce::Rectangle<int> bounds,
                                      const char* title, juce::Colour colour)
        {
            g.setColour (colour.withAlpha (0.92f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (title, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 14, juce::Justification::centredLeft);
        }

        struct Section { juce::Rectangle<int> bounds; };

        static constexpr int editorWidth = 980;
        static constexpr int headerHeight = 50;
        // A card: its title, then its knobs. The pick card holds two rows of
        // name + dial + read-out; the window ends where the cards do.
        static constexpr int cardTitleHeight = 26;
        static constexpr int knobRowHeight = KnobControl::labelHeight - 1 + pui::knobgrid::dial + 4
                                           + KnobControl::valueHeight;
        static constexpr int primaryHeight = cardTitleHeight + 2 * knobRowHeight + 4 + 6;
        static constexpr int advancedHeight = cardTitleHeight + 2 * knobRowHeight + 4 + 6;
        static constexpr int compactHeight = headerHeight + 8 + 88 + 10 + 246 + 10 + primaryHeight + 8;
        static constexpr int expandedHeight = compactHeight + 10 + advancedHeight;

        GuitarProcessor& guitar;
        juce::AudioProcessorValueTreeState& parameters;
        pui::ArcKnobLNF look;
        FretboardView fretboard;
        juce::TextButton advancedButton;
        bool advancedVisible = false;

        std::vector<std::unique_ptr<ChoiceControl>> choices;
        std::vector<std::unique_ptr<KnobControl>> knobs;
        std::vector<ChoiceControl*> performanceControls;
        std::vector<KnobControl*> playControls, toneControls, bodyControls, advancedControls;
        juce::Rectangle<int> performanceBounds, advancedBounds;
        std::array<Section, 3> sectionBounds;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuitarEditor)
    };
}
