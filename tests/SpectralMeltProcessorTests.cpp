#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "effects/spectralmelt/SpectralMelt.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using Catch::Approx;
using namespace dishsoap;
namespace
{
    constexpr double sampleRate = 48000.0;
    void setValue (SpectralMeltProcessor& p, const juce::String& id, float value)
    {
        auto* parameter = p.getState().getParameter (id); REQUIRE (parameter != nullptr);
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
    }
    struct Stats { bool finite = true; float peak = 0; double energy = 0, dc = 0; };
    Stats render (SpectralMeltProcessor& p, int length, int block, bool signal = true)
    {
        Stats s; juce::MidiBuffer midi; std::uint32_t random = 0x53504543u;
        for (int pos = 0; pos < length; pos += block)
        {
            const int count = std::min (block, length - pos); juce::AudioBuffer<float> audio (2, count); audio.clear();
            if (signal) for (int i = 0; i < count; ++i)
            {
                random ^= random << 13; random ^= random >> 17; random ^= random << 5;
                const float noise = ((float) (random & 0xffffu) / 32768.0f - 1.0f) * .025f;
                const int n = pos + i; const float value = .12f * (float) std::sin (
                    juce::MathConstants<double>::twoPi * 233.0 * n / sampleRate) + noise;
                audio.setSample (0, i, value); audio.setSample (1, i, value * .79f);
            }
            p.processBlock (audio, midi);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < count; ++i)
            { const float v = audio.getSample (c, i); s.finite &= std::isfinite (v); s.peak = std::max (s.peak, std::abs (v)); s.energy += (double) v*v; s.dc += v; }
        }
        s.dc /= (double) length * 2.0; return s;
    }
    std::vector<float> deterministic (int block)
    {
        SpectralMeltProcessor p; p.setCurrentProgram (20); p.prepareToPlay (sampleRate, block);
        std::vector<float> out (48000); juce::MidiBuffer midi; std::uint32_t random = 1234567;
        for (int pos=0; pos<(int)out.size(); pos+=block)
        { const int count=std::min(block,(int)out.size()-pos); juce::AudioBuffer<float> a(2,count);
          for(int i=0;i<count;++i){random^=random<<13;random^=random>>17;random^=random<<5;float v=((float)(random&0xffffu)/32768.0f-1)*.08f;a.setSample(0,i,v);a.setSample(1,i,v*.8f);}
          p.processBlock(a,midi);std::copy(a.getReadPointer(0),a.getReadPointer(0)+count,out.begin()+pos); }
        return out;
    }
}

TEST_CASE ("Spectral Melt supports mono stereo and optional sidechain layouts")
{
    juce::ScopedJuceInitialiser_GUI init; SpectralMeltProcessor p;
    juce::AudioProcessor::BusesLayout mono, stereo, side, mismatch;
    mono.inputBuses.add(juce::AudioChannelSet::mono()); mono.inputBuses.add(juce::AudioChannelSet::disabled()); mono.outputBuses.add(juce::AudioChannelSet::mono());
    stereo.inputBuses.add(juce::AudioChannelSet::stereo()); stereo.inputBuses.add(juce::AudioChannelSet::disabled()); stereo.outputBuses.add(juce::AudioChannelSet::stereo());
    side.inputBuses.add(juce::AudioChannelSet::stereo()); side.inputBuses.add(juce::AudioChannelSet::stereo()); side.outputBuses.add(juce::AudioChannelSet::stereo());
    mismatch.inputBuses.add(juce::AudioChannelSet::mono()); mismatch.inputBuses.add(juce::AudioChannelSet::disabled()); mismatch.outputBuses.add(juce::AudioChannelSet::stereo());
    CHECK(p.isBusesLayoutSupported(mono)); CHECK(p.isBusesLayoutSupported(stereo)); CHECK(p.isBusesLayoutSupported(side)); CHECK_FALSE(p.isBusesLayoutSupported(mismatch));
}

TEST_CASE ("Spectral Melt reports latency and its dry path is exactly aligned")
{
    juce::ScopedJuceInitialiser_GUI init; SpectralMeltProcessor p; setValue(p,"mix",0); setValue(p,"output",0); p.prepareToPlay(sampleRate,257);
    CHECK(p.getLatencySamples()==SpectralMeltProcessor::fftSize); juce::AudioBuffer<float>a(2,5000);a.clear();a.setSample(0,0,.5f);a.setSample(1,0,-.4f);juce::MidiBuffer m;p.processBlock(a,m);
    CHECK(a.getSample(0,SpectralMeltProcessor::fftSize)==Approx(.5f).margin(1e-7f)); CHECK(a.getSample(1,SpectralMeltProcessor::fftSize)==Approx(-.4f).margin(1e-7f));
}

