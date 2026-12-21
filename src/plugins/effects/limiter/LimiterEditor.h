#pragma once

#include "Limiter.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    // Visual limiter: Gain / Ceiling / Release knobs; the last three seconds of
    // level, before (grey) and after (green), with the ceiling drawn across it
    // and the gain reduction hanging from the top; and a gain-reduction meter.
    class LimiterEditor : public juce::AudioProcessorEditor,
                          private juce::Timer
    {
    public:
        explicit LimiterEditor (LimiterProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            addKnob ("gain", "Gain");
            addKnob ("ceiling", "Ceiling");
            addKnob ("release", "Release");
            addKnob ("clip", "Soft Clip");
            // What each number is (after the attachments, which set their own text).
            pui::showUnit (*knobs.at ("gain").slider, " dB");
            pui::showUnit (*knobs.at ("ceiling").slider, " dB");
            pui::showUnit (*knobs.at ("release").slider, " ms");
            pui::showAsPercent (*knobs.at ("clip").slider);
            knobs.at ("clip").slider->setTooltip ("Pre-limiter ADAA soft clipper: shaves sharp micro-transients before brickwall limiting.");

            auto styleToggle = [this] (juce::TextButton& b, const char* label, const char* tip)
            {
                b.setButtonText (label);
                b.setClickingTogglesState (true);
                b.setColour (juce::TextButton::buttonColourId, pui::panelHi);
                b.setColour (juce::TextButton::buttonOnColourId, pui::accent);
                b.setColour (juce::TextButton::textColourOffId, pui::dim);
                b.setColour (juce::TextButton::textColourOnId, pui::bg0);
                b.setTooltip (tip);
                addAndMakeVisible (b);
            };
            styleToggle (autoRelBtn,  "AUTO", "Program-dependent dual-stage auto-release (reduces pumping on masters).");
            styleToggle (truePeakBtn, "TP",   "4x true-peak inter-sample limiting (recommended for streaming & mastering).");
            autoRelAttach  = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "auto_rel", autoRelBtn);
            truePeakAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "true_peak", truePeakBtn);

            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // and toggle button keeps its minimum ergonomic size.
            setSize (680, 36 + 20 + 20 + 20 + pui::knobgrid::height (2) + pui::knobgrid::control + 14);
            startTimerHz (30);
        }
        ~LimiterEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Limiter", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 DYNAMICS"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, knobCard.toFloat());
            card (g, scopeCard.toFloat());
            card (g, grCard.toFloat());
            head (g, knobCard, "CONTROLS"); head (g, scopeCard, "LEVEL, LAST 3 SECONDS");
            g.setColour (accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawFittedText ("REDUCTION", grCard.getX() + 6, grCard.getY() + 7, grCard.getWidth() - 12, 12,
                              juce::Justification::centred, 1, 0.8f);

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }

            paintScope (g, scopeCard.reduced (12).withTrimmedTop (14));
            paintGr (g, grCard.reduced (8).withTrimmedTop (16));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            knobCard = body.removeFromLeft (204); body.removeFromLeft (12);
            grCard   = body.removeFromRight (84); body.removeFromRight (12);
            scopeCard = body;

            auto kc = knobCard.reduced (10); kc.removeFromTop (20);
            auto toggleRow = kc.removeFromBottom (pui::knobgrid::control);
            kc.removeFromBottom (8);
            const int btnGap = 6;
            const int btnW = (toggleRow.getWidth() - btnGap) / 2;
            autoRelBtn.setBounds (toggleRow.removeFromLeft (btnW));
            toggleRow.removeFromLeft (btnGap);
            truePeakBtn.setBounds (toggleRow);

            const juce::String order[4] = { "gain", "ceiling", "release", "clip" };
            const int cw = kc.getWidth() / 2;
            const int ch = kc.getHeight() / 2;
            for (int i = 0; i < 4; ++i)
            {
                juce::Rectangle<int> cell (kc.getX() + (i % 2) * cw, kc.getY() + (i / 2) * ch, cw, ch);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (14);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

    private:
        // ── Before and after, with the ceiling ───────────────────────────────
        // The last three seconds, newest on the right, on a dB scale. Grey is
        // the level reaching the limiter (after the Gain knob) and green the
        // level coming out, so grey showing above green is what the limiter
        // took off. The ceiling is the line across it, which green never
        // crosses; the red trace hanging from the top is the gain reduction on
        // the same scale.
        static constexpr float scopeTopDb = 12.0f, scopeBottomDb = -36.0f;

        void paintScope (juce::Graphics& g, juce::Rectangle<int> area)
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
            for (int db = 0; db >= -24; db -= 12)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) y ((float) db), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(), (int) y ((float) db) - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }
            // The two ends of the scale, kept inside the display's height.
            g.setColour (faint);
            g.drawText ("+12", scale.getX(), (int) r.getY(), scale.getWidth() - 4, 12, juce::Justification::centredRight);
            g.drawText ("-36", scale.getX(), (int) r.getBottom() - 12, scale.getWidth() - 4, 12, juce::Justification::centredRight);

            const float ceiling = state.getRawParameterValue ("ceiling")->load();
            g.saveState();
            g.reduceClipRegion (area.reduced (1));

            const int N = LimiterProcessor::scopeN;
            const int newest = proc.scopeWrite.load (std::memory_order_relaxed);
            // The sound comes out a few milliseconds after it went in (the
            // lookahead), so each output slice is paired with the input slice
            // that many hops earlier.
            const int lead = juce::jlimit (0, N / 4, proc.scopeInLead.load (std::memory_order_relaxed));
            juce::Path beforeFill, afterFill, afterLine, taken;
            beforeFill.startNewSubPath (r.getX(), r.getBottom());
            afterFill.startNewSubPath (r.getX(), r.getBottom());
            taken.startNewSubPath (r.getX(), r.getY());
            for (int i = lead; i < N; ++i)
            {
                const auto slot = (size_t) ((newest + i) % N);
                const auto inSlot = (size_t) ((newest + i - lead) % N);
                const float x = r.getX() + (float) (i - lead) / (float) (N - 1 - lead) * r.getWidth();
                const float in = y (toDb (proc.scopeIn[inSlot].load (std::memory_order_relaxed)));
                const float out = y (toDb (proc.scopeOut[slot].load (std::memory_order_relaxed)));
                const float gr = proc.scopeGr[slot].load (std::memory_order_relaxed);
                beforeFill.lineTo (x, in);
                afterFill.lineTo (x, out);
                if (i == lead) afterLine.startNewSubPath (x, out); else afterLine.lineTo (x, out);
                // Reduction hangs from the top of the scale, in the scale's own dB.
                taken.lineTo (x, r.getY() + juce::jlimit (0.0f, span, -gr) / span * r.getHeight());
            }
            beforeFill.lineTo (r.getRight(), r.getBottom());   beforeFill.closeSubPath();
            afterFill.lineTo (r.getRight(), r.getBottom());    afterFill.closeSubPath();
            taken.lineTo (r.getRight(), r.getY());             taken.closeSubPath();

            g.setColour (before.withAlpha (0.42f));   g.fillPath (beforeFill);
            g.setColour (after.withAlpha (0.40f));    g.fillPath (afterFill);
            g.setColour (after);                      g.strokePath (afterLine, juce::PathStrokeType (1.4f));
            g.setColour (takenOff.withAlpha (0.28f)); g.fillPath (taken);
            g.setColour (takenOff);                   g.strokePath (taken, juce::PathStrokeType (1.2f));

            // The ceiling.
            const float cy = y (ceiling);
            g.setColour (setPoint);
            const float dashes[] { 6.0f, 4.0f };
            g.drawDashedLine ({ r.getX() + 1.0f, cy, r.getRight() - 1.0f, cy }, dashes, 2, 1.4f);
            g.restoreState();
            // Its name sits on a dark tab so it reads over the levels.
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            const juce::Rectangle<int> tab ((int) r.getRight() - 118, (int) cy + 4, 112, 15);
            g.setColour (bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (setPoint);
            g.drawText ("Ceiling " + juce::String (ceiling, 1) + " dB", tab, juce::Justification::centred);

            // What the colours mean. "Before" is measured after the Gain knob.
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", legend.removeFromLeft (26).withTrimmedRight (4), juce::Justification::centredRight);
            const bool gainAdded = state.getRawParameterValue ("gain")->load() > 0.05f;
            legendKey (g, legend, before.withAlpha (0.7f), gainAdded ? "Before (with Gain)" : "Before");
            legendKey (g, legend, after, "After");
            legendKey (g, legend, takenOff, "Taken off");
        }

        // ── Gain-reduction meter ─────────────────────────────────────────────
        // Hangs from the top like the reduction trace, on a 0 to 18 dB scale.
        void paintGr (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto readout = area.removeFromBottom (14);
            area.removeFromBottom (2);
            auto scale = area.removeFromLeft (24);
            auto r = area.toFloat();
            displayPanel (g, r, 3.0f);

            constexpr float fullScale = 18.0f;
            const float gr = juce::jlimit (0.0f, fullScale, -proc.uiGrDb.load (std::memory_order_relaxed));

            g.setFont (juce::FontOptions (10.0f));
            g.setColour (faint);
            for (int db = 0; db <= 18; db += 6)
            {
                const int ty = juce::jlimit (scale.getY(), scale.getBottom() - 12,
                                             (int) (r.getY() + (float) db / fullScale * r.getHeight()) - 6);
                g.drawText (db == 0 ? juce::String ("0") : "-" + juce::String (db), scale.getX(), ty,
                            scale.getWidth() - 4, 12, juce::Justification::centredRight);
            }

            if (gr >= 0.05f)
            {
                auto inner = r.reduced (2.0f);
                g.setColour (takenOff);
                g.fillRoundedRectangle (inner.withHeight (juce::jmax (2.0f, gr / fullScale * inner.getHeight())), 2.0f);
            }

            // At rest it reads "0.0 dB", never "-0.0".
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
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 76, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        LimiterProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::TextButton autoRelBtn, truePeakBtn;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoRelAttach, truePeakAttach;
        juce::Rectangle<int> knobCard, scopeCard, grCard;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LimiterEditor)
    };
}
