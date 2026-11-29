#include "effects/flanger/Flanger.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

namespace
{
    constexpr double sampleRate=48000.0;constexpr int blockSize=128,sectionSamples=5*(int)sampleRate,gapSamples=(int)(.25*sampleRate);
    struct Metrics{bool finite=true;float peak=0,rms=0;double dc=0;};
    juce::AudioBuffer<float> makeSource()
    {
        juce::AudioBuffer<float>a(2,sectionSamples);std::uint32_t random=0x464c4152u;
        for(int i=0;i<sectionSamples;++i){random^=random<<13;random^=random>>17;random^=random<<5;float noise=(float)(random&0xffffu)/32768.0f-1.0f;double t=(double)i/sampleRate;float beat=(float)std::exp(-std::fmod(t,.25)*35.0);float guitar=.10f*(float)std::sin(juce::MathConstants<double>::twoPi*147.0*t)+.055f*(float)std::sin(juce::MathConstants<double>::twoPi*294.0*t)+.032f*(float)std::sin(juce::MathConstants<double>::twoPi*1176.0*t);float v=guitar*(.55f+.45f*beat)+noise*.025f*beat;a.setSample(0,i,v);a.setSample(1,i,v*.81f);}return a;
    }
    juce::AudioBuffer<float> renderProgram(const juce::AudioBuffer<float>&source,int program)
    {dishsoap::FlangerProcessor p;p.setCurrentProgram(program);p.prepareToPlay(sampleRate,blockSize);juce::AudioBuffer<float>out(2,sectionSamples);juce::MidiBuffer midi;for(int pos=0;pos<sectionSamples;pos+=blockSize){int count=std::min(blockSize,sectionSamples-pos);juce::AudioBuffer<float>b(2,count);for(int c=0;c<2;++c)b.copyFrom(c,0,source,c,pos,count);p.processBlock(b,midi);for(int c=0;c<2;++c)out.copyFrom(c,pos,b,c,0,count);}return out;}
    Metrics measure(const juce::AudioBuffer<float>&a){Metrics r;double ss=0,sum=0,n=(double)a.getNumChannels()*a.getNumSamples();for(int c=0;c<a.getNumChannels();++c)for(int i=0;i<a.getNumSamples();++i){float v=a.getSample(c,i);r.finite&=std::isfinite(v);r.peak=std::max(r.peak,std::abs(v));ss+=(double)v*v;sum+=v;}r.rms=(float)std::sqrt(ss/n);r.dc=sum/n;return r;}
    bool writeWav(const juce::File&f,const juce::AudioBuffer<float>&a){f.deleteFile();std::unique_ptr<juce::OutputStream>s(f.createOutputStream());if(!s)return false;juce::WavAudioFormat w;auto writer=w.createWriterFor(s,juce::AudioFormatWriterOptions().withSampleRate(sampleRate).withNumChannels(2).withBitsPerSample(24));if(!writer||!writer->writeFromAudioSampleBuffer(a,0,a.getNumSamples()))return false;writer.reset();s.reset();return true;}
}

int main(int argc,char**argv)
{
    juce::ScopedJuceInitialiser_GUI initialiseJuce;const bool all=argc>1&&juce::String::fromUTF8(argv[1])=="--all-presets";const auto output=juce::File::getCurrentWorkingDirectory().getChildFile(argc>1&&!all?argv[1]:"build/auditions/flanger/flanger-showcase.wav");output.getParentDirectory().createDirectory();const auto source=makeSource();dishsoap::FlangerProcessor names;
    if(all){bool valid=true;float quietest=100,loudest=-100;for(int program=0;program<24;++program){auto audio=renderProgram(source,program);auto m=measure(audio);float db=juce::Decibels::gainToDecibels(m.rms);quietest=std::min(quietest,db);loudest=std::max(loudest,db);std::cout<<program<<'\t'<<names.getProgramName(program)<<"\tpeak="<<juce::Decibels::gainToDecibels(m.peak)<<"\trms="<<db<<"\tdc="<<m.dc<<'\n';valid&=m.finite&&m.peak<=1.0001f&&m.rms>1e-5f&&std::abs(m.dc)<.01;}std::cout<<"Factory RMS spread="<<loudest-quietest<<" dB\n";return valid?0:4;}
    constexpr std::array<int,8>programs{1,4,7,9,12,15,18,22};juce::AudioBuffer<float>showcase(2,sectionSamples+(int)programs.size()*(sectionSamples+gapSamples));showcase.clear();for(int c=0;c<2;++c)showcase.copyFrom(c,0,source,c,0,sectionSamples);std::cout<<"0s Dry source\n";int destination=sectionSamples+gapSamples;for(int program:programs){auto audio=renderProgram(source,program);auto m=measure(audio);for(int c=0;c<2;++c){audio.applyGainRamp(c,0,240,0,1);audio.applyGainRamp(c,sectionSamples-1000,1000,1,0);showcase.copyFrom(c,destination,audio,c,0,sectionSamples);}std::cout<<destination/sampleRate<<"s "<<names.getProgramName(program)<<" RMS "<<juce::Decibels::gainToDecibels(m.rms)<<" dBFS\n";destination+=sectionSamples+gapSamples;}auto metrics=measure(showcase);if(!metrics.finite||!writeWav(output,showcase))return 3;std::cout<<"Wrote "<<output.getFullPathName()<<"\nPeak "<<juce::Decibels::gainToDecibels(metrics.peak)<<" dBFS, RMS "<<juce::Decibels::gainToDecibels(metrics.rms)<<" dBFS, DC "<<metrics.dc<<'\n';return metrics.peak<=1.0001f?0:4;
}
