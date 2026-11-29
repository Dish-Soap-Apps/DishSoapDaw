#pragma once

#include "Humanize.h"
#include "core/PluginUI.h"

#include <array>
#include <memory>

namespace dishsoap
{
    class HumanizeEditor : public juce::AudioProcessorEditor,
                           private juce::Timer
    {
    public:
        explicit HumanizeEditor (HumanizeProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            curve.addItemList ({ "Natural", "Soft", "Hard", "Fixed", "Compress", "Expand" }, 1);
            curve.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            curve.setColour (juce::ComboBox::textColourId, pui::text);
            curve.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (curve);
            curveAttachment = std::make_unique<ComboAttachment> (state, "curve", curve);
            std::array<juce::Slider*, 5> controls { &amount, &fixed, &velocityRandom, &timing, &seed };
            constexpr const char* ids[] { "amount", "fixed", "velrand", "timing", "seed" };
            for (size_t i = 0; i < controls.size(); ++i) configureSlider (*controls[i], ids[i], sliderAttachments[i]);

            // What each number is. Curve amount is how much of the curve is
            // applied, Random velocity the most a velocity moves either way
            // (in MIDI velocity steps), Longest delay the latest a note can
            // land. Fixed velocity is a MIDI velocity and Random seed a plain
            // number.
            pui::showAsPercent (amount);
            velocityRandom.textFromValueFunction = [] (double value)
            {
                return juce::String::fromUTF8 ("\xC2\xB1") + juce::String (juce::roundToInt (value));
            };
            velocityRandom.valueFromTextFunction = [] (const juce::String& text)
            {
                return text.retainCharacters ("0123456789.").getDoubleValue();
            };
            velocityRandom.updateText();
            pui::showUnit (timing, " ms");

            // The Natural curve leaves velocity as played, so there is nothing
            // to mix in; only the Fixed curve uses the fixed velocity.
            curveParam = state.getRawParameterValue ("curve");
            timingParam = state.getRawParameterValue ("timing");   // Longest delay, drawn on the display
            amount.setTooltip ("How much of the velocity curve is applied. Not used while the curve is Natural.");
            fixed.setTooltip ("The velocity every note moves towards. Only used while the curve is Fixed.");
            curve.setTooltip ("How the played velocity is reshaped before it is sent.");
            velocityRandom.setTooltip ("The most each note's velocity is moved up or down at random.");
            timing.setTooltip ("Each note is sent late by a random time up to this; none is ever early.");
            seed.setTooltip ("Which run of random moves is used: another number gives another feel; setting a number starts its run again.");
            updateActiveControls();
            setSize (790, 420);
            startTimerHz (30);
        }

        ~HumanizeEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent2); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (accent); g.fillEllipse (19.5f, 15.5f, 6.0f, 6.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Humanize", 38, 0, 280, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MIDI"), 0, 0,
                        getWidth() - 16, 36, juce::Justification::centredRight);
            card (g, controlsCard.toFloat()); card (g, displayCard.toFloat());
            heading (g, controlsCard, "VELOCITY AND TIMING"); heading (g, displayCard, "THE LAST 32 NOTES: VELOCITY AND TIMING, PLAYED AND SENT");
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Velocity curve", curveLabel, juce::Justification::centredLeft);
            constexpr const char* names[] { "Curve amount", "Fixed velocity", "Random velocity", "Longest delay", "Random seed" };
            for (size_t i = 0; i < knobLabels.size(); ++i)
                g.drawText (names[i], knobLabels[i], juce::Justification::centred);
            drawScatter (g, displayArea);
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (300); body.removeFromLeft (12); displayCard = body;
            auto c = controlsCard.reduced (12); c.removeFromTop (25);
            curveLabel = c.removeFromTop (14); curve.setBounds (c.removeFromTop (36)); c.removeFromTop (12);
            std::array<juce::Slider*, 5> sliders { &amount, &fixed, &velocityRandom, &timing, &seed };
            // Each cell: the name, the dial straight under it, its read-out
            // straight under that; the rows share out what height is left.
            const int w = c.getWidth() / 3, h = c.getHeight() / 2;
            const int dialRoom = juce::jmin (66, w - 6, h - 15 - 15 - 12);
            for (size_t i = 0; i < sliders.size(); ++i)
            {
                auto cell = juce::Rectangle<int> (c.getX() + (int) (i % 3) * w,
                                                  c.getY() + (int) (i / 3) * h, w, h);
                knobLabels[i] = cell.removeFromTop (15);
                sliders[i]->setBounds (cell.removeFromTop (dialRoom + 15).reduced (3, 0));
            }
            auto d = displayCard.reduced (12); d.removeFromTop (25); displayArea = d;
        }

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

        void configureSlider (juce::Slider& slider, const juce::String& id,
                              std::unique_ptr<SliderAttachment>& attachment)
        {
            slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 15);
            slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
            slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (slider);
            attachment = std::make_unique<SliderAttachment> (state, id, slider);
        }

        static void heading (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& text)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (text, area.getX() + 12, area.getY() + 7, area.getWidth() - 24, 12,
                        juce::Justification::centredLeft);
        }

        // ── The display ──────────────────────────────────────────────────────
        // The last notes the processor handled, one pair of dots each: the
        // note as played ("before" grey, on the left edge because it was on
        // time, at its played velocity) and as sent ("after" green, at the
        // delay it was given and the velocity it went out with). The newest
        // is the brightest and is joined by a line. Before any note has been
        // played there are no dots and no reading, only a hint.
        void drawScatter (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            displayPanel (g, area.toFloat(), 6.0f);
            g.saveState();
            g.reduceClipRegion (area);
            auto inner = area.reduced (10, 8);

            auto legend = inner.removeFromTop (16);
            legendKey (g, legend, before, "As played (on time)");
            legendKey (g, legend, after, "As sent");
            legendKey (g, legend, setPoint, "Longest delay");
            auto readout = inner.removeFromTop (16);
            inner.removeFromTop (6);

            // The notes, newest first.
            struct Note { int in = 0, out = 0; float delayMs = 0.0f; };
            std::array<Note, HumanizeProcessor::uiHistorySize> notes {};
            const auto written = proc.uiHistoryCount.load (std::memory_order_relaxed);
            const int count = (int) juce::jmin (written, (std::uint32_t) notes.size());
            float longestDelay = 0.0f;
            for (int age = 0; age < count; ++age)
            {
                const auto packed = proc.uiHistory[(size_t) ((written - 1 - (std::uint32_t) age) % (std::uint32_t) notes.size())]
                                        .load (std::memory_order_relaxed);
                auto& note = notes[(size_t) age];
                note.in = juce::jlimit (1, 127, (int) (packed & 127u));
                note.out = juce::jlimit (1, 127, (int) ((packed >> 7) & 127u));
                note.delayMs = (float) ((packed >> 14) & 1023u) * 0.1f;
                longestDelay = juce::jmax (longestDelay, note.delayMs);
            }

            // The time axis fits the Max Delay setting (and any older note
            // that was later still), on a round number of milliseconds.
            const float maxDelay = timingParam != nullptr ? juce::jlimit (0.0f, 50.0f, timingParam->load()) : 0.0f;
            float axisMs = 50.0f;
            for (const float candidate : { 2.0f, 5.0f, 10.0f, 20.0f, 50.0f })
                if (candidate >= juce::jmax (maxDelay, longestDelay)) { axisMs = candidate; break; }

            auto axisTitle = inner.removeFromBottom (13);
            auto axisNumbers = inner.removeFromBottom (14);
            const auto plot = inner.withTrimmedLeft (34).withTrimmedRight (10).toFloat();
            const auto xFor = [&] (float ms) { return plot.getX() + juce::jlimit (0.0f, axisMs, ms) / axisMs * plot.getWidth(); };
            const auto yFor = [&] (int velocity) { return plot.getBottom() - (float) (velocity - 1) / 126.0f * plot.getHeight(); };

            g.setFont (juce::FontOptions (10.0f));
            for (int step = 0; step <= 5; ++step)
            {
                const float ms = axisMs * (float) step / 5.0f;
                const float x = xFor (ms);
                g.setColour (line.withAlpha (step == 0 ? 0.8f : 0.3f));
                g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
                g.setColour (dim);
                g.drawText (axisMs < 5.0f ? juce::String (ms, 1) : juce::String (juce::roundToInt (ms)), (int) x - 20, axisNumbers.getY() + 1, 40, 12,
                            juce::Justification::centred, false);
            }
            for (const int velocity : { 1, 32, 64, 96, 127 })
            {
                const float y = yFor (velocity);
                g.setColour (line.withAlpha (velocity == 1 ? 0.8f : 0.3f));
                g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
                g.setColour (dim);
                g.drawText (juce::String (velocity), inner.getX(), (int) y - 6, 28, 12,
                            juce::Justification::centredRight, false);
            }
            g.setColour (faint);
            g.drawText ("milliseconds after the note was played", (int) plot.getX(), axisTitle.getY(),
                        (int) plot.getWidth(), 13, juce::Justification::centred, false);
            g.drawText ("velocity", readout.getX(), readout.getY(), 60, readout.getHeight(),
                        juce::Justification::centredLeft, false);

            // The latest a note can be sent: the Longest delay setting.
            {
                const float x = xFor (maxDelay);
                g.setColour (setPoint.withAlpha (0.9f));
                const float dashes[] { 5.0f, 4.0f };
                g.drawDashedLine ({ x, plot.getY(), x, plot.getBottom() }, dashes, 2, 1.3f);
            }

            if (count == 0)
            {
                // On a dark tab, so the grid and the Max Delay line do not run through the words.
                const juce::String hint ("Play some notes: each one shows here as played and as sent");
                const juce::Font hintFont (juce::FontOptions (12.0f));
                const auto tab = plot.withSizeKeepingCentre (
                    juce::jmin (plot.getWidth() - 8.0f, (float) juce::GlyphArrangement::getStringWidthInt (hintFont, hint) + 20.0f), 24.0f);
                g.setColour (bg0.withAlpha (0.92f));
                g.fillRoundedRectangle (tab, 4.0f);
                g.setColour (faint); g.setFont (hintFont);
                g.drawText (hint, tab.toNearestInt(), juce::Justification::centred, true);
                g.restoreState();
                return;
            }

            // Oldest first, so the newest is on top.
            for (int age = count - 1; age >= 0; --age)
            {
                const auto& note = notes[(size_t) age];
                const float fresh = 1.0f - (float) age / (float) notes.size();   // 1 = newest
                const float alpha = 0.22f + 0.78f * fresh * fresh;
                const juce::Point<float> played (plot.getX(), yFor (note.in)), sent (xFor (note.delayMs), yFor (note.out));
                if (age == 0)
                {
                    g.setColour (text.withAlpha (0.55f));
                    g.drawLine ({ played, sent }, 1.2f);
                }
                const float radius = age == 0 ? 5.0f : 3.5f;
                g.setColour (before.withAlpha (alpha));
                g.fillEllipse (played.x - radius * 0.8f, played.y - radius * 0.8f, radius * 1.6f, radius * 1.6f);
                g.setColour (after.withAlpha (alpha));
                g.fillEllipse (sent.x - radius, sent.y - radius, radius * 2.0f, radius * 2.0f);
            }

            const auto& newest = notes[0];
            g.setColour (text); g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            g.drawText ("Last note: velocity " + juce::String (newest.in) + juce::String::fromUTF8 (" \xE2\x86\x92 ")
                            + juce::String (newest.out) + ", sent " + juce::String (newest.delayMs, 1) + " ms later",
                        readout.withTrimmedLeft (60), juce::Justification::centredRight, true);
            g.restoreState();
        }

        void timerCallback() override { updateActiveControls(); repaint (displayArea); }

        void updateActiveControls()
        {
            const int selected = curveParam != nullptr ? (int) curveParam->load() : 0;
            pui::setActive (amount, selected != 0);   // 0 = Natural
            pui::setActive (fixed, selected == 3);    // 3 = Fixed
        }

        HumanizeProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        juce::ComboBox curve;
        juce::Slider amount, fixed, velocityRandom, timing, seed;
        std::unique_ptr<ComboAttachment> curveAttachment;
        std::array<std::unique_ptr<SliderAttachment>, 5> sliderAttachments;
        std::atomic<float>* curveParam = nullptr;
        std::atomic<float>* timingParam = nullptr;
        juce::Rectangle<int> controlsCard, displayCard, displayArea, curveLabel;
        std::array<juce::Rectangle<int>, 5> knobLabels {};

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HumanizeEditor)
    };
}
