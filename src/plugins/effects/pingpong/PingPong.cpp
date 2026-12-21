#include "PingPong.h"
#include "PingPongEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout PingPongProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "time", 1 }, "Time",
                   NormalisableRange<float> (20.0f, 1500.0f, 1.0f, 0.4f), 350.0f));   // ms
        l.add (std::make_unique<AudioParameterBool> (
                   ParameterID { "sync", 1 }, "Sync", false));
        l.add (std::make_unique<AudioParameterChoice> (
                   ParameterID { "division", 1 }, "Division",
                   StringArray { "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16", "1/16T" }, 6));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "feedback", 1 }, "Feedback",
                   NormalisableRange<float> (0.0f, 0.95f, 0.001f), 0.45f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "tone", 1 }, "Tone",
                   NormalisableRange<float> (500.0f, 18000.0f, 1.0f, 0.4f), 7000.0f));   // feedback LP
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "cut", 1 }, "Low Cut",
                   NormalisableRange<float> (20.0f, 2000.0f, 1.0f, 0.4f), 120.0f));      // feedback HP
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "width", 1 }, "Width",
                   NormalisableRange<float> (0.0f, 2.0f, 0.001f), 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "duck", 1 }, "Duck",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        l.add (std::make_unique<AudioParameterFloat> (
                   ParameterID { "mix", 1 }, "Mix",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.35f));
        return l;
    }

    PingPongProcessor::PingPongProcessor()
        : PluginBase ("Dish Soap Ping-Pong", layout(), false)
    {
        timeParam     = apvts.getRawParameterValue ("time");
        syncParam     = apvts.getRawParameterValue ("sync");
        divisionParam = apvts.getRawParameterValue ("division");
        fbParam       = apvts.getRawParameterValue ("feedback");
        toneParam     = apvts.getRawParameterValue ("tone");
        cutParam      = apvts.getRawParameterValue ("cut");
        widthParam    = apvts.getRawParameterValue ("width");
        duckParam     = apvts.getRawParameterValue ("duck");
        mixParam      = apvts.getRawParameterValue ("mix");

        factoryPresets = {
            { "Eighths",   { { "time", 250.0f }, { "sync", 1.0f }, { "division", 6.0f }, { "feedback", 0.4f },  { "tone", 8000.0f }, { "cut", 120.0f }, { "width", 1.0f }, { "duck", 0.0f }, { "mix", 0.35f } } },
            { "Dub Tape",  { { "time", 420.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.72f }, { "tone", 3500.0f }, { "cut", 250.0f }, { "width", 1.2f }, { "duck", 0.0f }, { "mix", 0.45f } } },
            { "Wide 1/4",  { { "time", 500.0f }, { "sync", 1.0f }, { "division", 3.0f }, { "feedback", 0.5f },  { "tone", 9000.0f }, { "cut", 100.0f }, { "width", 1.5f }, { "duck", 0.0f }, { "mix", 0.4f } } },
            { "Slapback",  { { "time", 110.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.2f },  { "tone", 7000.0f }, { "cut", 150.0f }, { "width", 0.8f }, { "duck", 0.0f }, { "mix", 0.3f } } },
            { "Ducked Vox",{ { "time", 380.0f }, { "sync", 1.0f }, { "division", 6.0f }, { "feedback", 0.55f }, { "tone", 6000.0f }, { "cut", 180.0f }, { "width", 1.1f }, { "duck", 0.7f }, { "mix", 0.4f } } },
            { "Init",      { { "time", 300.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.35f }, { "tone", 8000.0f }, { "cut", 120.0f }, { "width", 1.0f }, { "duck", 0.0f }, { "mix", 0.30f } } },
            // -- Rhythmic --
            { "Dotted Wide",{ { "time", 375.0f },{ "sync", 1.0f }, { "division", 5.0f }, { "feedback", 0.45f }, { "tone", 8500.0f }, { "cut", 140.0f }, { "width", 1.4f }, { "duck", 0.0f }, { "mix", 0.35f } } },
            { "Sixteenths",{ { "time", 125.0f }, { "sync", 1.0f }, { "division", 8.0f }, { "feedback", 0.3f },  { "tone", 7000.0f }, { "cut", 200.0f }, { "width", 1.2f }, { "duck", 0.0f }, { "mix", 0.25f } } },
            { "Half Note", { { "time", 1000.0f },{ "sync", 1.0f }, { "division", 1.0f }, { "feedback", 0.5f },  { "tone", 7500.0f }, { "cut", 120.0f }, { "width", 1.3f }, { "duck", 0.0f }, { "mix", 0.35f } } },
            // -- Ambience --
            { "Airy Trails",{ { "time", 620.0f },{ "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.62f }, { "tone", 11000.0f },{ "cut", 300.0f }, { "width", 1.5f }, { "duck", 0.0f }, { "mix", 0.4f } } },
            { "Dark Bounce",{ { "time", 450.0f },{ "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.6f },  { "tone", 2800.0f }, { "cut", 220.0f }, { "width", 1.2f }, { "duck", 0.0f }, { "mix", 0.4f } } },
            // -- Ducked --
            { "Ducked Lead",{ { "time", 300.0f },{ "sync", 1.0f }, { "division", 6.0f }, { "feedback", 0.5f },  { "tone", 8000.0f }, { "cut", 160.0f }, { "width", 1.3f }, { "duck", 0.5f }, { "mix", 0.38f } } },
            { "Duck Wash", { { "time", 700.0f }, { "sync", 0.0f }, { "division", 6.0f }, { "feedback", 0.7f },  { "tone", 6000.0f }, { "cut", 250.0f }, { "width", 1.5f }, { "duck", 0.85f },{ "mix", 0.5f } } },
        };
    }

    juce::AudioProcessorEditor* PingPongProcessor::createEditor() { return new PingPongEditor (*this); }

    void PingPongProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        feedbackTail.reset();
        const int maxDelay = (int) (1.6 * sr) + 4;
        delayL.prepare (maxDelay); delayL.reset();
        delayR.prepare (maxDelay); delayR.reset();
        for (auto* f : { &lpL, &lpR, &hpL, &hpR }) f->reset();
        lastTone = lastCut = -1.0f;
        duckEnv.prepare (sampleRate); duckEnv.reset(); duckEnv.setTimes (5.0f, 150.0f);
        mixSmooth.reset  (sampleRate, 0.02); mixSmooth.setCurrentAndTargetValue  (mixParam->load());
        fbSmooth.reset   (sampleRate, 0.02); fbSmooth.setCurrentAndTargetValue   (fbParam->load());
        timeSmooth.reset (sampleRate, 0.05);
        timeSmooth.setCurrentAndTargetValue (juce::jlimit (5.0f, 1500.0f, timeParam->load()) * 0.001f * (float) sr);
    }

    void PingPongProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        feedbackTail.observe (1.5, fbParam->load());

        // Delay time: free (ms) or tempo-synced.
        float timeMs = timeParam->load();
        if (syncParam->load() > 0.5f)
        {
            double bpm = 120.0;
            if (auto* ph = getPlayHead())
                if (auto pos = ph->getPosition())
                    if (auto b = pos->getBpm())
                        bpm = *b;
            timeMs = beatsForDivision ((int) divisionParam->load()) * (float) (60000.0 / juce::jmax (1.0, bpm));
        }
        timeMs = juce::jlimit (5.0f, 1500.0f, timeMs);
        uiTimeMs.store (timeMs, std::memory_order_relaxed);
        timeSmooth.setTargetValue (timeMs * 0.001f * (float) sr);

        mixSmooth.setTargetValue (mixParam->load());
        fbSmooth.setTargetValue (fbParam->load());

        const float tone = toneParam->load();
        const float cut  = cutParam->load();
        if (std::abs (tone - lastTone) > 0.5f) { lpL.makeLowpass (sr, tone, 0.707f); lpR.makeLowpass (sr, tone, 0.707f); lastTone = tone; }
        if (std::abs (cut  - lastCut)  > 0.5f) { hpL.makeHighpass (sr, cut, 0.707f); hpR.makeHighpass (sr, cut, 0.707f); lastCut  = cut; }

        const float width = widthParam->load();
        const float duck  = duckParam->load();

        const int numSamples  = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        const bool stereo     = numChannels >= 2;

        for (int n = 0; n < numSamples; ++n)
        {
            const float mix = mixSmooth.getNextValue();
            const float fb  = fbSmooth.getNextValue();
            const float t   = timeSmooth.getNextValue();

            const float inL = buffer.getSample (0, n);
            const float inR = stereo ? buffer.getSample (1, n) : inL;

            // Filtered taps (feedback tone shaping).
            const float dL = hpL.process (lpL.process (delayL.read (t)));
            const float dR = hpR.process (lpR.process (delayR.read (t)));

            // The bounce. The sound goes into the left line only, and each
            // line feeds the other, so the first echo is on the left, the
            // second on the right, and so on, wherever the source sits. (With
            // each side feeding its own line, a centred source kept both
            // lines identical and every echo stayed in the middle.)
            delayL.write (0.5f * (inL + inR) + dR * fb);
            delayR.write (dL * fb);

            // Wet with stereo width.
            const float m = 0.5f * (dL + dR), s = 0.5f * (dL - dR) * width;
            float wetL = m + s, wetR = m - s;

            // Ducking: pull the wet down while dry is present.
            if (duck > 0.0f)
            {
                const float env = duckEnv.process (0.5f * (std::abs (inL) + std::abs (inR)));
                const float dgain = 1.0f - duck * juce::jlimit (0.0f, 1.0f, env * 3.0f);
                wetL *= dgain; wetR *= dgain;
            }

            if (stereo)
            {
                buffer.setSample (0, n, inL * (1.0f - mix) + wetL * mix);
                buffer.setSample (1, n, inR * (1.0f - mix) + wetR * mix);
            }
            else
            {
                // Sum both ping-pong taps on mono outputs so even echoes are never dropped.
                buffer.setSample (0, n, inL * (1.0f - mix) + 0.5f * (wetL + wetR) * mix);
            }
        }
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::PingPongProcessor();
}
#endif
