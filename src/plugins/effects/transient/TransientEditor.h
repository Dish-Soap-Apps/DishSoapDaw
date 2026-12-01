#pragma once

#include "Transient.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    // Visual transient shaper. Left: Attack / Sustain / Sensitivity / Output /
    // Mix. Centre: the last second and a half of level on a dB scale, before
    // (grey) and after (green), with the gain the shaper applied in a labelled
    // lane beneath (cyan = added, red = taken off). Right: the gain right now,
    // on the same +18 to -18 dB scale.
    class TransientEditor : public juce::AudioProcessorEditor,
                            private juce::Timer
    {
    public:
        explicit TransientEditor (TransientProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            const char* ids[5]    = { "attack", "sustain", "sens", "output", "mix" };
            const char* labels[5] = { "Attack", "Sustain", "Sensitivity", "Output", "Mix" };
            for (int i = 0; i < 5; ++i) addKnob (ids[i], labels[i]);

            // Read-outs with their units (after the attachments are made).
            // Attack and Sustain are gains, not times.
            pui::showUnit (dial ("attack"), " dB");
            pui::showUnit (dial ("sustain"), " dB");
            pui::showAsPercent (dial ("sens"));
            pui::showUnit (dial ("output"), " dB");
            pui::showAsPercent (dial ("mix"));

            dial ("attack").setTooltip ("Turns the start of each hit up (above 0 dB) or down (below 0 dB).");
            dial ("sustain").setTooltip ("Turns the body and tail after each hit up (above 0 dB) or down (below 0 dB).");
            dial ("sens").setTooltip ("How readily a hit counts as a transient. Used when Attack or Sustain is not 0 dB.");
            dial ("mix").setTooltip ("Blend of shaped and unshaped sound. Used when Attack or Sustain is not 0 dB.");
            updateActive();
            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (670, 36 + 20 + 20 + 18 + pui::knobgrid::height (3));
            startTimerHz (30);
        }
        ~TransientEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Transient", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 SHAPER"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, graphCard.toFloat());
            card (g, meterCard.toFloat());
            head (g, controlsCard, "ATTACK, SUSTAIN, OUTPUT");
            head (g, graphCard, "LEVEL, LAST 1.5 SECONDS");
            head (g, meterCard, "GAIN");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }

            paintGraph (g, graphCard.reduced (12).withTrimmedTop (14));
            paintMeter (g, meterCard.reduced (8).withTrimmedTop (16));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (228); body.removeFromLeft (12);
            meterCard = body.removeFromRight (76); body.removeFromRight (12);
            graphCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            const juce::String order[5] = { "attack", "sustain", "sens", "output", "mix" };
            const int cw = cc.getWidth() / 2, chh = cc.getHeight() / 3;
            for (int i = 0; i < 5; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % 2) * cw, cc.getY() + (i / 2) * chh, cw, chh);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

    private:
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // With Attack and Sustain both at 0 dB nothing is shaped, so there is
        // nothing for Sensitivity to detect or Mix to blend.
        void updateActive()
        {
            const bool shaping = std::abs (state.getRawParameterValue ("attack")->load()) > 0.049f
                              || std::abs (state.getRawParameterValue ("sustain")->load()) > 0.049f;
            pui::setActive (dial ("sens"), shaping);
            pui::setActive (dial ("mix"), shaping);
        }

        // ── Before and after, with the gain that made the difference ─────────
        // The last second and a half, newest on the right. Top: the level going
        // in (grey) and coming out (green) on a dB scale. Bottom, on the same
        // time axis: the gain the shaper applied, in dB either side of 0:
        // cyan above the line where it added, red below where it took off.
        static constexpr float scopeTopDb = 6.0f, scopeBottomDb = -54.0f;
        static constexpr float gainLimitDb = 18.0f;      // Attack and Sustain reach 18 dB either way

        void paintGraph (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            const juce::Colour added = accent2;

            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto scale = area.removeFromLeft (26);
            auto gainArea = area.removeFromBottom (juce::roundToInt ((float) area.getHeight() * 0.34f));
            area.removeFromBottom (6);
            auto r = area.toFloat(), gr = gainArea.toFloat();
            displayPanel (g, r);
            displayPanel (g, gr);

            static constexpr float span = scopeTopDb - scopeBottomDb;
            const auto y = [&r] (float db)
            {
                return r.getY() + (scopeTopDb - juce::jlimit (scopeBottomDb, scopeTopDb, db)) / span * r.getHeight();
            };
            const auto toDb = [] (float gain) { return juce::Decibels::gainToDecibels (gain, -100.0f); };
            const float gainMid = gr.getCentreY(), gainHalf = gr.getHeight() * 0.5f - 8.0f;
            const auto gainY = [gainMid, gainHalf] (float db)
            {
                return gainMid - juce::jlimit (-gainLimitDb, gainLimitDb, db) / gainLimitDb * gainHalf;
            };

            // The two dB scales.
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= -48; db -= 12)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) y ((float) db), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(), (int) y ((float) db) - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }
            for (int db = -18; db <= 18; db += 18)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) gainY ((float) db), gr.getX() + 1.0f, gr.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (db > 0 ? "+" + juce::String (db) : juce::String (db), scale.getX(), (int) gainY ((float) db) - 6,
                            scale.getWidth() - 4, 12, juce::Justification::centredRight);
            }

            const int N = TransientProcessor::scopeN;
            const int newest = proc.scopeWrite.load (std::memory_order_relaxed);
            juce::Path beforeFill, afterFill, afterLine, addedFill, takenFill;
            beforeFill.startNewSubPath (r.getX(), r.getBottom());
            afterFill.startNewSubPath (r.getX(), r.getBottom());
            addedFill.startNewSubPath (gr.getX(), gainMid);
            takenFill.startNewSubPath (gr.getX(), gainMid);
            for (int i = 0; i < N; ++i)
            {
                const auto slot = (size_t) ((newest + i) % N);
                const float x = r.getX() + (float) i / (float) (N - 1) * r.getWidth();
                const float in = y (toDb (proc.envInHist[slot].load (std::memory_order_relaxed)));
                const float out = y (toDb (proc.envOutHist[slot].load (std::memory_order_relaxed)));
                const float gainDb = proc.gainHist[slot].load (std::memory_order_relaxed);
                beforeFill.lineTo (x, in);
                afterFill.lineTo (x, out);
                if (i == 0) afterLine.startNewSubPath (x, out); else afterLine.lineTo (x, out);
                addedFill.lineTo (x, gainY (juce::jmax (0.0f, gainDb)));
                takenFill.lineTo (x, gainY (juce::jmin (0.0f, gainDb)));
            }
            beforeFill.lineTo (r.getRight(), r.getBottom());   beforeFill.closeSubPath();
            afterFill.lineTo (r.getRight(), r.getBottom());    afterFill.closeSubPath();
            addedFill.lineTo (gr.getRight(), gainMid);         addedFill.closeSubPath();
            takenFill.lineTo (gr.getRight(), gainMid);         takenFill.closeSubPath();

            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            g.setColour (before.withAlpha (0.42f));   g.fillPath (beforeFill);
            g.setColour (after.withAlpha (0.40f));    g.fillPath (afterFill);
            g.setColour (after);                      g.strokePath (afterLine, juce::PathStrokeType (1.4f));
            g.restoreState();

            g.saveState();
            g.reduceClipRegion (gainArea.reduced (1));
            g.setColour (added.withAlpha (0.85f));    g.fillPath (addedFill);
            g.setColour (takenOff.withAlpha (0.85f)); g.fillPath (takenFill);
            g.restoreState();

            // What the lower lane is, on a dark tab so it reads over the trace.
            g.setFont (juce::FontOptions (10.0f));
            const juce::Rectangle<int> tab ((int) gr.getX() + 5, (int) gr.getY() + 4, 104, 14);
            g.setColour (bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (dim);
            g.drawText ("Gain applied, dB", tab, juce::Justification::centred);

            // What the colours mean.
            g.setColour (faint);
            g.drawText ("dB", legend.removeFromLeft (26).withTrimmedRight (4), juce::Justification::centredRight);
            legendKey (g, legend, before.withAlpha (0.7f), "Before");
            legendKey (g, legend, after, "After");
            legendKey (g, legend, added, "Added");
            legendKey (g, legend, takenOff, "Taken off");
        }

        // ── Gain meter ───────────────────────────────────────────────────────
        // The gain being applied right now: up from the middle (cyan) when the
        // shaper adds, down (red) when it takes off, on the lane's own scale.
        void paintMeter (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto readout = area.removeFromBottom (14).expanded (6, 0);
            area.removeFromBottom (2);
            auto scale = area.removeFromLeft (26);
            auto r = area.toFloat();
            displayPanel (g, r, 3.0f);

            const float gdb = juce::jlimit (-gainLimitDb, gainLimitDb, proc.uiGainDb.load (std::memory_order_relaxed));
            const float mid = r.getCentreY(), half = r.getHeight() * 0.5f - 8.0f;

            g.setFont (juce::FontOptions (10.0f));
            for (int db = -18; db <= 18; db += 18)
            {
                const float ty = mid - (float) db / gainLimitDb * half;
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) ty, r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (db > 0 ? "+" + juce::String (db) : juce::String (db), scale.getX(), (int) ty - 6,
                            scale.getWidth() - 4, 12, juce::Justification::centredRight);
            }

            const bool atRest = std::abs (gdb) < 0.05f;
            if (! atRest)
            {
                const float ty = mid - gdb / gainLimitDb * half;
                auto bar = gdb > 0.0f ? juce::Rectangle<float> (r.getX(), ty, r.getWidth(), mid - ty)
                                      : juce::Rectangle<float> (r.getX(), mid, r.getWidth(), ty - mid);
                g.setColour (gdb > 0.0f ? accent2 : takenOff);
                g.fillRoundedRectangle (bar.reduced (3.0f, 0.0f), 2.0f);
            }

            g.setColour (dim);
            g.setFont (juce::FontOptions (10.5f));
            g.drawText (atRest ? juce::String ("0.0 dB") : (gdb > 0.0f ? "+" : "") + juce::String (gdb, 1) + " dB",
                        readout, juce::Justification::centred);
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

        TransientProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::Rectangle<int> controlsCard, graphCard, meterCard;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransientEditor)
    };
}
