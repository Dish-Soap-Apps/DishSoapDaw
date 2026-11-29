#pragma once

#include "FilterLab.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <complex>
#include <map>

namespace dishsoap
{
    class FilterLabEditor final : public juce::AudioProcessorEditor,
                                  private juce::Timer
    {
    public:
        explicit FilterLabEditor (FilterLabProcessor& processorToUse)
            : juce::AudioProcessorEditor (processorToUse), proc (processorToUse), state (processorToUse.getState())
        {
            lnfCyan.arc = juce::Colour (0xff55E6E0);
            lnfPink.arc = juce::Colour (0xffFF77C8);
            lnfGold.arc = juce::Colour (0xffFFD166);
            setLookAndFeel (&lnf);
            setTitle ("Dish Soap Filter Lab fluid modulation processor");
            setDescription ("Morph continuously from lowpass through bandpass to highpass, blend a tuned "
                            "comb, and route input or sidechain envelope, LFO and eight-step motion into cutoff.");

            addKnob ("cutoff", "Cutoff", &lnfCyan);
            addKnob ("resonance", "Resonance", &lnfCyan);
            addKnob ("morph", "Low / Band / High", &lnfCyan);
            addKnob ("drive", "Filter Drive", &lnfCyan);
            addKnob ("envAmount", "Octaves", &lnfPink);
            addKnob ("envAttack", "Attack", &lnfPink);
            addKnob ("envRelease", "Release", &lnfPink);
            addKnob ("lfoRate", "Rate", &lnfGold);
            addKnob ("lfoDepth", "Octaves", &lnfGold);
            addKnob ("stepDepth", "Step Octaves", &lnfGold);
            addKnob ("stepSmooth", "Step Glide", &lnfGold);
            addKnob ("comb", "Comb Blend", &lnfPink);
            addKnob ("combTune", "Comb Tune", &lnfPink);
            addKnob ("combDamp", "Comb Damping", &lnfPink);
            addKnob ("stereo", "Stereo Motion", &lnfCyan);
            addKnob ("mix", "Mix", &lnfCyan);
            addKnob ("output", "Output", &lnfCyan);

            configureCombo (detectorBox, { "INPUT", "SIDECHAIN" });
            configureCombo (shapeBox, { "SINE", "TRIANGLE", "SAW", "SQUARE", "RANDOM HOLD" });
            configureCombo (rateBox, { "1/4", "1/8", "1/16", "1/16T", "1/32" });
            detectorAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "detector", detectorBox);
            shapeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "lfoShape", shapeBox);
            rateAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "stepRate", rateBox);

            for (int step = 0; step < FilterLabProcessor::stepCount; ++step)
            {
                auto& slider = stepSliders[(size_t) step];
                slider.setSliderStyle (juce::Slider::LinearVertical);
                slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 48, 14);
                slider.setColour (juce::Slider::trackColourId, juce::Colour (0xff273247));
                slider.setColour (juce::Slider::thumbColourId, juce::Colour (0xffFFD166));
                slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
                slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                slider.setTooltip ("Step " + juce::String (step + 1) + " bipolar cutoff value: "
                                   "this share of Step Octaves, up or down. Works when Step Octaves is above 0");
                addAndMakeVisible (slider);
                stepAttachments[(size_t) step]
                    = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                        state, "step" + juce::String (step + 1), slider);
                pui::showAsPercent (slider);
            }
            showUnits();
            explainInactiveControls();
            dimInactiveControls();

            setSize (1100, 740);
            startTimerHz (30);
        }

        ~FilterLabEditor() override
        {
            stopTimer();
            setLookAndFeel (nullptr);
            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                knob.slider->setLookAndFeel (nullptr);
            }
        }

        void timerCallback() override
        {
            dimInactiveControls();
            repaint (labDisplay);
            repaint (stepCard);
            repaint (detectorStatus);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (juce::Colour (0xff55E6E0));
            g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (pui::bg0);
            g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (pui::text);
            g.setFont (juce::FontOptions (17.0f).withStyle ("Bold"));
            g.drawText ("Filter Lab", 38, 0, 300, 38, juce::Justification::centredLeft);
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("DISH SOAP  |  FLUID SIGNAL RESEARCH", 0, 0, getWidth() - 16, 38,
                        juce::Justification::centredRight);

            pui::card (g, filterCard.toFloat());
            pui::card (g, labCard.toFloat());
            pui::card (g, modulationCard.toFloat());
            pui::card (g, stepCard.toFloat());
            pui::card (g, combCard.toFloat());
            heading (g, filterCard, "FILTER");
            heading (g, labCard, "FILTER RESPONSE & WHAT MOVES THE CUTOFF");
            heading (g, modulationCard, "CUTOFF MODULATION");
            heading (g, stepCard, "EIGHT-STEP CUTOFF PATTERN");
            heading (g, combCard, "COMB & OUTPUT");

            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            g.setColour (juce::Colour (0xffFF77C8));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("ENVELOPE", envelopeHeading, juce::Justification::centredLeft);
            g.setColour (juce::Colour (0xffFFD166));
            g.drawText ("LFO", lfoHeading, juce::Justification::centredLeft);
            // What each drop-down chooses, beside it.
            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Source", detectorCaption, juce::Justification::centredLeft);
            g.drawText ("Shape", shapeCaption, juce::Justification::centredLeft);
            g.drawText ("Step length", rateCaption, juce::Justification::centredLeft);
            // The step that is playing is lit, when the pattern is in use.
            const int playingStep = proc.uiStepIndex.load (std::memory_order_relaxed);
            const bool stepsUsed = raw ("stepDepth") > 0.0005f;
            for (int step = 0; step < FilterLabProcessor::stepCount; ++step)
            {
                g.setColour (stepsUsed && step == playingStep ? juce::Colour (0xffFFD166) : pui::faint);
                g.drawText (juce::String (step + 1), stepLabels[(size_t) step], juce::Justification::centred);
            }
            // What the envelope is really listening to.
            const bool wantsSidechain = raw ("detector") > 0.5f;
            const bool usingSidechain = proc.uiExternalSidechain.load (std::memory_order_relaxed);
            g.setColour (usingSidechain ? juce::Colour (0xff71F1B8) : wantsSidechain ? pui::warn : pui::faint);
            g.drawText (usingSidechain ? "FOLLOWS THE SIDECHAIN"
                                       : wantsSidechain ? "NO SIDECHAIN: USING THE INPUT" : "FOLLOWS THE INPUT",
                        detectorStatus, juce::Justification::centred);
            paintLab (g, labDisplay);
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (38);
            body.reduce (12, 10);
            auto upper = body.removeFromTop (414);
            body.removeFromTop (10);
            auto lower = body;

            filterCard = upper.removeFromLeft (236);
            upper.removeFromLeft (10);
            modulationCard = upper.removeFromRight (256);
            upper.removeFromRight (10);
            labCard = upper;

            stepCard = lower.removeFromLeft (650);
            lower.removeFromLeft (10);
            combCard = lower;

            layoutGrid (filterCard.reduced (12).withTrimmedTop (24),
                        { "cutoff", "resonance", "morph", "drive" }, 2, 98);

            // Each drop-down has its caption on its left.
            constexpr int captionWidth = 50;
            auto modulation = modulationCard.reduced (11).withTrimmedTop (23);
            envelopeHeading = modulation.removeFromTop (13);
            auto detectorRow = modulation.removeFromTop (36);
            detectorCaption = detectorRow.removeFromLeft (captionWidth);
            detectorBox.setBounds (detectorRow);
            modulation.removeFromTop (6);
            layoutRow (modulation.removeFromTop (pui::knobgrid::label + 70 + valueHeight),
                       { "envAmount", "envAttack", "envRelease" }, 70);
            detectorStatus = modulation.removeFromTop (18);
            modulation.removeFromTop (14);
            lfoHeading = modulation.removeFromTop (13);
            auto shapeRow = modulation.removeFromTop (36);
            shapeCaption = shapeRow.removeFromLeft (captionWidth);
            shapeBox.setBounds (shapeRow);
            modulation.removeFromTop (6);
            layoutRow (modulation, { "lfoRate", "lfoDepth" }, 80);   // the rest of the card

            labDisplay = labCard.reduced (12).withTrimmedTop (24);

            auto steps = stepCard.reduced (10).withTrimmedTop (23);
            auto stepOptions = steps.removeFromRight (194).withTrimmedLeft (4);
            auto rateRow = stepOptions.removeFromTop (36);
            rateCaption = rateRow.removeFromLeft (64);
            rateBox.setBounds (rateRow);
            stepOptions.removeFromTop (3);
            layoutRow (stepOptions, { "stepDepth", "stepSmooth" }, 88);
            const int stepWidth = steps.getWidth() / FilterLabProcessor::stepCount;
            for (int step = 0; step < FilterLabProcessor::stepCount; ++step)
            {
                auto cell = steps.removeFromLeft (stepWidth);
                stepLabels[(size_t) step] = cell.removeFromTop (12);
                stepSliders[(size_t) step].setBounds (cell.reduced (3, 0));
            }

            layoutGrid (combCard.reduced (10).withTrimmedTop (23),
                        { "comb", "combTune", "combDamp", "stereo", "mix", "output" }, 3, 64);
        }

    private:
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label,
                      juce::LookAndFeel* lookAndFeel)
        {
            Knob knob;
            knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (
                juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            knob.slider->setLookAndFeel (lookAndFeel);
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 67, 14);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTooltip (label);
            addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                state, id, *knob.slider);
            knobs.emplace (id, std::move (knob));
        }

        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

        // Every read-out says what its number is (after the attachments,
        // which install the plain-number text).
        void showUnits()
        {
            pui::showAsFrequency (*knobs["cutoff"].slider);
            for (const char* id : { "resonance", "drive", "stepSmooth", "comb", "combDamp", "stereo", "mix" })
                pui::showAsPercent (*knobs[id].slider);
            pui::showUnit (*knobs["envAmount"].slider, " oct");
            pui::showUnit (*knobs["envAttack"].slider, " ms");
            pui::showUnit (*knobs["envRelease"].slider, " ms");
            pui::showUnit (*knobs["combTune"].slider, " st");
            pui::showUnit (*knobs["output"].slider, " dB");

            // Octaves and the LFO's rate, to two decimals instead of three.
            auto twoDecimals = [] (juce::Slider& slider, const juce::String& unit)
            {
                slider.textFromValueFunction = [unit] (double value)
                {
                    return juce::String (value, 2) + unit;
                };
                slider.valueFromTextFunction = [] (const juce::String& typed)
                {
                    return typed.retainCharacters ("-0123456789.").getDoubleValue();
                };
                slider.updateText();
            };
            twoDecimals (*knobs["lfoDepth"].slider, " oct");
            twoDecimals (*knobs["stepDepth"].slider, " oct");
            twoDecimals (*knobs["lfoRate"].slider, " Hz");

            // The morph dial crossfades low-pass into band-pass (first half)
            // and band-pass into high-pass (second half).
            auto& morph = *knobs["morph"].slider;
            morph.textFromValueFunction = [] (double value)
            {
                if (value < 0.0005)                 return juce::String ("LP");
                if (std::abs (value - 0.5) < 0.0005) return juce::String ("BP");
                if (value > 0.9995)                 return juce::String ("HP");
                return value < 0.5
                    ? "LP>BP " + juce::String (juce::roundToInt (value * 200.0)) + "%"
                    : "BP>HP " + juce::String (juce::roundToInt ((value - 0.5) * 200.0)) + "%";
            };
            morph.valueFromTextFunction = [] (const juce::String& typed)
            {
                const auto name = typed.toUpperCase();
                const bool hasNumber = typed.containsAnyOf ("0123456789");
                const double share = typed.retainCharacters ("0123456789.").getDoubleValue() / 100.0;
                if (! hasNumber)
                    return name.contains ("HP") ? 1.0 : name.contains ("BP") ? 0.5 : 0.0;
                if (name.contains ("BP>HP")) return juce::jlimit (0.5, 1.0, 0.5 + share * 0.5);
                if (name.contains ("LP>BP")) return juce::jlimit (0.0, 0.5, share * 0.5);
                return juce::jlimit (0.0, 1.0, share);      // a bare number: percent of the whole sweep
            };
            morph.updateText();
        }

        // What each control that can go dead is waiting for.
        void explainInactiveControls()
        {
            knobs["morph"].slider->setTooltip ("Filter type: low-pass, through band-pass, to high-pass");
            knobs["envAmount"].slider->setTooltip ("Envelope Octaves: how far the envelope moves the cutoff, up or down");
            knobs["lfoDepth"].slider->setTooltip ("LFO Octaves: how far the LFO moves the cutoff, up and down");
            const juce::String needsEnvelope ("Works when the envelope's Octaves is not 0");
            knobs["envAttack"].slider->setTooltip ("Envelope Attack. " + needsEnvelope);
            knobs["envRelease"].slider->setTooltip ("Envelope Release. " + needsEnvelope);
            detectorBox.setTooltip ("What the envelope listens to: the input, or the sidechain. " + needsEnvelope);
            const juce::String needsLfo ("Works when the LFO's Octaves or Stereo Motion is above 0");
            knobs["lfoRate"].slider->setTooltip ("LFO Rate. " + needsLfo);
            shapeBox.setTooltip ("LFO shape. " + needsLfo);
            const juce::String needsSteps ("Works when Step Octaves is above 0");
            knobs["stepSmooth"].slider->setTooltip ("Step Glide. " + needsSteps);
            rateBox.setTooltip ("How long each step lasts. " + needsSteps);
            const juce::String needsComb ("Works when Comb Blend is above 0");
            knobs["combTune"].slider->setTooltip ("Comb Tune. " + needsComb);
            knobs["combDamp"].slider->setTooltip ("Comb Damping. " + needsComb);
        }

        // Fades the controls the processor is not reading right now. Each
        // modulation source reaches the cutoff only through its Octaves dial,
        // and the comb is heard only through Comb Blend.
        void dimInactiveControls()
        {
            const bool envelopeUsed = std::abs (raw ("envAmount")) > 0.005f;
            pui::setActive (*knobs["envAttack"].slider, envelopeUsed);
            pui::setActive (*knobs["envRelease"].slider, envelopeUsed);
            pui::setActive (detectorBox, envelopeUsed);

            // The LFO also drives Stereo Motion, so it needs both at 0 to be idle.
            const bool lfoUsed = raw ("lfoDepth") > 0.0005f || raw ("stereo") > 0.0005f;
            pui::setActive (*knobs["lfoRate"].slider, lfoUsed);
            pui::setActive (shapeBox, lfoUsed);

            const bool stepsUsed = raw ("stepDepth") > 0.0005f;
            for (auto& slider : stepSliders)
                pui::setActive (slider, stepsUsed);
            pui::setActive (*knobs["stepSmooth"].slider, stepsUsed);
            pui::setActive (rateBox, stepsUsed);

            const bool combUsed = raw ("comb") > 0.0005f;
            pui::setActive (*knobs["combTune"].slider, combUsed);
            pui::setActive (*knobs["combDamp"].slider, combUsed);
        }

        void configureCombo (juce::ComboBox& box, const juce::StringArray& items)
        {
            box.addItemList (items, 1);
            box.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff20283A));
            box.setColour (juce::ComboBox::textColourId, pui::text);
            box.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff536079));
            addAndMakeVisible (box);
        }

        // The read-out under each dial (its text box).
        static constexpr int valueHeight = 14;

        // A knob's name, dial and read-out stacked tight and centred in its
        // cell: the name just above the dial and the value just under it, so
        // neither drifts away from the dial when the cell is tall. The dial
        // grows with the cell up to `largestDial` and never below the
        // knob grid's room for one.
        void placeKnob (const char* id, juce::Rectangle<int> cell, int largestDial)
        {
            auto& knob = knobs[id];
            const int dial = juce::jlimit (pui::knobgrid::dial, juce::jmax (pui::knobgrid::dial, largestDial),
                                           juce::jmin (cell.getWidth() - 8,
                                                       cell.getHeight() - pui::knobgrid::label - valueHeight));
            auto block = cell.withSizeKeepingCentre (cell.getWidth(), pui::knobgrid::label + dial + valueHeight);
            knob.labelArea = block.removeFromTop (pui::knobgrid::label);
            knob.slider->setBounds (block.reduced (4, 0));
        }

        void layoutGrid (juce::Rectangle<int> area,
                         std::initializer_list<const char*> ids, int columns, int largestDial)
        {
            const int rows = ((int) ids.size() + columns - 1) / columns;
            const int width = area.getWidth() / columns;
            const int height = area.getHeight() / rows;
            int index = 0;
            for (const auto* id : ids)
            {
                juce::Rectangle<int> cell (area.getX() + index % columns * width,
                                           area.getY() + index / columns * height,
                                           width, height);
                placeKnob (id, cell, largestDial);
                ++index;
            }
        }

        void layoutRow (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int largestDial)
        {
            const int width = area.getWidth() / (int) ids.size();
            for (const auto* id : ids)
                placeKnob (id, area.removeFromLeft (width), largestDial);
        }

        void heading (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& text)
        {
            g.setColour (juce::Colour (0xff55E6E0).withAlpha (0.94f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (text, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        static juce::String hzText (float hz)
        {
            return hz < 1000.0f ? juce::String (juce::roundToInt (hz)) + " Hz"
                                : juce::String (hz / 1000.0f, 2) + " kHz";
        }

        // The filter's gain at one frequency: the same state-variable filter
        // the processor runs, with its low, band and high outputs blended by
        // the LP / BP / HP dial exactly as the processor blends them.
        static float filterGainDb (float hz, float cutoff, float resonance, float morph, float sampleRate)
        {
            const float pi = juce::MathConstants<float>::pi;
            const float g = std::tan (pi * juce::jlimit (20.0f, sampleRate * 0.45f, cutoff) / sampleRate);
            const float k = 2.0f - juce::jlimit (0.0f, 0.97f, resonance) * 1.92f;
            const std::complex<float> s (0.0f, std::tan (pi * juce::jmin (hz, sampleRate * 0.499f) / sampleRate) / g);
            const std::complex<float> denominator = s * s + k * s + 1.0f;
            const std::complex<float> low = 1.0f / denominator, band = s / denominator, high = s * s / denominator;
            const std::complex<float> blended = morph < 0.5f ? low + (band - low) * (morph * 2.0f)
                                                             : band + (high - band) * ((morph - 0.5f) * 2.0f);
            return juce::Decibels::gainToDecibels (std::abs (blended), -100.0f);
        }

        // Top: the filter's response over frequency, with where the Cutoff knob
        // is set and where the cutoff is right now. Below: how many octaves
        // each modulation source is moving the cutoff at this moment. A source
        // whose Octaves dial is at 0 is drawn empty and marked "off".
        void paintLab (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            pui::displayPanel (g, bounds.toFloat(), 14.0f);
            auto area = bounds.reduced (12, 10);
            static const juce::Colour responseColour (0xff55E6E0), combColour (0xffFF77C8);
            constexpr int scaleWidth = 30;
            static constexpr float topDb = 24.0f, bottomDb = -48.0f, lowHz = 20.0f, highHz = 20000.0f;

            const float sampleRate = proc.getSampleRate() > 0.0 ? (float) proc.getSampleRate() : 48000.0f;
            const float cutoffKnob = raw ("cutoff");
            const float cutoffNow = juce::jlimit (20.0f, sampleRate * 0.45f, proc.uiCutoff.load (std::memory_order_relaxed));
            const float resonance = raw ("resonance");
            const float morph = juce::jlimit (0.0f, 1.0f, proc.uiMorph.load (std::memory_order_relaxed));
            const float combBlend = raw ("comb");
            const bool combUsed = combBlend > 0.0005f;

            auto legend = area.removeFromTop (16);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", legend.removeFromLeft (scaleWidth).withTrimmedRight (5), juce::Justification::centredRight);
            pui::legendKey (g, legend, responseColour, "Filter response now");
            pui::legendKey (g, legend, pui::setPoint, "Cutoff knob");
            if (combUsed) pui::legendKey (g, legend, combColour, "Comb peaks");
            area.removeFromTop (4);

            auto status = area.removeFromBottom (16);
            area.removeFromBottom (4);
            auto modulation = area.removeFromBottom (14 + 3 * 20 + 14);
            area.removeFromBottom (8);
            auto hzRow = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (scaleWidth);
            hzRow.removeFromLeft (scaleWidth);
            const auto graph = area.toFloat();
            pui::displayPanel (g, graph);

            const auto xForHz = [&graph] (float hz)
            {
                return graph.getX() + std::log (juce::jlimit (lowHz, highHz, hz) / lowHz)
                                          / std::log (highHz / lowHz) * graph.getWidth();
            };
            const auto yForDb = [&graph] (float db)
            {
                return graph.getY() + (topDb - juce::jlimit (bottomDb, topDb, db)) / (topDb - bottomDb) * graph.getHeight();
            };

            // The scales: dB up the side, Hz along the bottom.
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 12; db >= -36; db -= 12)
            {
                g.setColour (pui::line.withAlpha (db == 0 ? 0.85f : 0.45f));
                g.drawHorizontalLine ((int) yForDb ((float) db), graph.getX() + 1.0f, graph.getRight() - 1.0f);
                g.setColour (pui::faint);
                g.drawText (db > 0 ? "+" + juce::String (db) : juce::String (db), scale.getX(), (int) yForDb ((float) db) - 6,
                            scale.getWidth() - 5, 12, juce::Justification::centredRight);
            }
            for (const int hz : { 50, 100, 200, 500, 1000, 2000, 5000, 10000 })
            {
                const float x = xForHz ((float) hz);
                g.setColour (pui::line.withAlpha (0.45f));
                g.drawVerticalLine ((int) x, graph.getY() + 1.0f, graph.getBottom() - 1.0f);
                g.setColour (pui::faint);
                g.drawText (hz == 100 ? juce::String ("100 Hz") : hz == 1000 ? juce::String ("1 kHz")
                            : hz == 10000 ? juce::String ("10 kHz") : hz < 1000 ? juce::String (hz) : juce::String (hz / 1000) + "k",
                            (int) x - 24, hzRow.getY(), 48, hzRow.getHeight(), juce::Justification::centred);
            }

            g.saveState();
            g.reduceClipRegion (area.reduced (1));

            // The comb's peaks, only while the comb is blended in; brighter as it rings.
            if (combUsed)
            {
                const float combHz = proc.uiCombFrequency.load (std::memory_order_relaxed);
                const float ringing = juce::jlimit (0.0f, 1.0f,
                    proc.uiCombEnergy.load (std::memory_order_relaxed) * combBlend * 4.0f);
                g.setColour (combColour.withAlpha (0.35f + ringing * 0.6f));
                const float tickHeight = 8.0f + 26.0f * combBlend;
                for (int harmonic = 1; harmonic <= 48; ++harmonic)
                {
                    const float hz = combHz * (float) harmonic;
                    if (hz > juce::jmin (highHz, sampleRate * 0.5f)) break;
                    if (hz < lowHz) continue;
                    const float x = xForHz (hz);
                    g.fillRect (juce::Rectangle<float> (x - 0.75f, graph.getBottom() - tickHeight, 1.5f, tickHeight));
                }
            }

            // The response curve.
            juce::Path curve, fill;
            fill.startNewSubPath (graph.getX(), graph.getBottom());
            const int points = juce::jmax (2, (int) graph.getWidth() / 2);
            for (int point = 0; point <= points; ++point)
            {
                const float along = (float) point / (float) points;
                const float hz = lowHz * std::pow (highHz / lowHz, along);
                const float x = graph.getX() + along * graph.getWidth();
                const float y = yForDb (filterGainDb (hz, cutoffNow, resonance, morph, sampleRate));
                if (point == 0) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
                fill.lineTo (x, y);
            }
            fill.lineTo (graph.getRight(), graph.getBottom()); fill.closeSubPath();
            g.setColour (responseColour.withAlpha (0.13f)); g.fillPath (fill);
            g.setColour (responseColour); g.strokePath (curve, juce::PathStrokeType (2.0f));

            // Where the knob is set (amber) and where the cutoff is right now.
            const float knobX = xForHz (cutoffKnob), nowX = xForHz (cutoffNow);
            const float dashes[] { 5.0f, 4.0f };
            g.setColour (pui::setPoint);
            g.drawDashedLine ({ knobX, graph.getY() + 1.0f, knobX, graph.getBottom() - 1.0f }, dashes, 2, 1.3f);
            if (std::abs (nowX - knobX) > 1.5f)
            {
                g.setColour (responseColour.withAlpha (0.75f));
                g.drawLine (nowX, graph.getY() + 1.0f, nowX, graph.getBottom() - 1.0f, 1.2f);
            }
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            auto tab = juce::Rectangle<int> (128, 15).withPosition ((int) nowX + 5, (int) graph.getY() + 4);
            if (tab.getRight() > (int) graph.getRight() - 2) tab.setX ((int) nowX - 5 - tab.getWidth());
            g.setColour (pui::bg0.withAlpha (0.85f)); g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (responseColour); g.drawText ("Cutoff now " + hzText (cutoffNow), tab, juce::Justification::centred);
            g.restoreState();

            // What is moving the cutoff, in octaves, on one shared scale.
            g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("WHAT IS MOVING THE CUTOFF RIGHT NOW, IN OCTAVES", modulation.removeFromTop (14),
                        juce::Justification::centredLeft);
            constexpr int nameWidth = 78, readoutWidth = 74;
            static constexpr float fullOctaves = 6.0f;
            const std::array<juce::Colour, 3> sourceColours { juce::Colour (0xffFF77C8), juce::Colour (0xffFFD166),
                                                              juce::Colour (0xff55E6E0) };
            const std::array<juce::String, 3> sourceNames {
                "ENVELOPE", "LFO",
                raw ("stepDepth") > 0.0005f ? "STEP " + juce::String (proc.uiStepIndex.load (std::memory_order_relaxed) + 1)
                                            : juce::String ("STEPS") };
            const std::array<float, 3> octavesNow { proc.uiEnvOctaves.load (std::memory_order_relaxed),
                                                    proc.uiLfoOctaves.load (std::memory_order_relaxed),
                                                    proc.uiStepOctaves.load (std::memory_order_relaxed) };
            const float envAmount = raw ("envAmount"), lfoDepth = raw ("lfoDepth"), stepDepth = raw ("stepDepth");
            // The furthest each source can push: the envelope one way only, the others both ways.
            const std::array<float, 3> reachLow  { juce::jmin (0.0f, envAmount), -lfoDepth, -stepDepth };
            const std::array<float, 3> reachHigh { juce::jmax (0.0f, envAmount),  lfoDepth,  stepDepth };
            juce::Rectangle<float> track;
            for (int source = 0; source < 3; ++source)
            {
                auto row = modulation.removeFromTop (20);
                const bool used = reachHigh[(size_t) source] - reachLow[(size_t) source] > 0.005f;
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.setColour (used ? sourceColours[(size_t) source] : pui::faint);
                g.drawText (sourceNames[(size_t) source], row.removeFromLeft (nameWidth), juce::Justification::centredLeft);
                auto readout = row.removeFromRight (readoutWidth);
                track = row.reduced (0, 5).toFloat();
                const auto xForOctaves = [&track] (float octaves)
                {
                    return track.getCentreX() + juce::jlimit (-fullOctaves, fullOctaves, octaves) / fullOctaves * track.getWidth() * 0.5f;
                };
                g.setColour (juce::Colour (0xff20293A)); g.fillRoundedRectangle (track, 3.0f);
                if (used)
                {
                    const float from = xForOctaves (reachLow[(size_t) source]), to = xForOctaves (reachHigh[(size_t) source]);
                    g.setColour (sourceColours[(size_t) source].withAlpha (0.20f));
                    g.fillRect (juce::Rectangle<float> (from, track.getY(), to - from, track.getHeight()));
                    const float now = xForOctaves (octavesNow[(size_t) source]);
                    g.setColour (sourceColours[(size_t) source]);
                    g.fillRect (juce::Rectangle<float> (juce::jmin (now, track.getCentreX()), track.getY(),
                                                        std::abs (now - track.getCentreX()), track.getHeight()));
                    g.fillRect (juce::Rectangle<float> (now - 1.0f, track.getY() - 2.0f, 2.0f, track.getHeight() + 4.0f));
                }
                g.setColour (pui::line);
                g.drawLine (track.getCentreX(), track.getY() - 2.0f, track.getCentreX(), track.getBottom() + 2.0f, 1.0f);
                g.setFont (juce::FontOptions (10.0f));
                g.setColour (used ? pui::dim : pui::faint);
                g.drawText (used ? (octavesNow[(size_t) source] >= 0.0f ? "+" : "") + juce::String (octavesNow[(size_t) source], 2) + " oct"
                                 : juce::String ("off"),
                            readout, juce::Justification::centredRight);
            }
            // The octave scale under the three bars.
            auto octaveRow = modulation.removeFromTop (14);
            g.setFont (juce::FontOptions (10.0f)); g.setColour (pui::faint);
            for (int octaves = -6; octaves <= 6; octaves += 3)
            {
                const float x = track.getCentreX() + (float) octaves / fullOctaves * track.getWidth() * 0.5f;
                g.drawText (octaves > 0 ? "+" + juce::String (octaves) : juce::String (octaves),
                            (int) x - 20, octaveRow.getY(), 40, octaveRow.getHeight(), juce::Justification::centred);
            }

            // In words: where the cutoff is, and whether the comb is heard.
            const float totalOctaves = std::log2 (juce::jmax (1.0f, cutoffNow) / juce::jmax (1.0f, cutoffKnob));
            g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Cutoff " + hzText (cutoffNow) + " (knob " + hzText (cutoffKnob) + ", "
                        + (totalOctaves >= 0.0f ? "+" : "") + juce::String (totalOctaves, 2) + " oct)   |   "
                        + (combUsed ? "Comb " + juce::String (juce::roundToInt (combBlend * 100.0f)) + "%, a peak every "
                                          + hzText (proc.uiCombFrequency.load (std::memory_order_relaxed))
                                    : juce::String ("Comb off (Comb Blend at 0)")),
                        status, juce::Justification::centredLeft);
        }

        FilterLabProcessor& proc; juce::TooltipWindow tooltipWindow { this, 600 };
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf, lnfCyan, lnfPink, lnfGold;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox detectorBox, shapeBox, rateBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> detectorAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> shapeAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> rateAttachment;
        std::array<juce::Slider, FilterLabProcessor::stepCount> stepSliders;
        std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>,
                   FilterLabProcessor::stepCount> stepAttachments;
        std::array<juce::Rectangle<int>, FilterLabProcessor::stepCount> stepLabels;
        juce::Rectangle<int> filterCard, labCard, modulationCard, stepCard, combCard, labDisplay;
        juce::Rectangle<int> envelopeHeading, lfoHeading, detectorStatus;
        juce::Rectangle<int> detectorCaption, shapeCaption, rateCaption;
    };
}
