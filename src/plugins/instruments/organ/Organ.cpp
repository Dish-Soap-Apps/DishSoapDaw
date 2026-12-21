#include "Organ.h"
#include "OrganEditor.h"

#include <algorithm>
#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;
    APVTS::ParameterLayout OrganProcessor::layout()
    {
        using namespace juce; APVTS::ParameterLayout result;
        const char* labels[] { "16'", "5 1/3'", "8'", "4'", "2 2/3'", "2'", "1 3/5'", "1 1/3'", "1'" };
        constexpr float defaults[] { .8f,0,.8f,.35f,0,.18f,0,0,.08f };
        for (int index = 0; index < 9; ++index)
            result.add (std::make_unique<AudioParameterFloat> (ParameterID { "draw" + String (index + 1), 1 },
                labels[index], NormalisableRange<float> (0, 1, .001f), defaults[index]));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "foldback", 1 }, "Tonewheel Foldback", true));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "click", 1 }, "Key Click", NormalisableRange<float> (0,1,.001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "leakage", 1 }, "Leakage", NormalisableRange<float> (0,.15f,.0001f), .012f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "percussion", 1 }, "Percussion", NormalisableRange<float> (0,1,.001f), .3f));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "percHarmonic", 1 }, "Percussion Harmonic", StringArray { "Second", "Third" }, 1));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "percDecay", 1 }, "Percussion Decay", StringArray { "Fast", "Slow" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "percVolume", 1 }, "Percussion Volume", StringArray { "Normal", "Soft" }, 0));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "scanner", 1 }, "Scanner", StringArray { "Off","C1","C2","C3","V1","V2","V3" }, 2));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "expression", 1 }, "Expression", NormalisableRange<float> (0,1,.001f), .8f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Preamp Drive", NormalisableRange<float> (0,1,.001f), .18f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Tone", NormalisableRange<float> (1200,20000,1,.4f), 14000));
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "rotary", 1 }, "Rotary Motor", StringArray { "Stop","Chorale","Tremolo" }, 1));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "rotaryMix", 1 }, "Rotary Mix", NormalisableRange<float> (0,1,.001f), .8f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "width", 1 }, "Stereo Width", NormalisableRange<float> (0,1,.001f), .8f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output", NormalisableRange<float> (-24,6,.1f), -9.8f));
        return result;
    }

    OrganProcessor::OrganProcessor() : PluginBase ("Dish Soap Organ", layout(), Kind::synth)
    {
        tailSeconds = 1;
        for (int index = 0; index < 9; ++index)
            drawbarParams[(size_t) index] = apvts.getRawParameterValue ("draw" + juce::String (index + 1));
        auto preset = [] (const char* name, std::array<float,9> bars, float clickAmount, float leak,
                          float percussionAmount, float scannerMode, float driveAmount, float toneHz,
                          float rotaryMode, float rotaryAmount, float widthAmount, float output)
        {
            FactoryPreset result { name, { {"foldback",1},{"click",clickAmount},{"leakage",leak},
                {"percussion",percussionAmount},{"percHarmonic",1},{"percDecay",0},{"percVolume",0},
                {"scanner",scannerMode},{"expression",.82f},{"drive",driveAmount},{"tone",toneHz},
                {"rotary",rotaryMode},{"rotaryMix",rotaryAmount},{"width",widthAmount},{"output",output} } };
            for (int index=0;index<9;++index) result.values.push_back ({"draw"+juce::String(index+1),bars[(size_t)index]});
            return result;
        };
        factoryPresets = {
            preset("Init",{.8f,0,.8f,.35f,0,.18f,0,0,.08f},.18f,.012f,.3f,2,.18f,14000,1,.8f,.8f,-10),
            preset("Jazz 888",{1,0,1,0,0,0,0,0,0},.12f,.01f,.35f,2,.14f,13500,1,.8f,.72f,-10),
            preset("Jazz Trio",{.72f,0,1,.46f,0,.18f,0,0,.08f},.18f,.012f,.52f,3,.18f,15500,1,.9f,.8f,-12),
            preset("Jimmy Groove",{.45f,0,1,.82f,.2f,.62f,.16f,.1f,.18f},.28f,.018f,.48f,1,.3f,17500,2,1,1,-15),
            preset("Gospel Shout",{1,.3f,1,.86f,.4f,.65f,.25f,.18f,.32f},.3f,.022f,.22f,2,.34f,18000,2,1,1,-17),
            preset("Sunday Warm",{.82f,.08f,.9f,.38f,.08f,.22f,0,0,.05f},.08f,.016f,.12f,3,.22f,9200,1,.85f,.7f,-12),
            preset("Rock Full",{1,.58f,1,.94f,.52f,.78f,.35f,.28f,.48f},.32f,.026f,.08f,1,.58f,19000,2,1,1,-20),
            preset("Overdriven 888",{1,0,1,0,0,0,0,0,0},.2f,.018f,.18f,0,.78f,15000,2,1,.92f,-18),
            preset("Ballad Swell",{.7f,0,.88f,.3f,0,.15f,0,0,0},.05f,.01f,0,3,.12f,8500,1,.9f,.88f,-10),
            preset("Percussive Trio",{0,0,1,.38f,0,.14f,0,0,0},.2f,.008f,.82f,1,.12f,17000,1,.72f,.62f,-10),
            preset("Third Harmonic",{.25f,0,.9f,.28f,0,.1f,0,0,0},.16f,.01f,1,2,.16f,18000,1,.7f,.7f,-12),
            preset("Soft Percussion",{.6f,0,.92f,.22f,0,.08f,0,0,0},.1f,.008f,.58f,2,.1f,14500,1,.75f,.72f,-10),
            preset("Chapel Stop",{.86f,.15f,.92f,.4f,.12f,.22f,.08f,0,.05f},.03f,.02f,0,0,.08f,9800,0,0,.35f,-11),
            preset("Cathedral Principal",{.65f,.22f,1,.72f,.42f,.58f,.34f,.24f,.3f},.02f,.028f,0,3,.16f,12500,0,.2f,.8f,-16),
            preset("Theatre Wide",{.62f,.28f,.88f,.58f,.3f,.48f,.28f,.18f,.24f},.1f,.024f,.08f,3,.2f,13200,1,.65f,1,-16),
            preset("Flute 008",{0,0,1,0,0,0,0,0,0},.02f,.004f,0,3,.04f,8800,1,.55f,.82f,-7),
            preset("Stopped Flute",{.52f,0,.85f,.12f,0,0,0,0,0},.01f,.006f,0,2,.04f,6200,0,0,.3f,-8),
            preset("Clarinet Reed",{.15f,.48f,.75f,.18f,.5f,.1f,.32f,.08f,.14f},.08f,.014f,.1f,1,.28f,10500,1,.62f,.6f,-14),
            preset("French Horn",{.85f,.32f,.7f,.56f,.18f,.28f,.08f,0,.04f},.03f,.018f,0,2,.22f,7200,1,.7f,.58f,-13),
            preset("Accordion",{.2f,.35f,.78f,.64f,.38f,.48f,.3f,.24f,.2f},.12f,.02f,.05f,3,.24f,11800,0,.25f,.84f,-16),
            preset("Bass Pedals",{1,0,.45f,.1f,0,0,0,0,0},.02f,.012f,0,0,.28f,4200,0,0,.1f,-10),
            preset("Walking Left Hand",{.92f,0,.68f,.22f,0,.08f,0,0,0},.12f,.014f,.24f,1,.3f,6800,1,.58f,.34f,-12),
            preset("Bright Comp",{.15f,0,1,.86f,.28f,.62f,.22f,.15f,.3f},.32f,.012f,.7f,1,.24f,19500,2,.92f,.86f,-17),
            preset("Fast Leslie Lead",{.35f,0,1,.85f,.25f,.7f,.2f,.12f,.2f},.34f,.018f,.3f,0,.4f,19000,2,1,1,-17),
            preset("Slow Leslie Bed",{.72f,.1f,.9f,.45f,.12f,.32f,.08f,.05f,.08f},.08f,.022f,0,3,.18f,10800,1,1,1,-14),
            preset("Stopped Cabinet",{.6f,0,1,.62f,.12f,.45f,.08f,0,.1f},.14f,.018f,.2f,2,.34f,13800,0,1,.8f,-15),
            preset("Scanner C1",{.58f,0,.92f,.45f,0,.28f,0,0,.08f},.1f,.012f,.1f,1,.16f,14000,0,0,1,-12),
            preset("Scanner C3",{.58f,0,.92f,.45f,0,.28f,0,0,.08f},.1f,.012f,.1f,3,.16f,14000,0,0,1,-12),
            preset("Vibrato V3",{.3f,0,1,.7f,.18f,.5f,.12f,.08f,.16f},.16f,.014f,.24f,6,.22f,16500,0,0,.72f,-15),
            preset("Leaky Console",{.8f,.2f,.88f,.5f,.2f,.35f,.15f,.1f,.18f},.38f,.12f,.18f,2,.38f,9200,1,.82f,.75f,-18),
            preset("Hot Tubes",{1,.3f,1,.8f,.35f,.62f,.22f,.18f,.3f},.25f,.035f,.1f,1,1,17500,2,1,1,-23),
            preset("Tonewheel Galaxy",{1,1,1,1,1,1,1,1,1},.45f,.08f,.85f,6,1,20000,2,1,1,-24)
        };
        for(auto&value:factoryPresets[11].values)if(value.first=="percVolume")value.second=1;
        for(auto&value:factoryPresets[10].values)if(value.first=="percDecay")value.second=1;
        constexpr std::array<float,32> calibratedOutput {{
            -9.8f,-10.4f,-11.1f,-11.7f,-11.3f,-10.7f,-11.4f,-13.0f,
            -9.8f,-11.6f,-12.0f,-10.1f,-14.2f,-13.0f,-11.3f,-11.3f,
            -10.4f,-11.5f,-10.2f,-12.9f,-15.8f,-10.6f,-12.0f,-13.5f,
            -10.1f,-11.3f,-12.6f,-13.0f,-15.8f,-10.9f,-10.2f,-12.9f }};
        for(size_t presetIndex=0;presetIndex<factoryPresets.size();++presetIndex)
            for(auto&value:factoryPresets[presetIndex].values)
                if(value.first=="output")value.second=calibratedOutput[presetIndex];
        jassert (factoryPresets.size()==32); jassert (validateFactoryPrograms().wasOk());
    }

    void OrganProcessor::prepareToPlay (double sampleRate, int)
    {
        sr=juce::jmax(8000.0,sampleRate); sampleClock=0; voices={}; pitchBend.fill(0); ageCounter=0; sustainDown=false;
        wheelClock.fill (0);
        wheelSpeed.fill (1);
        for (auto& bend : bendSmooth) { bend.reset (sr, .005); bend.setCurrentAndTargetValue (0); }
        rotarySpeaker.prepare(sr); scannerDelay.assign((size_t)std::ceil(sr*.035),0); scannerWrite=scopeDivider=0;scannerPhase=0;toneState={};dcInput={};dcOutput={};uiPeak=0;hornTurn=drumTurn=0;
        smoothersReady=false;pullParameters();
        for(int i=0;i<9;++i){drawbarSmooth[(size_t)i].reset(sr,.02);drawbarSmooth[(size_t)i].setCurrentAndTargetValue(drawbars[(size_t)i]);}
        const std::array<std::pair<juce::SmoothedValue<float>*,float>,6> s{{{&expressionSmooth,expression},{&driveSmooth,drive},{&toneSmooth,tone},{&rotaryMixSmooth,rotaryMix},{&widthSmooth,width},{&outputSmooth,outputDb}}};
        for(auto&v:s){v.first->reset(sr,.025);v.first->setCurrentAndTargetValue(v.second);}smoothersReady=true;
    }

    void OrganProcessor::pullParameters()
    {
        auto get=[this](const char*id){return apvts.getRawParameterValue(id)->load();};
        for(int i=0;i<9;++i)drawbars[(size_t)i]=drawbarParams[(size_t)i]->load();foldback=get("foldback")>.5f;click=get("click");leakage=get("leakage");percussion=get("percussion");percussionHarmonic=(int)get("percHarmonic");percussionDecay=(int)get("percDecay");percussionVolume=(int)get("percVolume");scanner=(int)get("scanner");expression=get("expression");drive=get("drive");tone=get("tone");rotary=(int)get("rotary");rotaryMix=get("rotaryMix");width=get("width");outputDb=get("output");
        if(smoothersReady){for(int i=0;i<9;++i)drawbarSmooth[(size_t)i].setTargetValue(drawbars[(size_t)i]);expressionSmooth.setTargetValue(expression);driveSmooth.setTargetValue(drive);toneSmooth.setTargetValue(tone);rotaryMixSmooth.setTargetValue(rotaryMix);widthSmooth.setTargetValue(width);outputSmooth.setTargetValue(outputDb);}
    }

    OrganProcessor::Voice& OrganProcessor::allocateVoice()
    {for(auto&v:voices)if(v.note<0)return v;return *std::min_element(voices.begin(),voices.end(),[](auto&a,auto&b){return a.age<b.age;});}
    float OrganProcessor::wheel (int note, int channel) const noexcept
    {
        note = foldback ? juce::jlimit (24, 96, note) : juce::jlimit (0, 127, note);
        const double hz = juce::MidiMessage::getMidiNoteInHertz (note);
        // Integrate fractional wheel speed, never switch integer notes or
        // recompute a new phase origin while the pitch wheel is moving.
        const double cycles = wheelClock[(size_t) (channel - 1)] * hz / sr + note * .0173;
        return (float) std::sin (juce::MathConstants<double>::twoPi * cycles);
    }
    float OrganProcessor::protect(float x)noexcept{if(!std::isfinite(x))return 0;float m=std::abs(x);if(m<=.98f)return x;return std::copysign(.98f+.02f*(1-std::exp(-(m-.98f)*4)),x);}

    void OrganProcessor::handleMidi(const juce::MidiMessage&m)
    {
        if(m.isNoteOn()){bool any=false;for(auto&v:voices)any|=v.keyDown;auto&v=allocateVoice();v.note=m.getNoteNumber();v.channel=m.getChannel();v.velocity=m.getFloatVelocity();v.envelope=0;v.click=1;v.percussion=1;v.keyDown=true;v.sustained=v.releasing=false;v.percussionEnabled=!any;v.age=++ageCounter;v.noise=0x9e3779b9u^(std::uint32_t)v.note*0x85ebca6bu;}
        else if(m.isNoteOff()){for(auto&v:voices)if(v.note==m.getNoteNumber()&&v.channel==m.getChannel()&&v.keyDown){v.keyDown=false;v.sustained=sustainDown;v.releasing=!v.sustained;}}
        else if(m.isSustainPedalOn())sustainDown=true;
        else if(m.isSustainPedalOff()){sustainDown=false;for(auto&v:voices)if(v.sustained){v.sustained=false;v.releasing=true;}}
        else if (m.isPitchWheel())
        {
            const auto channel = (size_t) juce::jlimit (0, 15, m.getChannel() - 1);
            pitchBend[channel] = (float) (m.getPitchWheelValue() - 8192) / 8192.0f;
            bendSmooth[channel].setTargetValue (pitchBend[channel]);
        }
        else if(m.isController()&&m.getControllerNumber()==11)expressionCc=(float)m.getControllerValue()/127.0f;
        else if (m.isAllSoundOff())
        {
            for (auto& voice : voices)
                if (voice.channel == m.getChannel()) { voice = {}; voice.note = -1; }
            if (std::none_of (voices.begin(), voices.end(), [] (const auto& voice) { return voice.note >= 0; }))
            {
                std::fill (scannerDelay.begin(), scannerDelay.end(), 0.0f);
                rotarySpeaker.reset(); toneState = dcInput = dcOutput = {}; hornTurn = drumTurn = 0;
            }
        }
        else if (m.isAllNotesOff())
        {
            for (auto& voice : voices)
                if (voice.channel == m.getChannel())
                { voice.keyDown = false; voice.sustained = sustainDown; voice.releasing = ! sustainDown; }
        }
    }

    void OrganProcessor::processRange(juce::AudioBuffer<float>&buffer,int start,int count)
    {
        static constexpr int offsets[]{-12,7,0,12,19,24,28,31,36};float peak=0;int active=0;
        for(int n=start;n<start+count;++n){std::array<float,9>bars{};float gainSum=0;for(int i=0;i<9;++i){bars[(size_t)i]=drawbarSmooth[(size_t)i].getNextValue();gainSum+=bars[(size_t)i]*bars[(size_t)i];}float sum=0;active=0;
            for(auto&v:voices)if(v.note>=0){float a=1-std::exp(-1/(.004f*(float)sr)),r=1-std::exp(-1/(.055f*(float)sr));v.envelope+=((v.releasing?0:1)-v.envelope)*(v.releasing?r:a);if(v.releasing&&v.envelope<.00005f){v={};v.note=-1;continue;}++active;float toneSum=0;for(int i=0;i<9;++i){toneSum+=wheel(v.note+offsets[i],v.channel)*bars[(size_t)i]*bars[(size_t)i];}toneSum/=std::max(.7f,std::sqrt(gainSum));v.noise^=v.noise<<13;v.noise^=v.noise>>17;v.noise^=v.noise<<5;float noise=(float)(v.noise&0xffffu)/32767.5f-1;v.click*=std::exp(-1/(.008f*(float)sr));float percDecaySeconds=percussionDecay?1.15f:.38f;v.percussion*=std::exp(-1/(percDecaySeconds*(float)sr));float perc=v.percussionEnabled?wheel(v.note+(percussionHarmonic?19:12),v.channel)*v.percussion*percussion*(percussionVolume?.55f:1):0;float leak=(wheel(v.note-1,v.channel)+wheel(v.note+1,v.channel))*.5f*leakage;sum+=(toneSum+perc+noise*v.click*click+leak)*v.envelope*(.32f+.68f*v.velocity);}
            sum/=std::sqrt((float)juce::jmax(1,active));float expr=expressionSmooth.getNextValue()*expressionCc,drv=driveSmooth.getNextValue();sum=std::tanh(sum*(1+drv*6)*expr)/(1+drv*.8f);scannerPhase+=juce::MathConstants<double>::twoPi*6.7/sr;if(scannerPhase>juce::MathConstants<double>::twoPi)scannerPhase-=juce::MathConstants<double>::twoPi;float depth=scanner==0?0:(float)((scanner-1)%3+1)/3;float scanLfo=(float)std::sin(scannerPhase);float delaySamples=(3+depth*2.8f*(.5f+.5f*scanLfo))*(float)sr*.001f;const int delaySize=(int)scannerDelay.size();const int delayInt=(int)std::floor(delaySamples);const float delayFrac=delaySamples-(float)delayInt;int read0=scannerWrite-delayInt;while(read0<0)read0+=delaySize;int read1=read0-1;if(read1<0)read1+=delaySize;float scanned=scannerDelay[(size_t)read0]*(1.0f-delayFrac)+scannerDelay[(size_t)read1]*delayFrac;scannerDelay[(size_t)scannerWrite]=sum;if(++scannerWrite>=delaySize)scannerWrite=0;float scannerOut=scanner==0?sum:scanner<=3?sum*.68f+scanned*.52f:scanned;rotarySpeaker.setMode(rotary);auto spun=rotarySpeaker.process(scannerOut);float rm=rotaryMixSmooth.getNextValue(),w=widthSmooth.getNextValue();float left=scannerOut+(spun[0]-scannerOut)*rm,right=scannerOut+(spun[1]-scannerOut)*rm;float mid=(left+right)*.5f,side=(left-right)*.5f*w;left=mid+side;right=mid-side;float tc=1-std::exp(-juce::MathConstants<float>::twoPi*toneSmooth.getNextValue()/(float)sr);toneState[0]+=tc*(left-toneState[0]);toneState[1]+=tc*(right-toneState[1]);left=toneState[0]-dcInput[0]+outputDcCoefficient()*dcOutput[0];right=toneState[1]-dcInput[1]+outputDcCoefficient()*dcOutput[1];dcInput[0]=toneState[0];dcInput[1]=toneState[1];dcOutput[0]=left;dcOutput[1]=right;float out=juce::Decibels::decibelsToGain(outputSmooth.getNextValue());left=protect(left*out);right=protect(right*out);buffer.setSample(0,n,left);if(buffer.getNumChannels()>1)buffer.setSample(1,n,right);peak=juce::jmax(peak,juce::jmax(std::abs(left),std::abs(right)));if(++scopeDivider>=scopeDecimation){scopeDivider=0;int i=uiScopeWrite.load(std::memory_order_relaxed);uiScopeWrite.store((i+1)%scopeSize,std::memory_order_relaxed);uiScope[(size_t)i].store(left);}sampleClock+=1;for(size_t channel=0;channel<wheelClock.size();++channel){if(bendSmooth[channel].isSmoothing())wheelSpeed[channel]=std::exp2((double)bendSmooth[channel].getNextValue()/6.0);wheelClock[channel]+=wheelSpeed[channel];}}
        uiPeak=juce::jmax(peak,uiPeak*.86f);uiEnergy.store(uiPeak);uiActiveVoices.store(active);uiHornHz.store(rotarySpeaker.currentHornHz());uiDrumHz.store(rotarySpeaker.currentDrumHz());uiScanner.store((float)(.5+.5*std::sin(scannerPhase)));
        // For the display only: turn the pictured rotors by what the cabinet turned in this stretch.
        hornTurn+=(double)rotarySpeaker.currentHornHz()*count/sr;hornTurn-=std::floor(hornTurn);
        drumTurn+=(double)rotarySpeaker.currentDrumHz()*count/sr;drumTurn-=std::floor(drumTurn);
        uiHornTurn.store((float)hornTurn,std::memory_order_relaxed);uiDrumTurn.store((float)drumTurn,std::memory_order_relaxed);
    }
    void OrganProcessor::processBlock(juce::AudioBuffer<float>&buffer,juce::MidiBuffer&midi){juce::ScopedNoDenormals no;pullParameters();buffer.clear();int position=0;for(const auto meta:midi){int s=juce::jlimit(position,buffer.getNumSamples(),meta.samplePosition);if(s>position)processRange(buffer,position,s-position);handleMidi(meta.getMessage());position=s;}if(position<buffer.getNumSamples())processRange(buffer,position,buffer.getNumSamples()-position);midi.clear();}
    juce::AudioProcessorEditor*OrganProcessor::createEditor(){return new OrganEditor(*this);}
}
#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor*JUCE_CALLTYPE createPluginFilter(){return new dishsoap::OrganProcessor();}
#endif
