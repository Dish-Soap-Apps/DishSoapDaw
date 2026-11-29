#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/ghostchoir/GhostChoir.h"

#include <algorithm>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;

namespace
{
    constexpr double rate=48000.0;
    struct Event { int sample; juce::MidiMessage message; };
    struct Result
    {
        std::vector<float> left,right;
        bool finite=true;
        float peak=0.0f;
        double energy=0.0;
    };

    void setParameter(GhostChoirProcessor& processor,const juce::String& id,float value)
    {
        auto* parameter=processor.getState().getParameter(id);
        REQUIRE(parameter!=nullptr);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    }

    Result render(GhostChoirProcessor& processor,int total,int blockSize,const std::vector<Event>& events={})
    {
        Result result;
        result.left.resize((size_t)total);
        result.right.resize((size_t)total);
        for(int position=0;position<total;position+=blockSize)
        {
            const int count=std::min(blockSize,total-position);
            juce::MidiBuffer midi;
            for(const auto& event:events)
                if(event.sample>=position&&event.sample<position+count)
                    midi.addEvent(event.message,event.sample-position);
            juce::AudioBuffer<float> audio(2,count);
            audio.clear();
            processor.processBlock(audio,midi);
            for(int sample=0;sample<count;++sample)
                for(int channel=0;channel<2;++channel)
                {
                    const float value=audio.getSample(channel,sample);
                    result.finite&=std::isfinite(value);
                    result.peak=std::max(result.peak,std::abs(value));
                    result.energy+=(double)value*value;
                    (channel==0?result.left:result.right)[(size_t)(position+sample)]=value;
                }
        }
        return result;
    }

    std::vector<Event> phrase()
    {
        return {
            {0,juce::MidiMessage::noteOn(1,48,.68f)},{0,juce::MidiMessage::noteOn(1,55,.76f)},
            {0,juce::MidiMessage::noteOn(1,60,.84f)},{15000,juce::MidiMessage::noteOff(1,48)},
            {15000,juce::MidiMessage::noteOff(1,55)},{15000,juce::MidiMessage::noteOff(1,60)},
            {18000,juce::MidiMessage::noteOn(1,52,.74f)},{18000,juce::MidiMessage::noteOn(1,59,.82f)},
            {18000,juce::MidiMessage::noteOn(1,64,.90f)},{40000,juce::MidiMessage::noteOff(1,52)},
            {40000,juce::MidiMessage::noteOff(1,59)},{40000,juce::MidiMessage::noteOff(1,64)}
        };
    }

    double difference(const std::vector<float>& a,const std::vector<float>& b)
    {
        double result=0.0;
        for(size_t index=0;index<a.size();++index)
        {
            const double delta=(double)a[index]-b[index];
            result+=delta*delta;
        }
        return result;
    }

    std::vector<float> renderConfiguration(int source,int start,int end,float travel,int section=2)
    {
        GhostChoirProcessor processor;
        setParameter(processor,"source",(float)source);
        setParameter(processor,"section",(float)section);
        setParameter(processor,"vowelStart",(float)start);
        setParameter(processor,"vowelEnd",(float)end);
        setParameter(processor,"travel",travel);
        setParameter(processor,"motionDepth",0.0f);
        setParameter(processor,"attack",.003f);
        setParameter(processor,"room",0.0f);
        processor.prepareToPlay(rate,128);
        return render(processor,24000,128,{{0,juce::MidiMessage::noteOn(1,60,.86f)}}).left;
    }
}

TEST_CASE("Ghost Choir accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    GhostChoirProcessor processor;
    juce::AudioProcessor::BusesLayout mono,stereo;
    mono.outputBuses.add(juce::AudioChannelSet::mono());
    stereo.outputBuses.add(juce::AudioChannelSet::stereo());
    CHECK(processor.isBusesLayoutSupported(mono));
    CHECK(processor.isBusesLayoutSupported(stereo));
}

TEST_CASE("Every Ghost Choir factory program is audible finite and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    GhostChoirProcessor names;
    REQUIRE(names.getNumPrograms()==32);
    CHECK(names.getProgramName(0)=="Init Ghost Choir");
    CHECK(names.getProgramName(31)=="Last Apparition");
    for(int program=0;program<names.getNumPrograms();++program)
    {
        GhostChoirProcessor processor;
        processor.setCurrentProgram(program);
        processor.prepareToPlay(rate,257);
        const auto result=render(processor,54000,257,phrase());
        INFO(program<<": "<<names.getProgramName(program));
        CHECK(result.finite);
        CHECK(result.energy>1.0e-7);
        CHECK(result.peak<=1.0001f);
    }
}

TEST_CASE("Voiced whisper and hybrid exciters remain distinct")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto voiced=renderConfiguration(0,0,4,.4f);
    const auto whisper=renderConfiguration(1,0,4,.4f);
    const auto hybrid=renderConfiguration(2,0,4,.4f);
    CHECK(difference(voiced,whisper)>.001);
    CHECK(difference(voiced,hybrid)>.001);
    CHECK(difference(whisper,hybrid)>.001);
}

TEST_CASE("All five vocal tract vowels are distinguishable")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    std::array<std::vector<float>,5> vowels;
    for(int vowel=0;vowel<5;++vowel) vowels[(size_t)vowel]=renderConfiguration(0,vowel,vowel,0.0f);
    for(int first=0;first<5;++first)
        for(int second=first+1;second<5;++second)
        {
            INFO(first<<" vs "<<second);
            CHECK(difference(vowels[(size_t)first],vowels[(size_t)second])>.0001);
        }
}

