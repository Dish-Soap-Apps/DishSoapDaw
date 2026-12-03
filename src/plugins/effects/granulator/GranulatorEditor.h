#pragma once

#include "Granulator.h"
#include "core/PluginUI.h"
#include <array>
#include <cmath>
#include <map>

namespace dishsoap
{
    class GranulatorEditor final : public juce::AudioProcessorEditor,
                                    private juce::Timer
    {
    public:
        explicit GranulatorEditor (GranulatorProcessor& processorToUse)
            : juce::AudioProcessorEditor (processorToUse), proc (processorToUse), state (processorToUse.getState())
        {
            lnfMint.arc = juce::Colour (0xff65F4CF);
            lnfPink.arc = juce::Colour (0xffFF78BA);
            lnfGold.arc = juce::Colour (0xffFFD166);
            setLookAndFeel (&lnf);
            setTitle ("Dish Soap Granulator particle chamber");
            setDescription ("Capture a rolling eight-second memory and scatter smooth overlapping grains through space.");

            addKnob ("grainSize", "Grain Size", &lnfMint);
            addKnob ("density", "Density", &lnfMint);
            addKnob ("position", "Memory Position", &lnfMint);
            addKnob ("spray", "Position Spray", &lnfMint);
            addKnob ("pitch", "Pitch", &lnfPink);
            addKnob ("pitchJitter", "Pitch Drift", &lnfPink);
            addKnob ("reverse", "Reverse Chance", &lnfPink);
            addKnob ("spread", "Stereo Spread", &lnfPink);
            addKnob ("feedback", "Feedback", &lnfGold);
            addKnob ("smooth", "Smoothing", &lnfGold);
            addKnob ("mix", "Mix", &lnfGold);
            addKnob ("output", "Output", &lnfGold);
            showUnits();

            windowBox.addItemList ({ "HANN", "TUKEY", "GAUSSIAN" }, 1);
            windowBox.setTooltip ("Grain shape: how each grain fades in and out (its window)");
            windowBox.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff151C2D));
            windowBox.setColour (juce::ComboBox::textColourId, pui::text);
            windowBox.setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff50667D));
            addAndMakeVisible (windowBox);
            windowAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
                state, "window", windowBox);

            freezeButton.setButtonText ("FREEZE MEMORY");
            freezeButton.setClickingTogglesState (true);
            freezeButton.setTooltip ("Stop recording and keep generating from the captured memory");
            freezeButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff24344B));
            freezeButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffBEEBFF));
            freezeButton.setColour (juce::TextButton::textColourOffId, pui::text);
            freezeButton.setColour (juce::TextButton::textColourOnId, juce::Colour (0xff152437));
            addAndMakeVisible (freezeButton);
            freezeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                state, "freeze", freezeButton);

            clearButton.setButtonText ("CLEAR MEMORY");
            clearButton.setTooltip ("Clear the captured audio memory safely at the next audio callback");
            clearButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff37243A));
            clearButton.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffFFB7D5));
            clearButton.onClick = [this] { proc.requestMemoryClear(); };
            addAndMakeVisible (clearButton);

            setSize (1000, 680);
            startTimerHz (30);
        }

        ~GranulatorEditor() override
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
            // Feedback is what gets written back into the memory, and a frozen
            // memory is not written to.
            pui::setActive (*knobs["feedback"].slider,
                            state.getRawParameterValue ("freeze")->load() < 0.5f);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (juce::Colour (0xff65F4CF));
            g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0); g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (17.0f).withStyle ("Bold"));
            g.drawText ("Granulator", 38, 0, 300, 38, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 PARTICLE MEMORY LAB"),
                        0, 0, getWidth() - 16, 38, juce::Justification::centredRight);

            card (g, leftCard.toFloat());
            card (g, chamberCard.toFloat());
            card (g, rightCard.toFloat());
            card (g, bottomCard.toFloat());
            heading (g, leftCard, "GRAINS");
            heading (g, chamberCard, "RECORDED MEMORY & THE GRAINS READING IT");
            heading (g, rightCard, "PITCH & SPACE");
            heading (g, bottomCard, "FEEDBACK & OUTPUT");

            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                g.setColour (dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            g.setColour (dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Grain shape", windowCaption, juce::Justification::centredLeft);
            paintChamber (g, chamberDisplay);
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (38);
            body.reduce (12, 10);
            auto upper = body.removeFromTop (430);
            body.removeFromTop (10);
            bottomCard = body;
            leftCard = upper.removeFromLeft (214);
            upper.removeFromLeft (10);
            rightCard = upper.removeFromRight (214);
            upper.removeFromRight (10);
            chamberCard = upper;

            layoutGrid (leftCard.reduced (10).withTrimmedTop (24),
                        { "grainSize", "density", "position", "spray" }, 2, 89);
            layoutGrid (rightCard.reduced (10).withTrimmedTop (24),
                        { "pitch", "pitchJitter", "reverse", "spread" }, 2, 89);

            auto center = chamberCard.reduced (12);
            center.removeFromTop (22);
            auto actions = center.removeFromBottom (40);
            freezeButton.setBounds (actions.removeFromLeft (150).reduced (2));
            actions.removeFromLeft (8);
            windowCaption = actions.removeFromLeft (62);         // the drop-down's caption, on its left
            windowBox.setBounds (actions.removeFromLeft (124).reduced (2));
            actions.removeFromLeft (8);
            clearButton.setBounds (actions.reduced (2));
            center.removeFromBottom (7);
            chamberDisplay = center;

            auto bottom = bottomCard.reduced (12);
            bottom.removeFromTop (22);
            layoutRow (bottom, { "feedback", "smooth", "mix", "output" }, 100);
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
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 66, 14);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTooltip (label);
            addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                state, id, *knob.slider);
            knobs.emplace (id, std::move (knob));
        }

        // Every read-out says what its number is (after the attachments,
        // which install the plain-number text).
        void showUnits()
        {
            pui::showUnit (*knobs["grainSize"].slider, " ms");
            pui::showUnit (*knobs["density"].slider, "/s");          // grains started per second
            knobs["density"].slider->setTooltip ("Density: grains started each second");
            pui::showUnit (*knobs["pitch"].slider, " st");
            pui::showUnit (*knobs["output"].slider, " dB");
            for (const char* id : { "spray", "reverse", "spread", "feedback", "smooth", "mix" })
                pui::showAsPercent (*knobs[id].slider);
            knobs["reverse"].slider->setTooltip ("Reverse Chance: how many of the grains play backwards");
            knobs["smooth"].slider->setTooltip ("Smoothing: softens the grains by rolling off their highs");
            knobs["feedback"].slider->setTooltip (
                "Feedback: works while the memory is recording (Freeze Memory off)");

            // Memory is how far back in the recording grains are taken from:
            // the processor reads 0.025 s + 7.55 s x the dial behind "now".
            auto& memory = *knobs["position"].slider;
            memory.textFromValueFunction = [] (double value)
            {
                return juce::String (0.025 + value * 7.55, 2) + " s";
            };
            memory.valueFromTextFunction = [] (const juce::String& typed)
            {
                const double seconds = typed.retainCharacters ("0123456789.").getDoubleValue();
                return juce::jlimit (0.0, 1.0, (seconds - 0.025) / 7.55);
            };
            memory.setTooltip ("Memory Position: how far back in the recording grains are taken from");
            memory.updateText();

            // Pitch Drift detunes each grain at random by up to the dial x 12
            // semitones either way.
            auto& drift = *knobs["pitchJitter"].slider;
            drift.textFromValueFunction = [] (double value)
            {
                return juce::String::fromUTF8 ("\xC2\xB1") + juce::String (value * 12.0, 1) + " st";
            };
            drift.valueFromTextFunction = [] (const juce::String& typed)
            {
                return juce::jlimit (0.0, 1.0,
                                     typed.retainCharacters ("0123456789.").getDoubleValue() / 12.0);
            };
            drift.updateText();
        }

        // The read-out under each dial (its text box).
        static constexpr int valueHeight = 14;

        // A knob's name, dial and read-out stacked tight and centred in its
        // cell: the name just above the dial and the value just under it, with
        // the cell's spare height above and below. The dial grows with the
        // cell up to `largestDial` and never below the knob grid's room for one.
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
            const int cellWidth = area.getWidth() / columns;
            const int cellHeight = area.getHeight() / rows;
            int index = 0;
            for (const auto* id : ids)
            {
                juce::Rectangle<int> cell (area.getX() + (index % columns) * cellWidth,
                                           area.getY() + (index / columns) * cellHeight,
                                           cellWidth, cellHeight);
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
            g.setColour (juce::Colour (0xff65F4CF).withAlpha (0.92f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (text, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        // The eight seconds of sound in the memory, as the processor recorded
        // it (level against time, newest at the right), and under it each
        // grain at the moment of the recording it is reading right now.
        void paintChamber (juce::Graphics& g, juce::Rectangle<int> bounds)
        {
            pui::displayPanel (g, bounds.toFloat(), 14.0f);
            auto area = bounds.reduced (12, 10);
            static const juce::Colour grainColour (0xff65F4CF), reversedColour (0xffFF78BA);
            static constexpr float lowDb = -48.0f, memorySeconds = 8.0f;
            constexpr int scaleWidth = 30;
            static constexpr int columns = GranulatorProcessor::memoryColumns;

            const bool frozen = proc.uiFrozen.load (std::memory_order_relaxed);
            const float filled = juce::jlimit (0.0f, 1.0f, proc.uiMemoryFill.load (std::memory_order_relaxed));
            const float writeAt = juce::jlimit (0.0f, 1.0f, proc.uiMemoryWrite.load (std::memory_order_relaxed));

            auto legend = area.removeFromTop (16);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", legend.removeFromLeft (scaleWidth).withTrimmedRight (5), juce::Justification::centredRight);
            pui::legendKey (g, legend, pui::before, "Recorded sound");
            pui::legendKey (g, legend, grainColour, "Grain");
            pui::legendKey (g, legend, reversedColour, "Reversed grain");
            pui::legendKey (g, legend, pui::setPoint, "Memory knob");
            area.removeFromTop (4);

            auto status = area.removeFromBottom (16);
            area.removeFromBottom (4);
            auto timeRow = area.removeFromBottom (14);
            auto lane = area.removeFromBottom (64);
            auto laneCaption = area.removeFromBottom (14);
            area.removeFromBottom (4);
            auto scale = area.removeFromLeft (scaleWidth);
            auto laneScale = lane.removeFromLeft (scaleWidth);
            laneCaption.removeFromLeft (scaleWidth);
            timeRow.removeFromLeft (scaleWidth);
            const auto wave = area.toFloat();
            const auto grains = lane.toFloat();
            pui::displayPanel (g, wave);
            pui::displayPanel (g, grains);

            // A moment `ago` (a fraction of the eight seconds) sits this far left of "now".
            const auto xForAgo = [&wave] (float ago) { return wave.getRight() - juce::jlimit (0.0f, 1.0f, ago) * wave.getWidth(); };
            const auto yForDb = [&wave] (float db)
            {
                return wave.getBottom() - (juce::jlimit (lowDb, 0.0f, db) - lowDb) / -lowDb * wave.getHeight();
            };

            // Scales: dB for the recording, seconds along the bottom, left / right for the grains.
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= -36; db -= 12)
            {
                g.setColour (pui::line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) yForDb ((float) db), wave.getX() + 1.0f, wave.getRight() - 1.0f);
                g.setColour (pui::faint);
                g.drawText (juce::String (db), scale.getX(), (int) yForDb ((float) db) - (db == 0 ? 1 : 6), scale.getWidth() - 5, 12,
                            juce::Justification::centredRight);
            }
            for (int seconds = 0; seconds <= (int) memorySeconds; seconds += 2)
            {
                const float x = xForAgo ((float) seconds / memorySeconds);
                if (seconds > 0 && seconds < (int) memorySeconds)
                {
                    g.setColour (pui::line.withAlpha (0.45f));
                    g.drawVerticalLine ((int) x, wave.getY() + 1.0f, wave.getBottom() - 1.0f);
                    g.drawVerticalLine ((int) x, grains.getY() + 1.0f, grains.getBottom() - 1.0f);
                }
                g.setColour (pui::faint);
                if (seconds == 0)
                    g.drawText (frozen ? "newest" : "now", (int) x - 60, timeRow.getY(), 60, timeRow.getHeight(), juce::Justification::centredRight);
                else if (seconds == (int) memorySeconds)
                    g.drawText (juce::String (seconds) + " s ago", (int) x, timeRow.getY(), 60, timeRow.getHeight(), juce::Justification::centredLeft);
                else
                    g.drawText (juce::String (seconds) + " s", (int) x - 30, timeRow.getY(), 60, timeRow.getHeight(), juce::Justification::centred);
            }
            g.setColour (pui::faint);
            g.drawText ("L", laneScale.withTrimmedRight (5).removeFromTop (14), juce::Justification::centredRight);
            g.drawText ("R", laneScale.withTrimmedRight (5).removeFromBottom (14), juce::Justification::centredRight);
            g.drawText ("Grains playing now, each at the moment it is reading (up = left, down = right)",
                        laneCaption, juce::Justification::centredLeft);

            // The recording, oldest slice first. The slice being recorded is the newest.
            const int currentColumn = juce::jlimit (0, columns - 1, (int) (writeAt * (float) columns));
            std::array<float, columns> levelByAge {};      // index 0 = oldest
            float loudest = 0.0f;
            juce::Path recorded;
            recorded.startNewSubPath (wave.getX(), wave.getBottom());
            for (int k = 1; k <= columns; ++k)
            {
                const int column = (currentColumn + k) % columns;
                const float peak = proc.uiMemoryPeak[(size_t) column].load (std::memory_order_relaxed);
                levelByAge[(size_t) (k - 1)] = peak;
                loudest = juce::jmax (loudest, peak);
                float ago = writeAt - ((float) column + 0.5f) / (float) columns;
                if (column == currentColumn) ago = 0.0f; else if (ago < 0.0f) ago += 1.0f;
                const float y = yForDb (juce::Decibels::gainToDecibels (peak, -100.0f));
                if (k == 1) recorded.lineTo (wave.getX(), y);
                recorded.lineTo (xForAgo (ago), y);
            }
            recorded.lineTo (wave.getRight(), wave.getBottom());
            recorded.closeSubPath();
            // The recorded level at a moment `ago`, for showing how loud a grain is.
            const auto levelAt = [&levelByAge] (float ago)
            {
                const int index = juce::jlimit (0, columns - 1, (int) ((1.0f - ago) * (float) columns));
                return levelByAge[(size_t) index];
            };

            g.saveState();
            g.reduceClipRegion (wave.toNearestInt().reduced (1));
            g.setColour (pui::before.withAlpha (0.50f));
            g.fillPath (recorded);
            // The part of the eight seconds nothing has been recorded into yet.
            if (filled < 0.995f)
            {
                const auto empty = wave.withRight (xForAgo (filled));
                g.setColour (pui::bg0.withAlpha (0.55f)); g.fillRect (empty);
                if (empty.getWidth() > 110.0f)
                {
                    g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
                    g.drawText ("not recorded yet", empty.toNearestInt(), juce::Justification::centred);
                }
            }
            g.restoreState();

            // Where the Memory knob starts grains, and how far Position Spray scatters them.
            const float memoryAgo = (0.025f + state.getRawParameterValue ("position")->load() * 7.55f) / memorySeconds;
            const float sprayAgo = state.getRawParameterValue ("spray")->load() * 1.8f / memorySeconds;
            const auto both = wave.getUnion (grains);
            g.saveState();
            g.reduceClipRegion (both.toNearestInt().reduced (1));
            if (sprayAgo > 0.001f)
            {
                const float from = xForAgo (memoryAgo + sprayAgo), to = xForAgo (memoryAgo - sprayAgo);
                g.setColour (pui::setPoint.withAlpha (0.09f));
                g.fillRect (juce::Rectangle<float> (from, both.getY(), to - from, both.getHeight()));
            }
            const float knobX = xForAgo (memoryAgo);
            const float dashes[] { 5.0f, 4.0f };
            g.setColour (pui::setPoint);
            g.drawDashedLine ({ knobX, both.getY() + 1.0f, knobX, both.getBottom() - 1.0f }, dashes, 2, 1.3f);

            // The grains, each where it is really reading. A grain reading
            // silence is not drawn bright: its brightness follows what it plays.
            int playing = 0;
            for (int index = 0; index < GranulatorProcessor::maximumGrains; ++index)
            {
                const float phase = proc.uiGrainPhase[(size_t) index].load (std::memory_order_relaxed);
                if (phase < 0.0f || phase > 1.0f) continue;
                ++playing;
                const float ago = proc.uiGrainAgo[(size_t) index].load (std::memory_order_relaxed);
                const float pan = juce::jlimit (-1.0f, 1.0f, proc.uiGrainPan[(size_t) index].load (std::memory_order_relaxed));
                const bool reversed = proc.uiGrainRate[(size_t) index].load (std::memory_order_relaxed) < 0.0f;
                const float envelope = std::sin (juce::MathConstants<float>::pi * phase);
                const float loudness = juce::jlimit (0.0f, 1.0f,
                    (juce::Decibels::gainToDecibels (levelAt (ago), -100.0f) + 60.0f) / 48.0f);
                const float strength = envelope * loudness;
                if (strength < 0.02f) continue;
                const float x = xForAgo (ago);
                const float y = grains.getCentreY() + pan * (grains.getHeight() * 0.5f - 9.0f);
                const float radius = 2.5f + envelope * 4.5f;
                const auto colour = reversed ? reversedColour : grainColour;
                g.setColour (colour.withAlpha (0.20f * strength));
                g.drawLine (x, wave.getY() + 1.0f, x, y, 1.0f);
                g.setColour (colour.withAlpha (0.25f + 0.75f * strength));
                g.fillEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f);
            }
            g.restoreState();

            // The knob's value on a dark tab at the top of its line.
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            auto tab = juce::Rectangle<int> (124, 15).withPosition ((int) knobX + 5, (int) wave.getY() + 4);
            if (tab.getRight() > (int) wave.getRight() - 2) tab.setX ((int) knobX - 5 - tab.getWidth());
            g.setColour (pui::bg0.withAlpha (0.85f)); g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (pui::setPoint);
            g.drawText ("Memory " + juce::String (memoryAgo * memorySeconds, 2) + " s ago", tab, juce::Justification::centred);

            // In words.
            const bool silent = loudest < 0.001f;
            g.setColour (frozen ? juce::Colour (0xffDDF8FF) : grainColour);
            g.drawText (frozen ? "MEMORY FROZEN" : "RECORDING", status, juce::Justification::centredLeft);
            g.setColour (pui::dim);
            g.drawText (juce::String (playing) + (playing == 1 ? " GRAIN PLAYING   |   " : " GRAINS PLAYING   |   ")
                        + (silent ? juce::String ("ONLY SILENCE IN THE MEMORY")
                                  : juce::String (filled * memorySeconds, 1) + " s OF 8 s RECORDED"),
                        status, juce::Justification::centredRight);
        }

        GranulatorProcessor& proc; juce::TooltipWindow tooltipWindow { this, 600 };
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf, lnfMint, lnfPink, lnfGold;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox windowBox;
        juce::TextButton freezeButton, clearButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> windowAttachment;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> freezeAttachment;
        juce::Rectangle<int> leftCard, chamberCard, rightCard, bottomCard, chamberDisplay, windowCaption;
    };
}
