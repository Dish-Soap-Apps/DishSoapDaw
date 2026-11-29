#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"
#include "engine/PlaybackEngine.h"
#include "dsp/PitchDetect.h"
#include <vector>

namespace dishsoap
{
    // A tuner, reading the master output. Not a plugin and not a mixer widget:
    // you reach for a tuner between takes, so it is a small window you open,
    // use, and close.
    //
    // It listens to the MASTER because that is what you are already monitoring -
    // arm a track with input monitoring on and play, and the tuner hears it. On
    // a busy mix you solo the track first, which is the same thing you would do
    // to hear it anyway.
    class TunerPanel : public juce::Component,
                       private juce::Timer
    {
    public:
        explicit TunerPanel (PlaybackEngine& e) : engine (e)
        {
            setSize (360, 260);
            buffer.resize (PlaybackEngine::tunerSize);
            setTitle ("Tuner");
            setDescription ("Shows the pitch of what the master is playing, and how many "
                            "cents sharp or flat it is.");
            startTimerHz (12);   // slower than the eye needs; the analysis is not free
        }

        ~TunerPanel() override { stopTimer(); }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            auto r = getLocalBounds().toFloat().reduced (12.0f);

            theme::chrome::studioBed (g, getLocalBounds().toFloat());

            g.setColour (juce::Colours::black.withAlpha (0.34f));
            g.fillRoundedRectangle (r.translated (0.0f, 2.0f), 5.0f);
            g.setGradientFill ({ c::surface2.brighter (0.045f), r.getX(), r.getY(),
                                 c::bg, r.getX(), r.getBottom(), false });
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (c::line);
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);

            const bool have = hz > 0.0f;

            // Note name, big. The whole point of a tuner is readable at arm's
            // length, so this is the largest type in the app.
            g.setColour (have ? c::accent2 : c::faint);
            g.setFont (theme::type::ui (64.0f, true));
            g.drawText (have ? noteName : juce::String ("--"),
                        r.removeFromTop (86.0f), juce::Justification::centred);

            g.setFont (theme::type::mono (13.0f));
            g.setColour (c::dim);
            g.drawText (have ? juce::String (hz, 1) + " Hz" : juce::String ("no clear pitch"),
                        r.removeFromTop (20.0f), juce::Justification::centred);

            // Cents meter: a centre mark and a needle. In tune = the needle sits
            // on the mark and turns green, which is readable without reading.
            auto dial = r.removeFromTop (70.0f).reduced (16.0f, 10.0f);
            g.setGradientFill ({ c::bg, dial.getX(), dial.getY(),
                                 c::surface3, dial.getX(), dial.getBottom(), false });
            g.fillRoundedRectangle (dial, 3.0f);
            g.setColour (c::line);
            g.drawRoundedRectangle (dial.reduced (0.5f), 3.0f, 1.0f);

            const float midX = dial.getCentreX();
            g.setColour (c::line);
            for (int t = -50; t <= 50; t += 10)
            {
                const float x = midX + (float) t / 50.0f * dial.getWidth() * 0.5f;
                const float h = (t % 50 == 0) ? 0.9f : (t == 0 ? 1.0f : 0.45f);
                g.fillRect (x - 0.5f, dial.getCentreY() - dial.getHeight() * 0.5f * h,
                            1.0f, dial.getHeight() * h);
            }
            g.setColour (c::good.withAlpha (0.52f));
            g.fillRect (midX - 1.0f, dial.getY(), 2.0f, dial.getHeight());

            if (have)
            {
                const bool inTune = std::abs (cents) < 5.0f;
                const float x = midX + (float) juce::jlimit (-50.0, 50.0, cents) / 50.0f
                                     * dial.getWidth() * 0.5f;
                g.setColour (juce::Colours::black.withAlpha (0.45f));
                g.fillRoundedRectangle (x - 4.0f, dial.getY() - 2.0f, 8.0f,
                                        dial.getHeight() + 6.0f, 3.0f);
                g.setColour (inTune ? c::good : c::accent2);
                g.fillRoundedRectangle (x - 3.0f, dial.getY() - 3.0f, 6.0f,
                                        dial.getHeight() + 6.0f, 3.0f);
            }

            g.setColour (c::dim);
            g.setFont (theme::type::body());
            g.drawText (have ? (cents >= 0.0 ? "+" : "") + juce::String (cents, 1) + " cents"
                             : juce::String(),
                        r.removeFromTop (20.0f), juce::Justification::centred);

            g.setColour (c::faint);
            g.setFont (theme::type::caption());
            g.drawText ("Listening to the master output", r, juce::Justification::centredTop);
        }

    private:
        void timerCallback() override
        {
            const int n = engine.getTunerSamples (buffer.data(), (int) buffer.size());
            const auto p = dsp::detectPitch (buffer.data(), n, engine.getSampleRate());

            if (p.hz > 0.0f)
            {
                // Light smoothing: a tuner that twitches is harder to use than
                // one that lags slightly, and vibrato should not make it jump.
                hz = hz > 0.0f ? 0.7f * hz + 0.3f * p.hz : p.hz;
                cents = dsp::centsOffNearest (hz);
                const int midi = (int) std::lround (dsp::midiNoteForHz (hz));
                noteName = juce::MidiMessage::getMidiNoteName (midi, true, true, 3);
                quietFrames = 0;
            }
            else if (++quietFrames > 6)   // ~half a second of nothing before we give up
            {
                hz = 0.0f;
            }
            repaint();
        }

        PlaybackEngine& engine;
        std::vector<float> buffer;
        float hz = 0.0f;
        double cents = 0.0;
        juce::String noteName;
        int quietFrames = 0;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TunerPanel)
    };
}