TEST_CASE("Vowel travel throat and formant shift reshape the tract")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CHECK(difference(renderConfiguration(0,0,4,0.0f),renderConfiguration(0,0,4,1.0f))>.0001);
    auto make=[](float throat,float shift)
    {
        GhostChoirProcessor processor;
        setParameter(processor,"throat",throat);
        setParameter(processor,"formantShift",shift);
        setParameter(processor,"attack",.003f);
        processor.prepareToPlay(rate,128);
        return render(processor,20000,128,{{0,juce::MidiMessage::noteOn(1,57,.8f)}}).left;
    };
    CHECK(difference(make(.1f,-8.0f),make(.9f,8.0f))>.0001);
}

TEST_CASE("Section sizes create distinct deterministic ensembles")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    CHECK(difference(renderConfiguration(0,0,3,.5f,0),renderConfiguration(0,0,3,.5f,3))>.0001);
}

TEST_CASE("Sustain holds a voice and panic releases it")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    GhostChoirProcessor processor;
    setParameter(processor,"release",.02f);
    processor.prepareToPlay(rate,128);
    render(processor,9000,128,{
        {0,juce::MidiMessage::noteOn(1,57,.8f)},
        {1800,juce::MidiMessage::controllerEvent(1,64,127)},
        {3600,juce::MidiMessage::noteOff(1,57)}});
    CHECK(processor.uiActiveVoices.load()==1);
    render(processor,12000,128,{{0,juce::MidiMessage::allSoundOff(1)}});
    CHECK(processor.uiActiveVoices.load()==0);
}

TEST_CASE("Pitch pressure timbre and mod wheel provide expressive control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make=[](bool expressive)
    {
        GhostChoirProcessor processor;
        processor.prepareToPlay(rate,128);
        std::vector<Event> events{{0,juce::MidiMessage::noteOn(1,60,.78f)}};
        if(expressive)
        {
            events.push_back({2500,juce::MidiMessage::pitchWheel(1,12288)});
            events.push_back({2500,juce::MidiMessage::channelPressureChange(1,112)});
            events.push_back({2500,juce::MidiMessage::controllerEvent(1,74,118)});
            events.push_back({2500,juce::MidiMessage::controllerEvent(1,1,110)});
        }
        return render(processor,22000,128,events).left;
    };
    CHECK(difference(make(false),make(true))>.0001);
}

TEST_CASE("Ghost Choir is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    GhostChoirProcessor small,large;
    small.setCurrentProgram(30);
    large.setCurrentProgram(30);
    small.prepareToPlay(rate,64);
    large.prepareToPlay(rate,511);
    const auto a=render(small,68000,64,phrase());
    const auto b=render(large,68000,511,phrase());
    float maximum=0.0f;
    for(size_t index=0;index<a.left.size();++index)
        maximum=std::max(maximum,std::abs(a.left[index]-b.left[index]));
    CHECK(maximum<1.0e-6f);
}

TEST_CASE("Ghost Choir recalls every source vowel and spatial control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const std::vector<std::pair<juce::String,float>> values{
        {"source",2},{"section",3},{"vowelStart",4},{"vowelEnd",1},{"travel",.81f},
        {"motionRate",1.3f},{"motionDepth",.62f},{"breath",.54f},{"throat",.68f},
        {"formantShift",-7.2f},{"brightness",.73f},{"attack",.47f},{"release",3.2f},
        {"vibratoRate",6.4f},{"vibratoDepth",.42f},{"drift",.33f},{"consonant",.28f},
        {"shimmer",.58f},{"room",.47f},{"width",.88f},{"output",-7.3f},{"pitchRange",3}
    };
    GhostChoirProcessor source;
    for(const auto& value:values) setParameter(source,value.first,value.second);
    juce::MemoryBlock stateBlock;
    source.getStateInformation(stateBlock);
    GhostChoirProcessor restored;
    restored.setStateInformation(stateBlock.getData(),(int)stateBlock.getSize());
    for(const auto& value:values)
        CHECK(restored.getState().getRawParameterValue(value.first)->load()
              ==Approx(value.second).margin(.011f));
}

TEST_CASE("Dense maximum-section performances remain stable at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for(double sampleRate:{44100.0,48000.0,96000.0})
    {
        GhostChoirProcessor processor;
        setParameter(processor,"section",3.0f);
        for(auto id:{"travel","motionDepth","breath","throat","brightness","vibratoDepth",
                     "drift","consonant","shimmer","room","width"})
            setParameter(processor,id,1.0f);
        setParameter(processor,"output",6.0f);
        processor.prepareToPlay(sampleRate,257);
        std::vector<Event> events;
        for(int note=24;note<108;++note)
        {
            events.push_back({(note-24)*6,juce::MidiMessage::noteOn(1,note,1.0f)});
            events.push_back({(int)(sampleRate*.48)+(note-24)*4,juce::MidiMessage::noteOff(1,note)});
        }
        const auto result=render(processor,(int)sampleRate,257,events);
        INFO(sampleRate);
        CHECK(result.finite);
        CHECK(result.peak<=1.0001f);
        CHECK(result.energy>1.0e-7);
    }
}

#include "PluginPanicChecks.h"
TEST_CASE ("GhostChoir hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    GhostChoirProcessor processor;
    checkHardMidiPanic (processor);
}
