#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"
#include "engine/PlaybackEngine.h"
#include <vector>

namespace dishsoap
{
    // Oscilloscope: the master waveform, close up. A meter tells you HOW MUCH;
    // a scope tells you WHAT SHAPE - clipping flattening the tops, DC offset
    // sitting the trace off centre, a square wave where you expected a sine.
    //
    // Shares the engine's full-rate mono analysis ring with the tuner, so it
    // costs the audio thread nothing extra.
    class ScopePanel : public juce::Component,
                       private juce::Timer
    {
    public:
        explicit ScopePanel (PlaybackEngine& e) : engine (e)
        {
            setSize (460, 260);
            ring.resize (PlaybackEngine::tunerSize);
            setTitle ("Oscilloscope");
            setDescription ("The master output's waveform.");

            addAndMakeVisible (zoomSlider);
            zoomSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            zoomSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            zoomSlider.setRange (256.0, (double) PlaybackEngine::tunerSize, 1.0);
            zoomSlider.setSkewFactorFromMidPoint (2048.0);
            zoomSlider.setValue (2048.0, juce::dontSendNotification);
            zoomSlider.setTooltip ("Time window (samples shown)");
            zoomSlider.onValueChange = [this] { repaint(); };

            startTimerHz (30);
        }

        ~ScopePanel() override { stopTimer(); }

        void resized() override
        {
            zoomSlider.setBounds (getLocalBounds().removeFromBottom (26).reduced (16, 4));
        }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            auto r = getLocalBounds().reduced (12).withTrimmedBottom (26).toFloat();

            theme::chrome::studioBed (g, getLocalBounds().toFloat());

            g.setColour (juce::Colours::black.withAlpha (0.34f));
            g.fillRoundedRectangle (r.translated (0.0f, 2.0f), 5.0f);
            g.setGradientFill ({ c::bg.brighter (0.045f), r.getX(), r.getY(),
                                 c::surface2, r.getX(), r.getBottom(), false });
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (c::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);

            g.setColour (c::lineSoft);
            for (int i = 1; i < 8; ++i)
            {
                const float x = r.getX() + r.getWidth() * (float) i / 8.0f;
                g.drawVerticalLine ((int) x, r.getY() + 1.0f, r.getBottom() - 1.0f);
            }

            // Centre line + half-scale marks: without a reference, "how big" is
            // unanswerable and the trace is just decoration.
            g.setColour (c::line);
            g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());
            g.setColour (c::lineSoft);
            g.drawHorizontalLine ((int) (r.getCentreY() - r.getHeight() * 0.25f), r.getX(), r.getRight());
            g.drawHorizontalLine ((int) (r.getCentreY() + r.getHeight() * 0.25f), r.getX(), r.getRight());

            const int have = engine.getTunerSamples (ring.data(), (int) ring.size());
            const int want = juce::jlimit (64, have, (int) zoomSlider.getValue());
            if (want < 8)
                return;

            // Trigger on a rising zero-crossing so a steady tone stands still
            // instead of sliding across the screen. Search only the part of the
            // ring we are not about to draw, and fall back to "no trigger"
            // rather than showing nothing.
            int start = have - want;
            for (int i = have - want; i-- > 1;)
                if (ring[(size_t) i - 1] <= 0.0f && ring[(size_t) i] > 0.0f)
                {
                    start = i;
                    break;
                }

            juce::Path trace;
            float peak = 0.0f;
            for (int i = 0; i < want; ++i)
            {
                const float v = juce::jlimit (-1.0f, 1.0f, ring[(size_t) (start + i)]);
                peak = juce::jmax (peak, std::abs (v));
                const float x = r.getX() + r.getWidth() * (float) i / (float) (want - 1);
                const float y = r.getCentreY() - v * r.getHeight() * 0.47f;
                if (i == 0) trace.startNewSubPath (x, y);
                else        trace.lineTo (x, y);
            }

            // Red once anything touches full scale - the scope should say
            // "clipping" in the same language as the meters.
            const auto traceColour = peak >= 0.999f ? c::rec : c::accent2;
            g.setColour (traceColour.withAlpha (0.18f));
            g.strokePath (trace, juce::PathStrokeType (3.8f));
            g.setColour (traceColour);
            g.strokePath (trace, juce::PathStrokeType (1.2f));

            g.setColour (c::faint);
            g.setFont (theme::type::caption());
            g.drawText (juce::String (want) + " samples  -  "
                            + juce::String (1000.0 * want / juce::jmax (1.0, engine.getSampleRate()), 1)
                            + " ms",
                        r.reduced (6.0f), juce::Justification::topRight);

            g.setColour (c::accent2.withAlpha (0.72f));
            g.setFont (theme::type::meta());
            g.drawText ("MASTER  /  RISING TRIGGER", r.reduced (6.0f),
                        juce::Justification::topLeft);
        }

    private:
        void timerCallback() override { repaint(); }

        PlaybackEngine& engine;
        std::vector<float> ring;
        juce::Slider zoomSlider;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ScopePanel)
    };
}
