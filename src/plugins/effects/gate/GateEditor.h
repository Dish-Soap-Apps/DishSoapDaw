#pragma once

#include "Gate.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    // Visual gate. Left: the controls (Threshold / Range / Ratio / Attack / Hold /
    // Release / Hysteresis / Key high-pass / Lookahead). Centre: the last two seconds of level,
    // before (grey) and after (green), with the Open and Close thresholds drawn
    // across it and the gain reduction hanging from the top. Right: a lamp that
    // is lit while the gate is open, and a reduction meter.
    class GateEditor : public juce::AudioProcessorEditor,
                       private juce::Timer
    {
    public:
        explicit GateEditor (GateProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            const char* ids[9]    = { "threshold", "range", "ratio", "attack", "hold", "release", "hyst", "scfreq", "lookahead" };
            const char* labels[9] = { "Threshold", "Range", "Ratio", "Attack", "Hold", "Release",
                                      "Hysteresis", "Key high-pass", "Lookahead" };
            for (int i = 0; i < 9; ++i) addKnob (ids[i], labels[i]);
            // What each number is (after the attachments, which set their own text).
            for (auto* id : { "threshold", "range", "hyst" })
                pui::showUnit (*knobs.at (id).slider, " dB");
            for (auto* id : { "attack", "hold", "release", "lookahead" })
                pui::showUnit (*knobs.at (id).slider, " ms");
            pui::showUnit (*knobs.at ("ratio").slider, ":1");
            pui::showAsFrequency (*knobs.at ("scfreq").slider);
            knobs.at ("hyst").slider->setTooltip ("How far under the Threshold the sound must fall before the gate shuts again, "
                                                  "so it does not flutter open and shut");
            knobs.at ("scfreq").slider->setTooltip ("The gate ignores sound below this when deciding whether to open. 20 Hz is off.");
            knobs.at ("lookahead").slider->setTooltip ("Opens the gate this much before the sound arrives, so the start of a note is not cut");
            setSize (780, 340);
            startTimerHz (30);
        }
        ~GateEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Gate", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 DYNAMICS"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, activityCard.toFloat());
            card (g, lampCard.toFloat());
            card (g, grCard.toFloat());
            head (g, controlsCard, "CONTROLS");
            head (g, activityCard, "LEVEL, LAST 2 SECONDS");
            g.setColour (accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawFittedText ("REDUCTION", grCard.getX() + 6, grCard.getY() + 7, grCard.getWidth() - 12, 12,
                              juce::Justification::centred, 1, 0.8f);

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }

            paintLamp     (g, lampCard);
            paintActivity (g, activityCard.reduced (12).withTrimmedTop (14));
            paintMeter    (g, grCard.reduced (8).withTrimmedTop (16));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (300); body.removeFromLeft (12);
            auto rightCol = body.removeFromRight (84); body.removeFromRight (12);
            lampCard = rightCol.removeFromTop (58); rightCol.removeFromTop (8);
            grCard = rightCol;
            activityCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            const juce::String order[9] = { "threshold", "range", "ratio", "attack", "hold", "release", "hyst", "scfreq", "lookahead" };
            // Rows on the knob grid (pui::knobgrid): the name, the dial right
            // under it, its value, then the gap before the next row's name.
            const int cw = cc.getWidth() / 3, chh = pui::knobgrid::cellHeight;
            for (int i = 0; i < 9; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % 3) * cw, cc.getY() + (i / 3) * chh, cw, chh);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

        // A lamp that is lit while the gate is open and dark while it is shut.
        void paintLamp (juce::Graphics& g, juce::Rectangle<int> c)
        {
            using namespace pui;
            const bool isOpen = proc.uiOpen.load (std::memory_order_relaxed) > 0.5f;
            auto r = c.reduced (10).toFloat().withTrimmedTop (4.0f);
            const float d = juce::jmin (r.getWidth(), r.getHeight()) - 12.0f;
            juce::Rectangle<float> dot (0, 0, d, d); dot.setCentre (r.getCentreX(), r.getCentreY() - 4.0f);
            if (isOpen)
            {
                g.setColour (after.withAlpha (0.25f)); g.fillEllipse (dot.expanded (4.0f));
                g.setColour (after); g.fillEllipse (dot);
                g.setColour (bg0.withAlpha (0.35f));
                g.fillEllipse (dot.reduced (dot.getWidth() * 0.32f).translated (0, -dot.getHeight() * 0.12f));
            }
            else
            {
                g.setColour (bg0); g.fillEllipse (dot);
                g.setColour (line); g.drawEllipse (dot, 1.5f);
            }
            g.setColour (isOpen ? after : dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (isOpen ? "OPEN" : "SHUT", c.getX(), c.getBottom() - 17, c.getWidth(), 13, juce::Justification::centred);
        }

        // ── Before and after, with the two thresholds ────────────────────────
        // The last two seconds, newest on the right, on a dB scale. Grey is the
        // level going in and green the level coming out, so grey showing above
        // green is what the gate took off. The gate opens when the level it
        // listens to rises over the Open line and shuts once it has fallen
        // under the Close line; the red trace hanging from the top is the gain
        // reduction on the same scale. The level it listens to is drawn as a
        // line of its own only when it is not simply the sound going in (the
        // detector filter is on, or a side-chain input is connected).
        static constexpr float scopeTopDb = 6.0f, scopeBottomDb = -90.0f;

        void paintActivity (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto scale = area.removeFromLeft (26);
            auto r = area.toFloat();
            displayPanel (g, r);

            static constexpr float span = scopeTopDb - scopeBottomDb;
            const auto y = [&r] (float db)
            {
                return r.getY() + (scopeTopDb - juce::jlimit (scopeBottomDb, scopeTopDb, db)) / span * r.getHeight();
            };
            const auto toDb = [] (float gain) { return juce::Decibels::gainToDecibels (gain, -100.0f); };

            // The dB scale.
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= -80; db -= 20)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) y ((float) db), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(), (int) y ((float) db) - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }

            const float openThr  = raw ("threshold");
            const float closeThr = openThr - raw ("hyst");
            const bool keyShown = raw ("scfreq") > 21.0f
                               || proc.uiExternalKey.load (std::memory_order_relaxed) > 0.5f;

            g.saveState();
            g.reduceClipRegion (area.reduced (1));

            const int N = GateProcessor::scopeN;
            const int newest = proc.scopeWrite.load (std::memory_order_relaxed);
            juce::Path beforeFill, afterFill, afterLine, takenLine, keyLine;
            beforeFill.startNewSubPath (r.getX(), r.getBottom());
            afterFill.startNewSubPath (r.getX(), r.getBottom());
            for (int i = 0; i < N; ++i)
            {
                const auto slot = (size_t) ((newest + i) % N);
                const float x = r.getX() + (float) i / (float) (N - 1) * r.getWidth();
                const float in  = y (toDb (proc.inHist[slot].load (std::memory_order_relaxed)));
                const float out = y (toDb (proc.outHist[slot].load (std::memory_order_relaxed)));
                const float key = y (proc.levelHist[slot].load (std::memory_order_relaxed));
                // Reduction hangs from the top of the scale, in the scale's own dB.
                const float gr = r.getY() + juce::jlimit (0.0f, span, proc.grHist[slot].load (std::memory_order_relaxed))
                                                / span * r.getHeight();
                beforeFill.lineTo (x, in);
                afterFill.lineTo (x, out);
                if (i == 0) { afterLine.startNewSubPath (x, out); takenLine.startNewSubPath (x, gr); keyLine.startNewSubPath (x, key); }
                else        { afterLine.lineTo (x, out);          takenLine.lineTo (x, gr);          keyLine.lineTo (x, key); }
            }
            beforeFill.lineTo (r.getRight(), r.getBottom());  beforeFill.closeSubPath();
            afterFill.lineTo (r.getRight(), r.getBottom());   afterFill.closeSubPath();

            g.setColour (before.withAlpha (0.42f));   g.fillPath (beforeFill);
            g.setColour (after.withAlpha (0.40f));    g.fillPath (afterFill);
            g.setColour (after);                      g.strokePath (afterLine, juce::PathStrokeType (1.4f));
            // A shut gate takes everything off, so the reduction is drawn as a
            // line at its depth with nothing filled in above it: a gate at rest
            // would otherwise colour the whole display red.
            g.setColour (takenOff);                   g.strokePath (takenLine, juce::PathStrokeType (1.2f));
            if (keyShown)
            {
                g.setColour (accent2);
                g.strokePath (keyLine, juce::PathStrokeType (1.2f));
            }

            // The two thresholds.
            const float openY = y (openThr), closeY = y (closeThr);
            g.setColour (setPoint);
            const float longDashes[] { 6.0f, 4.0f };
            const float shortDashes[] { 2.0f, 4.0f };
            g.drawDashedLine ({ r.getX() + 1.0f, openY, r.getRight() - 1.0f, openY }, longDashes, 2, 1.4f);
            g.drawDashedLine ({ r.getX() + 1.0f, closeY, r.getRight() - 1.0f, closeY }, shortDashes, 2, 1.4f);
            g.restoreState();

            // Their names sit on dark tabs so they read over the levels: Open
            // above its line at the right, Close below its line beside it, so
            // the two never land on each other however small the gap.
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            const int tabW = 108, tabH = 15;
            const auto tab = [&] (const juce::String& label, int x, int tabY)
            {
                const juce::Rectangle<int> t (x, tabY, tabW, tabH);
                g.setColour (bg0.withAlpha (0.85f));
                g.fillRoundedRectangle (t.toFloat(), 3.0f);
                g.setColour (setPoint);
                g.drawText (label, t, juce::Justification::centred);
            };
            const int openX = (int) r.getRight() - 6 - tabW;
            const int closeX = openX - 4 - tabW;
            tab ("Open " + juce::String (openThr, 1) + " dB", openX,
                 openY - 19.0f > r.getY() + 2.0f ? (int) openY - 19 : (int) openY + 4);
            tab ("Close " + juce::String (closeThr, 1) + " dB", closeX,
                 closeY + 21.0f < r.getBottom() - 2.0f ? (int) closeY + 4 : (int) closeY - 19);

            // What the colours mean.
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", legend.removeFromLeft (26).withTrimmedRight (4), juce::Justification::centredRight);
            legendKey (g, legend, before.withAlpha (0.7f), "Before");
            legendKey (g, legend, after, "After");
            legendKey (g, legend, takenOff, "Taken off");
            if (keyShown)
                legendKey (g, legend, accent2, "Key");
        }

        // ── Gain-reduction meter ─────────────────────────────────────────────
        // Hangs from the top like the reduction trace; its scale runs from 0
        // to the Range setting (at least 12 dB).
        void paintMeter (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto readout = area.removeFromBottom (14);
            area.removeFromBottom (2);
            auto scale = area.removeFromLeft (26);
            auto r = area.toFloat();
            displayPanel (g, r, 3.0f);

            const float maxGr = juce::jmax (12.0f, -raw ("range"));
            const float gr = juce::jlimit (0.0f, maxGr, proc.uiGrDb.load (std::memory_order_relaxed));
            const float frac = gr / maxGr;

            g.setFont (juce::FontOptions (10.0f));
            g.setColour (faint);
            for (int i = 0; i <= 2; ++i)
            {
                const float f = (float) i * 0.5f;
                const int ty = juce::jlimit (scale.getY(), scale.getBottom() - 12,
                                             (int) (r.getY() + f * r.getHeight()) - 6);
                g.drawText (juce::String (juce::roundToInt (-f * maxGr)), scale.getX(), ty, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }

            if (frac > 0.002f)
            {
                auto inner = r.reduced (2.0f);
                auto fill = inner.withHeight (juce::jmax (2.0f, frac * inner.getHeight()));
                // Faint, with a solid edge at the depth: a shut gate fills the
                // whole meter, and that is its resting state, not an alarm.
                g.setColour (takenOff.withAlpha (0.12f));
                g.fillRoundedRectangle (fill, 2.0f);
                g.setColour (takenOff);
                g.fillRect (fill.withTop (fill.getBottom() - 2.0f));
            }

            g.setColour (dim);
            g.setFont (juce::FontOptions (10.5f));
            g.drawText (gr < 0.05f ? juce::String ("0.0 dB") : "-" + juce::String (gr, 1) + " dB",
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
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            k.slider->setTitle (label);
            knobs[id] = std::move (k);
        }

        GateProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::Rectangle<int> controlsCard, activityCard, lampCard, grCard;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GateEditor)
    };
}
