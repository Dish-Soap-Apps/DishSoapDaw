#include "Flanger.h"
#include "FlangerEditor.h"

#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout FlangerProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "model", 1 }, "Model",
            StringArray { "Vintage BBD", "Tape", "Jet", "Through Zero" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "shape", 1 }, "Sweep Shape",
            StringArray { "Sine", "Triangle", "Parabolic" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "polarity", 1 }, "Polarity",
            StringArray { "Positive", "Negative" }, 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "rate", 1 }, "Rate",
            NormalisableRange<float> (0.01f, 12.0f, 0.001f, 0.35f), 0.24f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "depth", 1 }, "Depth",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.62f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "manual", 1 }, "Manual",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.42f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "feedback", 1 }, "Feedback",
            NormalisableRange<float> (-0.94f, 0.94f, 0.001f), 0.46f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Feedback Tone",
            NormalisableRange<float> (700.0f, 19000.0f, 1.0f, 0.38f), 7200.0f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Path Drive",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "stereo", 1 }, "Stereo Phase",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.38f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Mix",
            NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.50f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-18.0f, 6.0f, 0.1f), -1.0f));
        return result;
    }

    FlangerProcessor::FlangerProcessor()
        : PluginBase ("Dish Soap Flanger", layout(), Kind::effect)
    {
        modelParam = apvts.getRawParameterValue ("model");
        shapeParam = apvts.getRawParameterValue ("shape");
        polarityParam = apvts.getRawParameterValue ("polarity");
        rateParam = apvts.getRawParameterValue ("rate");
        depthParam = apvts.getRawParameterValue ("depth");
        manualParam = apvts.getRawParameterValue ("manual");
        feedbackParam = apvts.getRawParameterValue ("feedback");
        toneParam = apvts.getRawParameterValue ("tone");
        driveParam = apvts.getRawParameterValue ("drive");
        stereoParam = apvts.getRawParameterValue ("stereo");
        mixParam = apvts.getRawParameterValue ("mix");
        outputParam = apvts.getRawParameterValue ("output");
        tailSeconds = 1.0f;

        auto p = [] (const char* name, float model, float shape, float polarity, float rate,
                     float depth, float manual, float feedback, float tone, float drive,
                     float stereo, float mix, float output)
        {
            return FactoryPreset { name, {
                { "model", model }, { "shape", shape }, { "polarity", polarity }, { "rate", rate },
                { "depth", depth }, { "manual", manual }, { "feedback", feedback }, { "tone", tone },
                { "drive", drive }, { "stereo", stereo }, { "mix", mix }, { "output", output }
            } };
        };
        factoryPresets = {
            p ("Init",             0,0,0,.24f,.62f,.42f, .46f,7200,.18f,.38f,.50f,   .4f),
            p ("BBD Velvet",       0,0,0,.13f,.48f,.34f, .28f,4800,.24f,.22f,.46f,  1.8f),
            p ("BBD Electric",     0,1,0,.42f,.76f,.52f, .68f,8500,.36f,.48f,.52f, -3.0f),
            p ("BBD Negative",     0,0,1,.18f,.68f,.40f,-.56f,6200,.30f,.35f,.50f,  1.8f),
            p ("Bucket Brigade",   0,2,0,.08f,.94f,.62f, .82f,3600,.52f,.18f,.56f, -1.8f),
            p ("Clockwork",        0,1,1,2.10f,.38f,.28f,-.34f,9800,.14f,.78f,.42f,  6.0f),
            p ("Tape Feather",     1,0,0,.10f,.42f,.46f, .18f,6800,.28f,.42f,.46f,  5.5f),
            p ("Reel Sweep",       1,0,0,.22f,.82f,.54f, .52f,5400,.46f,.62f,.52f, -1.9f),
            p ("Reverse Reel",     1,1,1,.16f,.74f,.38f,-.48f,4300,.55f,.36f,.50f, -1.8f),
            p ("Worn Capstan",     1,2,0,.055f,1.0f,.66f,.64f,2900,.72f,.74f,.58f, -2.7f),
            p ("Tape Seasick",     1,0,0,.72f,.86f,.72f, .22f,5100,.38f,.92f,.56f,  1.6f),
            p ("Slow Rewind",      1,1,1,.025f,.92f,.22f,-.62f,3900,.62f,.30f,.52f, -2.7f),
            p ("Jet Stream",       2,0,0,.28f,.74f,.38f, .76f,12500,.18f,.28f,.50f,  2.5f),
            p ("Silver Jet",       2,1,0,.52f,.86f,.56f, .88f,16800,.24f,.58f,.54f,  1.2f),
            p ("Negative Jet",     2,0,1,.20f,.78f,.42f,-.82f,11000,.32f,.44f,.50f,  0.8f),
            p ("Jet Oscillator",   2,2,0,1.30f,.96f,.64f, .91f,14200,.48f,.72f,.58f, -0.5f),
            p ("Static Comb",      2,0,0,.01f,.0f,.48f, .84f,15000,.16f,.0f,.50f,  2.7f),
            p ("Stereo Flyby",     2,0,0,.34f,.88f,.48f, .72f,13200,.22f,1.0f,.52f,  0.6f),
            p ("Zero Crossing",    3,0,0,.14f,.78f,.50f, .18f,12000,.08f,.0f,.50f,  5.2f),
            p ("Zero Wide",        3,0,0,.22f,.92f,.50f, .24f,13800,.12f,.86f,.50f,  4.9f),
            p ("Zero Negative",    3,1,1,.11f,.88f,.50f,-.32f,9800,.20f,.52f,.50f,  4.1f),
            p ("Zero Pulse",       3,2,0,.86f,.70f,.56f, .36f,15800,.18f,.68f,.54f,  3.1f),
            p ("Abyss Flange",     3,0,1,.035f,1.0f,.34f,-.72f,2400,.74f,1.0f,.62f, -3.6f),
            p ("Runaway Aircraft", 2,2,0,4.20f,1.0f,.72f, .94f,19000,1.0f,1.0f,.68f, -2.7f)
        };
        jassert (validateFactoryPrograms().wasOk());
    }

    float FlangerProcessor::protect (float sample) noexcept
    {
        if (! std::isfinite (sample)) return 0.0f;
        const float magnitude = std::abs (sample);
        if (magnitude <= .98f) return sample;
        return std::copysign (.98f + .02f * (1.0f - std::exp (-(magnitude - .98f) * 4.0f)), sample);
    }

    float FlangerProcessor::lfo (int shape, double value) noexcept
    {
        value -= std::floor (value);
        if (shape == 1) return 1.0f - 4.0f * std::abs ((float) value - .5f);
        if (shape == 2)
        {
            const float x = (float) value * 2.0f - 1.0f;
            return std::copysign (x * x, x);
        }
        return (float) std::sin (juce::MathConstants<double>::twoPi * value);
    }

    float FlangerProcessor::randomBipolar() noexcept
    {
        randomState ^= randomState << 13; randomState ^= randomState >> 17; randomState ^= randomState << 5;
        return (float) (randomState & 0x00ffffffu) / 8388608.0f - 1.0f;
    }

    void FlangerProcessor::resetSmoother (juce::SmoothedValue<float>& smoother, float value, double seconds)
    {
        smoother.reset (sr, seconds); smoother.setCurrentAndTargetValue (value);
    }

    void FlangerProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr = juce::jmax (8000.0, sampleRate);
        referenceDelay = (int) std::ceil (sr * .0045);
        const int maximumDelay = (int) std::ceil (sr * .025) + referenceDelay + 8;
        for (auto& delay : wetDelay) { delay.prepare (maximumDelay); delay.reset(); }
        for (auto& delay : dryDelay) { delay.prepare (referenceDelay + 8); delay.reset(); }
        for (auto& filter : feedbackTone) filter.reset();
        heldBbd.fill (0); dcInput.fill (0); dcOutput.fill (0); bbdNoisePresence.prepare (sr);
        phase = tapePhase = 0; tapeWander = 0; bbdCounter = 0; randomState = 0x464c4e47u; lastTone = -1; lastToneModel = -1;
        resetSmoother (rateSmooth, rateParam->load(), .04); resetSmoother (depthSmooth, depthParam->load(), .04);
        resetSmoother (manualSmooth, manualParam->load(), .04); resetSmoother (feedbackSmooth, feedbackParam->load(), .025);
        resetSmoother (driveSmooth, driveParam->load(), .025); resetSmoother (stereoSmooth, stereoParam->load(), .04);
        resetSmoother (mixSmooth, mixParam->load(), .025);
        resetSmoother (outputSmooth, juce::Decibels::decibelsToGain (outputParam->load()), .025);
        scopeHop = juce::jmax (1, (int) (sr * scopeSeconds / scopeN)); scopeCounter = 0;
        scopeFilled.store (0, std::memory_order_relaxed);
        setLatencySamples (referenceDelay);
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    void FlangerProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void FlangerProcessor::processWetBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ignoreUnused (midi); juce::ScopedNoDenormals noDenormals;
        auto main = getBusBuffer (buffer, false, 0); const int count = juce::jmin (2, main.getNumChannels());
        if (count == 0) return;
        rateSmooth.setTargetValue (rateParam->load()); depthSmooth.setTargetValue (depthParam->load());
        manualSmooth.setTargetValue (manualParam->load()); feedbackSmooth.setTargetValue (feedbackParam->load());
        driveSmooth.setTargetValue (driveParam->load()); stereoSmooth.setTargetValue (stereoParam->load());
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));
        const int model = juce::jlimit (0, 3, (int) std::round (modelParam->load()));
        const int shape = juce::jlimit (0, 2, (int) std::round (shapeParam->load()));
        const float polarity = polarityParam->load() > .5f ? -1.0f : 1.0f;
        const float tone = toneParam->load();
        if (std::abs (tone - lastTone) > .5f || model != lastToneModel)
        {
            lastToneModel = model;     // each machine has its own ceiling
            const float modelLimit = model == 0 ? 9200.0f : (model == 1 ? 12500.0f : 19000.0f);
            for (auto& filter : feedbackTone) filter.makeLowpass (sr, juce::jmin (tone, modelLimit), .707f);
            lastTone = tone;
        }
        float inPeak=0,outPeak=0,lastLeft=0,lastRight=0; bool crossing=false;
        float shownLeft=0,shownRight=0;   // display only: the delay really used, after its limits
        for (int sample=0; sample<main.getNumSamples(); ++sample)
        {
            const float rate=rateSmooth.getNextValue(),depth=depthSmooth.getNextValue();
            const float manual=manualSmooth.getNextValue(),feedback=feedbackSmooth.getNextValue();
            const float drive=driveSmooth.getNextValue(),stereo=stereoSmooth.getNextValue();
            const float mix=mixSmooth.getNextValue(),output=outputSmooth.getNextValue();
            // The path drive gains quiet signals by (1 + 4 drive) / (1 + 0.65 drive),
            // so high Feedback with drive made a loop gain above 1: it rang on at full
            // level forever, even started by the BBD noise alone. Keeping the loop just
            // below unity still rings long after the source stops, then dies away.
            const float pathGain=(1.0f+drive*4.0f)/(1.0f+drive*.65f);
            const float loopFeedback=juce::jlimit(-.95f/pathGain,.95f/pathGain,feedback);
            float inputMagnitude=0;
            for (int channel=0; channel<count; ++channel) inputMagnitude=juce::jmax(inputMagnitude,std::abs(main.getSample(channel,sample)));
            const float bbdNoise=drive*.0008f*bbdNoisePresence.process(inputMagnitude);   // hiss rides on the signal only
            tapeWander += .0007f * (randomBipolar() - tapeWander);
            for (int channel=0; channel<count; ++channel)
            {
                const float input=main.getSample(channel,sample); inPeak=juce::jmax(inPeak,std::abs(input));
                dryDelay[(size_t)channel].write(input); const float dry=dryDelay[(size_t)channel].readCubic((float)referenceDelay);
                const double channelPhase=phase+(channel==1 ? stereo*.5 : 0.0);
                float mod=lfo(shape,channelPhase);
                float differentialMs=0;
                if(model==0) differentialMs=.25f+manual*2.4f+mod*depth*2.1f;
                else if(model==1) differentialMs=.7f+manual*4.8f+(mod*.82f+lfo(0,tapePhase)*.13f+tapeWander*.20f)*depth*4.1f;
                else if(model==2) differentialMs=.08f+manual*1.15f+mod*depth*1.05f;
                else differentialMs=(manual-.5f)*2.2f+mod*depth*3.1f;
                const float wetSamples=juce::jlimit(1.0f,(float)(referenceDelay-1)+(float)(sr*.018),
                    (float)referenceDelay+differentialMs*.001f*(float)sr);
                float wet=wetDelay[(size_t)channel].readCubic(wetSamples);
                if(model==0)
                {
                    const int hold=1+(int)std::round((1.0f-tone/19000.0f)*3.0f);
                    if((bbdCounter%hold)==0) heldBbd[(size_t)channel]=wet+randomBipolar()*bbdNoise;
                    wet=heldBbd[(size_t)channel];
                }
                const float driven=std::tanh(wet*(1.0f+drive*4.0f))/(1.0f+drive*.65f);
                const float feedbackSignal=feedbackTone[(size_t)channel].process(driven);
                wetDelay[(size_t)channel].write(input+feedbackSignal*loopFeedback);
                float combined=dry*std::sqrt(juce::jmax(0.0f,1.0f-mix))+driven*polarity*std::sqrt(mix);
                const float blocked=combined-dcInput[(size_t)channel]+outputDcCoefficient()*dcOutput[(size_t)channel];
                dcInput[(size_t)channel]=combined;dcOutput[(size_t)channel]=blocked;
                const float result=protect(blocked*output);main.setSample(channel,sample,result);outPeak=juce::jmax(outPeak,std::abs(result));
                if(channel==0)lastLeft=differentialMs;else lastRight=differentialMs;
                const float shownMs=(wetSamples-(float)referenceDelay)*1000.0f/(float)sr;
                if(channel==0)shownLeft=shownMs;else shownRight=shownMs;
                crossing = crossing || (model==3 && std::abs(differentialMs)<.08f);
            }
            if(++scopeCounter>=scopeHop)
            {
                scopeCounter=0;
                const int slot=scopeWrite.load(std::memory_order_relaxed);
                scopeLeftMs[(size_t)slot].store(shownLeft,std::memory_order_relaxed);
                scopeRightMs[(size_t)slot].store(count>1?shownRight:shownLeft,std::memory_order_relaxed);
                scopeWrite.store((slot+1)%scopeN,std::memory_order_relaxed);
                const int filled=scopeFilled.load(std::memory_order_relaxed);
                if(filled<scopeN)scopeFilled.store(filled+1,std::memory_order_relaxed);
            }
            ++bbdCounter; phase+=rate/sr; tapePhase+=rate*.37/sr;
            if(phase>=4096)phase-=4096;if(tapePhase>=4096)tapePhase-=4096;
        }
        uiPhase.store((float)(phase-std::floor(phase)),std::memory_order_relaxed);uiDelayLeftMs.store(lastLeft);
        uiDelayRightMs.store(count>1?lastRight:lastLeft);uiCrossing.store(crossing);uiModel.store(model);
        uiInputLevel.store(juce::jmax(inPeak,uiInputLevel.load()*.84f));uiOutputLevel.store(juce::jmax(outPeak,uiOutputLevel.load()*.84f));
    }

    juce::AudioProcessorEditor* FlangerProcessor::createEditor() { return new FlangerEditor (*this); }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new dishsoap::FlangerProcessor(); }
#endif
