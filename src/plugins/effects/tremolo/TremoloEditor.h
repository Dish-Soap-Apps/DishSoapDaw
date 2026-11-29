#pragma once

#include "Tremolo.h"
#include "core/PluginUI.h"
#include "dsp/Lfo.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual tremolo / auto-pan. Left: Mode + Shape, Sync + Note length, and Rate /
    // Depth / Smooth / Phase knobs. Right: the MOTION panel: the gain each
    // channel gets over one cycle (shape, depth, stereo phase and the Smooth
    // rounding included), with a key, a gain scale, the length of the cycle,
    // and dots at the gains the processor is applying right now.
    class TremoloEditor : public juce::AudioProcessorEditor,
                          private juce::Timer
    {
    public:
        explicit TremoloEditor (TremoloProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            for (auto* c : { &modeBox, &shapeBox, &divisionBox })
            {
                c->setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                c->setColour (juce::ComboBox::textColourId, pui::text);
                c->setColour (juce::ComboBox::outlineColourId, pui::line);
                addAndMakeVisible (*c);
            }
            modeBox.addItemList ({ "Tremolo", "Auto-pan" }, 1);
            shapeBox.addItemList ({ "Sine", "Triangle", "Saw", "Square" }, 1);
            divisionBox.addItemList ({ "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16", "1/16T" }, 1);
            modeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", modeBox);
            shapeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "shape", shapeBox);
            divAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "division", divisionBox);

            syncButton.setButtonText ("SYNC");
            syncButton.setClickingTogglesState (true);
            syncButton.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            syncButton.setColour (juce::TextButton::buttonOnColourId, pui::accent);
            syncButton.setColour (juce::TextButton::textColourOffId, pui::dim);
            syncButton.setColour (juce::TextButton::textColourOnId, pui::bg0);
            addAndMakeVisible (syncButton);
            syncAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "sync", syncButton);

            addKnob ("rate", "Rate"); addKnob ("depth", "Depth");
            addKnob ("smooth", "Smooth"); addKnob ("phase", "Phase");
            // What each number is (after the attachments, which set their own text).
            pui::showUnit (*knobs.at ("rate").slider, " Hz");
            pui::showAsPercent (*knobs.at ("depth").slider);
            {
                // Smooth is 0 to 1 for a 0 to 30 ms smoothing time: show the time.
                auto& smooth = *knobs.at ("smooth").slider;
                smooth.textFromValueFunction = [] (double value) { return juce::String (value * 30.0, 1) + " ms"; };
                smooth.valueFromTextFunction = [] (const juce::String& text)
                { return text.retainCharacters ("0123456789.").getDoubleValue() / 30.0; };
                smooth.updateText();
            }
            {
                // Phase is the right channel's offset in cycles (0 to 0.5): show degrees.
                auto& phase = *knobs.at ("phase").slider;
                phase.textFromValueFunction = [] (double value)
                { return juce::String (juce::roundToInt (value * 360.0)) + juce::String::fromUTF8 ("\xC2\xB0"); };
                phase.valueFromTextFunction = [] (const juce::String& text)
                { return text.retainCharacters ("0123456789.").getDoubleValue() / 360.0; };
                phase.updateText();
            }
            knobs.at ("rate").slider->setTooltip ("Speed of the movement. Applies when SYNC is off; with SYNC on, the note length sets the speed.");
            divisionBox.setTooltip ("Note length of one cycle. Applies when SYNC is on.");
            modeBox.setTooltip ("Tremolo moves the volume; Auto-pan moves the sound between left and right.");
            shapeBox.setTooltip ("The shape of the movement over one cycle.");
            syncButton.setTooltip ("On: one cycle lasts the note length beside it, following the song's tempo. Off: the Rate dial sets the speed.");
            knobs.at ("phase").slider->setTooltip ("How far the right channel's movement trails the left's. Applies in Tremolo mode; Auto-pan does not use it.");

            setSize (660, 372);
            updateActiveControls();
            startTimerHz (30);
        }
        ~TremoloEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActiveControls(); repaint(); }

        // The processor takes its speed from Rate or from the note length,
        // never both, and Auto-pan moves one pan position so it has no use for
        // the left/right Phase offset.
        void updateActiveControls()
        {
            const bool synced = raw ("sync") > 0.5f, autoPan = raw ("mode") > 0.5f;
            pui::setActive (*knobs.at ("rate").slider, ! synced);
            pui::setActive (divisionBox, synced);
            pui::setActive (*knobs.at ("phase").slider, ! autoPan);
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Tremolo", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MODULATION"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, motionCard.toFloat());
            head (g, controlsCard, "MOVEMENT");
            head (g, motionCard, proc.getState().getRawParameterValue ("mode")->load() > 0.5f ? "PAN MOTION" : "GAIN MOTION");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            // What each drop-down and the button choose.
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Mode", modeCaption, juce::Justification::centredLeft);
            g.drawText ("Shape", shapeCaption, juce::Justification::centredLeft);
            g.drawText ("Tempo", syncCaption, juce::Justification::centredLeft);
            g.drawText ("Note length", divisionCaption, juce::Justification::centredLeft);

            paintMotion (g, motionCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (272); body.removeFromLeft (12);
            motionCard = body;

            // Two rows of a caption over a drop-down or button, then a 2 x 2
            // grid of dials (pui::knobgrid sizes).
            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            const auto captionedRow = [&cc] (juce::Rectangle<int>& leftCaption, juce::Rectangle<int>& rightCaption,
                                             juce::Component& left, juce::Component& right)
            {
                auto captions = cc.removeFromTop (14);
                auto row = cc.removeFromTop (pui::knobgrid::control);
                leftCaption = captions.removeFromLeft (captions.getWidth() / 2).reduced (4, 0);
                rightCaption = captions.reduced (4, 0);
                left.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
                right.setBounds (row.reduced (2, 0));
            };
            captionedRow (modeCaption, shapeCaption, modeBox, shapeBox);
            cc.removeFromTop (8);
            captionedRow (syncCaption, divisionCaption, syncButton, divisionBox);
            cc.removeFromTop (10);

            const juce::String order[4] = { "rate", "depth", "smooth", "phase" };
            namespace kg = pui::knobgrid;
            const int cw = cc.getWidth() / 2;
            const int dialRoom = juce::jlimit (kg::dial, cw - 8, (cc.getHeight() + kg::rowGap) / 2 - kg::rowGap - kg::label - kg::value);
            const int pitch = kg::label + dialRoom + kg::value + kg::rowGap;
            for (int i = 0; i < 4; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % 2) * cw, cc.getY() + (i / 2) * pitch, cw, kg::label + dialRoom + kg::value);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (kg::label);
                k.slider->setBounds (cell.reduced (4, 0));
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

        // ── One cycle of the movement ────────────────────────────────────────
        // The gain each channel gets across one cycle, worked out the way the
        // processor does it: shape, Depth, the right channel's Phase offset and
        // the Smooth rounding at the current speed. The two dots are the gains
        // the processor really applied last, placed at its place in the cycle.
        void paintMotion (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            const juce::Colour leftColour = accent, rightColour = accent2;

            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto footer = area.removeFromBottom (14);
            area.removeFromBottom (2);
            auto scale = area.removeFromLeft (34);
            footer.removeFromLeft (34);
            auto r = area.toFloat();
            displayPanel (g, r);

            const bool  autoPan  = raw ("mode") > 0.5f;
            const float depth    = raw ("depth");
            const auto  shape    = (dsp::LfoShape) juce::jlimit (0, 4, (int) raw ("shape"));
            const float phaseOff = raw ("phase");
            const float smoothMs = raw ("smooth") * 30.0f;
            const float rate     = proc.uiRateHz.load (std::memory_order_relaxed);
            const float now      = juce::jlimit (0.0f, 1.0f, proc.uiLfoPhase.load (std::memory_order_relaxed));
            const bool  oneCurve = ! autoPan && phaseOff < 0.001f;      // left and right move together

            const float top = r.getY() + 8.0f, bot = r.getBottom() - 8.0f, h = bot - top;
            auto valY = [&] (float v01) { return bot - juce::jlimit (0.0f, 1.0f, v01) * h; };   // 0 bottom, 1 top

            // The gain scale.
            g.setFont (juce::FontOptions (10.0f));
            for (int percent = 0; percent <= 100; percent += 50)
            {
                const float y = valY ((float) percent / 100.0f);
                g.setColour (line.withAlpha (percent == 50 ? 0.35f : 0.6f));
                g.drawHorizontalLine ((int) y, r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (percent) + "%", scale.getX(), (int) y - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }

            // The curves. Smooth is a one-pole on the movement, so it is run
            // here over a few cycles until it repeats, then one cycle is kept.
            constexpr int points = 256;
            const float coef = (smoothMs > 0.01f && rate > 0.0001f)
                                 ? std::exp (-1.0f / (smoothMs * 0.001f * rate * (float) points)) : 0.0f;
            const int warmUp = coef > 0.0f ? 4 : 0;
            float smoothed[2] = { 0.0f, 0.0f };
            juce::Path curve[2];
            for (int cycle = 0; cycle <= warmUp; ++cycle)
            {
                const bool keep = cycle == warmUp;
                for (int i = 0; i < points + (keep ? 1 : 0); ++i)
                {
                    const double phase = (double) i / (double) points;
                    float gain[2];
                    if (autoPan)
                    {
                        const float bip = dsp::lfoValueBipolar (shape, phase);
                        smoothed[0] = bip + coef * (smoothed[0] - bip);
                        const float angle = (smoothed[0] * depth + 1.0f) * juce::MathConstants<float>::halfPi * 0.5f;
                        gain[0] = std::cos (angle);
                        gain[1] = std::sin (angle);
                    }
                    else
                    {
                        for (int ch = 0; ch < 2; ++ch)
                        {
                            const float bip = dsp::lfoValueBipolar (shape, phase + (ch == 1 ? (double) phaseOff : 0.0));
                            smoothed[ch] = bip + coef * (smoothed[ch] - bip);
                            gain[ch] = 1.0f - depth + depth * (smoothed[ch] * 0.5f + 0.5f);
                        }
                    }
                    if (! keep) continue;
                    const float x = r.getX() + (float) phase * r.getWidth();
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        if (i == 0) curve[ch].startNewSubPath (x, valY (gain[ch]));
                        else        curve[ch].lineTo (x, valY (gain[ch]));
                    }
                }
            }

            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            g.setColour (leftColour);
            g.strokePath (curve[0], juce::PathStrokeType (1.8f));
            if (! oneCurve)
            {
                g.setColour (rightColour);
                g.strokePath (curve[1], juce::PathStrokeType (1.8f));
            }

            // Where the movement is now, and the gains really being applied.
            const float nowX = r.getX() + now * r.getWidth();
            g.setColour (text.withAlpha (0.35f));
            g.drawVerticalLine ((int) nowX, r.getY() + 1.0f, r.getBottom() - 1.0f);
            const float gainNow[2] = { proc.uiGainL.load (std::memory_order_relaxed),
                                       proc.uiGainR.load (std::memory_order_relaxed) };
            for (int ch = oneCurve ? 0 : 1; ch >= 0; --ch)
            {
                g.setColour (ch == 0 ? leftColour : rightColour);
                g.fillEllipse (nowX - 3.5f, valY (gainNow[ch]) - 3.5f, 7.0f, 7.0f);
            }
            g.restoreState();

            // What the colours mean.
            legend.removeFromLeft (34);
            if (oneCurve)
                legendKey (g, legend, leftColour, "Left and right gain");
            else
            {
                legendKey (g, legend, leftColour, "Left gain");
                legendKey (g, legend, rightColour, "Right gain");
            }
            legendKey (g, legend, text.withAlpha (0.5f), "Now");

            // The time axis: one cycle, and how long that is.
            const bool synced = raw ("sync") > 0.5f;
            const juce::String speed = juce::String (rate, 2) + " Hz";
            const juce::String cycleText = synced
                ? "One cycle: " + juce::StringArray ({ "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16", "1/16T" })
                                      [juce::jlimit (0, 9, (int) raw ("division"))] + " note, " + speed
                : "One cycle at " + speed;
            juce::String length = "-";
            if (rate > 0.0001f)
            {
                const float seconds = 1.0f / rate;
                length = seconds >= 1.0f ? juce::String (seconds, 2) + " s"
                                         : juce::String (juce::roundToInt (seconds * 1000.0f)) + " ms";
            }
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText ("0", footer.removeFromLeft (24), juce::Justification::centredLeft);
            g.drawText (length, footer.removeFromRight (56), juce::Justification::centredRight);
            g.setColour (dim);
            g.drawFittedText (cycleText, footer, juce::Justification::centred, 1, 0.8f);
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

        TremoloProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox modeBox, shapeBox, divisionBox;
        juce::TextButton syncButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttach, shapeAttach, divAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> syncAttach;
        juce::Rectangle<int> controlsCard, motionCard;
        juce::Rectangle<int> modeCaption, shapeCaption, syncCaption, divisionCaption;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TremoloEditor)
    };
}
