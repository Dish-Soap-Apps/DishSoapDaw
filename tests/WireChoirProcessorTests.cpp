#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "instruments/wirechoir/WireChoir.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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

    void setParameter(WireChoirProcessor& processor,const juce::String& id,float value)
    {
        auto* parameter=processor.getState().getParameter(id);
        REQUIRE(parameter!=nullptr);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    }

    Result render(WireChoirProcessor& processor,int total,int blockSize,const std::vector<Event>& events={})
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
            {0,juce::MidiMessage::noteOn(1,48,.70f)},{0,juce::MidiMessage::noteOn(1,55,.76f)},
            {0,juce::MidiMessage::noteOn(1,60,.84f)},{14000,juce::MidiMessage::noteOff(1,48)},
            {14000,juce::MidiMessage::noteOff(1,55)},{14000,juce::MidiMessage::noteOff(1,60)},
            {18000,juce::MidiMessage::noteOn(1,52,.92f)},{18000,juce::MidiMessage::noteOn(1,59,.82f)},
            {18000,juce::MidiMessage::noteOn(1,64,.88f)},{38000,juce::MidiMessage::noteOff(1,52)},
            {38000,juce::MidiMessage::noteOff(1,59)},{38000,juce::MidiMessage::noteOff(1,64)}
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

    std::vector<float> renderRegister(const juce::String& registerId)
    {
        WireChoirProcessor processor;
        for(auto id:{"bass16","cello8","viola8","violin4","brass"}) setParameter(processor,id,0.0f);
        setParameter(processor,registerId,1.0f);
        setParameter(processor,"bowNoise",0.0f);
        setParameter(processor,"ensembleDepth",0.0f);
        setParameter(processor,"room",0.0f);
        setParameter(processor,"phaser",0.0f);
        setParameter(processor,"drive",0.0f);
        setParameter(processor,"attack",.003f);
        processor.prepareToPlay(rate,128);
        return render(processor,18000,128,{{0,juce::MidiMessage::noteOn(1,60,.86f)}}).left;
    }
}

TEST_CASE("Wire Choir accepts mono and stereo output layouts")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    WireChoirProcessor processor;
    juce::AudioProcessor::BusesLayout mono,stereo;
    mono.outputBuses.add(juce::AudioChannelSet::mono());
    stereo.outputBuses.add(juce::AudioChannelSet::stereo());
    CHECK(processor.isBusesLayoutSupported(mono));
    CHECK(processor.isBusesLayoutSupported(stereo));
}

TEST_CASE("Every Wire Choir factory program is audible finite and bounded")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    WireChoirProcessor names;
    REQUIRE(names.getNumPrograms()==32);
    CHECK(names.getProgramName(0)=="Init Wire Choir");
    CHECK(names.getProgramName(31)=="Last Light");
    for(int program=0;program<names.getNumPrograms();++program)
    {
        WireChoirProcessor processor;
        processor.setCurrentProgram(program);
        processor.prepareToPlay(rate,257);
        const auto result=render(processor,52000,257,phrase());
        INFO(program<<": "<<names.getProgramName(program));
        CHECK(result.finite);
        CHECK(result.energy>1.0e-7);
        CHECK(result.peak<=1.0001f);
    }
}

TEST_CASE("Divide-down registers remain spectrally distinct")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const auto bass=renderRegister("bass16");
    const auto cello=renderRegister("cello8");
    const auto viola=renderRegister("viola8");
    const auto violin=renderRegister("violin4");
    CHECK(difference(bass,cello)>.001);
    CHECK(difference(cello,viola)>.001);
    CHECK(difference(viola,violin)>.001);
    CHECK(difference(bass,violin)>.001);
}

TEST_CASE("Triple ensemble and circuit choices alter the production path")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make=[](int circuit,float ensemble)
    {
        WireChoirProcessor processor;
        setParameter(processor,"circuit",(float)circuit);
        setParameter(processor,"drive",.72f);
        setParameter(processor,"ensembleDepth",ensemble);
        setParameter(processor,"room",0.0f);
        processor.prepareToPlay(rate,128);
        return render(processor,22000,128,{{0,juce::MidiMessage::noteOn(1,60,.86f)}}).left;
    };
    CHECK(difference(make(0,0.0f),make(0,1.0f))>.001);
    CHECK(difference(make(0,.7f),make(1,.7f))>.001);
    CHECK(difference(make(1,.7f),make(2,.7f))>.001);
}

TEST_CASE("Sustain holds a register and panic releases it")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    WireChoirProcessor processor;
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
    auto make=[](bool expression)
    {
        WireChoirProcessor processor;
        processor.prepareToPlay(rate,128);
        std::vector<Event> events{{0,juce::MidiMessage::noteOn(1,60,.78f)}};
        if(expression)
        {
            events.push_back({2500,juce::MidiMessage::pitchWheel(1,12288)});
            events.push_back({2500,juce::MidiMessage::channelPressureChange(1,112)});
            events.push_back({2500,juce::MidiMessage::controllerEvent(1,74,118)});
            events.push_back({2500,juce::MidiMessage::controllerEvent(1,1,110)});
        }
        return render(processor,20000,128,events).left;
    };
    CHECK(difference(make(false),make(true))>.001);
}

