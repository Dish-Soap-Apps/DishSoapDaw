#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "instruments/organ/Organ.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
using Catch::Approx;using namespace dishsoap;
namespace
{
constexpr double rate=48000;struct Event{int sample;juce::MidiMessage message;};struct Result{std::vector<float>left,right;bool finite=true;float peak=0;double energy=0;};
void set(OrganProcessor&p,const juce::String&id,float value){auto*x=p.getState().getParameter(id);REQUIRE(x!=nullptr);x->setValueNotifyingHost(x->convertTo0to1(value));}
Result render(OrganProcessor&p,int total,int block,const std::vector<Event>&events={}){Result r;r.left.resize((size_t)total);r.right.resize((size_t)total);for(int pos=0;pos<total;pos+=block){int count=std::min(block,total-pos);juce::MidiBuffer midi;for(auto&e:events)if(e.sample>=pos&&e.sample<pos+count)midi.addEvent(e.message,e.sample-pos);juce::AudioBuffer<float>a(2,count);a.clear();p.processBlock(a,midi);for(int n=0;n<count;++n)for(int c=0;c<2;++c){float v=a.getSample(c,n);r.finite&=std::isfinite(v);r.peak=std::max(r.peak,std::abs(v));r.energy+=(double)v*v;(c?r.right:r.left)[(size_t)(pos+n)]=v;}}return r;}
std::vector<Event>chord(){return{{0,juce::MidiMessage::noteOn(1,48,.8f)},{0,juce::MidiMessage::noteOn(1,55,.75f)},{0,juce::MidiMessage::noteOn(1,60,.85f)},{36000,juce::MidiMessage::noteOff(1,48)},{36000,juce::MidiMessage::noteOff(1,55)},{36000,juce::MidiMessage::noteOff(1,60)}};}
double diff(const std::vector<float>&a,const std::vector<float>&b){double d=0;for(size_t i=0;i<a.size();++i){double x=(double)a[i]-b[i];d+=x*x;}return d;}
}
TEST_CASE("Organ accepts mono and stereo outputs"){juce::ScopedJuceInitialiser_GUI j;OrganProcessor p;juce::AudioProcessor::BusesLayout m,s;m.outputBuses.add(juce::AudioChannelSet::mono());s.outputBuses.add(juce::AudioChannelSet::stereo());CHECK(p.isBusesLayoutSupported(m));CHECK(p.isBusesLayoutSupported(s));}
TEST_CASE("Every Organ program is finite audible and bounded"){juce::ScopedJuceInitialiser_GUI j;OrganProcessor names;REQUIRE(names.getNumPrograms()==32);CHECK(names.getProgramName(31)=="Tonewheel Galaxy");for(int i=0;i<32;++i){OrganProcessor p;p.setCurrentProgram(i);p.prepareToPlay(rate,257);auto r=render(p,60000,257,chord());INFO(i<<":"<<names.getProgramName(i));CHECK(r.finite);CHECK(r.energy>.000001);CHECK(r.peak<=1.0001f);}}
TEST_CASE("Nine drawbars address distinct harmonic registrations"){juce::ScopedJuceInitialiser_GUI j;auto one=[](int bar){OrganProcessor p;for(int i=1;i<=9;++i)set(p,"draw"+juce::String(i),i==bar?1.0f:0.0f);set(p,"percussion",0);set(p,"click",0);set(p,"leakage",0);set(p,"scanner",0);set(p,"rotaryMix",0);p.prepareToPlay(rate,128);return render(p,24000,128,{{0,juce::MidiMessage::noteOn(1,48,.8f)}}).left;};auto a=one(1),b=one(3),c=one(9);CHECK(diff(a,b)>.01);CHECK(diff(a,c)>.01);}
TEST_CASE("Percussion adds a decaying harmonic transient"){juce::ScopedJuceInitialiser_GUI j;auto make=[](float amount){OrganProcessor p;set(p,"percussion",amount);set(p,"click",0);set(p,"rotaryMix",0);p.prepareToPlay(rate,128);return render(p,24000,128,{{0,juce::MidiMessage::noteOn(1,60,1.0f)}}).left;};CHECK(diff(make(0),make(1))>.001);}
TEST_CASE("Scanner chorus and vibrato are distinct stereo processes"){juce::ScopedJuceInitialiser_GUI j;auto make=[](int mode){OrganProcessor p;set(p,"scanner",(float)mode);set(p,"rotaryMix",0);set(p,"width",1);p.prepareToPlay(rate,128);return render(p,48000,128,chord());};auto off=make(0),chorus=make(3),vibrato=make(6);CHECK(diff(off.left,chorus.left)>.01);CHECK(diff(chorus.left,vibrato.left)>.01);}
TEST_CASE("Rotary motors reach independent chorale and tremolo rates"){juce::ScopedJuceInitialiser_GUI j;OrganProcessor slow;set(slow,"rotary",1);slow.prepareToPlay(rate,128);render(slow,5*(int)rate,128,chord());float sh=slow.uiHornHz.load(),sd=slow.uiDrumHz.load();OrganProcessor fast;set(fast,"rotary",2);fast.prepareToPlay(rate,128);render(fast,5*(int)rate,128,chord());CHECK(fast.uiHornHz.load()>sh*3);CHECK(fast.uiDrumHz.load()>sd*3);CHECK(fast.uiHornHz.load()>fast.uiDrumHz.load());}
TEST_CASE("Sustain holds keys and panic releases them"){juce::ScopedJuceInitialiser_GUI j;OrganProcessor p;p.prepareToPlay(rate,128);render(p,12000,128,{{0,juce::MidiMessage::noteOn(1,48,.8f)},{2000,juce::MidiMessage::controllerEvent(1,64,127)},{4000,juce::MidiMessage::noteOff(1,48)}});CHECK(p.uiActiveVoices.load()==1);render(p,48000,128,{{0,juce::MidiMessage::allSoundOff(1)}});CHECK(p.uiActiveVoices.load()==0);}
TEST_CASE("Organ is callback-size invariant"){juce::ScopedJuceInitialiser_GUI j;OrganProcessor a,b;a.setCurrentProgram(29);b.setCurrentProgram(29);a.prepareToPlay(rate,64);b.prepareToPlay(rate,511);auto x=render(a,72000,64,chord()),y=render(b,72000,511,chord());float maximum=0;for(size_t i=0;i<x.left.size();++i)maximum=std::max(maximum,std::abs(x.left[i]-y.left[i]));CHECK(maximum<1e-6f);}
TEST_CASE("Organ recalls all twenty-four controls"){juce::ScopedJuceInitialiser_GUI j;OrganProcessor a;std::vector<std::pair<juce::String,float>>v;for(int i=1;i<=9;++i)v.push_back({"draw"+juce::String(i),(float)i*.091f});v.insert(v.end(),{{"foldback",0},{"click",.72f},{"leakage",.103f},{"percussion",.84f},{"percHarmonic",0},{"percDecay",1},{"percVolume",1},{"scanner",6},{"expression",.63f},{"drive",.77f},{"tone",8765},{"rotary",2},{"rotaryMix",.54f},{"width",.68f},{"output",-7.2f}});for(auto&x:v)set(a,x.first,x.second);juce::MemoryBlock data;a.getStateInformation(data);OrganProcessor b;b.setStateInformation(data.getData(),(int)data.getSize());for(auto&x:v)CHECK(b.getState().getRawParameterValue(x.first)->load()==Approx(x.second).margin(.011f));}
TEST_CASE("Dense Organ chords remain finite at production rates"){juce::ScopedJuceInitialiser_GUI j;for(double sr:{44100.0,48000.0,96000.0}){OrganProcessor p;p.setCurrentProgram(31);p.prepareToPlay(sr,257);std::vector<Event>e;for(int n=24;n<88;++n){e.push_back({(n-24)*11,juce::MidiMessage::noteOn(1,n,1.0f)});e.push_back({(int)(sr*.7)+(n-24)*7,juce::MidiMessage::noteOff(1,n)});}auto r=render(p,(int)sr,257,e);INFO(sr);CHECK(r.finite);CHECK(r.peak<=1.0001f);}}

