#include "Rotary.h"
#include "RotaryEditor.h"

#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;
    APVTS::ParameterLayout RotaryProcessor::layout()
    {
        using namespace juce; APVTS::ParameterLayout r;
        r.add(std::make_unique<AudioParameterChoice>(ParameterID{"mode",1},"Rotor Mode",StringArray{"Brake","Chorale","Tremolo"},1));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"speed",1},"Speed Trim",NormalisableRange<float>(.5f,1.5f,.001f),1.0f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"inertia",1},"Rotor Inertia",NormalisableRange<float>(.1f,1.0f,.001f),.58f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"crossover",1},"Crossover",NormalisableRange<float>(350,1400,1,.5f),760));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"hornLevel",1},"Horn Level",NormalisableRange<float>(-12,6,.1f),0));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"drumLevel",1},"Drum Level",NormalisableRange<float>(-12,6,.1f),0));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"drive",1},"Cabinet Drive",NormalisableRange<float>(0,1,.001f),.22f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"doppler",1},"Doppler",NormalisableRange<float>(0,1,.001f),.72f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"distance",1},"Mic Distance",NormalisableRange<float>(.15f,3.0f,.001f,.5f),.75f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"angle",1},"Mic Angle",NormalisableRange<float>(20,180,.1f),100));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"stereo",1},"Stereo Width",NormalisableRange<float>(0,1,.001f),.82f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"room",1},"Cabinet Room",NormalisableRange<float>(0,1,.001f),.16f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"mix",1},"Mix",NormalisableRange<float>(0,1,.001f),1.0f));
        r.add(std::make_unique<AudioParameterFloat>(ParameterID{"output",1},"Output",NormalisableRange<float>(-18,6,.1f),-2));
        return r;
    }

    RotaryProcessor::RotaryProcessor() : PluginBase("Dish Soap Rotary",layout(),Kind::effect)
    {
        modeParam=apvts.getRawParameterValue("mode");speedParam=apvts.getRawParameterValue("speed");inertiaParam=apvts.getRawParameterValue("inertia");
        crossoverParam=apvts.getRawParameterValue("crossover");hornLevelParam=apvts.getRawParameterValue("hornLevel");drumLevelParam=apvts.getRawParameterValue("drumLevel");driveParam=apvts.getRawParameterValue("drive");dopplerParam=apvts.getRawParameterValue("doppler");distanceParam=apvts.getRawParameterValue("distance");angleParam=apvts.getRawParameterValue("angle");stereoParam=apvts.getRawParameterValue("stereo");roomParam=apvts.getRawParameterValue("room");mixParam=apvts.getRawParameterValue("mix");outputParam=apvts.getRawParameterValue("output");tailSeconds=.3f;
        auto p=[](const char*n,float mode,float speed,float inertia,float cross,float horn,float drum,float drive,float doppler,float distance,float angle,float stereo,float room,float mix,float output){return FactoryPreset{n,{{"mode",mode},{"speed",speed},{"inertia",inertia},{"crossover",cross},{"hornLevel",horn},{"drumLevel",drum},{"drive",drive},{"doppler",doppler},{"distance",distance},{"angle",angle},{"stereo",stereo},{"room",room},{"mix",mix},{"output",output}}};};
        factoryPresets={
            p("Init",1,1,.58f,760,0,0,.22f,.72f,.75f,100,.82f,.16f,1,-2.2f),
            p("Warm Chorale",1,.82f,.76f,690,-1,1,.34f,.55f,1.1f,92,.72f,.24f,1,-4.9f),
            p("Wide Chorale",1,1.05f,.62f,820,1,-1,.18f,.68f,.55f,148,1,.18f,1,-.1f),
            p("Distant Chapel",1,.72f,.88f,640,-2,2,.28f,.35f,2.4f,120,.76f,.62f,.88f,-6.2f),
            p("Close Wooden",1,1.12f,.46f,720,-1,3,.56f,.78f,.28f,72,.54f,.12f,1,-8.8f),
            p("Chorale Shimmer",1,1.28f,.34f,980,3,-3,.16f,.86f,.42f,136,.96f,.26f,1,1.6f),
            p("Classic Tremolo",2,1,.55f,760,0,0,.26f,.78f,.7f,100,.84f,.16f,1,-2.7f),
            p("Fast Gospel",2,1.22f,.38f,830,2,0,.44f,.84f,.48f,118,.92f,.22f,1,-5),
            p("Rock Cabinet",2,.92f,.44f,690,-1,2,.72f,.72f,.38f,82,.72f,.08f,1,-8.1f),
            p("Bright Horn",2,1.08f,.52f,520,5,-6,.22f,.9f,.52f,142,1,.14f,1,.5f),
            p("Heavy Drum",2,.84f,.68f,1080,-6,5,.62f,.48f,.66f,74,.58f,.20f,1,-10.9f),
            p("Tremolo Room",2,.76f,.72f,740,0,1,.38f,.62f,1.6f,126,.88f,.72f,.9f,-6.8f),
            p("Brake Slowdown",0,1,.92f,760,0,0,.42f,.74f,.58f,110,.86f,.22f,1,-5.5f),
            p("Brake Close",0,1,.28f,680,-1,2,.66f,.82f,.24f,64,.46f,.08f,1,-11),
            p("Stopped Cabinet",0,1,.12f,780,0,1,.58f,.0f,.7f,90,.0f,.28f,.82f,-9.8f),
            p("Mono Leslie",2,1,.5f,760,0,0,.32f,.72f,.64f,90,0,.18f,1,-3.7f),
            p("Opposed Mics",2,.96f,.48f,820,1,-1,.24f,.9f,.48f,180,1,.14f,1,-1.4f),
            p("Narrow Pair",1,1.14f,.54f,730,0,0,.26f,.62f,.82f,32,.28f,.16f,1,-3.1f),
            p("Hall Rotor",1,.66f,.86f,620,-2,2,.30f,.46f,2.7f,150,1,.88f,.82f,-6.9f),
            p("Dirty Bearings",2,.88f,.74f,700,0,2,.92f,.64f,.32f,94,.78f,.12f,1,-8.8f),
            p("Doppler Siren",2,1.42f,.22f,920,4,-5,.30f,1,.22f,164,1,.10f,1,.5f),
            p("Slow Orbit",1,.52f,1,880,1,-1,.18f,1,.34f,180,1,.36f,1,-.2f),
            p("Broken Cabinet",2,1.34f,.18f,1180,5,2,1,1,.18f,46,.92f,.44f,1,-10.2f),
            p("Rotor Storm",2,1.5f,.1f,540,6,5,1,1,.15f,180,1,1,.94f,-14.6f)
        };jassert(validateFactoryPrograms().wasOk());
    }

    float RotaryProcessor::protect(float sample) noexcept{if(!std::isfinite(sample))return 0;float m=std::abs(sample);if(m<=.98f)return sample;return std::copysign(.98f+.02f*(1-std::exp(-(m-.98f)*4)),sample);}
    void RotaryProcessor::resetSmoother(juce::SmoothedValue<float>&s,float v,double t){s.reset(sr,t);s.setCurrentAndTargetValue(v);}
    void RotaryProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        sr=juce::jmax(8000.0,sampleRate);referenceDelay=(int)std::ceil(sr*.003);int max=(int)std::ceil(sr*.008)+8;hornDelay.prepare(max);drumDelay.prepare(max);hornDelay.reset();drumDelay.reset();for(auto&d:dryDelay){d.prepare(referenceDelay+8);d.reset();}
        hornPhase=drumPhase=0;hornSpeed=drumSpeed=0;crossoverState=cabinetState=0;roomState.fill(0);dcInput.fill(0);dcOutput.fill(0);
        resetSmoother(speedSmooth,speedParam->load(),.05);resetSmoother(inertiaSmooth,inertiaParam->load(),.05);resetSmoother(crossoverSmooth,crossoverParam->load(),.05);resetSmoother(hornLevelSmooth,juce::Decibels::decibelsToGain(hornLevelParam->load()),.03);resetSmoother(drumLevelSmooth,juce::Decibels::decibelsToGain(drumLevelParam->load()),.03);resetSmoother(driveSmooth,driveParam->load(),.03);resetSmoother(dopplerSmooth,dopplerParam->load(),.04);resetSmoother(distanceSmooth,distanceParam->load(),.05);resetSmoother(angleSmooth,angleParam->load(),.05);resetSmoother(stereoSmooth,stereoParam->load(),.05);resetSmoother(roomSmooth,roomParam->load(),.05);resetSmoother(mixSmooth,mixParam->load(),.03);resetSmoother(outputSmooth,juce::Decibels::decibelsToGain(outputParam->load()),.03);setLatencySamples(referenceDelay);
        prepareLatencyMatchedBypass (sampleRate, maxBlock);
    }

    void RotaryProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        processWithLatencyMatchedBypass (buffer, [this, &midi] (juce::AudioBuffer<float>& chunk)
        { processWetBlock (chunk, midi); });
    }

    void RotaryProcessor::processWetBlock(juce::AudioBuffer<float>&buffer,juce::MidiBuffer&midi)
    {
        juce::ignoreUnused(midi);juce::ScopedNoDenormals noDenormals;auto main=getBusBuffer(buffer,false,0);int channels=juce::jmin(2,main.getNumChannels());if(channels==0)return;
        speedSmooth.setTargetValue(speedParam->load());inertiaSmooth.setTargetValue(inertiaParam->load());crossoverSmooth.setTargetValue(crossoverParam->load());hornLevelSmooth.setTargetValue(juce::Decibels::decibelsToGain(hornLevelParam->load()));drumLevelSmooth.setTargetValue(juce::Decibels::decibelsToGain(drumLevelParam->load()));driveSmooth.setTargetValue(driveParam->load());dopplerSmooth.setTargetValue(dopplerParam->load());distanceSmooth.setTargetValue(distanceParam->load());angleSmooth.setTargetValue(angleParam->load());stereoSmooth.setTargetValue(stereoParam->load());roomSmooth.setTargetValue(roomParam->load());mixSmooth.setTargetValue(mixParam->load());outputSmooth.setTargetValue(juce::Decibels::decibelsToGain(outputParam->load()));int mode=juce::jlimit(0,2,(int)std::round(modeParam->load()));float inPeak=0,outPeak=0;
        for(int n=0;n<main.getNumSamples();++n)
        {
            float speed=speedSmooth.getNextValue(),inertia=inertiaSmooth.getNextValue();float targetHorn=(mode==0?0:(mode==1?.72f:6.3f))*speed,targetDrum=(mode==0?0:(mode==1?.48f:5.1f))*speed;float hornCoeff=1-std::exp(-1.0f/((.18f+inertia*2.4f)*(float)sr)),drumCoeff=1-std::exp(-1.0f/((.32f+inertia*4.2f)*(float)sr));hornSpeed+=(targetHorn-hornSpeed)*hornCoeff;drumSpeed+=(targetDrum-drumSpeed)*drumCoeff;
            float cross=crossoverSmooth.getNextValue(),crossCoeff=1-std::exp(-juce::MathConstants<float>::twoPi*cross/(float)sr);float hornGain=hornLevelSmooth.getNextValue(),drumGain=drumLevelSmooth.getNextValue(),drive=driveSmooth.getNextValue(),doppler=dopplerSmooth.getNextValue(),distance=distanceSmooth.getNextValue(),angle=angleSmooth.getNextValue(),stereo=stereoSmooth.getNextValue(),room=roomSmooth.getNextValue(),mix=mixSmooth.getNextValue(),output=outputSmooth.getNextValue();float input=0;for(int c=0;c<channels;++c){float v=main.getSample(c,n);inPeak=juce::jmax(inPeak,std::abs(v));input+=v;}input/=(float)channels;float gain=1+drive*7;float driven=std::tanh(input*gain)/(1+drive*.72f);cabinetState+=.18f*(driven-cabinetState);float cabinet=driven*.74f+cabinetState*.26f;crossoverState+=crossCoeff*(cabinet-crossoverState);float drum=crossoverState,horn=cabinet-crossoverState;hornDelay.write(horn);drumDelay.write(drum);
            for(int c=0;c<channels;++c)
            {
                float micPhase=(angle/360.0f)*stereo*(c==0?-1.0f:1.0f);double hp=hornPhase+micPhase,dp=drumPhase-micPhase*.72;float distanceScale=1/(.55f+distance*.45f);float hornSin=(float)std::sin(juce::MathConstants<double>::twoPi*hp),drumSin=(float)std::sin(juce::MathConstants<double>::twoPi*dp);float hornSamples=(float)referenceDelay+hornSin*doppler*distanceScale*.00072f*(float)sr;float drumSamples=(float)referenceDelay+drumSin*doppler*distanceScale*.00038f*(float)sr;float hornAmp=.64f+.36f*(float)std::cos(juce::MathConstants<double>::twoPi*hp)*distanceScale;float drumAmp=.72f+.28f*(float)std::cos(juce::MathConstants<double>::twoPi*dp)*distanceScale;float wet=hornDelay.readCubic(hornSamples)*hornAmp*hornGain+drumDelay.readCubic(drumSamples)*drumAmp*drumGain;roomState[(size_t)c]+=.025f*((wet+roomState[(size_t)(1-c)]*.35f)-roomState[(size_t)c]);wet=wet*(1-room*.28f)+roomState[(size_t)c]*room*.85f;float original=main.getSample(c,n);dryDelay[(size_t)c].write(original);float dry=dryDelay[(size_t)c].readCubic((float)referenceDelay);float combined=dry*std::sqrt(juce::jmax(0.0f,1-mix))+wet*std::sqrt(mix);float blocked=combined-dcInput[(size_t)c]+outputDcCoefficient()*dcOutput[(size_t)c];dcInput[(size_t)c]=combined;dcOutput[(size_t)c]=blocked;float result=protect(blocked*output);main.setSample(c,n,result);outPeak=juce::jmax(outPeak,std::abs(result));
            }
            hornPhase+=hornSpeed/sr;drumPhase+=drumSpeed/sr;if(hornPhase>=4096)hornPhase-=4096;if(drumPhase>=4096)drumPhase-=4096;
        }
        uiHornPhase.store((float)(hornPhase-std::floor(hornPhase)));uiDrumPhase.store((float)(drumPhase-std::floor(drumPhase)));uiHornSpeed.store(hornSpeed);uiDrumSpeed.store(drumSpeed);uiMode.store(mode);uiInputLevel.store(juce::jmax(inPeak,uiInputLevel.load()*.84f));uiOutputLevel.store(juce::jmax(outPeak,uiOutputLevel.load()*.84f));
    }
    juce::AudioProcessorEditor* RotaryProcessor::createEditor(){return new RotaryEditor(*this);}
}
#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new dishsoap::RotaryProcessor();}
#endif