TEST_CASE("Wire Choir is callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    WireChoirProcessor small,large;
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

TEST_CASE("Wire Choir recalls every register ensemble and circuit control")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    const std::vector<std::pair<juce::String,float>> values{
        {"circuit",2},{"bass16",.81f},{"cello8",.73f},{"viola8",.62f},{"violin4",.54f},
        {"brass",.68f},{"bowNoise",.31f},{"attack",.47f},{"release",3.2f},
        {"brightness",9182},{"resonance",.72f},{"ensembleRate",1.4f},{"ensembleDepth",.83f},
        {"ensembleSpread",.91f},{"drift",.42f},{"phaser",.58f},{"drive",.64f},
        {"room",.47f},{"width",.88f},{"output",-7.3f},{"pitchRange",3}
    };
    WireChoirProcessor source;
    for(const auto& value:values) setParameter(source,value.first,value.second);
    juce::MemoryBlock stateBlock;
    source.getStateInformation(stateBlock);
    WireChoirProcessor restored;
    restored.setStateInformation(stateBlock.getData(),(int)stateBlock.getSize());
    for(const auto& value:values)
        CHECK(restored.getState().getRawParameterValue(value.first)->load()
              ==Approx(value.second).margin(.011f));
}

TEST_CASE("Dense full-register performances remain stable at production rates")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    for(double sampleRate:{44100.0,48000.0,96000.0})
    {
        WireChoirProcessor processor;
        for(auto id:{"bass16","cello8","viola8","violin4","brass","ensembleDepth","phaser","drive","room"})
            setParameter(processor,id,1.0f);
        setParameter(processor,"resonance",1.0f);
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
TEST_CASE ("WireChoir hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    WireChoirProcessor processor;
    checkHardMidiPanic (processor);
}

TEST_CASE("Wire Choir's circuits are warm, bright and soft at matched loudness")
{
    // A chord held for a second, every register up, each circuit in turn.
    // Measured after the first 0.3 s: the share of energy below 250 Hz and
    // above 3 kHz, and the overall level.
    juce::ScopedJuceInitialiser_GUI initialise;
    struct Voice { double level, lows, highs; };
    const auto measure=[](int circuit,float drive)
    {
        WireChoirProcessor processor;
        setParameter(processor,"circuit",(float)circuit);
        setParameter(processor,"drive",drive);
        setParameter(processor,"brightness",14000.0f);
        setParameter(processor,"room",0.0f);
        for(const char* id:{"bass16","cello8","viola8","violin4"}) setParameter(processor,id,.7f);
        processor.prepareToPlay(rate,256);
        std::vector<Event> chord;
        for(int note:{48,55,60,64,67}) chord.push_back({0,juce::MidiMessage::noteOn(1,note,.8f)});
        const auto out=render(processor,(int)rate,256,chord);
        const float lowCoefficient=(float)(1.0-std::exp(-2.0*juce::MathConstants<double>::pi*250.0/rate));
        const float highCoefficient=(float)(1.0-std::exp(-2.0*juce::MathConstants<double>::pi*3000.0/rate));
        // Four one-pole stages each, so the bands are about 24 dB per octave.
        double all=0,lows=0,highs=0; float low[4]{},high[4]{};
        for(size_t i=0;i<out.left.size();++i)
        {
            const float x=out.left[i];
            float l=x; for(auto& stage:low){ stage+=lowCoefficient*(l-stage); l=stage; }
            float h=x; for(auto& stage:high){ stage+=highCoefficient*(h-stage); h=h-stage; }
            if(i<(size_t)(rate*.3)) continue;
            all+=(double)x*x; lows+=(double)l*l; highs+=(double)h*h;
        }
        return Voice{10.0*std::log10(all/(rate*.7)+1e-30),10.0*std::log10(lows/all),10.0*std::log10(highs/all)};
    };
    for(const float drive:{.15f,.6f})
    {
        const auto amber=measure(0,drive), silver=measure(1,drive), velvet=measure(2,drive);
        std::printf("circuits at drive %.2f: amber %.1f dB lows %.1f highs %.1f | silver %.1f dB lows %.1f highs %.1f | velvet %.1f dB lows %.1f highs %.1f\n",
                    drive,amber.level,amber.lows,amber.highs,silver.level,silver.lows,silver.highs,velvet.level,velvet.lows,velvet.highs);
        INFO("drive "<<drive<<"  amber "<<amber.level<<" dB, lows "<<amber.lows<<", highs "<<amber.highs
             <<" | silver "<<silver.level<<", "<<silver.lows<<", "<<silver.highs
             <<" | velvet "<<velvet.level<<", "<<velvet.lows<<", "<<velvet.highs);
        // Silver has clearly the most highs, Velvet clearly the fewest.
        CHECK(silver.highs>amber.highs+3.0);
        CHECK(amber.highs>velvet.highs+3.0);
        // Amber has the most low end of the three.
        CHECK(amber.lows>silver.lows+1.5);
        CHECK(amber.lows>velvet.lows);
        // Switching circuits does not jump in loudness.
        CHECK(std::abs(amber.level-silver.level)<1.5);
        CHECK(std::abs(amber.level-velvet.level)<1.5);
        CHECK(std::abs(silver.level-velvet.level)<1.5);
    }
}
