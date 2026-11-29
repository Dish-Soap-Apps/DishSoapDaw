#pragma once

#include "BitCrush.h"
#include "core/PluginUI.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual bit-crusher. Left: Bits / Rate / Filter / Resonance / Noise / Mix / Level.
    // Right: the scope, the sound going in (grey) against the sound coming out
    // (green) after every control, with the steps the Bits setting allows drawn
    // across it. You can watch the signal turn into stairs, and watch the
    // filter, the noise, the mix and the level change them.
    class BitCrushEditor : public juce::AudioProcessorEditor,
                           private juce::Timer
    {
    public:
        explicit BitCrushEditor (BitCrushProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            addKnob ("bits", "Bits");   addKnob ("rate", "Rate");
            addKnob ("filter", "Filter"); addKnob ("reso", "Resonance");
            addKnob ("noise", "Noise"); addKnob ("mix", "Mix");
            addKnob ("level", "Level");
            // What each number is (after the attachments, which set their own text).
            pui::showUnit (*knobs.at ("bits").slider, " bit");
            pui::showAsFrequency (*knobs.at ("rate").slider);
            pui::showAsFrequency (*knobs.at ("filter").slider);
            {
                // Resonance is the low-pass filter's Q, which has no unit: name it.
                auto& reso = *knobs.at ("reso").slider;
                reso.textFromValueFunction = [] (double value) { return "Q " + juce::String (value, 2); };
                reso.valueFromTextFunction = [] (const juce::String& text)
                { return text.retainCharacters ("0123456789.").getDoubleValue(); };
                reso.updateText();
            }
            pui::showAsPercent (*knobs.at ("noise").slider);
            pui::showAsPercent (*knobs.at ("mix").slider);
            pui::showUnit (*knobs.at ("level").slider, " dB");
            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (24 + controlsWidth + 12 + 354, 36 + 20 + 20 + 18 + pui::knobgrid::height (gridRows));
            startTimerHz (30);
        }
        ~BitCrushEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("BitCrush", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 LO-FI"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, scopeCard.toFloat());
            head (g, controlsCard, "CONTROLS");
            head (g, scopeCard, "BEFORE AND AFTER");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }

            paintScope (g, scopeCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (controlsWidth); body.removeFromLeft (12);
            scopeCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            const juce::String order[7] = { "bits", "rate", "filter", "reso", "noise", "mix", "level" };
            const int cw = cc.getWidth() / gridColumns, chh = cc.getHeight() / gridRows;
            for (int i = 0; i < 7; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % gridColumns) * cw, cc.getY() + (i / gridColumns) * chh, cw, chh);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (13);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

        // The newest few milliseconds of sound, going in (grey) and coming out
        // (green). The output is the plug-in's real output, after the crusher,
        // the noise, the filter, the mix and the level. The faint violet lines
        // are the steps the Bits setting allows, at the Level in use: with the
        // filter open and Mix at 100% the green trace sits on them.
        void paintScope (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto scale = area.removeFromLeft (24);
            legend.removeFromLeft (24);
            auto r = area.toFloat();
            displayPanel (g, r);

            const float lim = 1.08f;
            const float cy = r.getCentreY(), halfH = r.getHeight() * 0.5f;
            auto Y = [&] (float a) { return cy - juce::jlimit (-lim, lim, a) / lim * halfH; };

            // The steps the signal snaps to, where they are far enough apart
            // to tell from one another. The crusher rounds to 2^bits steps per
            // unit (shared/dsp/BitCrusher.h), then Level scales the result.
            const float levels = std::pow (2.0f, juce::jlimit (1.0f, 16.0f, raw ("bits")));
            const float levelGain = juce::Decibels::decibelsToGain (raw ("level"));
            const float stepHeight = levelGain / levels / lim * halfH;
            const bool showSteps = stepHeight >= 4.0f;
            if (showSteps)
            {
                g.setColour (accent.withAlpha (0.30f));
                const int last = (int) std::floor (lim * levels / levelGain);
                for (int k = -last; k <= last; ++k)
                    g.drawHorizontalLine ((int) Y ((float) k / levels * levelGain), r.getX() + 1.0f, r.getRight() - 1.0f);
            }

            // The amplitude scale: full scale up, silence, full scale down.
            g.setFont (juce::FontOptions (10.0f));
            for (int a = -1; a <= 1; ++a)
            {
                const float y = Y ((float) a);
                g.setColour (line.withAlpha (a == 0 ? 0.75f : 0.5f));
                g.drawHorizontalLine ((int) y, r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (a > 0 ? "+1" : a < 0 ? "-1" : "0", scale.getX(), (int) y - 6,
                            scale.getWidth() - 4, 12, juce::Justification::centredRight);
            }

            const int N = BitCrushProcessor::scopeN;
            const int wpos = proc.scopeWrite.load (std::memory_order_relaxed);
            juce::Path inP, outP;
            for (int i = 0; i < N; ++i)
            {
                const auto slot = (size_t) ((wpos + i) % N);
                const float x = r.getX() + (float) i / (float) (N - 1) * r.getWidth();
                const float in = Y (proc.scopeIn[slot].load (std::memory_order_relaxed));
                const float out = Y (proc.scopeOut[slot].load (std::memory_order_relaxed));
                if (i == 0) { inP.startNewSubPath (x, in); outP.startNewSubPath (x, out); }
                else        { inP.lineTo (x, in);          outP.lineTo (x, out); }
            }
            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            g.setColour (before.withAlpha (0.8f)); g.strokePath (inP, juce::PathStrokeType (1.0f));
            g.setColour (after);                   g.strokePath (outP, juce::PathStrokeType (1.6f));
            g.restoreState();

            // How much time the picture spans, then what the colours mean.
            const double sampleRate = proc.getSampleRate();
            if (sampleRate > 0.0)
            {
                g.setColour (faint);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (juce::String ((double) N / sampleRate * 1000.0, 1) + " ms wide",
                            legend.removeFromRight (74), juce::Justification::centredRight);
            }
            legendKey (g, legend, before, "Before");
            legendKey (g, legend, after, "After");
            if (showSteps)
                legendKey (g, legend, accent.withAlpha (0.6f), "Bit steps");
        }

        void head (juce::Graphics& g, juce::Rectangle<int> c, const juce::String& t)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (t, c.getX() + 12, c.getY() + 7, c.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        struct Knob { std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label; juce::Rectangle<int> labelArea; };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        BitCrushProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::Rectangle<int> controlsCard, scopeCard;

        // The knob grid, and the width of the card that holds it.
        static constexpr int gridColumns = 4, gridRows = 2;
        static constexpr int controlsWidth = 20 + pui::knobgrid::width (gridColumns);

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BitCrushEditor)
    };
}