TEST_CASE ("Every Spectral Melt program is finite audible and bounded")
{
    juce::ScopedJuceInitialiser_GUI init; SpectralMeltProcessor names; REQUIRE(names.getNumPrograms()==24);
    CHECK(names.getProgramName(13)=="Infinite Tint"); CHECK(names.getProgramName(23)=="Total Dissolution");
    for(int i=0;i<24;++i){SpectralMeltProcessor p;p.setCurrentProgram(i);p.prepareToPlay(sampleRate,257);auto s=render(p,72000,257);INFO(i<<": "<<names.getProgramName(i));CHECK(s.finite);CHECK(s.energy>.001);CHECK(s.peak<=1.0001f);CHECK(std::abs(s.dc)<.02);}
}

TEST_CASE ("Freeze preserves spectral energy after input stops")
{
    juce::ScopedJuceInitialiser_GUI init; SpectralMeltProcessor p;setValue(p,"mix",1);p.prepareToPlay(sampleRate,128);render(p,8192,128,true);setValue(p,"freeze",1);render(p,4096,128,true);auto tail=render(p,24000,128,false);CHECK(tail.finite);CHECK(tail.energy>.01);CHECK(p.uiFrozen.load());
}

TEST_CASE ("Bin shift and harmonic stretch materially transform the output")
{
    juce::ScopedJuceInitialiser_GUI init;
    auto make=[](float shift,float stretch){SpectralMeltProcessor p;setValue(p,"mix",1);setValue(p,"shift",shift);setValue(p,"stretch",stretch);p.prepareToPlay(sampleRate,128);std::vector<float> o(32000);juce::MidiBuffer m;for(int pos=0;pos<32000;pos+=128){juce::AudioBuffer<float>a(2,128);for(int i=0;i<128;++i){float v=.1f*(float)std::sin(juce::MathConstants<double>::twoPi*311.0*(pos+i)/sampleRate);a.setSample(0,i,v);a.setSample(1,i,v);}p.processBlock(a,m);std::copy(a.getReadPointer(0),a.getReadPointer(0)+128,o.begin()+pos);}return o;};
    auto plain=make(0,1),melted=make(23,1.47f);double d=0;for(size_t i=4096;i<plain.size();++i)d+=std::pow((double)plain[i]-melted[i],2);CHECK(d>.01);
}

TEST_CASE ("External sidechain drives cross synthesis independently")
{
    juce::ScopedJuceInitialiser_GUI init; SpectralMeltProcessor p;juce::AudioProcessor::BusesLayout l;l.inputBuses.add(juce::AudioChannelSet::stereo());l.inputBuses.add(juce::AudioChannelSet::stereo());l.outputBuses.add(juce::AudioChannelSet::stereo());REQUIRE(p.setBusesLayout(l));setValue(p,"cross",1);setValue(p,"mix",1);p.prepareToPlay(sampleRate,256);juce::AudioBuffer<float>a(4,12000);for(int i=0;i<12000;++i){float main=.1f*(float)std::sin(juce::MathConstants<double>::twoPi*220*i/sampleRate), side=.2f*(float)std::sin(juce::MathConstants<double>::twoPi*1760*i/sampleRate);a.setSample(0,i,main);a.setSample(1,i,main);a.setSample(2,i,side);a.setSample(3,i,side);}juce::MidiBuffer m;p.processBlock(a,m);double e=0;for(int i=4096;i<12000;++i)e+=(double)a.getSample(0,i)*a.getSample(0,i);CHECK(e>.001);CHECK(p.uiExternalSidechain.load());
}

TEST_CASE ("Spectral Melt remains callback-size invariant")
{
    juce::ScopedJuceInitialiser_GUI init;auto a=deterministic(64),b=deterministic(511);float d=0;for(size_t i=0;i<a.size();++i)d=std::max(d,std::abs(a[i]-b[i]));CHECK(d<1e-6f);
}

TEST_CASE ("Spectral Melt recalls all controls and survives extreme rates")
{
    juce::ScopedJuceInitialiser_GUI init;SpectralMeltProcessor source;const std::array<std::pair<juce::String,float>,13> values{{{"freeze",1},{"blur",.83f},{"shift",-31.2f},{"stretch",1.72f},{"formant",13.4f},{"cross",.72f},{"motion",.91f},{"rate",2.2f},{"smear",.64f},{"feedback",.81f},{"stereo",.93f},{"mix",.88f},{"output",-3.2f}}};for(auto&v:values)setValue(source,v.first,v.second);juce::MemoryBlock data;source.getStateInformation(data);SpectralMeltProcessor restored;restored.setStateInformation(data.getData(),(int)data.getSize());for(auto&v:values)CHECK(restored.getState().getRawParameterValue(v.first)->load()==Approx(v.second).margin(.011f));
    for(double rate:{44100.0,48000.0,96000.0}){SpectralMeltProcessor p;p.setCurrentProgram(23);p.prepareToPlay(rate,257);auto s=render(p,(int)rate,257,true);INFO(rate);CHECK(s.finite);CHECK(s.peak<=1.0001f);}
}
