#pragma once

#include "Multiband.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    // Three columns, one per band. Above each band's knobs: its level going
    // into the compressor (grey) and coming out (green) on a dB scale with the
    // threshold marked on it (amber), so Threshold is set against the level
    // you can see; and how much is being taken off (red), as a meter and a
    // number. "Which band is doing the work" is answered by looking.
    class MultibandEditor : public juce::AudioProcessorEditor,
                            private juce::Timer
    {
    public:
        explicit MultibandEditor (MultibandProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);

            addKnob ("x1", "Low/Mid");
            addKnob ("x2", "Mid/High");
            knobs["x1"].slider->setTooltip ("Where the low band ends and the mid band begins");
            knobs["x2"].slider->setTooltip ("Where the mid band ends and the high band begins");
            // The upper crossover is kept at least a fifth above the lower one
            // (so the mid band is never inside-out). Show the frequency that
            // is in use, not one the plug-in is quietly overriding.
            knobs["x2"].slider->textFromValueFunction = [this] (double value)
            {
                const double lower = knobs["x1"].slider->getValue();
                return juce::String (juce::roundToInt (juce::jmax (lower * 1.2, value))) + " Hz";
            };
            knobs["x1"].slider->textFromValueFunction = [] (double value) { return juce::String (juce::roundToInt (value)) + " Hz"; };
            knobs["x1"].slider->onValueChange = [this] { knobs["x2"].slider->updateText(); };
            knobs["x1"].slider->updateText();
            knobs["x2"].slider->updateText();

            for (int b = 0; b < MultibandProcessor::kNumBands; ++b)
            {
                const juce::String id (b);
                addKnob ("th" + id, "Threshold");
                addKnob ("ra" + id, "Ratio");
                addKnob ("at" + id, "Attack");
                addKnob ("re" + id, "Release");
                addKnob ("mg" + id, "Gain");
                // At 1:1 the band is not compressed at all, so its threshold
                // and timing have nothing to act on (see timerCallback).
                for (const char* dead : { "th", "at", "re" })
                    knobs[dead + id].slider->setTooltip ("Works when this band's Ratio is above 1:1");

                static const char* bandNames[3] = { "low", "mid", "high" };
                auto btn = std::make_unique<juce::TextButton> ("Solo");
                btn->setTitle (juce::String ("Solo the ") + bandNames[b] + " band");
                btn->setClickingTogglesState (true);
                btn->setColour (juce::TextButton::buttonOnColourId, pui::accent);
                btn->setColour (juce::TextButton::textColourOnId, pui::bg0);
                btn->setTooltip (juce::String ("Solo: listen to the ") + bandNames[b] + " band on its own");
                addAndMakeVisible (*btn);
                soloAttach[(size_t) b] = std::make_unique<
                    juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "so" + id, *btn);
                solo[(size_t) b] = std::move (btn);
            }

            setTitle ("Multiband compressor controls");
            setDescription ("Three-band dynamics with adjustable crossovers, and each band's level, threshold and gain reduction shown");
            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (760, 36 + 20 + crossoverHeight + 12 + 20 + 18 + 66 + pui::knobgrid::height (2));
            startTimerHz (24);
        }

        ~MultibandEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            auto b = getLocalBounds().toFloat();
            background (g, b);

            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Multiband", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 DYNAMICS"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, crossoverCard.toFloat());
            sectionTitle (g, crossoverCard, "CROSSOVERS");

            // Which band lies where along the crossovers: each band's name
            // over its own card, level with the dials that bound it.
            {
                static const char* bandNames[3] = { "Low band", "Mid band", "High band" };
                const auto& dialBounds = knobs["x1"].slider->getBounds();
                const int rowY = dialBounds.getY() + pui::knobgrid::dial / 2 - 7;
                g.setFont (juce::FontOptions (10.5f));
                g.setColour (faint);
                for (int i = 0; i < 3; ++i)
                {
                    auto span = juce::Range<int> (bandCard[i].getX(), bandCard[i].getRight());
                    if (i > 0) span.setStart (span.getStart() + 64);
                    if (i < 2) span.setEnd (span.getEnd() - 64);
                    g.drawText (bandNames[i], span.getStart(), rowY, span.getLength(), 14,
                                juce::Justification::centred);
                }
            }

            static const char* names[3] = { "LOW", "MID", "HIGH" };
            for (int i = 0; i < 3; ++i)
            {
                card (g, bandCard[i].toFloat());
                g.setColour (accent.withAlpha (0.9f));
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (names[i], bandCard[i].withHeight (18).reduced (10, 2),
                            juce::Justification::centredLeft);

                paintBandDisplay (g, i);
            }

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
        }

        void resized() override
        {
            auto b = getLocalBounds();
            b.removeFromTop (36);
            b.reduce (12, 10);

            // Crossovers across the top: they belong to the whole plugin, not
            // to any one band.
            crossoverCard = b.removeFromTop (crossoverHeight);
            auto xo = crossoverCard.reduced (10).withTrimmedTop (18);
            b.removeFromTop (12);
            // Three band cards with an 8 px gap between them, the last one
            // ending where the crossover card ends.
            constexpr int gap = 8;
            const int cw = (b.getWidth() - 2 * gap) / 3;
            for (int i = 0; i < 3; ++i)
                bandCard[i] = juce::Rectangle<int> (b.getX() + i * (cw + gap), b.getY(),
                                                    i == 2 ? b.getRight() - (b.getX() + 2 * (cw + gap)) : cw,
                                                    b.getHeight());

            // Each crossover dial sits over the gap between the two bands it
            // divides.
            constexpr int xw = 120;
            for (int i = 0; i < 2; ++i)
            {
                const int centre = bandCard[i].getRight() + gap / 2;
                auto cell = juce::Rectangle<int> (centre - xw / 2, xo.getY(), xw, xo.getHeight());
                auto& k = knobs[i == 0 ? "x1" : "x2"];
                k.labelArea = cell.removeFromTop (14);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }

            for (int i = 0; i < 3; ++i)
            {
                auto inner = bandCard[i].reduced (10);
                inner.removeFromTop (18);

                auto head = inner.removeFromTop (66);
                // The band's display uses the strip around the solo button:
                // the reduction meter to its left with the read-out under
                // both, the level bars to its right.
                grMeter[i]   = { head.getX() + 15, head.getY(), 16, pui::knobgrid::control };
                grReadout[i] = { head.getX(), head.getY() + 38, 100, 28 };
                levelArea[i] = head.withTrimmedLeft (106);
                head.removeFromLeft (46);
                head.removeFromLeft (8);
                solo[(size_t) i]->setBounds (head.removeFromTop (pui::knobgrid::control).removeFromLeft (44));

                const juce::String id (i);
                const juce::String ids[5] = { "th" + id, "ra" + id, "at" + id, "re" + id, "mg" + id };
                // Five knobs per band: three across, two down.
                const int kh = inner.getHeight() / 2;
                const int kw = inner.getWidth() / 3;
                for (int j = 0; j < 5; ++j)
                {
                    juce::Rectangle<int> cell (inner.getX() + (j % 3) * kw,
                                               inner.getY() + (j / 3) * kh, kw, kh);
                    auto& k = knobs[ids[j]];
                    k.labelArea = cell.removeFromTop (13);
                    k.slider->setBounds (pui::knobgrid::knobArea (cell));
                }
            }
        }

    private:
        void timerCallback() override
        {
            // A band at 1:1 has no gain reduction whatever the level, so its
            // Threshold, Attack and Release do nothing until Ratio is raised.
            for (int b = 0; b < MultibandProcessor::kNumBands; ++b)
            {
                const juce::String id (b);
                const bool compressing = state.getRawParameterValue ("ra" + id)->load() > 1.05f;   // 0.1 steps from 1.0
                for (const char* dead : { "th", "at", "re" })
                    pui::setActive (*knobs[dead + id].slider, compressing);
            }
            repaint();
        }

        // One band's display, drawn from what its compressor measured in the
        // last block of sound (Multiband.cpp: uiInDb, uiOutDb, uiGrDb).
        void paintBandDisplay (juce::Graphics& g, int band)
        {
            using namespace pui;
            const juce::String id (band);
            const float threshold = state.getRawParameterValue ("th" + id)->load();
            const bool compressing = state.getRawParameterValue ("ra" + id)->load() > 1.05f;
            const float inDb  = proc.uiInDb[(size_t) band].load (std::memory_order_relaxed);
            const float outDb = proc.uiOutDb[(size_t) band].load (std::memory_order_relaxed);
            const float gr = juce::jlimit (0.0f, 24.0f, -proc.uiGrDb[(size_t) band].load (std::memory_order_relaxed));

            // What is being taken off: a meter that hangs from the top, the
            // way the gain is moving (full height is 24 dB, a line every 6),
            // and the amount in words underneath.
            auto m = grMeter[band].toFloat();
            g.setColour (bg0);
            g.fillRoundedRectangle (m, 2.0f);
            if (gr > 0.05f)
            {
                g.setColour (takenOff);
                g.fillRoundedRectangle (m.withHeight (m.getHeight() * gr / 24.0f), 2.0f);
            }
            g.setColour (line.withAlpha (0.7f));
            for (int step = 1; step < 4; ++step)
                g.drawHorizontalLine ((int) (m.getY() + m.getHeight() * (float) step / 4.0f), m.getX(), m.getRight());

            auto readout = grReadout[band];
            g.setFont (juce::FontOptions (10.0f));
            g.setColour (dim);
            g.drawText ("Taken off", readout.removeFromTop (13), juce::Justification::centredLeft);
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            g.setColour (gr > 0.05f ? takenOff : faint);
            g.drawText (gr > 0.05f ? "-" + juce::String (gr, 1) + " dB" : juce::String ("0.0 dB"),
                        readout, juce::Justification::centredLeft);

            // The band's level before and after, -60 to 0 dB, left to right.
            const auto area = levelArea[band];
            constexpr int nameWidth = 24;
            const float x0 = (float) (area.getX() + nameWidth);
            const float width = (float) (area.getWidth() - nameWidth);
            const auto x = [x0, width] (float db)
            {
                return x0 + (juce::jlimit (-60.0f, 0.0f, db) + 60.0f) / 60.0f * width;
            };
            const auto bar = [&] (int top, const char* name, float db, juce::Colour colour)
            {
                g.setColour (dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (name, area.getX(), area.getY() + top, nameWidth - 3, 12, juce::Justification::centredLeft);
                const juce::Rectangle<float> track (x0, (float) (area.getY() + top + 1), width, 10.0f);
                g.setColour (bg0);
                g.fillRoundedRectangle (track, 2.0f);
                g.setColour (line.withAlpha (0.7f));
                for (float tick : { -45.0f, -30.0f, -15.0f })
                    g.drawVerticalLine ((int) x (tick), track.getY(), track.getBottom());
                const float length = x (db) - x0;
                if (length > 0.5f)
                {
                    g.setColour (colour);
                    g.fillRoundedRectangle (track.withWidth (length), 2.0f);
                }
            };
            bar (0, "In", inDb, before);
            bar (14, "Out", outDb, after);

            // The threshold, across both bars. Faded while Ratio is 1:1, when
            // it has nothing to act on.
            g.setColour (setPoint.withAlpha (compressing ? 1.0f : 0.4f));
            g.fillRect (juce::Rectangle<float> (x (threshold) - 1.0f, (float) area.getY(), 2.0f, 26.0f));

            // The scale under the bars, then what the amber mark is.
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            const int scaleY = area.getY() + 28;
            g.drawText ("-60", (int) x0, scaleY, 24, 12, juce::Justification::centredLeft);
            g.drawText ("-30", (int) x (-30.0f) - 12, scaleY, 24, 12, juce::Justification::centred);
            g.drawText ("0 dB", (int) (x0 + width) - 30, scaleY, 30, 12, juce::Justification::centredRight);
            auto key = juce::Rectangle<int> (area.getX(), area.getY() + 46, area.getWidth(), 14);
            legendKey (g, key, setPoint, "Threshold");
        }

        struct Knob { std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label; juce::Rectangle<int> labelArea; };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                       juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        static void sectionTitle (juce::Graphics& g, juce::Rectangle<int> area,
                                  const juce::String& title)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (title, area.getX() + 12, area.getY() + 7,
                        area.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        MultibandProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        // The shared look, with button text at a size that lets "Solo" fit its
        // button.
        struct LookAndFeel : pui::ArcKnobLNF
        {
            juce::Font getTextButtonFont (juce::TextButton&, int) override { return juce::FontOptions (13.0f); }
        };
        LookAndFeel lnf;
        std::map<juce::String, Knob> knobs;
        std::array<std::unique_ptr<juce::TextButton>, 3> solo;
        std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>, 3> soloAttach;
        juce::Rectangle<int> crossoverCard, bandCard[3], grMeter[3], grReadout[3], levelArea[3];

        // The crossover card: its heading, a label, a full-size dial and its value.
        static constexpr int crossoverHeight = 20 + 18 + pui::knobgrid::label + 12 + pui::knobgrid::dial + pui::knobgrid::value;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultibandEditor)
    };
}
