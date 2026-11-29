#pragma once

#include "Phaser.h"
#include "core/PluginUI.h"
#include <map>
#include <complex>
#include <cmath>

namespace dishsoap
{
    // Visual phaser. Left: Rate / Depth / Center / Feedback / Spread / Mix +
    // Stages. Right: the live magnitude response computed from the actual
    // all-pass chain — the notches sit where the phaser is cancelling and
    // SWEEP across the spectrum as the LFO runs, deepening with Feedback and
    // multiplying with Stages.
    class PhaserEditor : public juce::AudioProcessorEditor,
                         private juce::Timer
    {
    public:
        explicit PhaserEditor (PhaserProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            const char* ids[6]    = { "rate", "depth", "center", "feedback", "spread", "mix" };
            const char* labels[6] = { "Rate", "Depth", "Center", "Feedback", "Spread", "Mix" };
            for (int i = 0; i < 6; ++i) addKnob (ids[i], labels[i]);

            // Read-outs with their units (after the attachments are made).
            pui::showUnit (dial ("rate"), " Hz");
            pui::showAsPercent (dial ("depth"));
            pui::showAsFrequency (dial ("center"));
            pui::showAsPercent (dial ("feedback"));
            pui::showAsPercent (dial ("mix"));
            // Spread turns the right channel's sweep up to half a cycle on.
            auto& spread = dial ("spread");
            spread.textFromValueFunction = [] (double value)
            {
                return juce::String (juce::roundToInt (value * 180.0)) + juce::String::fromUTF8 ("\xC2\xB0");
            };
            spread.valueFromTextFunction = [] (const juce::String& text)
            {
                return text.retainCharacters ("0123456789.").getDoubleValue() / 180.0;
            };
            spread.updateText();

            dial ("rate").setTooltip ("Sweep speed. Used when Depth is above 0.");
            dial ("spread").setTooltip ("Sweep offset between left and right. Used when Depth is above 0.");
            updateActive();

            stagesBox.addItemList ({ "2", "4", "6", "8", "12" }, 1);
            stagesBox.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            stagesBox.setColour (juce::ComboBox::textColourId, pui::text);
            stagesBox.setColour (juce::ComboBox::outlineColourId, pui::line);
            stagesBox.setTooltip ("How many filter stages the sound passes through: more stages make more notches.");
            addAndMakeVisible (stagesBox);
            stagesAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "stages", stagesBox);

            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (24 + controlsWidth + 12 + 372, 36 + 20 + 20 + 18 + pui::knobgrid::height (gridRows));
            startTimerHz (30);
        }
        ~PhaserEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Phaser", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MODULATION"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, respCard.toFloat());
            head (g, controlsCard, "SWEEP, NOTCHES AND MIX");
            head (g, respCard, "GAIN AT EACH FREQUENCY, NOW");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Stages", stagesLabel, juce::Justification::centred);

            paintResponse (g, respCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (controlsWidth); body.removeFromLeft (12);
            respCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            const juce::String order[6] = { "rate", "depth", "center", "feedback", "spread", "mix" };
            const int cw = cc.getWidth() / gridColumns, chh = cc.getHeight() / gridRows;
            for (int i = 0; i < 7; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % gridColumns) * cw, cc.getY() + (i / gridColumns) * chh, cw, chh);
                if (i < 6)
                {
                    auto& k = knobs[order[i]];
                    k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                    k.slider->setBounds (pui::knobgrid::knobArea (cell));
                }
                else
                {
                    stagesLabel = cell.removeFromTop (pui::knobgrid::label);
                    stagesBox.setBounds (pui::knobgrid::knobArea (cell).withSizeKeepingCentre (cell.getWidth() - 12, pui::knobgrid::control));
                }
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // With Depth at 0 the notches stand still, so the sweep's speed and
        // its left/right offset change nothing.
        void updateActive()
        {
            const bool sweeping = raw ("depth") > 0.0f;
            pui::setActive (dial ("rate"), sweeping);
            pui::setActive (dial ("spread"), sweeping);
        }

        // ── What the phaser does to each frequency, right now ────────────────
        // Gain against frequency for the left channel, worked out from the
        // all-pass setting the processor is using at this moment, so the
        // notches move as the sweep runs. Frequency runs left to right in Hz,
        // gain up and down in dB; the amber line is the Center the sweep moves
        // around.
        void paintResponse (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto footer = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (30);
            footer.removeFromLeft (30);
            auto r = area.toFloat();
            displayPanel (g, r);

            const float srD   = juce::jmax (8000.0f, proc.uiSr.load (std::memory_order_relaxed));
            const float a     = proc.uiCoef.load (std::memory_order_relaxed);
            const int   nStg  = PhaserProcessor::stagesFor ((int) raw ("stages"));
            const float fb    = raw ("feedback");
            const float mix   = raw ("mix");

            const float fLo = 40.0f, fHi = juce::jmin (18000.0f, srD * 0.49f);
            const float logLo = std::log (fLo), logHi = std::log (fHi);
            const float dbTop = 12.0f, dbBot = -36.0f;
            auto Yd = [&] (float db) { return r.getY() + (dbTop - juce::jlimit (dbBot, dbTop, db)) / (dbTop - dbBot) * r.getHeight(); };
            auto Xf = [&] (float f) { return r.getX() + (std::log (juce::jlimit (fLo, fHi, f)) - logLo) / (logHi - logLo) * r.getWidth(); };

            // The frequency axis.
            g.setFont (juce::FontOptions (10.0f));
            for (float f : { 100.0f, 1000.0f, 10000.0f })
            {
                if (f >= fHi) continue;
                const float x = Xf (f);
                g.setColour (line.withAlpha (0.45f)); g.drawVerticalLine ((int) x, r.getY() + 1.0f, r.getBottom() - 1.0f);
                g.setColour (faint);
                g.drawText (f >= 1000.0f ? juce::String (juce::roundToInt (f / 1000.0f)) + " kHz"
                                         : juce::String (juce::roundToInt (f)) + " Hz",
                            (int) x - 24, footer.getY() + 1, 48, 12, juce::Justification::centred);
            }
            // The dB scale; its two ends are kept inside the display's height.
            for (int db = 0; db >= -24; db -= 12)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) Yd ((float) db), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(), (int) Yd ((float) db) - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }
            g.setColour (faint);
            g.drawText ("+12", scale.getX(), (int) r.getY(), scale.getWidth() - 4, 12, juce::Justification::centredRight);
            g.drawText ("-36", scale.getX(), (int) r.getBottom() - 12, scale.getWidth() - 4, 12, juce::Justification::centredRight);

            // H(z) = (1-mix) + mix * A^n / (1 - fb A^n),  A = (a + z^-1)/(1 + a z^-1).
            using cf = std::complex<float>;
            auto magDb = [&] (float f)
            {
                const float w = juce::MathConstants<float>::twoPi * f / srD;
                const cf z1 (std::cos (-w), std::sin (-w));
                const cf A = (cf (a, 0.0f) + z1) / (cf (1.0f, 0.0f) + cf (a, 0.0f) * z1);
                cf An (1.0f, 0.0f);
                for (int k = 0; k < nStg; ++k) An *= A;
                const cf H = cf (1.0f - mix, 0.0f) + cf (mix, 0.0f) * An / (cf (1.0f, 0.0f) - cf (fb, 0.0f) * An);
                return 20.0f * std::log10 (juce::jmax (1.0e-4f, std::abs (H)));
            };

            juce::Path curve; bool st = false;
            for (float px = r.getX(); px <= r.getRight(); px += 1.0f)
            {
                const float tt = (px - r.getX()) / r.getWidth();
                const float f  = std::exp (logLo + tt * (logHi - logLo));
                const float y  = Yd (magDb (f));
                if (! st) { curve.startNewSubPath (px, y); st = true; } else curve.lineTo (px, y);
            }
            auto fillP = curve;
            fillP.lineTo (r.getRight(), r.getBottom()); fillP.lineTo (r.getX(), r.getBottom()); fillP.closeSubPath();

            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            g.setColour (accent.withAlpha (0.16f)); g.fillPath (fillP);
            g.setColour (accent); g.strokePath (curve, juce::PathStrokeType (1.8f));

            // The Center the sweep moves around.
            const float center = raw ("center");
            const float cx = Xf (center);
            g.setColour (setPoint);
            const float dashes[] { 6.0f, 4.0f };
            g.drawDashedLine ({ cx, r.getY() + 1.0f, cx, r.getBottom() - 1.0f }, dashes, 2, 1.4f);
            g.restoreState();
            // Its name sits on a dark tab beside the line, on whichever side has room.
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            const juce::String centerText = "Center " + (center < 1000.0f ? juce::String (juce::roundToInt (center)) + " Hz"
                                                                          : juce::String (center / 1000.0f, 2) + " kHz");
            const int tabW = 108;
            const int tabX = cx + 5.0f + (float) tabW < r.getRight() - 3.0f ? (int) cx + 5 : (int) cx - 5 - tabW;
            const juce::Rectangle<int> tab (tabX, (int) r.getBottom() - 20, tabW, 15);
            g.setColour (bg0.withAlpha (0.85f));
            g.fillRoundedRectangle (tab.toFloat(), 3.0f);
            g.setColour (setPoint);
            g.drawText (centerText, tab, juce::Justification::centred);

            // What the colours mean, and how many stages make the notches.
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("dB", legend.removeFromLeft (30).withTrimmedRight (4), juce::Justification::centredRight);
            g.setColour (dim);
            g.setFont (juce::FontOptions (10.5f));
            g.drawText (juce::String (nStg) + " stages", legend.removeFromRight (62), juce::Justification::centredRight);
            legendKey (g, legend, accent, "Gain, left channel");
            legendKey (g, legend, setPoint, "Center");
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

        PhaserProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox stagesBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> stagesAttach;
        juce::Rectangle<int> controlsCard, respCard, stagesLabel;

        // The knob grid, and the width of the card that holds it.
        static constexpr int gridColumns = 4, gridRows = 2;
        static constexpr int controlsWidth = 20 + pui::knobgrid::width (gridColumns);

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhaserEditor)
    };
}
