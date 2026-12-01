#pragma once

#include "Distortion.h"
#include "core/PluginUI.h"
#include "dsp/Waveshaper.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual distortion. Left: Drive / Bias / Tone / Mix / Level knobs + Type.
    // Right: the transfer curve: what comes out for what goes in at the current
    // Drive/Bias/Type/Mix/Level (the resting offset Bias adds is taken off, as
    // the processor does), with labelled axes, the "no change" diagonal and live
    // dots at the signal's current peak. An output meter in dB sits on the far right.
    class DistortionEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
    {
    public:
        explicit DistortionEditor (DistortionProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            addKnob ("drive", "Drive"); addKnob ("bias", "Bias"); addKnob ("tone", "Tone");
            addKnob ("mix", "Mix");     addKnob ("level", "Level");
            // What each number is (after the attachments, which set their own text).
            pui::showUnit (*knobs.at ("drive").slider, " dB");
            pui::showAsPercent (*knobs.at ("bias").slider);     // -100% to 100% of the offset
            pui::showAsPercent (*knobs.at ("tone").slider);     // 50% is flat
            pui::showAsPercent (*knobs.at ("mix").slider);
            pui::showUnit (*knobs.at ("level").slider, " dB");

            typeBox.addItem ("Soft", 1); typeBox.addItem ("Hard", 2);
            typeBox.addItem ("Fold", 3); typeBox.addItem ("Sine", 4);
            typeBox.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            typeBox.setColour (juce::ComboBox::textColourId, pui::text);
            typeBox.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (typeBox);
            typeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "type", typeBox);

            // Tall enough for three rows of the knob grid (pui::knobgrid).
            setSize (640, 340);
            startTimerHz (30);
        }
        ~DistortionEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Distortion", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 DRIVE"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, curveCard.toFloat());
            card (g, meterCard.toFloat());
            head (g, controlsCard, "CONTROLS");
            head (g, curveCard, "CURVE: IN TO OUT, BEFORE TONE");
            head (g, meterCard, "OUT, dB");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Type", typeLabel, juce::Justification::centred);

            paintCurve (g, curveCard.reduced (12).withTrimmedTop (14));
            paintMeter (g, meterCard.reduced (8).withTrimmedTop (16));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (232); body.removeFromLeft (12);
            meterCard = body.removeFromRight (76); body.removeFromRight (12);
            curveCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            const juce::String order[5] = { "drive", "bias", "tone", "mix", "level" };
            // Rows on the knob grid (pui::knobgrid): the name, the dial right
            // under it, its value, then the gap before the next row's name.
            const int cw = cc.getWidth() / 2, chh = pui::knobgrid::cellHeight;
            for (int i = 0; i < 6; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % 2) * cw, cc.getY() + (i / 2) * chh, cw, chh);
                if (i < 5)
                {
                    auto& k = knobs[order[i]];
                    k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                    k.slider->setBounds (pui::knobgrid::knobArea (cell));
                }
                else
                {
                    // The caption sits right on top of its drop-down, which lines
                    // up with the Level dial beside it.
                    typeLabel = cell.removeFromTop (pui::knobgrid::label);
                    cell.removeFromTop (4);
                    typeBox.setBounds (cell.removeFromTop (pui::knobgrid::control).reduced (6, 0));
                }
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

        // What the processor does to one sample, minus the frequency-dependent
        // parts (Tone and the DC filter): drive into the shaper with the Bias
        // offset, take the shaper's resting offset back off so silence stays
        // silent, blend with the dry sample, then Level.
        float curveEval (float x, float driveLin, float biasOff, dsp::ShaperType type, float mix, float levelLin) const
        {
            const float wet = dsp::shape (x * driveLin + biasOff, type) - dsp::shape (biasOff, type);
            return (x * (1.0f - mix) + wet * mix) * levelLin;
        }

        // ── The curve: what comes out for what goes in ───────────────────────
        // In runs left to right and Out bottom to top, both from -1 to +1 where
        // 1 is full scale. The diagonal is "no change"; the dots sit where the
        // loudest sample of the sound going in lands on the curve right now.
        void paintCurve (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto footer = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (26);
            auto r = area.toFloat();
            displayPanel (g, r);

            const float lim = 1.25f;   // view extents in x and y
            auto X = [&] (float x) { return r.getCentreX() + x / lim * r.getWidth()  * 0.5f; };
            auto Y = [&] (float y) { return r.getCentreY() - y / lim * r.getHeight() * 0.5f; };

            // Grid + axes, with the numbers on both.
            g.setColour (line.withAlpha (0.3f));
            for (float v = -1.0f; v <= 1.0f; v += 0.5f)
            {
                g.drawVerticalLine   ((int) X (v), r.getY() + 1.0f, r.getBottom() - 1.0f);
                g.drawHorizontalLine ((int) Y (v), r.getX() + 1.0f, r.getRight() - 1.0f);
            }
            g.setColour (line.withAlpha (0.8f));
            g.drawHorizontalLine ((int) Y (0.0f), r.getX() + 1.0f, r.getRight() - 1.0f);
            g.drawVerticalLine   ((int) X (0.0f), r.getY() + 1.0f, r.getBottom() - 1.0f);
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            const char* marks[3] = { "-1", "0", "+1" };
            for (int i = 0; i < 3; ++i)
            {
                const float v = (float) (i - 1);
                g.drawText (marks[i], scale.getX(), (int) Y (v) - 6, scale.getWidth() - 4, 12, juce::Justification::centredRight);
                g.drawText (marks[i], (int) X (v) - 14, footer.getY() + 1, 28, 12, juce::Justification::centred);
            }

            g.saveState();
            g.reduceClipRegion (area.reduced (1));

            // Identity reference (no distortion).
            const juce::Colour unchanged = before.withAlpha (0.6f);
            g.setColour (unchanged);
            g.drawLine (X (-lim), Y (-lim), X (lim), Y (lim), 1.0f);

            const float driveLin = juce::Decibels::decibelsToGain (raw ("drive"));
            const float biasOff  = raw ("bias") * 0.7f;
            const auto  type     = (dsp::ShaperType) (int) raw ("type");
            const float mix      = raw ("mix");
            const float levelLin = juce::Decibels::decibelsToGain (raw ("level"));

            // The transfer curve.
            juce::Path curve; bool started = false;
            for (float px = r.getX(); px <= r.getRight(); px += 1.0f)
            {
                const float x = (px - r.getCentreX()) / (r.getWidth() * 0.5f) * lim;
                const float y = curveEval (x, driveLin, biasOff, type, mix, levelLin);
                const float py = Y (juce::jlimit (-lim, lim, y));
                if (! started) { curve.startNewSubPath (px, py); started = true; }
                else curve.lineTo (px, py);
            }
            g.setColour (accent.withAlpha (0.25f)); g.strokePath (curve, juce::PathStrokeType (5.0f));
            g.setColour (accent); g.strokePath (curve, juce::PathStrokeType (2.0f));

            // Live dots: where the loudest sample going in sits on the curve,
            // on the positive side and on the negative side.
            const float in = juce::jlimit (0.0f, lim, proc.uiInPeak.load (std::memory_order_relaxed));
            if (in > 0.001f)
            {
                const float yOut = juce::jlimit (-lim, lim, curveEval (in, driveLin, biasOff, type, mix, levelLin));
                g.setColour (accent2);
                g.fillEllipse (X (in) - 3.5f, Y (yOut) - 3.5f, 7.0f, 7.0f);
                const float yOutN = juce::jlimit (-lim, lim, curveEval (-in, driveLin, biasOff, type, mix, levelLin));
                g.fillEllipse (X (-in) - 3.5f, Y (yOutN) - 3.5f, 7.0f, 7.0f);
            }
            g.restoreState();

            // The names of the two axes, on dark tabs in the corners the curve keeps clear of.
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            const auto axisName = [&] (const char* name, juce::Rectangle<int> tab)
            {
                g.setColour (bg0.withAlpha (0.85f));
                g.fillRoundedRectangle (tab.toFloat(), 3.0f);
                g.setColour (dim);
                g.drawText (name, tab, juce::Justification::centred);
            };
            axisName ("Out", { (int) r.getX() + 5, (int) r.getY() + 5, 30, 14 });
            axisName ("In",  { (int) r.getRight() - 29, (int) r.getBottom() - 19, 24, 14 });

            // What the colours mean.
            legendKey (g, legend, accent, "Curve");
            legendKey (g, legend, unchanged, "No change");
            legendKey (g, legend, accent2, "Peak now");
        }

        // ── Output level ─────────────────────────────────────────────────────
        // The peak level coming out, in dB below full scale (0 dB). Green up
        // to full scale, red for anything over it. It falls back gradually so
        // a single block's peak can be read.
        static constexpr float meterTopDb = 6.0f, meterBottomDb = -48.0f;

        void paintMeter (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto readout = area.removeFromBottom (14).expanded (6, 0);
            area.removeFromBottom (2);
            auto scale = area.removeFromLeft (26);
            auto r = area.toFloat();
            displayPanel (g, r, 3.0f);

            const float out = proc.uiOutPeak.load (std::memory_order_relaxed);
            shownOut = juce::jmax (out, shownOut * 0.86f);
            if (shownOut < 1.0e-5f) shownOut = 0.0f;
            const float db = juce::Decibels::gainToDecibels (shownOut, -100.0f);

            static constexpr float span = meterTopDb - meterBottomDb;
            const auto y = [&r] (float atDb)
            {
                return r.getY() + (meterTopDb - juce::jlimit (meterBottomDb, meterTopDb, atDb)) / span * r.getHeight();
            };

            if (db > meterBottomDb)
            {
                auto inner = r.reduced (3.0f, 2.0f);
                const float zeroY = y (0.0f), levelY = juce::jmax (inner.getY(), y (db));
                g.setColour (after);
                g.fillRect (juce::Rectangle<float> (inner.getX(), juce::jmax (levelY, zeroY), inner.getWidth(),
                                                    inner.getBottom() - juce::jmax (levelY, zeroY)));
                if (levelY < zeroY)
                {
                    g.setColour (danger);
                    g.fillRect (juce::Rectangle<float> (inner.getX(), levelY, inner.getWidth(), zeroY - levelY));
                }
            }

            g.setFont (juce::FontOptions (10.0f));
            for (int mark = 0; mark >= -36; mark -= 12)
            {
                g.setColour (line.withAlpha (mark == 0 ? 0.9f : 0.5f));
                g.drawHorizontalLine ((int) y ((float) mark), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (mark), scale.getX(), (int) y ((float) mark) - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }

            g.setColour (dim);
            g.setFont (juce::FontOptions (10.5f));
            g.drawText (db > -60.0f ? juce::String (db, 1) + " dB" : juce::String ("Silent"),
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
            knobs[id] = std::move (k);
        }

        DistortionProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox typeBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> typeAttach;
        juce::Rectangle<int> controlsCard, curveCard, meterCard, typeLabel;
        float shownOut = 0.0f;      // the meter's level, falling back between peaks

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DistortionEditor)
    };
}
