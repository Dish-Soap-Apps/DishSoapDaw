#include "FilterLab.h"
#include "FilterLabEditor.h"
#include "dsp/Lfo.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout FilterLabProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        NormalisableRange<float> cutoffRange (30.0f, 20000.0f, 0.1f);
        cutoffRange.setSkewForCentre (1000.0f);
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "cutoff", 1 }, "Cutoff", cutoffRange, 1200.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "resonance", 1 }, "Resonance",
            NormalisableRange<float> (0.0f, 0.97f, 0.001f), 0.22f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "morph", 1 }, "Filter Morph",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "drive", 1 }, "Filter Drive",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.12f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "envAmount", 1 }, "Envelope Octaves",
            NormalisableRange<float> (-6.0f, 6.0f, 0.01f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "envAttack", 1 }, "Envelope Attack",
            NormalisableRange<float> (0.5f, 200.0f, 0.1f, 0.36f), 8.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "envRelease", 1 }, "Envelope Release",
            NormalisableRange<float> (8.0f, 2000.0f, 1.0f, 0.36f), 180.0f));
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "detector", 1 }, "Envelope Source",
            StringArray { "Input", "Sidechain" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "lfoRate", 1 }, "LFO Rate",
            NormalisableRange<float> (0.02f, 20.0f, 0.001f, 0.35f), 0.35f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "lfoDepth", 1 }, "LFO Octaves",
            NormalisableRange<float> (0.0f, 6.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "lfoShape", 1 }, "LFO Shape",
            StringArray { "Sine", "Triangle", "Saw", "Square", "Random" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (
            ParameterID { "stepRate", 1 }, "Step Rate",
            StringArray { "1/4", "1/8", "1/16", "1/16T", "1/32" }, 2));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "stepDepth", 1 }, "Step Octaves",
            NormalisableRange<float> (0.0f, 6.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "stepSmooth", 1 }, "Step Glide",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.08f));
        for (int step = 0; step < stepCount; ++step)
            result.add (std::make_unique<AudioParameterFloat> (
                ParameterID { "step" + String (step + 1), 1 }, "Step " + String (step + 1),
                NormalisableRange<float> (-1.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "comb", 1 }, "Comb Blend",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "combTune", 1 }, "Comb Tune",
            NormalisableRange<float> (-24.0f, 24.0f, 0.01f), 0.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "combDamp", 1 }, "Comb Damping",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.28f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "stereo", 1 }, "Stereo Motion",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.25f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        result.add (std::make_unique<AudioParameterFloat> (
            ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-18.0f, 6.0f, 0.1f), -1.0f));
        return result;
    }

    FilterLabProcessor::FilterLabProcessor()
        : PluginBase ("Dish Soap Filter Lab", layout(), false, true)
    {
        cutoffParam = apvts.getRawParameterValue ("cutoff");
        resonanceParam = apvts.getRawParameterValue ("resonance");
        morphParam = apvts.getRawParameterValue ("morph");
        driveParam = apvts.getRawParameterValue ("drive");
        envAmountParam = apvts.getRawParameterValue ("envAmount");
        envAttackParam = apvts.getRawParameterValue ("envAttack");
        envReleaseParam = apvts.getRawParameterValue ("envRelease");
        detectorParam = apvts.getRawParameterValue ("detector");
        lfoRateParam = apvts.getRawParameterValue ("lfoRate");
        lfoDepthParam = apvts.getRawParameterValue ("lfoDepth");
        lfoShapeParam = apvts.getRawParameterValue ("lfoShape");
        stepRateParam = apvts.getRawParameterValue ("stepRate");
        stepDepthParam = apvts.getRawParameterValue ("stepDepth");
        stepSmoothParam = apvts.getRawParameterValue ("stepSmooth");
        for (int step = 0; step < stepCount; ++step)
            stepParams[(size_t) step] = apvts.getRawParameterValue ("step" + juce::String (step + 1));
        combParam = apvts.getRawParameterValue ("comb");
        combTuneParam = apvts.getRawParameterValue ("combTune");
        combDampParam = apvts.getRawParameterValue ("combDamp");
        stereoParam = apvts.getRawParameterValue ("stereo");
        mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output");
        tailSeconds = 2.0f;

        auto p = [] (const char* name, float cutoff, float resonance, float morph, float drive,
                     float env, float lfoRate, float lfoDepth, float lfoShape,
                     float stepRate, float stepDepth, float stepGlide,
                     std::array<float, stepCount> steps, float comb, float combTune,
                     float combDamp, float stereo, float mix, float output, float detector = 0.0f)
        {
            FactoryPreset preset { name, {
                { "cutoff", cutoff }, { "resonance", resonance }, { "morph", morph },
                { "drive", drive }, { "envAmount", env }, { "envAttack", 8.0f },
                { "envRelease", 180.0f }, { "detector", detector },
                { "lfoRate", lfoRate }, { "lfoDepth", lfoDepth }, { "lfoShape", lfoShape },
                { "stepRate", stepRate }, { "stepDepth", stepDepth }, { "stepSmooth", stepGlide },
                { "comb", comb }, { "combTune", combTune }, { "combDamp", combDamp },
                { "stereo", stereo }, { "mix", mix }, { "output", output }
            } };
            for (int step = 0; step < stepCount; ++step)
                preset.values.emplace_back ("step" + juce::String (step + 1), steps[(size_t) step]);
            return preset;
        };

        using Steps = std::array<float, stepCount>;
        const Steps flat { 0, 0, 0, 0, 0, 0, 0, 0 };
        factoryPresets = {
            p ("Init",              1200, .22f, .00f, .12f,  0.0f, .35f, .0f, 0, 2, .0f, .08f, flat,                            .00f,   0, .28f, .25f, 1.0f, -2.1f),
            p ("Silk Lowpass",      2800, .18f, .00f, .08f,  0.0f, .20f, .0f, 0, 2, .0f, .10f, flat,                            .00f,   0, .30f, .10f, 1.0f, -1.2f),
            p ("Vowel Band",        1150, .54f, .50f, .18f,  1.2f, .40f, .2f, 0, 2, .0f, .10f, flat,                            .08f,   0, .42f, .22f, .60f,  6.0f),
            p ("Air Highpass",       720, .20f, 1.00f, .10f,  0.0f, .25f, .0f, 0, 2, .0f, .10f, flat,                            .00f,   0, .30f, .18f, .55f,  6.0f),
            p ("Rubber Envelope",    180, .66f, .08f, .36f,  4.2f, .20f, .0f, 0, 2, .0f, .10f, flat,                            .12f, -12, .55f, .16f, 1.0f, -4.3f),
            p ("Inverse Pluck",     4200, .48f, .12f, .22f, -4.6f, .20f, .0f, 0, 2, .0f, .10f, flat,                            .00f,   0, .40f, .12f, 1.0f, -2.0f),
            p ("Sidechain Mouth",    260, .62f, .42f, .30f,  4.8f, .20f, .0f, 0, 2, .0f, .10f, flat,                            .06f,   0, .48f, .22f, 1.0f,  0.0f, 1),
            p ("Slow Liquid",        680, .40f, .16f, .18f,  0.5f, .08f, 3.2f, 0, 2, .0f, .10f, flat,                            .10f,   0, .56f, .68f, 1.0f,  0.0f),
            p ("Triangle Sweep",     430, .52f, .06f, .22f,  0.0f, .32f, 4.4f, 1, 2, .0f, .10f, flat,                            .00f,   0, .35f, .45f, 1.0f, -1.5f),
            p ("Random Bubbles",    1050, .44f, .38f, .16f,  0.0f, 1.10f, 2.8f, 4, 2, .0f, .10f, flat,                            .18f,  12, .60f, .82f, .70f,  4.0f),
            p ("Stereo Siren",       340, .72f, .64f, .28f,  0.0f, .18f, 5.0f, 0, 2, .0f, .10f, flat,                            .10f,   7, .40f, 1.0f, .70f,  3.0f),
            p ("Square Chopper",     520, .38f, .08f, .24f,  0.0f, 3.60f, 3.6f, 3, 2, .0f, .10f, flat,                            .00f,   0, .40f, .15f, 1.0f, -0.3f),
            p ("Eight Step Acid",    190, .78f, .04f, .48f,  1.2f, .20f, .0f, 0, 2, 4.8f, .06f, Steps {-.6f,.1f,.8f,-.2f,.5f,-.8f,.3f,1}, .08f, 0, .38f, .18f, 1.0f, -4.2f),
            p ("Stepping Stones",    410, .46f, .28f, .20f,  0.0f, .20f, .0f, 0, 1, 3.2f, .20f, Steps {0,.5f,-.3f,.8f,.2f,-.7f,.4f,-.1f}, .16f, 7, .52f, .48f, .75f,  2.2f),
            p ("Glide Sequence",     280, .58f, .10f, .24f,  0.5f, .20f, .0f, 0, 2, 4.0f, .82f, Steps {-1,-.2f,.6f,.1f,.9f,.3f,-.5f,.4f}, .12f, 0, .44f, .70f, 1.0f, -0.5f),
            p ("Polymetric Glass",   880, .68f, .48f, .18f,  0.0f, .13f, 1.8f, 1, 3, 3.6f, .35f, Steps {.2f,.9f,-.4f,.6f,-.8f,.1f,.7f,-.2f}, .42f, 12, .72f, .88f, .65f,  5.5f),
            p ("Comb Strings",       460, .82f, .18f, .22f,  0.8f, .17f, .4f, 0, 2, .0f, .10f, flat,                            .76f,  12, .54f, .36f, 1.0f, -0.5f),
            p ("Subharmonic Pipe",   180, .86f, .02f, .34f,  1.8f, .10f, .6f, 0, 2, .0f, .10f, flat,                            .88f, -12, .78f, .18f, 1.0f, -11.0f),
            p ("Metallic Canal",    1420, .74f, .52f, .38f,  0.0f, .43f, 1.5f, 2, 2, 1.8f, .12f, Steps {.6f,-.4f,.8f,-.7f,.2f,.9f,-.2f,.4f}, .72f, 19, .22f, .74f, .65f,  4.4f),
            p ("Hollow Fifths",      360, .80f, .34f, .26f,  0.6f, .11f, 1.1f, 0, 2, .0f, .10f, flat,                            .82f,   7, .66f, .58f, .80f,  2.1f),
            p ("Talking Machine",    310, .70f, .12f, .42f,  3.8f, .72f, 1.7f, 1, 2, 2.4f, .42f, Steps {-1,.2f,.8f,-.4f,.5f,-.7f,1,.1f}, .30f, 0, .50f, .62f, 1.0f, -2.5f),
            p ("Neon Drain",        3600, .88f, .86f, .52f, -2.6f, .24f, 4.2f, 2, 3, 2.6f, .18f, Steps {.8f,-.7f,.5f,-.2f,1,-.5f,.2f,-.9f}, .38f, -5, .30f, .92f, 1.0f, -0.5f),
            p ("Feedback Aquarium",  520, .94f, .44f, .58f,  2.2f, .09f, 3.8f, 4, 4, 3.1f, .65f, Steps {-1,.7f,-.4f,1,.1f,-.8f,.5f,-.2f}, .92f, 5, .34f, 1.0f, 1.0f, -12.2f),
            p ("Laboratory Failure",  90, .97f, .72f, .86f,  6.0f, 8.20f, 6.0f, 4, 4, 6.0f, .05f, Steps {1,-1,.8f,-.8f,.6f,-.6f,.4f,-.4f}, 1.0f, 24, .0f, 1.0f, 1.0f, -7.0f)
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    float FilterLabProcessor::MorphFilter::process (
        float input, float cutoff, float resonance, float morph) noexcept
    {
        cutoff = juce::jlimit (20.0f, (float) sampleRate * 0.45f, cutoff);
        resonance = juce::jlimit (0.0f, 0.97f, resonance);
        const float g = std::tan (juce::MathConstants<float>::pi * cutoff / (float) sampleRate);
        const float k = 2.0f - resonance * 1.92f;
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;
        const float v3 = input - ic2;
        const float band = a1 * ic1 + a2 * v3;
        const float low = ic2 + a2 * ic1 + a3 * v3;
        const float high = input - k * band - low;
        ic1 = 2.0f * band - ic1;
        ic2 = 2.0f * low - ic2;
        morph = juce::jlimit (0.0f, 1.0f, morph);
        return morph < 0.5f ? juce::jmap (morph * 2.0f, low, band)
                            : juce::jmap ((morph - 0.5f) * 2.0f, band, high);
    }

    double FilterLabProcessor::beatsForStepRate (int index) noexcept
    {
        constexpr std::array<double, 5> beats { 1.0, 0.5, 0.25, 1.0 / 6.0, 0.125 };
        return beats[(size_t) juce::jlimit (0, 4, index)];
    }

    float FilterLabProcessor::protect (float sample) noexcept
    {
        if (! std::isfinite (sample)) return 0.0f;
        const float magnitude = std::abs (sample);
        if (magnitude <= 0.98f) return sample;
        return std::copysign (0.98f + 0.02f * (1.0f - std::exp (-(magnitude - 0.98f) * 4.0f)), sample);
    }

    void FilterLabProcessor::resetSmoother (
        juce::SmoothedValue<float>& smoother, float value, double seconds)
    {
        smoother.reset (sr, seconds);
        smoother.setCurrentAndTargetValue (value);
    }

    void FilterLabProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = juce::jmax (8000.0, sampleRate);
        lfoPhase = stepPhase = 0.0;
        for (auto& filter : filters) { filter.setSampleRate (sr); filter.reset(); }
        for (auto& delay : combDelay) delay.prepare ((int) std::ceil (sr / 24.0) + 16);
        combDampingState.fill (0.0f);
        dcInput.fill (0.0f);
        dcOutput.fill (0.0f);
        envelopeFollower.prepare (sr);
        envelopeFollower.setTimes (envAttackParam->load(), envReleaseParam->load());

        resetSmoother (cutoffSmooth, cutoffParam->load(), 0.025);
        resetSmoother (resonanceSmooth, resonanceParam->load(), 0.025);
        resetSmoother (morphSmooth, morphParam->load(), 0.025);
        resetSmoother (driveSmooth, driveParam->load(), 0.02);
        resetSmoother (envAmountSmooth, envAmountParam->load(), 0.03);
        resetSmoother (lfoDepthSmooth, lfoDepthParam->load(), 0.03);
        resetSmoother (stepDepthSmooth, stepDepthParam->load(), 0.03);
        resetSmoother (stepSmoothSmooth, stepSmoothParam->load(), 0.03);
        resetSmoother (combSmooth, combParam->load(), 0.03);
        resetSmoother (combTuneSmooth, combTuneParam->load(), 0.03);
        resetSmoother (combDampSmooth, combDampParam->load(), 0.03);
        resetSmoother (stereoSmooth, stereoParam->load(), 0.04);
        resetSmoother (mixSmooth, mixParam->load(), 0.02);
        resetSmoother (outputSmooth, juce::Decibels::decibelsToGain (outputParam->load()), 0.02);
    }

    void FilterLabProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        auto main = getBusBuffer (buffer, false, 0);
        auto side = getBusCount (true) > 1 ? getBusBuffer (buffer, true, 1)
                                           : juce::AudioBuffer<float>();
        const bool externalAvailable = side.getNumChannels() > 0;
        const bool requestExternal = detectorParam->load() > 0.5f;
        const bool useExternal = requestExternal && externalAvailable;
        uiExternalSidechain.store (useExternal, std::memory_order_relaxed);
        const int channels = juce::jmin (2, main.getNumChannels());
        if (channels == 0) return;

        cutoffSmooth.setTargetValue (cutoffParam->load());
        resonanceSmooth.setTargetValue (resonanceParam->load());
        morphSmooth.setTargetValue (morphParam->load());
        driveSmooth.setTargetValue (driveParam->load());
        envAmountSmooth.setTargetValue (envAmountParam->load());
        lfoDepthSmooth.setTargetValue (lfoDepthParam->load());
        stepDepthSmooth.setTargetValue (stepDepthParam->load());
        stepSmoothSmooth.setTargetValue (stepSmoothParam->load());
        combSmooth.setTargetValue (combParam->load());
        combTuneSmooth.setTargetValue (combTuneParam->load());
        combDampSmooth.setTargetValue (combDampParam->load());
        stereoSmooth.setTargetValue (stereoParam->load());
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));
        envelopeFollower.setTimes (envAttackParam->load(), envReleaseParam->load());

        double bpm = 120.0;
        std::optional<double> songPpq;
        if (auto* playHead = getPlayHead())
            if (auto position = playHead->getPosition())
            {
                if (auto hostBpm = position->getBpm()) bpm = *hostBpm;
                if (const auto ppq = position->getPpqPosition(); ppq && position->getIsPlaying()
                    && std::isfinite (*ppq) && std::abs (*ppq) < 1.0e9)
                    songPpq = *ppq;
            }
        bpm = juce::jlimit (20.0, 400.0, bpm);
        const double stepBeats = beatsForStepRate ((int) std::round (stepRateParam->load()));
        const double stepFrequency = bpm / 60.0 / stepBeats;
        // While the song plays, step k covers beats [k, k + 1) * stepBeats from
        // beat 0 (like Duck), so the sequence sits on the bar wherever playback
        // starts or loops. Stopped, it runs on from where it was. The LFO has
        // only a free rate in Hz, so it keeps running free.
        if (songPpq)
        {
            stepPhase = *songPpq / stepBeats;
            stepPhase -= std::floor (stepPhase / stepCount) * stepCount;
        }
        const auto lfoShape = static_cast<dsp::LfoShape> (
            juce::jlimit (0, 4, (int) std::round (lfoShapeParam->load())));
        const double lfoRate = juce::jlimit (0.02, 20.0, (double) lfoRateParam->load());
        const float dcCoefficient = std::exp (-2.0f * juce::MathConstants<float>::pi * 8.0f / (float) sr);
        float finalCutoff = cutoffParam->load();
        float finalMorph = morphParam->load();
        float finalEnvelope = 0.0f;
        float finalLfo = 0.0f;
        float finalStep = 0.0f;
        float blockCombEnergy = 0.0f;
        int finalStepIndex = 0;
        float finalEnvOctaves = 0.0f, finalLfoOctaves = 0.0f, finalStepOctaves = 0.0f;   // display only
        float finalCombFrequency = uiCombFrequency.load (std::memory_order_relaxed);

        for (int sample = 0; sample < main.getNumSamples(); ++sample)
        {
            float detectorPeak = 0.0f;
            const auto& detectorBuffer = useExternal ? side : main;
            for (int channel = 0; channel < detectorBuffer.getNumChannels(); ++channel)
                detectorPeak = juce::jmax (detectorPeak, std::abs (
                    detectorBuffer.getSample (channel, sample)));
            const float envelope = juce::jlimit (0.0f, 1.0f,
                envelopeFollower.process (detectorPeak) * 2.5f);

            const float stepPosition = (float) (stepPhase - std::floor (stepPhase));
            const int stepIndex = ((int) std::floor (stepPhase)) % stepCount;
            const int nextStep = (stepIndex + 1) % stepCount;
            const float stepA = stepParams[(size_t) stepIndex]->load();
            const float stepB = stepParams[(size_t) nextStep]->load();
            const float glide = stepSmoothSmooth.getNextValue();
            float stepValue = stepA;
            if (glide > 0.0001f)
            {
                float transition = (stepPosition - (1.0f - glide)) / glide;
                transition = juce::jlimit (0.0f, 1.0f, transition);
                transition = transition * transition * (3.0f - 2.0f * transition);
                stepValue = juce::jmap (transition, stepA, stepB);
            }

            const float lfo = dsp::lfoValueBipolar (lfoShape, lfoPhase);
            const float baseCutoff = cutoffSmooth.getNextValue();
            const float resonance = resonanceSmooth.getNextValue();
            const float morph = morphSmooth.getNextValue();
            const float drive = driveSmooth.getNextValue();
            const float envOctaves = envelope * envAmountSmooth.getNextValue();
            const float lfoOctaves = lfo * lfoDepthSmooth.getNextValue();
            const float stepOctaves = stepValue * stepDepthSmooth.getNextValue();
            const float totalOctaves = juce::jlimit (-8.0f, 8.0f,
                                                      envOctaves + lfoOctaves + stepOctaves);
            const float cutoff = juce::jlimit (25.0f, (float) sr * 0.44f,
                baseCutoff * std::pow (2.0f, totalOctaves));
            const float combBlend = combSmooth.getNextValue();
            const float combTune = combTuneSmooth.getNextValue();
            const float combDamp = combDampSmooth.getNextValue();
            const float stereo = stereoSmooth.getNextValue();
            const float mix = mixSmooth.getNextValue();
            const float output = outputSmooth.getNextValue();
            const float combFrequency = juce::jlimit (28.0f, (float) sr * 0.20f,
                cutoff * std::pow (2.0f, combTune / 12.0f));
            const float combSamples = (float) sr / combFrequency;
            const float dampingCutoff = juce::jlimit (250.0f, (float) sr * 0.42f,
                18000.0f * std::pow (0.035f, combDamp));
            const float dampingAlpha = 1.0f - std::exp (
                -2.0f * juce::MathConstants<float>::pi * dampingCutoff / (float) sr);
            const float feedback = resonance * (0.18f + combBlend * 0.74f);

            for (int channel = 0; channel < channels; ++channel)
            {
                const float dry = main.getSample (channel, sample);
                const float drivenGain = 1.0f + drive * 7.0f;
                const float driven = std::tanh (dry * drivenGain) / (0.82f + 0.18f * drivenGain);
                const float channelSign = channel == 0 ? -1.0f : 1.0f;
                const float channelCutoff = juce::jlimit (25.0f, (float) sr * 0.44f,
                    cutoff * std::pow (2.0f, channelSign * stereo * (0.04f + std::abs (lfo) * 0.11f)));
                const float filtered = filters[(size_t) channel].process (
                    driven, channelCutoff, resonance, morph);
                auto& delay = combDelay[(size_t) channel];
                const float delayed = delay.readCubic (combSamples);
                combDampingState[(size_t) channel] += dampingAlpha
                    * (delayed - combDampingState[(size_t) channel]);
                delay.write (filtered + combDampingState[(size_t) channel] * feedback);
                float wet = juce::jmap (combBlend, filtered, combDampingState[(size_t) channel]);
                const float dcBlocked = wet - dcInput[(size_t) channel]
                    + dcCoefficient * dcOutput[(size_t) channel];
                dcInput[(size_t) channel] = wet;
                dcOutput[(size_t) channel] = dcBlocked;
                wet = dcBlocked;
                blockCombEnergy = juce::jmax (blockCombEnergy, std::abs (combDampingState[(size_t) channel]));
                main.setSample (channel, sample, protect ((dry * (1.0f - mix) + wet * mix) * output));
            }

            lfoPhase += lfoRate / sr;
            stepPhase += stepFrequency / sr;
            if (lfoPhase > 1048576.0) lfoPhase -= std::floor (lfoPhase);
            if (stepPhase > 1048576.0) stepPhase -= std::floor (stepPhase / stepCount) * stepCount;
            finalCutoff = cutoff;
            finalMorph = morph;
            finalEnvelope = envelope;
            finalLfo = lfo;
            finalStep = stepValue;
            finalStepIndex = stepIndex;
            finalEnvOctaves = envOctaves;
            finalLfoOctaves = lfoOctaves;
            finalStepOctaves = stepOctaves;
            finalCombFrequency = combFrequency;
        }

        uiCutoff.store (finalCutoff, std::memory_order_relaxed);
        uiMorph.store (finalMorph, std::memory_order_relaxed);
        uiEnvelope.store (finalEnvelope, std::memory_order_relaxed);
        uiLfo.store (finalLfo, std::memory_order_relaxed);
        uiStep.store (finalStep, std::memory_order_relaxed);
        uiStepIndex.store (finalStepIndex, std::memory_order_relaxed);
        uiEnvOctaves.store (finalEnvOctaves, std::memory_order_relaxed);
        uiLfoOctaves.store (finalLfoOctaves, std::memory_order_relaxed);
        uiStepOctaves.store (finalStepOctaves, std::memory_order_relaxed);
        uiCombFrequency.store (finalCombFrequency, std::memory_order_relaxed);
        const float oldEnergy = uiCombEnergy.load (std::memory_order_relaxed);
        uiCombEnergy.store (juce::jmax (blockCombEnergy, oldEnergy * 0.84f), std::memory_order_relaxed);
    }

    juce::AudioProcessorEditor* FilterLabProcessor::createEditor()
    {
        return new FilterLabEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::FilterLabProcessor();
}
#endif
