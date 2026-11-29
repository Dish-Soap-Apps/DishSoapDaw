#pragma once

#include "Chorus.h"
#include "core/PluginUI.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual chorus. Left: Rate / Depth / Voices / Width / Tone / Feedback / Mix
    // + Mode. Right: the LFO MOTION panel — each voice's delay-modulation curve
    // (L teal, R green) with live dots riding the sweep, so you can see the
    // voices spread, the depth, the stereo width and the rate all at once.
    class ChorusEditor : public juce::AudioProcessorEditor,
                         private juce::Timer
    {
    public:
        explicit ChorusEditor (ChorusProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            const char* ids[7]    = { "rate", "depth", "voices", "width", "tone", "feedback", "mix" };
            const char* labels[7] = { "Rate", "Depth", "Voices", "Width", "Tone", "Feedback", "Mix" };
            for (int i = 0; i < 7; ++i) addKnob (ids[i], labels[i]);
            // What each number is (after the attachments, which set their own text).
            // Voices is a plain count and stays a bare number.
            pui::showUnit (*knobs.at ("rate").slider, " Hz");
            pui::showAsPercent (*knobs.at ("depth").slider);
            pui::showAsPercent (*knobs.at ("width").slider);
            pui::showAsFrequency (*knobs.at ("tone").slider);
            pui::showAsPercent (*knobs.at ("feedback").slider);
            pui::showAsPercent (*knobs.at ("mix").slider);
            knobs.at ("mix").slider->setTooltip ("Blend of the dry and the modulated sound. Applies in Chorus and Flanger; Vibrato is always fully modulated.");

            modeBox.addItem ("Chorus", 1); modeBox.addItem ("Flanger", 2); modeBox.addItem ("Vibrato", 3);
            modeBox.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            modeBox.setColour (juce::ComboBox::textColourId, pui::text);
            modeBox.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (modeBox);
            modeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "mode", modeBox);

            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (24 + controlsWidth + 12 + 372, 36 + 20 + 20 + 18 + pui::knobgrid::control + 8 + pui::knobgrid::height (gridRows));
            updateActiveControls();
            startTimerHz (30);
        }
        ~ChorusEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActiveControls(); repaint(); }

        // Vibrato is fully wet whatever Mix says, so Mix does nothing there.
        void updateActiveControls()
        {
            pui::setActive (*knobs.at ("mix").slider, (int) raw ("mode") != 2);
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Chorus", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MODULATION"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, motionCard.toFloat());
            head (g, controlsCard, "CONTROLS");
            head (g, motionCard, "LFO MOTION");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Mode", modeLabel, juce::Justification::centred);

            paintMotion (g, motionCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (controlsWidth); body.removeFromLeft (12);
            motionCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            // The mode has a row of its own: its names need more width than
            // one knob's column gives.
            auto modeRow = cc.removeFromTop (pui::knobgrid::control); cc.removeFromTop (8);
            modeLabel = modeRow.removeFromLeft (44);
            modeBox.setBounds (modeRow.removeFromLeft (2 * pui::knobgrid::cellWidth));

            const juce::String order[7] = { "rate", "depth", "voices", "width", "tone", "feedback", "mix" };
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

        void paintMotion (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto r = area.toFloat();
            displayPanel (g, r);

            const int   voices = juce::jlimit (1, 4, (int) std::round (raw ("voices")));
            const float depth  = raw ("depth");
            const float invV   = 1.0f / (float) voices;
            const float widthPhase = raw ("width") * 0.5f * invV;   // as the processor spaces them
            const float now    = proc.uiLfoPhase.load (std::memory_order_relaxed);

            const float yc  = r.getCentreY();
            const float amp = depth * (r.getHeight() * 0.36f) + 1.0f;
            const float tp  = juce::MathConstants<float>::twoPi;

            g.setColour (line.withAlpha (0.4f)); g.drawHorizontalLine ((int) yc, r.getX(), r.getRight());

            auto curveY = [&] (float phase, float off) { return yc - std::sin (tp * (phase + off)) * amp; };

            // Faint modulation curves (one per voice per channel).
            for (int ch = 0; ch < 2; ++ch)
            {
                const float chOff = (ch == 1) ? widthPhase : 0.0f;
                for (int v = 0; v < voices; ++v)
                {
                    const float off = chOff + (float) v * invV;
                    juce::Path path; bool st = false;
                    for (float px = r.getX(); px <= r.getRight(); px += 2.0f)
                    {
                        const float ph = (px - r.getX()) / r.getWidth();
                        const float y = curveY (ph, off);
                        if (! st) { path.startNewSubPath (px, y); st = true; } else path.lineTo (px, y);
                    }
                    g.setColour ((ch == 0 ? accent : accent2).withAlpha (0.22f));
                    g.strokePath (path, juce::PathStrokeType (1.0f));
                }
            }

            // Now-line + live voice dots.
            const float nowX = r.getX() + now * r.getWidth();
            g.setColour (text.withAlpha (0.18f)); g.drawVerticalLine ((int) nowX, r.getY(), r.getBottom());
            for (int ch = 0; ch < 2; ++ch)
            {
                const float chOff = (ch == 1) ? widthPhase : 0.0f;
                for (int v = 0; v < voices; ++v)
                {
                    const float off = chOff + (float) v * invV;
                    const float y = curveY (now, off);
                    g.setColour (ch == 0 ? accent : accent2);
                    g.fillEllipse (nowX - 3.5f, y - 3.5f, 7.0f, 7.0f);
                }
            }

            g.setColour (accent);  g.setFont (juce::FontOptions (10.0f)); g.drawText ("L", (int) r.getX() + 6, (int) r.getY() + 3, 16, 12, juce::Justification::left);
            g.setColour (accent2); g.drawText ("R", (int) r.getX() + 20, (int) r.getY() + 3, 16, 12, juce::Justification::left);
            g.setColour (faint);   g.drawText (juce::String (voices) + (voices > 1 ? " voices" : " voice"),
                                               (int) r.getRight() - 80, (int) r.getY() + 3, 76, 12, juce::Justification::right);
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

        ChorusProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox modeBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttach;
        juce::Rectangle<int> controlsCard, motionCard, modeLabel;

        // The knob grid, and the width of the card that holds it.
        static constexpr int gridColumns = 4, gridRows = 2;
        static constexpr int controlsWidth = 20 + pui::knobgrid::width (gridColumns);

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChorusEditor)
    };
}
