#include "Delay.h"
#include "DelayEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;
    static constexpr double kMaxDelaySeconds = 2.0;

    APVTS::ParameterLayout DelayProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "time", 1 }, "Time",
                   NormalisableRange<float> (1.0f, 2000.0f, 1.0f, 0.4f), 350.0f));  // ms, skewed
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "feedback", 1 }, "Feedback",
                   NormalisableRange<float> (0.0f, 0.95f, 0.001f), 0.35f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "tone", 1 }, "Tone",
                   NormalisableRange<float> (500.0f, 18000.0f, 1.0f, 0.3f), 6000.0f)); // Hz
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.3f));
        // Multitap. Taps land at 1/N, 2/N ... of the delay time, so raising the
        // count subdivides the SAME echo rather than moving it - the rhythm you
        // dialled in stays where it was. 1 tap is the default, which is exactly
        // the old behaviour, so every existing state and preset is unchanged.
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "taps", 1 }, "Taps",
                   NormalisableRange<float> (1.0f, 4.0f, 1.0f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "tapmix", 1 }, "Tap Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.6f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "spread", 1 }, "Spread",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.5f));
        return l;
    }

    DelayProcessor::DelayProcessor()
        : PluginBase ("Dish Soap Delay", layout(), false)
    {
        timeParam = apvts.getRawParameterValue ("time");
        fbParam   = apvts.getRawParameterValue ("feedback");
        mixParam  = apvts.getRawParameterValue ("mix");
        toneParam = apvts.getRawParameterValue ("tone");
        tapsParam   = apvts.getRawParameterValue ("taps");
        tapMixParam = apvts.getRawParameterValue ("tapmix");
        spreadParam = apvts.getRawParameterValue ("spread");
        tailSeconds = (float) kMaxDelaySeconds;   // for host tail handling

        factoryPresets = {
            { "Init",          { { "time", 350.0f }, { "feedback", 0.30f }, { "tone", 8000.0f },  { "mix", 0.25f } } },
            // ── Short ──
            { "Slapback",      { { "time", 110.0f }, { "feedback", 0.15f }, { "tone", 7000.0f },  { "mix", 0.30f } } },
            { "Doubler",       { { "time", 45.0f },  { "feedback", 0.05f }, { "tone", 10000.0f }, { "mix", 0.35f } } },
            { "Rockabilly",    { { "time", 140.0f }, { "feedback", 0.28f }, { "tone", 5500.0f },  { "mix", 0.32f } } },
            // ── Rhythmic ──
            { "Eighth",        { { "time", 250.0f }, { "feedback", 0.35f }, { "tone", 7000.0f },  { "mix", 0.30f } } },
            { "Quarter",       { { "time", 500.0f }, { "feedback", 0.40f }, { "tone", 6000.0f },  { "mix", 0.35f } } },
            { "Dotted Eighth", { { "time", 375.0f }, { "feedback", 0.38f }, { "tone", 7500.0f },  { "mix", 0.32f } } },
            // ── Long / character ──
            { "Dub Echo",      { { "time", 420.0f }, { "feedback", 0.78f }, { "tone", 3000.0f },  { "mix", 0.45f } } },
            { "Ambient",       { { "time", 700.0f }, { "feedback", 0.60f }, { "tone", 9000.0f },  { "mix", 0.50f } } },
            { "Dark Repeats",  { { "time", 560.0f }, { "feedback", 0.66f }, { "tone", 2200.0f },  { "mix", 0.40f } } },
            { "Vocal Throw",   { { "time", 480.0f }, { "feedback", 0.22f }, { "tone", 6500.0f },  { "mix", 0.28f } } },
            // -- Multitap --
            { "Triplet Taps",  { { "time", 600.0f }, { "feedback", 0.25f }, { "tone", 7000.0f },  { "mix", 0.34f },
                                 { "taps", 3.0f }, { "tapmix", 0.7f }, { "spread", 0.6f } } },
            { "Ping Cascade",  { { "time", 500.0f }, { "feedback", 0.40f }, { "tone", 5000.0f },  { "mix", 0.40f },
                                 { "taps", 4.0f }, { "tapmix", 0.55f }, { "spread", 0.85f } } },
            { "Wide Doubles",  { { "time", 320.0f }, { "feedback", 0.12f }, { "tone", 9000.0f },  { "mix", 0.30f },
                                 { "taps", 2.0f }, { "tapmix", 0.8f },  { "spread", 0.7f } } },
        };
    }

    juce::AudioProcessorEditor* DelayProcessor::createEditor() { return new DelayEditor (*this); }

    void DelayProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        feedbackTail.reset();
        const int maxSamples = (int) (kMaxDelaySeconds * sr) + 1;
        for (auto& line : lines) { line.prepare (maxSamples); line.reset(); }
        toneState = { 0.0f, 0.0f };

        delaySamples.reset (sr, 0.05);   // slow so time sweeps glide
        feedback.reset (sr, 0.01);
        mix.reset (sr, 0.01);
        delaySamples.setCurrentAndTargetValue ((float) (timeParam->load() * 0.001 * sr));
    }

    void DelayProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        feedbackTail.observe (2, fbParam->load());

        delaySamples.setTargetValue ((float) (timeParam->load() * 0.001 * sr));
        feedback.setTargetValue (fbParam->load());
        mix.setTargetValue (mixParam->load());

        // One-pole lowpass coefficient for the feedback tone control.
        const float fc = toneParam->load();
        const float lpCoeff = 1.0f - std::exp (-2.0f * juce::MathConstants<float>::pi
                                               * fc / (float) sr);

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = juce::jmin (buffer.getNumChannels(), (int) lines.size());

        // Multitap, read once per block: these are structural choices, not
        // things you sweep, so per-sample smoothing would buy nothing.
        const int   taps   = juce::jlimit (1, 4, (int) std::lround (tapsParam->load()));
        const float tapMix = tapMixParam->load();
        const float spread = spreadParam->load();
        const bool  stereo = numChannels >= 2;

        for (int n = 0; n < numSamples; ++n)
        {
            const float dly = delaySamples.getNextValue();
            const float fb  = feedback.getNextValue();
            const float m   = mix.getNextValue();

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float in  = buffer.getSample (ch, n);
                float out = lines[(size_t) ch].read (dly);

                // Feedback stays on the LAST tap only, so adding taps
                // subdivides the echo without also multiplying the regeneration
                // into a runaway.
                toneState[(size_t) ch] += lpCoeff * (out - toneState[(size_t) ch]);
                lines[(size_t) ch].write (in + toneState[(size_t) ch] * fb);

                // Earlier taps: quieter the earlier they are, and alternately
                // pushed to one side so a subdivided echo opens up instead of
                // piling into the middle.
                for (int k = 1; k < taps; ++k)
                {
                    const float t = lines[(size_t) ch].read (dly * (float) k / (float) taps);
                    float g = tapMix * (float) k / (float) taps;
                    if (stereo)
                    {
                        // Odd taps favour the left, even the right; spread=0
                        // leaves them centred.
                        const bool favoursLeft = (k % 2) == 1;
                        const bool thisSide    = (ch == 0) == favoursLeft;
                        g *= thisSide ? 1.0f : (1.0f - spread);
                    }
                    out += t * g;
                }

                buffer.setSample (ch, n, in * (1.0f - m) + out * m);
            }
        }
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::DelayProcessor();
}
#endif