#include "PluginPanicChecks.h"
TEST_CASE ("Organ hard panic is sample accurate and a later note can restart", "[panic]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OrganProcessor processor;
    checkHardMidiPanic (processor);
}
TEST_CASE ("Organ supports fractional phase-continuous pitch bends", "[organ-bend]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    auto make = [] (int block)
    {
        OrganProcessor p;
        for (int bar = 1; bar <= 9; ++bar) set (p, "draw" + juce::String (bar), bar == 3 ? 1.0f : 0.0f);
        for (const char* id : { "click", "percussion", "leakage", "scanner", "rotaryMix", "drive" }) set (p, id, 0);
        p.prepareToPlay (rate, block);
        return render (p, 96000, block, {{0,juce::MidiMessage::noteOn (1,69,.6f)},
            {24037,juce::MidiMessage::pitchWheel (1,9216)}}).left; // +0.25 semitone
    };
    const auto small = make (64), large = make (257);
    double first = -1, last = 0; int crossings = 0;
    for (size_t i = 1; i < small.size(); ++i)
    {
        REQUIRE (std::abs (small[i] - large[i]) < 1e-6f);
        REQUIRE (std::abs (small[i] - small[i - 1]) < .025f);
        if (i >= 48000 && small[i - 1] <= 0 && small[i] > 0)
        {
            const double at = (double) (i - 1) - small[i - 1] / (small[i] - small[i - 1]);
            if (first < 0) first = at;
            last = at; ++crossings;
        }
    }
    REQUIRE (crossings > 400);
    const double frequency = (crossings - 1) * rate / (last - first);
    REQUIRE (frequency == Approx (440.0 * std::pow (2.0, .25 / 12.0)).margin (.1));
}

TEST_CASE ("Organ notes-off respects sustain and channel panic leaves other keys alive", "[panic][sustain]")
{
    juce::ScopedJuceInitialiser_GUI initialise;
    OrganProcessor processor;
    processor.prepareToPlay (rate, 128);
    render (processor, 12000, 128, {{0,juce::MidiMessage::noteOn (1,60,.8f)},
        {0,juce::MidiMessage::controllerEvent (1,64,127)}, {37,juce::MidiMessage::allNotesOff (1)}});
    REQUIRE (processor.uiActiveVoices.load() == 1);
    // Ordinary key release has a 55 ms exponential tail, unlike hard panic.
    render (processor, 48000, 128, {{0,juce::MidiMessage::controllerEvent (1,64,0)}});
    REQUIRE (processor.uiActiveVoices.load() == 0);
    render (processor, 12000, 128, {{0,juce::MidiMessage::noteOn (1,60,.8f)},
        {0,juce::MidiMessage::noteOn (2,67,.8f)}, {37,juce::MidiMessage::allSoundOff (1)}});
    REQUIRE (processor.uiActiveVoices.load() == 1);
    render (processor, 128, 128, {{0,juce::MidiMessage::allSoundOff (2)}});
    REQUIRE (processor.uiActiveVoices.load() == 0);
}
