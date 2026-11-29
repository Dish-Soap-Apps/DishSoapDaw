#pragma once

#include "SpectralMelt.h"
#include "core/PluginUI.h"

#include <array>
#include <cmath>
#include <map>

namespace dishsoap
{
    class SpectralMeltEditor final : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        explicit SpectralMeltEditor (SpectralMeltProcessor& processorToUse)
            : juce::AudioProcessorEditor (processorToUse), proc (processorToUse), state (processorToUse.getState())
        {
            lnfHot.arc = juce::Colour (0xffFF6B8A);
            lnfGold.arc = juce::Colour (0xffFFD166);
            lnfCyan.arc = juce::Colour (0xff55E6E0);
            lnfViolet.arc = juce::Colour (0xffB47AFF);
            setLookAndFeel (&lnf);
            setTitle ("Dish Soap Spectral Melt frequency-domain transformation chamber");
            setDescription ("Freeze and blur spectra, shift bins, stretch harmonics, animate formants, "
                            "smear phase and cross-synthesise from an optional sidechain.");

            addKnob ("blur", "BLUR", &lnfHot);
            addKnob ("shift", "BIN SHIFT", &lnfHot);
            addKnob ("stretch", "HARMONIC STRETCH", &lnfHot);
            addKnob ("smear", "PHASE SMEAR", &lnfHot);
            addKnob ("formant", "FORMANT SHIFT", &lnfGold);
            addKnob ("motion", "FORMANT MOTION", &lnfGold);
            addKnob ("rate", "MOTION RATE", &lnfGold);
            addKnob ("cross", "CROSS SYNTHESIS", &lnfViolet);
            addKnob ("feedback", "FEEDBACK", &lnfViolet);
            addKnob ("stereo", "STEREO MELT", &lnfViolet);
            addKnob ("mix", "MIX", &lnfCyan);
            addKnob ("output", "OUTPUT", &lnfCyan);

            // Read-outs say what their number is.
            for (const auto* id : { "blur", "smear", "cross", "feedback", "stereo", "mix" })
                pui::showAsPercent (*knobs[id].slider);
            pui::showUnit (*knobs["shift"].slider, " bins");      // analysis bins, not semitones
            pui::showUnit (*knobs["stretch"].slider, "x");
            pui::showUnit (*knobs["formant"].slider, " st");
            pui::showUnit (*knobs["rate"].slider, " Hz");
            pui::showUnit (*knobs["output"].slider, " dB");
            {
                // Formant Motion sweeps the formant up and down by as much as 8 semitones.
                auto& motion = *knobs["motion"].slider;
                motion.textFromValueFunction = [] (double value) { return juce::String (value * 8.0, 1) + " st"; };
                motion.valueFromTextFunction = [] (const juce::String& text)
                {
                    return text.retainCharacters ("-0123456789.").getDoubleValue() / 8.0;
                };
                motion.setTextValueSuffix ({});
                motion.updateText();
            }
            knobs["blur"].slider->setTooltip ("BLUR: how slowly the spectrum follows the input. "
                                              "It does nothing while the spectrum is frozen.");
            knobs["stereo"].slider->setTooltip ("STEREO MELT: shifts the left side's spectrum down and the right side's up, "
                                                "a little, so the two sides differ.");
            knobs["motion"].slider->setTooltip ("FORMANT MOTION: how far the formant sweeps up and down.");
            knobs["rate"].slider->setTooltip ("MOTION RATE: how fast the formant sweeps. "
                                              "It applies when Formant Motion is above zero.");
            knobs["cross"].slider->setTooltip ("CROSS SYNTHESIS: shapes the sound with the spectrum of the sidechain input. "
                                               "It applies when a sidechain is connected and the spectrum is not frozen.");

            freezeButton.setButtonText ("FREEZE SPECTRUM");
            freezeButton.setClickingTogglesState (true);
            freezeButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff222B3E));
            freezeButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffD64D76));
            freezeButton.setColour (juce::TextButton::textColourOffId, pui::text);
            freezeButton.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
            freezeButton.setTooltip ("Capture the current spectral magnitude and let its phase continue naturally");
            addAndMakeVisible (freezeButton);
            freezeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                state, "freeze", freezeButton);
            setSize (1120, 720);
            refreshActive();
            startTimerHz (30);
        }

        ~SpectralMeltEditor() override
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
            refreshActive();
            repaint (chamberArea);
            repaint (meterArea);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (juce::Colour (0xffFF6B8A));
            g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (juce::Colour (0xffFFD166));
            g.fillEllipse (20.0f, 16.0f, 5.0f, 5.0f);
            g.setColour (pui::text);
            g.setFont (juce::FontOptions (17.0f).withStyle ("Bold"));
            g.drawText ("Spectral Melt", 38, 0, 280, 38, juce::Justification::centredLeft);
            g.setColour (pui::faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("DISH SOAP  |  FREQUENCY PHASE-CHANGE FACILITY", 0, 0, getWidth() - 16, 38,
                        juce::Justification::centredRight);

            pui::card (g, transformCard.toFloat());
            pui::card (g, chamberCard.toFloat());
            pui::card (g, motionCard.toFloat());
            pui::card (g, outputCard.toFloat());
            heading (g, transformCard, "SPECTRAL TRANSFORM", juce::Colour (0xffFF6B8A));
            heading (g, chamberCard, "SPECTRUM: BEFORE AND AFTER", juce::Colour (0xffFFD166));
            heading (g, motionCard, "FORMANTS & CROSS-SYNTHESIS", juce::Colour (0xffB47AFF));
            heading (g, outputCard, "LEVELS & OUTPUT", juce::Colour (0xff55E6E0));
            g.setColour (pui::dim);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            paintChamber (g, chamberArea);
            paintMeters (g, meterArea);
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (38);
            body.reduce (12, 10);
            auto upper = body.removeFromTop (510);
            body.removeFromTop (10);
            outputCard = body;
            transformCard = upper.removeFromLeft (260);
            upper.removeFromLeft (10);
            motionCard = upper.removeFromRight (286);
            upper.removeFromRight (10);
            chamberCard = upper;

            auto transform = transformCard.reduced (10).withTrimmedTop (23);
            freezeButton.setBounds (transform.removeFromTop (38).reduced (3, 1));
            transform.removeFromTop (6);
            layoutGrid (transform, { "blur", "shift", "stretch", "smear" }, 2, 112);   // as large as the column allows
            chamberArea = chamberCard.reduced (12).withTrimmedTop (24);
            layoutGrid (motionCard.reduced (10).withTrimmedTop (23),
                        { "formant", "motion", "rate", "cross", "feedback", "stereo" }, 2, 96);
            auto output = outputCard.reduced (12).withTrimmedTop (23);
            meterArea = output.removeFromLeft (output.getWidth() - 246);
            output.removeFromLeft (8);
            layoutRow (output, { "mix", "output" }, 64);
        }

    private:
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label, juce::LookAndFeel* look)
        {
            Knob knob;
            knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (
                juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            knob.slider->setLookAndFeel (look);
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 14);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTooltip (label);
            addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                state, id, *knob.slider);
            knobs.emplace (id, std::move (knob));
        }

        // Fades the dials the processor is ignoring right now.
        void refreshActive()
        {
            const bool frozen = state.getRawParameterValue ("freeze")->load() > 0.5f;
            const bool moving = state.getRawParameterValue ("motion")->load() > 0.0005f;
            // The same test the processor makes before it reads the sidechain.
            const bool sidechain = proc.getBusCount (true) > 1 && proc.getBus (true, 1) != nullptr
                && proc.getBus (true, 1)->isEnabled();
            pui::setActive (*knobs["blur"].slider, ! frozen);
            pui::setActive (*knobs["cross"].slider, sidechain && ! frozen);
            pui::setActive (*knobs["rate"].slider, moving);
        }

        // The read-out under each dial (its text box).
        static constexpr int valueHeight = 14;

        // A knob's name, dial and read-out stacked tight and centred in its
        // cell: the name just above the dial and the value just under it, with
        // the cell's spare height above and below, so a value never sits
        // against the next row's name. The dial grows with the cell up to
        // `largestDial` and never below the knob grid's room for one.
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

        void layoutGrid (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int columns,
                         int largestDial)
        {
            const int rows = ((int) ids.size() + columns - 1) / columns;
            const int width = area.getWidth() / columns, height = area.getHeight() / rows;
            int index = 0;
            for (const auto* id : ids)
            {
                auto cell = juce::Rectangle<int> (area.getX() + index % columns * width,
                                                   area.getY() + index / columns * height, width, height);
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

        void heading (juce::Graphics& g, juce::Rectangle<int> bounds,
                      const juce::String& textToDraw, juce::Colour colour)
        {
            g.setColour (colour.withAlpha (0.94f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (textToDraw, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        // The spectrum of the sound going in (grey) and of the melted sound
        // (green), both measured by the processor, on a dB scale against Hz.
        // The amber lines are the two bands the formant filter lifts: they move
        // with Formant Shift, and sweep only when Formant Motion is above 0.
        void paintChamber (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            pui::displayPanel (g, bounds.toFloat(), 14.0f);
            auto area = bounds.reduced (12, 10);
            constexpr int scaleWidth = 30;
            constexpr int bands = SpectralMeltProcessor::displayBands;

            const bool frozen = proc.uiFrozen.load (std::memory_order_relaxed);
            const bool busConnected = proc.uiExternalSidechain.load (std::memory_order_relaxed);
            const float cross = state.getRawParameterValue ("cross")->load();
            const float sidechainLevel = proc.uiSidechainLevel.load (std::memory_order_relaxed);

            auto legend = area.removeFromTop (16);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", legend.removeFromLeft (scaleWidth).withTrimmedRight (5), juce::Justification::centredRight);
            pui::legendKey (g, legend, pui::before, "Before");
            pui::legendKey (g, legend, pui::after, frozen ? "After (frozen)" : "After (melted, before Mix)");
            pui::legendKey (g, legend, pui::setPoint, "Formant peaks");
            area.removeFromTop (4);

            auto footer = area.removeFromBottom (36);
            area.removeFromBottom (4);
            auto hzRow = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (scaleWidth);
            hzRow.removeFromLeft (scaleWidth);
            const auto graph = area.toFloat();
            pui::displayPanel (g, graph);

            // Levels arrive as 0..1 for -60..+6 dB (a full-scale sine reads 0 dB).
            const auto yForLevel = [&graph] (float level)
            {
                return graph.getBottom() - juce::jlimit (0.0f, 1.0f, level) * graph.getHeight();
            };
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= -48; db -= 12)
            {
                const float y = yForLevel (((float) db + 60.0f) / 66.0f);
                g.setColour (pui::line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) y, graph.getX() + 1.0f, graph.getRight() - 1.0f);
                g.setColour (pui::faint);
                g.drawText (juce::String (db), scale.getX(), (int) y - 6, scale.getWidth() - 5, 12,
                            juce::Justification::centredRight);
            }

            // Band b sits at (b / (bands - 1)) ^ 2.15 of the way to half the sample rate.
            const float nyquist = (float) juce::jmax (8000.0, proc.getSampleRate()) * 0.5f;
            const float bandWidth = graph.getWidth() / (float) bands;
            const auto xForBand = [&graph, bandWidth] (float band) { return graph.getX() + bandWidth * (band + 0.5f); };
            const auto xForHz = [&] (float hz)
            {
                return xForBand (std::pow (juce::jlimit (0.0f, 1.0f, hz / nyquist), 1.0f / 2.15f) * (float) (bands - 1));
            };
            for (const int hz : { 100, 500, 1000, 2000, 5000, 10000, 20000 })
            {
                if ((float) hz > nyquist * 0.98f) continue;
                const float x = xForHz ((float) hz);
                g.setColour (pui::line.withAlpha (0.45f));
                g.drawVerticalLine ((int) x, graph.getY() + 1.0f, graph.getBottom() - 1.0f);
                g.setColour (pui::faint);
                g.drawText (hz == 100 ? juce::String ("100 Hz") : hz < 1000 ? juce::String (hz) : juce::String (hz / 1000) + "k",
                            (int) x - 24, hzRow.getY(), 48, hzRow.getHeight(), juce::Justification::centred);
            }

            juce::Path beforeFill, afterFill, afterLine;
            beforeFill.startNewSubPath (graph.getX(), graph.getBottom());
            afterFill.startNewSubPath (graph.getX(), graph.getBottom());
            for (int band = 0; band < bands; ++band)
            {
                const float x = xForBand ((float) band);
                const float in = yForLevel (proc.uiSpectrumIn[(size_t) band].load (std::memory_order_relaxed));
                const float out = yForLevel (proc.uiSpectrum[(size_t) band].load (std::memory_order_relaxed));
                if (band == 0) { beforeFill.lineTo (graph.getX(), in); afterFill.lineTo (graph.getX(), out); afterLine.startNewSubPath (graph.getX(), out); }
                beforeFill.lineTo (x, in); afterFill.lineTo (x, out); afterLine.lineTo (x, out);
                if (band == bands - 1) { beforeFill.lineTo (graph.getRight(), in); afterFill.lineTo (graph.getRight(), out); afterLine.lineTo (graph.getRight(), out); }
            }
            beforeFill.lineTo (graph.getRight(), graph.getBottom()); beforeFill.closeSubPath();
            afterFill.lineTo (graph.getRight(), graph.getBottom());  afterFill.closeSubPath();

            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            g.setColour (pui::before.withAlpha (0.42f)); g.fillPath (beforeFill);
            g.setColour (pui::after.withAlpha (0.36f));  g.fillPath (afterFill);
            g.setColour (pui::after);                    g.strokePath (afterLine, juce::PathStrokeType (1.5f));

            // The formant filter's two lifted bands, where they are right now.
            const float semitones = state.getRawParameterValue ("formant")->load()
                                    + proc.uiMotion.load (std::memory_order_relaxed) * 8.0f;
            const float ratio = juce::jmax (0.25f, std::pow (2.0f, semitones / 12.0f));
            const float dashes[] { 5.0f, 4.0f };
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            int tabRow = 0;
            for (const float centre : { 720.0f, 2200.0f })
            {
                const float hz = centre * ratio;
                if (hz < nyquist * 0.98f)
                {
                    const float x = xForHz (hz);
                    g.setColour (pui::setPoint);
                    g.drawDashedLine ({ x, graph.getY() + 1.0f, x, graph.getBottom() - 1.0f }, dashes, 2, 1.3f);
                    const juce::String label = hz < 1000.0f ? juce::String (juce::roundToInt (hz)) + " Hz"
                                                            : juce::String (hz / 1000.0f, 2) + " kHz";
                    // The lower peak's tab sits left of its line and the upper peak's right of
                    // its line, a row apart, so neither covers the other or the other's line.
                    auto tab = juce::Rectangle<int> (60, 15).withPosition (
                        tabRow == 0 ? (int) x - 4 - 60 : (int) x + 4, (int) graph.getY() + 4 + tabRow * 17);
                    if (tab.getX() < (int) graph.getX() + 2) tab.setX ((int) x + 4);
                    if (tab.getRight() > (int) graph.getRight() - 2) tab.setX ((int) x - 4 - tab.getWidth());
                    g.setColour (pui::bg0.withAlpha (0.85f)); g.fillRoundedRectangle (tab.toFloat(), 3.0f);
                    g.setColour (pui::setPoint); g.drawText (label, tab, juce::Justification::centred);
                }
                ++tabRow;
            }
            g.restoreState();

            // What it is doing, in words.
            const float motionDepth = state.getRawParameterValue ("motion")->load();
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.setColour (frozen ? juce::Colour (0xffFF7C9A) : pui::dim);
            g.drawText (juce::String (frozen ? "SPECTRUM FROZEN (its phase keeps moving)" : "FOLLOWING THE INPUT")
                        + (motionDepth > 0.0005f ? "   |   FORMANT SWEEPING" : "   |   FORMANT STILL"),
                        footer.removeFromTop (18), juce::Justification::centred);

            // Cross Synth needs a sidechain: say plainly whether it is in use.
            const bool crossWanted = cross > 0.0001f;
            const bool sidechainHeard = sidechainLevel > 0.001f;
            juce::String crossText;
            bool crossActive = false;
            if (! busConnected)       crossText = crossWanted ? "CROSS-SYNTHESIS DOES NOTHING: NO SIDECHAIN CONNECTED"
                                                              : "NO SIDECHAIN CONNECTED (CROSS-SYNTHESIS NEEDS ONE)";
            else if (! crossWanted)   crossText = "SIDECHAIN CONNECTED, NOT IN USE (CROSS-SYNTHESIS AT 0%)";
            else if (frozen)          crossText = "CROSS-SYNTHESIS PAUSED WHILE THE SPECTRUM IS FROZEN";
            else if (! sidechainHeard) crossText = "CROSS-SYNTHESIS ON, BUT THE SIDECHAIN IS SILENT";
            else                    { crossText = "CROSS-SYNTHESIS IN USE: SHAPED BY THE SIDECHAIN"; crossActive = true; }
            g.setColour (crossActive ? juce::Colour (0xffB47AFF) : pui::faint);
            g.drawText (crossText, footer, juce::Justification::centred);
        }

        // Two level bars of the same size on one dB scale: the sound coming in
        // and the sound going out (after Mix and Output).
        void paintMeters (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            pui::displayPanel (g, bounds.toFloat(), 8.0f);
            auto area = bounds.reduced (10, 8);
            constexpr float lowDb = -48.0f;
            auto scaleRow = area.removeFromBottom (14);
            area.removeFromBottom (3);
            const int rowHeight = area.getHeight() / 2;
            const float barsTop = (float) area.getY() + 5.0f;
            const std::array<float, 2> values { proc.uiInputLevel.load(), proc.uiOutputLevel.load() };
            const std::array<juce::String, 2> names { "INPUT", "OUTPUT" };
            juce::Rectangle<float> bar;
            for (int index = 0; index < 2; ++index)
            {
                auto row = area.removeFromTop (rowHeight);
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (names[(size_t) index], row.removeFromLeft (64), juce::Justification::centredLeft);
                bar = row.reduced (0, 5).toFloat();
                g.setColour (juce::Colour (0xff20293A));
                g.fillRoundedRectangle (bar, 3.0f);
                const float db = juce::Decibels::gainToDecibels (values[(size_t) index], -100.0f);
                const float filled = juce::jlimit (0.0f, 1.0f, (db - lowDb) / -lowDb);
                g.setColour (index ? pui::after : pui::before);
                if (filled > 0.0f)
                    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * filled), 3.0f);
            }
            g.setFont (juce::FontOptions (10.0f));
            for (int db = (int) lowDb; db <= 0; db += 12)
            {
                const float x = bar.getX() + ((float) db - lowDb) / -lowDb * bar.getWidth();
                g.setColour (pui::line.withAlpha (0.7f));
                g.drawVerticalLine ((int) juce::jmin (x, bar.getRight() - 1.0f), barsTop, (float) scaleRow.getY());
                g.setColour (pui::faint);
                const juce::String label = db == 0 ? juce::String ("0 dB") : juce::String (db);
                const auto justification = db == (int) lowDb ? juce::Justification::centredLeft
                                         : db == 0 ? juce::Justification::centredRight
                                                   : juce::Justification::centred;
                const int labelX = db == (int) lowDb ? (int) x : db == 0 ? (int) x - 40 : (int) x - 20;
                g.drawText (label, labelX, scaleRow.getY(), 40, scaleRow.getHeight(), justification);
            }
        }

        SpectralMeltProcessor& proc; juce::TooltipWindow tooltipWindow { this, 600 };
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf, lnfHot, lnfGold, lnfCyan, lnfViolet;
        std::map<juce::String, Knob> knobs;
        juce::TextButton freezeButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> freezeAttachment;
        juce::Rectangle<int> transformCard, chamberCard, motionCard, outputCard, chamberArea, meterArea;
    };
}
