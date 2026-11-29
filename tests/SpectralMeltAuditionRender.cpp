#include "effects/spectralmelt/SpectralMelt.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

namespace
{
    constexpr double sampleRate=48000.0; constexpr int blockSize=128, sectionSamples=5*(int)sampleRate;
    constexpr int gapSamples=(int)(.25*sampleRate);
    struct Metrics{bool finite=true;float peak=0,rms=0;double dc=0;};
    juce::AudioBuffer<float> makeSource(bool carrier)
    {
        juce::AudioBuffer<float>a(2,sectionSamples);std::uint32_t random=carrier?0x5155454eu:0x564f434cu;
        for(int i=0;i<sectionSamples;++i){random^=random<<13;random^=random>>17;random^=random<<5;float noise=(float)(random&0xffffu)/32768.0f-1.0f;double t=(double)i/sampleRate;
            float pulse=(float)std::exp(-std::fmod(t,.25)*42.0);float tonal=.085f*(float)std::sin(juce::MathConstants<double>::twoPi*(carrier?110.0:196.0)*t)+.045f*(float)std::sin(juce::MathConstants<double>::twoPi*(carrier?330.0:587.0)*t);
            float v=carrier?tonal+pulse*noise*.035f:noise*.055f*pulse+.07f*(float)std::sin(juce::MathConstants<double>::twoPi*880.0*t);a.setSample(0,i,v);a.setSample(1,i,v*.82f);}return a;
    }
    juce::AudioBuffer<float> renderProgram(const juce::AudioBuffer<float>&main,const juce::AudioBuffer<float>&side,int program)
    {
        dishsoap::SpectralMeltProcessor p;juce::AudioProcessor::BusesLayout l;l.inputBuses.add(juce::AudioChannelSet::stereo());l.inputBuses.add(juce::AudioChannelSet::stereo());l.outputBuses.add(juce::AudioChannelSet::stereo());p.setBusesLayout(l);p.setCurrentProgram(program);p.prepareToPlay(sampleRate,blockSize);juce::AudioBuffer<float>out(2,sectionSamples);juce::MidiBuffer midi;
        for(int pos=0;pos<sectionSamples;pos+=blockSize){int count=std::min(blockSize,sectionSamples-pos);juce::AudioBuffer<float>b(4,count);for(int c=0;c<2;++c){b.copyFrom(c,0,main,c,pos,count);b.copyFrom(c+2,0,side,c,pos,count);}p.processBlock(b,midi);for(int c=0;c<2;++c)out.copyFrom(c,pos,b,c,0,count);}return out;
    }
    Metrics measure(const juce::AudioBuffer<float>&a){Metrics r;double ss=0,sum=0,n=(double)a.getNumChannels()*a.getNumSamples();for(int c=0;c<a.getNumChannels();++c)for(int i=0;i<a.getNumSamples();++i){float v=a.getSample(c,i);r.finite&=std::isfinite(v);r.peak=std::max(r.peak,std::abs(v));ss+=(double)v*v;sum+=v;}r.rms=(float)std::sqrt(ss/n);r.dc=sum/n;return r;}
    bool writeWav(const juce::File&f,const juce::AudioBuffer<float>&a){f.deleteFile();std::unique_ptr<juce::OutputStream>s(f.createOutputStream());if(!s)return false;juce::WavAudioFormat w;auto writer=w.createWriterFor(s,juce::AudioFormatWriterOptions().withSampleRate(sampleRate).withNumChannels(2).withBitsPerSample(24));if(!writer||!writer->writeFromAudioSampleBuffer(a,0,a.getNumSamples()))return false;writer.reset();s.reset();return true;}
}
int main(int argc,char**argv)
{
    juce::ScopedJuceInitialiser_GUI init;bool all=argc>1&&juce::String::fromUTF8(argv[1])=="--all-presets";auto output=juce::File::getCurrentWorkingDirectory().getChildFile(argc>1&&!all?argv[1]:"build/auditions/spectralmelt/spectral-melt-showcase.wav");output.getParentDirectory().createDirectory();auto source=makeSource(true),side=makeSource(false);dishsoap::SpectralMeltProcessor names;
    if(all){bool valid=true;float lo=100,hi=-100;for(int i=0;i<24;++i){auto a=renderProgram(source,side,i);auto m=measure(a);float db=juce::Decibels::gainToDecibels(m.rms);lo=std::min(lo,db);hi=std::max(hi,db);std::cout<<i<<'\t'<<names.getProgramName(i)<<"\tpeak="<<juce::Decibels::gainToDecibels(m.peak)<<"\trms="<<db<<"\tdc="<<m.dc<<'\n';valid&=m.finite&&m.peak<=1.0001f&&m.rms>1e-5f&&std::abs(m.dc)<.01;}std::cout<<"Factory RMS spread="<<hi-lo<<" dB\n";return valid?0:4;}
    constexpr std::array<int,8>programs{1,4,6,9,13,15,17,23};juce::AudioBuffer<float>show(2,sectionSamples+(int)programs.size()*(sectionSamples+gapSamples));show.clear();for(int c=0;c<2;++c)show.copyFrom(c,0,source,c,0,sectionSamples);int dest=sectionSamples+gapSamples;std::cout<<"0s Dry source\n";for(int p:programs){auto a=renderProgram(source,side,p);auto m=measure(a);for(int c=0;c<2;++c){a.applyGainRamp(c,0,240,0,1);a.applyGainRamp(c,sectionSamples-1000,1000,1,0);show.copyFrom(c,dest,a,c,0,sectionSamples);}std::cout<<dest/sampleRate<<"s "<<names.getProgramName(p)<<" RMS "<<juce::Decibels::gainToDecibels(m.rms)<<" dBFS\n";dest+=sectionSamples+gapSamples;}auto m=measure(show);if(!m.finite||!writeWav(output,show))return 3;std::cout<<"Wrote "<<output.getFullPathName()<<"\nPeak "<<juce::Decibels::gainToDecibels(m.peak)<<" dBFS, RMS "<<juce::Decibels::gainToDecibels(m.rms)<<" dBFS, DC "<<m.dc<<'\n';return m.peak<=1.0001f?0:4;
}
