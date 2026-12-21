#pragma once

#include "Compressor.h"
#include "core/PluginUI.h"
#include "dsp/Dynamics.h"
#include <map>

namespace dishsoap
{
    // The visual face of the compressor: knobs on the left; in the middle the
    // last three seconds of level, before (grey) and after (green), with the
    // threshold drawn across it and the gain reduction hanging from the top;
    // on the right the transfer curve and a gain-reduction meter.
    class CompressorEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
    {
    public:
        explicit CompressorEditor (CompressorProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            addKnob ("threshold", "Threshold", " dB", "Sound louder than this is turned down");
            addKnob ("ratio",     "Ratio",     ":1",  "How hard it is turned down: 4:1 lets 4 dB over the threshold out as 1 dB");
            addKnob ("knee",      "Knee",      " dB", "How gradually the turning down starts around the threshold");
            addKnob ("attack",    "Attack",    " ms", "How quickly it turns down once the sound is over the threshold");
            addKnob ("release",   "Release",   " ms", "How quickly it lets go once the sound drops back");
            addKnob ("makeup",    "Makeup",    " dB", "Turns the result back up");
            addKnob ("scfreq",    "Ignore below", " Hz",
                     "The compressor ignores sound below this when deciding how much to turn down, "
                     "so bass does not pump everything else. 20 Hz is off.");
            addKnob ("mix",       "Mix",       "%",
                     "Parallel compression blend (100% = fully compressed, lower values blend in phase-locked dry signal).");
            pui::showAsPercent (*knobs.at ("mix").slider);

            modeBox.addItemList ({ "Clean VCA", "Opto", "FET", "Bus Glue" }, 1);
            modeBox.setTooltip ("Compressor topology & saturation character.");
            addAndMakeVisible (modeBox);
            modeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", modeBox);

            auto styleToggle = [this] (juce::TextButton& b, const char* text, const char* tip)
            {
                b.setButtonText (text);
                b.setClickingTogglesState (true);
                b.setColour (juce::TextButton::buttonColourId, pui::panelHi);
                b.setColour (juce::TextButton::buttonOnColourId, pui::accent);
                b.setColour (juce::TextButton::textColourOffId, pui::dim);
                b.setColour (juce::TextButton::textColourOnId, pui::bg0);
                b.setTooltip (tip);
                addAndMakeVisible (b);
            };
            styleToggle (rmsBtn, "RMS", "Switch detector between Peak (snappy) and RMS (smooth loudness)");
            rmsAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "detector", rmsBtn);
            styleToggle (autoRelBtn, "AUTO", "Program-dependent dual-stage auto-release (reduces pumping)");
            autoRelAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "auto_rel", autoRelBtn);
            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // and control keeps its minimum ergonomic size.
            setSize (24 + controlsWidth + 12 + 460 + 12 + sideWidth,
                     38 + 20 + 20 + 20 + pui::knobgrid::height (gridRows) + pui::knobgrid::control + 10);
            startTimerHz (30);
        }

        ~CompressorEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void timerCallback() override { repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            auto b = getLocalBounds().toFloat();
            background (g, b);

            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (17.0f).withStyle ("Bold"));
            g.drawText ("Compressor", 38, 0, 300, 38, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.5f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 DYNAMICS"),
                        0, 0, getWidth() - 16, 38, juce::Justification::centredRight);

            card (g, knobCard.toFloat());
            card (g, curveCard.toFloat());
            card (g, scopeCard.toFloat());
            card (g, grCard.toFloat());
            sectionHeader (g, knobCard, "CONTROLS");
            sectionHeader (g, curveCard, "RESPONSE");
            sectionHeader (g, scopeCard, "LEVEL, LAST 3 SECONDS");
            sectionHeader (g, grCard, "REDUCTION");

            for (auto& [id, k] : knobs)
            {
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }

            paintCurve (g, curveCard.reduced (12).withTrimmedTop (14).withTrimmedBottom (4));
            paintScope (g, scopeCard.reduced (12).withTrimmedTop (14));
            paintGr    (g, grCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (38);
            body.reduce (12, 10);

            knobCard = body.removeFromLeft (controlsWidth); body.removeFromLeft (12);
            auto side = body.removeFromRight (sideWidth); body.removeFromRight (12);
            scopeCard = body;
            curveCard = side.removeFromTop (sideWidth + 22);
            side.removeFromTop (10);
            grCard = side;

            // Knobs: three columns by three rows (cells 0..7 = knobs), plus a full-size
            // bottom control bar for Mode / RMS / Auto Release (height = knobgrid::control).
            auto kc = knobCard.reduced (10); kc.removeFromTop (20);
            auto bar = kc.removeFromBottom (pui::knobgrid::control);
            kc.removeFromBottom (8);
            const int gap = 6;
            const int modeW = (bar.getWidth() - 2 * gap) * 44 / 100;
            const int btnW  = (bar.getWidth() - modeW - 2 * gap) / 2;
            modeBox.setBounds (bar.removeFromLeft (modeW));
            bar.removeFromLeft (gap);
            rmsBtn.setBounds (bar.removeFromLeft (btnW));
            bar.removeFromLeft (gap);
            autoRelBtn.setBounds (bar);

            const juce::String order[8] = { "threshold", "ratio", "knee", "attack",
                                            "release", "makeup", "scfreq", "mix" };
            const int cw = kc.getWidth() / gridColumns, ch = kc.getHeight() / gridRows;
            for (int i = 0; i < 8; ++i)
            {
                juce::Rectangle<int> cell (kc.getX() + (i % gridColumns) * cw, kc.getY() + (i / gridColumns) * ch, cw, ch);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (14);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

    private:
        // ── Transfer curve ────────────────────────────────────────────────────
        void paintCurve (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            // Square plot, centred.
            const int side = juce::jmin (area.getWidth(), area.getHeight());
            auto r = juce::Rectangle<float> (0, 0, (float) side, (float) side)
                         .withCentre (area.toFloat().getCentre());

            constexpr float lo = -60.0f;
            auto X = [&] (float inDb)  { return r.getX() + (inDb - lo) / -lo * r.getWidth(); };
            auto Y = [&] (float outDb) { return r.getBottom() - (outDb - lo) / -lo * r.getHeight(); };

            displayPanel (g, r);

            // Grid + 1:1 reference.
            g.setColour (line.withAlpha (0.58f));
            for (int db = -50; db < 0; db += 10)
            {
                g.drawVerticalLine ((int) X ((float) db), r.getY(), r.getBottom());
                g.drawHorizontalLine ((int) Y ((float) db), r.getX(), r.getRight());
            }
            g.setColour (line.withAlpha (0.6f));
            g.drawLine (X (lo), Y (lo), X (0.0f), Y (0.0f), 1.0f);   // unity diagonal

            const float thr   = raw ("threshold");
            const float ratio = raw ("ratio");
            const float knee  = raw ("knee");
            const float mk    = raw ("makeup");

            // Threshold guide.
            g.setColour (warn.withAlpha (0.5f));
            g.drawVerticalLine ((int) X (thr), r.getY(), r.getBottom());

            // The compression curve.
            juce::Path curve;
            for (int i = 0; i <= 120; ++i)
            {
                const float inDb  = lo + (float) i / 120.0f * -lo;
                const float outDb = inDb + dsp::compressorGainDb (inDb, thr, ratio, knee) + mk;
                const float px = X (inDb), py = Y (juce::jlimit (lo, 6.0f, outDb));
                if (i == 0) curve.startNewSubPath (px, py); else curve.lineTo (px, py);
            }
            g.setColour (accent.withAlpha (0.25f));
            g.strokePath (curve, juce::PathStrokeType (5.0f));
            g.setColour (accent);
            g.strokePath (curve, juce::PathStrokeType (2.2f));

            // Live signal dot.
            const float inNow = juce::jlimit (lo, 0.0f, proc.uiInputDb.load());
            const float grNow = proc.uiGrDb.load();
            const float outNow = juce::jlimit (lo, 6.0f, inNow + grNow + mk);
            if (proc.uiInputDb.load() > lo + 1.0f)
            {
                const float dx = X (inNow), dy = Y (outNow);
                g.setColour (accent2.withAlpha (0.3f));
                g.fillEllipse (dx - 7.0f, dy - 7.0f, 14.0f, 14.0f);
                g.setColour (accent2);
                g.fillEllipse (dx - 3.5f, dy - 3.5f, 7.0f, 7.0f);
            }

            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("In",  (int) r.getRight() - 34, (int) r.getBottom() - 15, 30, 12, juce::Justification::right);
            g.drawText ("Out", (int) r.getX() + 4, (int) r.getY() + 3, 30, 12, juce::Justification::left);
        }

        // ── Before and after, with the threshold ─────────────────────────────
        // The last three seconds, newest on the right, on a dB scale. Grey is
        // the level going in and green the level coming out, so grey showing
        // above green is what the compressor took off. The threshold is the
        // line across it; the red trace hanging from the top is the gain
        // reduction on the same scale.
        static constexpr float scopeTopDb = 6.0f, scopeBottomDb = -60.0f;

        void paintScope (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            static const juce::Colour after (0xff5EE08C), reduction (0xffFF6B7A);

            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto scale = area.removeFromLeft (26);
            auto r = area.toFloat();
            displayPanel (g, r);

            const auto y = [&r] (float db)
            {
                return r.getY() + (scopeTopDb - juce::jlimit (scopeBottomDb, scopeTopDb, db))
                                      / (scopeTopDb - scopeBottomDb) * r.getHeight();
            };
            const auto toDb = [] (float gain) { return juce::Decibels::gainToDecibels (gain, -100.0f); };

            // The dB scale.
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= -48; db -= 12)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) y ((float) db), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(), (int) y ((float) db) - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }

            const float threshold = raw ("threshold");
            const float knee = raw ("knee");
            g.saveState();
            g.reduceClipRegion (area.reduced (1));

            // The knee: where turning down starts and where it is fully on.
            if (knee > 0.5f)
            {
                g.setColour (warn.withAlpha (0.07f));
                g.fillRect (juce::Rectangle<float> (r.getX(), y (threshold + knee * 0.5f), r.getWidth(),
                                                    y (threshold - knee * 0.5f) - y (threshold + knee * 0.5f)));
            }

            const int N = CompressorProcessor::scopeN;
            const int newest = proc.scopeWrite.load (std::memory_order_relaxed);
            juce::Path before, afterFill, afterLine, taken;
            before.startNewSubPath (r.getX(), r.getBottom());
            afterFill.startNewSubPath (r.getX(), r.getBottom());
            taken.startNewSubPath (r.getX(), r.getY());
            for (int i = 0; i < N; ++i)
            {
                const auto slot = (size_t) ((newest + i) % N);
                const float x = r.getX() + (float) i / (float) (N - 1) * r.getWidth();
                const float in = y (toDb (proc.scopeIn[slot].load (std::memory_order_relaxed)));
                const float out = y (toDb (proc.scopeOut[slot].load (std::memory_order_relaxed)));
                const float gr = proc.scopeGr[slot].load (std::memory_order_relaxed);
                before.lineTo (x, in);
                afterFill.lineTo (x, out);
                if (i == 0) afterLine.startNewSubPath (x, out); else afterLine.lineTo (x, out);
                // Reduction hangs from the 0 dB line of the scale's own top.
                taken.lineTo (x, r.getY() + juce::jlimit (0.0f, 60.0f, -gr) / (scopeTopDb - scopeBottomDb) * r.getHeight());
            }
            before.lineTo (r.getRight(), r.getBottom());       before.closeSubPath();
            afterFill.lineTo (r.getRight(), r.getBottom());    afterFill.closeSubPath();
            taken.lineTo (r.getRight(), r.getY());             taken.closeSubPath();

            g.setColour (dim.withAlpha (0.42f));      g.fillPath (before);
            g.setColour (after.withAlpha (0.40f));    g.fillPath (afterFill);
            g.setColour (after);                      g.strokePath (afterLine, juce::PathStrokeType (1.4f));
            g.setColour (reduction.withAlpha (0.28f)); g.fillPath (taken);
            g.setColour (reduction);                  g.strokePath (taken, juce::PathStrokeType (1.2f));

            // The threshold.
            const float ty = y (threshold);
            g.setColour (warn);
            const float dashes[] { 6.0f, 4.0f };
            g.drawDashedLine ({ r.getX() + 1.0f, ty, r.getRight() - 1.0f, ty }, dashes, 2, 1.4f);
            g.restoreState();
            // Its name sits on a dark tab so it reads over the levels.
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            const juce::String label = "Threshold " + juce::String (threshold, 1) + " dB";
            const int labelY = ty - 19.0f > r.getY() + 2.0f ? (int) ty - 19 : (int) ty + 4;
            const juce::Rectangle<int> tab ((int) r.getRight() - 128, labelY, 122, 15);
            g.setColour (bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (warn);
            g.drawText (label, tab, juce::Justification::centred);

            // What the colours mean.
            g.setFont (juce::FontOptions (10.5f));
            const auto key = [&] (juce::Colour colour, const char* name, int width)
            {
                auto item = legend.removeFromLeft (width);
                g.setColour (colour);
                g.fillRoundedRectangle (item.removeFromLeft (10).withSizeKeepingCentre (10, 10).toFloat(), 2.0f);
                g.setColour (dim);
                g.drawText (name, item.withTrimmedLeft (5), juce::Justification::centredLeft);
            };
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", legend.removeFromLeft (26).withTrimmedRight (4), juce::Justification::centredRight);
            g.setFont (juce::FontOptions (10.5f));
            key (dim.withAlpha (0.7f), "Before", 66);
            key (after, "After", 58);
            key (reduction, "Taken off", 84);
        }

        // ── Gain-reduction meter ─────────────────────────────────────────────
        void paintGr (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto r = area.withTrimmedBottom (16).toFloat();
            displayPanel (g, r, 3.0f);

            const float gr = juce::jlimit (0.0f, 24.0f, -proc.uiGrDb.load());   // dB of reduction
            const float frac = gr / 24.0f;
            // Hangs from the top, like the reduction trace in the level display.
            auto fill = r.withHeight (frac * r.getHeight());
            g.setColour (juce::Colour (0xffFF6B7A));
            g.fillRoundedRectangle (fill.reduced (2.0f), 3.0f);

            g.setColour (dim);
            g.setFont (juce::FontOptions (10.5f));
            // At rest it reads "0.0 dB", never "--0.0 dB".
            g.drawText (gr < 0.05f ? juce::String ("0.0 dB") : "-" + juce::String (gr, 1) + " dB",
                        area.removeFromBottom (14), juce::Justification::centred);
        }

        // ── helpers ───────────────────────────────────────────────────────────
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

        void sectionHeader (juce::Graphics& g, juce::Rectangle<int> cardR, const juce::String& t)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (t, cardR.getX() + 12, cardR.getY() + 7, cardR.getWidth() - 24, 12,
                        juce::Justification::centredLeft);
        }

        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label, const juce::String& unit,
                      const juce::String& tooltip)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                       juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 72, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            k.slider->setTextValueSuffix (unit);     // after attaching, so the read-out carries its unit
            k.slider->setTitle (label);
            k.slider->setTooltip (tooltip);
            knobs[id] = std::move (k);
        }

        CompressorProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox modeBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttach;
        juce::TextButton rmsBtn, autoRelBtn;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> rmsAttach, autoRelAttach;
        juce::Rectangle<int> knobCard, curveCard, scopeCard, grCard;

        // The knob grid, and the width of the card that holds it.
        static constexpr int gridColumns = 3, gridRows = 3;
        static constexpr int controlsWidth = 20 + pui::knobgrid::width (gridColumns);
        static constexpr int sideWidth = 150;     // the transfer curve and the reduction meter

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CompressorEditor)
    };
}
