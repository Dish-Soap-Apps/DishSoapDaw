#include "Looper.h"
#include "LooperEditor.h"

#include <cmath>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    APVTS::ParameterLayout LooperProcessor::layout()
    {
        using namespace juce; APVTS::ParameterLayout result;
        result.add (std::make_unique<AudioParameterChoice> (ParameterID { "bars", 1 }, "Loop Bars",
            StringArray { "1", "2", "4", "8" }, 0));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "quantize", 1 }, "Quantized Start", true));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "followTempo", 1 }, "Follow Host Tempo", true));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "reverse", 1 }, "Reverse", false));
        result.add (std::make_unique<AudioParameterBool> (ParameterID { "halfSpeed", 1 }, "Half Speed", false));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "input", 1 }, "Record Input",
            NormalisableRange<float> (-18, 6, .1f), 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "overdub", 1 }, "Overdub Level",
            NormalisableRange<float> (0, 1.5f, .001f), .78f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "decay", 1 }, "Loop Decay",
            NormalisableRange<float> (.5f, 1, .001f), 1));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "mutation", 1 }, "Mutation",
            NormalisableRange<float> (0, 1, .001f), 0));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "wow", 1 }, "Tape Wow",
            NormalisableRange<float> (0, 1, .001f), .08f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "tone", 1 }, "Loop Tone",
            NormalisableRange<float> (900, 16000, 1, .45f), 11000));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "drive", 1 }, "Tape Drive",
            NormalisableRange<float> (0, 1, .001f), .12f));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "mix", 1 }, "Loop Level",
            NormalisableRange<float> (0, 1, .001f), 1));
        result.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-18, 6, .1f), -2));
        for (const auto& trigger : std::array<std::pair<const char*, const char*>, 6> {{
            { "recordTrigger", "Record Trigger" }, { "playTrigger", "Play Trigger" },
            { "overdubTrigger", "Overdub Trigger" }, { "clearTrigger", "Clear Trigger" },
            { "undoTrigger", "Undo Trigger" }, { "mutateTrigger", "Mutate Trigger" } }})
            result.add (std::make_unique<AudioParameterBool> (ParameterID { trigger.first, 1 }, trigger.second, false));
        return result;
    }

    LooperProcessor::LooperProcessor() : PluginBase ("Dish Soap Looper", layout(), Kind::effect)
    {
        barsParam=apvts.getRawParameterValue("bars");quantizeParam=apvts.getRawParameterValue("quantize");followTempoParam=apvts.getRawParameterValue("followTempo");reverseParam=apvts.getRawParameterValue("reverse");halfSpeedParam=apvts.getRawParameterValue("halfSpeed");inputParam=apvts.getRawParameterValue("input");overdubParam=apvts.getRawParameterValue("overdub");decayParam=apvts.getRawParameterValue("decay");mutationParam=apvts.getRawParameterValue("mutation");wowParam=apvts.getRawParameterValue("wow");toneParam=apvts.getRawParameterValue("tone");driveParam=apvts.getRawParameterValue("drive");mixParam=apvts.getRawParameterValue("mix");outputParam=apvts.getRawParameterValue("output");
        const std::array<const char*,6> triggerIds {"recordTrigger","playTrigger","overdubTrigger","clearTrigger","undoTrigger","mutateTrigger"};
        for(size_t i=0;i<triggerIds.size();++i)triggerParams[i]=apvts.getRawParameterValue(triggerIds[i]);
        tailSeconds=64;
        auto p=[](const char*n,float reverse,float half,float overdub,float decay,float mutation,float wow,float tone,float drive,float mix,float output){return FactoryPreset{n,{{"bars",0},{"quantize",1},{"followTempo",1},{"reverse",reverse},{"halfSpeed",half},{"input",0},{"overdub",overdub},{"decay",decay},{"mutation",mutation},{"wow",wow},{"tone",tone},{"drive",drive},{"mix",mix},{"output",output}}};};
        factoryPresets={
            p("Init",0,0,.78f,1,0,.08f,11000,.12f,1,-2),p("Clean One Bar",0,0,.72f,1,0,0,16000,0,1,2),p("Warm Tape Loop",0,0,.68f,.99f,.04f,.18f,7200,.34f,1,-5.7f),p("Half Time Bloom",0,1,.74f,.995f,.08f,.26f,8400,.22f,1,-3.5f),p("Reverse Memory",1,0,.70f,1,.06f,.12f,10500,.18f,1,-3.3f),p("Reverse Half",1,1,.64f,.98f,.16f,.30f,6800,.38f,1,-5.6f),p("Fading Phrase",0,0,.76f,.82f,0,.08f,9000,.20f,1,-2.5f),p("Endless Bed",0,0,.62f,1,.08f,.16f,9800,.28f,1,-5),p("Dusty Cassette",0,0,.68f,.96f,.24f,.62f,4300,.52f,1,-7.1f),p("Worn Reversal",1,0,.66f,.93f,.32f,.54f,5100,.48f,1,-6.7f),p("Slow Aquarium",0,1,.58f,.98f,.42f,.48f,6200,.26f,1,-4),p("Backward Clouds",1,1,.56f,.99f,.48f,.40f,7400,.32f,1,-4.9f),p("Mutation Light",0,0,.72f,1,.22f,.12f,12000,.12f,1,-2),p("Mutation Medium",0,0,.66f,.98f,.52f,.28f,8800,.24f,1,-4.1f),p("Mutation Heavy",0,0,.60f,.95f,.86f,.44f,6600,.40f,1,-5.8f),p("Shifting Reverse",1,0,.62f,.97f,.72f,.36f,7600,.34f,1,-5.5f),p("Overdub Stack",0,0,1.12f,.94f,.10f,.14f,9200,.30f,1,-4.8f),p("Ghost Overdub",0,0,.34f,.88f,.28f,.22f,6800,.24f,1,-3.6f),p("Fripper Loop",0,0,.76f,.91f,.38f,.30f,8200,.42f,1,-6),p("Ambient Return",0,1,.54f,.99f,.34f,.38f,10500,.18f,.82f,-1.9f),p("Narrow Telephone",0,0,.70f,.92f,.18f,.16f,1900,.58f,1,-7.3f),p("Saturated Circle",0,0,.88f,.96f,.12f,.24f,7800,1,1,-9.4f),p("Dissolving Tape",1,1,.52f,.72f,.64f,.86f,2800,.72f,1,-6.9f),p("Loop Laboratory",1,0,1.18f,.90f,1,1,3600,1,1,-8.7f)};
        jassert(validateFactoryPrograms().wasOk());
    }

    float LooperProcessor::protect(float x)noexcept{if(!std::isfinite(x))return 0;float m=std::abs(x);if(m<=.98f)return x;return std::copysign(.98f+.02f*(1-std::exp(-(m-.98f)*4)),x);}
    float LooperProcessor::readCubicWrapped(const std::vector<Sample>&b,int length,double position)noexcept
    {if(length<2)return 0;while(position<0)position+=length;while(position>=length)position-=length;int i=(int)std::floor(position);float t=(float)(position-i);auto at=[&](int n)->float{n%=length;if(n<0)n+=length;return b[(size_t)n];};float ym=at(i-1),y0=at(i),y1=at(i+1),y2=at(i+2);float c1=.5f*(y1-ym),c2=ym-2.5f*y0+2*y1-.5f*y2,c3=.5f*(y2-ym)+1.5f*(y0-y1);return((c3*t+c2)*t+c1)*t+y0;}
    void LooperProcessor::resetSmoother(juce::SmoothedValue<float>&s,float v,double seconds){s.reset(sr,seconds);s.setCurrentAndTargetValue(v);}
    bool LooperProcessor::consumeRequest(std::atomic<std::uint32_t>&counter,std::uint32_t&handled)noexcept{auto now=counter.load(std::memory_order_relaxed);if(now==handled)return false;handled=now;return true;}
    void LooperProcessor::clearLoop(){if(audioStorage)audioStorage->length.store(0);loopLength=recordPosition=targetRecordSamples=0;pendingRecord=recording=playing=overdubbing=false;playPosition=0;undoAvailable=false;playbackDecayGain=1;uiPosition.store(0);uiRecordedSeconds.store(0);uiUndoAvailable.store(false);for(auto&v:uiWaveform)v.store(0);}
    void LooperProcessor::beginRecording(double bpm){sourceRate=sr;if(audioStorage)audioStorage->length.store(0);pendingRecord=false;recording=true;playing=overdubbing=false;recordPosition=0;loopLength=0;recordedBpm=bpm;static constexpr int beats[]{4,8,16,32};targetRecordSamples=juce::jlimit(256,maximumSamples,(int)std::round(beats[juce::jlimit(0,3,(int)barsParam->load())]*60.0/bpm*sr));playbackDecayGain=1;undoAvailable=false;for(auto&v:uiWaveform)v.store(0);}
    void LooperProcessor::finishRecording(){if(recordPosition<256){clearLoop();return;}loopLength=recordPosition;recording=false;playing=true;overdubbing=false;playPosition=0;playbackDecayGain=1;uiRecordedSeconds.store((float)(loopLength/sourceRate));}
    void LooperProcessor::toggleOverdub(){if(loopLength<=0)return;overdubbing=!overdubbing;playing=true;if(overdubbing){backupCount=0;lastBackupIndex=-1;undoAvailable=false;}}
    void LooperProcessor::performUndo(){if(!undoAvailable||loopLength<=0)return;activeBank=1-activeBank;refreshWaveform();}

    void LooperProcessor::prepareToPlay (double sampleRate, int)
    {
        std::lock_guard<std::mutex> guard (stateMutex);
        const auto snapshot = snapshotLoopLocked();
        sr = juce::jmax (8000.0, sampleRate);
        maximumSamples = (int) std::ceil (sr * 64.0);
        const int length = snapshot.audio.buffer ? snapshot.audio.buffer->getNumSamples() : 0;
        auto next = std::make_unique<LoopStorage> (std::max (maximumSamples, length));
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < length; ++i)
                next->banks[0][(size_t) channel][(size_t) i] = snapshot.audio.buffer->getSample (channel, i);
        next->length.store (length);
        next->rate.store (length > 0 ? snapshot.audio.sampleRate : sr);
        next->bpm.store (snapshot.bpm);
        next->position.store (snapshot.position);
        next->decayGain.store (snapshot.decayGain);
        next->play.store (snapshot.play);
        next->seed.store (snapshot.seed);
        publishStorageLocked (std::move (next));
        adoptPublishedStorage();
        toneState.fill (0); dcInput.fill (0); dcOutput.fill (0);
        wowPhase = internalPpq = 0;
        for (size_t i = 0; i < lastTriggerState.size(); ++i)
            lastTriggerState[i] = triggerParams[i]->load() > .5f;
        handledRecord = recordRequests.load(); handledPlay = playRequests.load();
        handledOverdub = overdubRequests.load(); handledClear = clearRequests.load();
        handledUndo = undoRequests.load(); handledMutate = mutateRequests.load();
        resetSmoother (inputSmooth, juce::Decibels::decibelsToGain (inputParam->load()), .02);
        resetSmoother (overdubSmooth, overdubParam->load(), .02);
        resetSmoother (decaySmooth, decayParam->load(), .04);
        resetSmoother (mutationSmooth, mutationParam->load(), .04);
        resetSmoother (wowSmooth, wowParam->load(), .05);
        resetSmoother (toneSmooth, toneParam->load(), .04);
        resetSmoother (driveSmooth, driveParam->load(), .03);
        resetSmoother (mixSmooth, mixParam->load(), .03);
        resetSmoother (outputSmooth, juce::Decibels::decibelsToGain (outputParam->load()), .03);
    }

    void LooperProcessor::processBlock(juce::AudioBuffer<float>&buffer,juce::MidiBuffer&midi)
    {
        juce::ignoreUnused(midi);juce::ScopedNoDenormals noDenormals;
        struct Reader
        {
            std::atomic<unsigned>& count;
            explicit Reader (std::atomic<unsigned>& c) : count (c) { count.fetch_add (1); }
            ~Reader() { count.fetch_sub (1); }
        } reader (audioReaders);
        adoptPublishedStorage();if(!audioStorage)return;
        sanitiseAudioInput(buffer);auto main=getBusBuffer(buffer,false,0);int channels=juce::jmin(2,main.getNumChannels());if(channels==0)return;
        double bpm=120,hostPpq=0;bool hostPlaying=false,hasPpq=false;if(auto*ph=getPlayHead())if(auto pos=ph->getPosition()){if(auto b=pos->getBpm())bpm=*b;if(auto ppq=pos->getPpqPosition()){hostPpq=*ppq;hasPpq=true;}hostPlaying=pos->getIsPlaying();}bpm=juce::jlimit(30.0,300.0,bpm);double ppqStart=hostPlaying&&hasPpq?hostPpq:internalPpq,ppqPerSample=(bpm/60.0)/sr;uiBpm.store((float)bpm);uiHostSync.store(hostPlaying&&hasPpq);
        bool commands[6]{consumeRequest(recordRequests,handledRecord),consumeRequest(playRequests,handledPlay),consumeRequest(overdubRequests,handledOverdub),consumeRequest(clearRequests,handledClear),consumeRequest(undoRequests,handledUndo),consumeRequest(mutateRequests,handledMutate)};for(int i=0;i<6;++i){bool now=triggerParams[(size_t)i]->load()>.5f;commands[i]|=now&&!lastTriggerState[(size_t)i];lastTriggerState[(size_t)i]=now;}
        if(commands[3])clearLoop();if(commands[4])performUndo();if(commands[5]){mutationSeed=mutationSeed*1664525u+1013904223u;uiMutationSeed.store((int)(mutationSeed&0x7fffffff));}if(commands[1]&&loopLength>0){playing=!playing;if(!playing)overdubbing=false;playbackDecayGain=1;}if(commands[2])toggleOverdub();if(commands[0]){if(recording)finishRecording();else if(pendingRecord)pendingRecord=false;else if(quantizeParam->load()>.5f){pendingRecord=true;pendingRecordPpq=std::ceil(ppqStart-1.0e-9);}else beginRecording(bpm);}
        auto& loopBuffer=audioStorage->banks[(size_t)activeBank];
        auto& undoBuffer=audioStorage->banks[(size_t)(1-activeBank)];
        const bool loopChangedThisBlock=pendingRecord||recording||overdubbing||std::any_of(std::begin(commands),std::end(commands),[](bool v){return v;});
        if(loopChangedThisBlock)revision.fetch_add(1);
        inputSmooth.setTargetValue(juce::Decibels::decibelsToGain(inputParam->load()));overdubSmooth.setTargetValue(overdubParam->load());decaySmooth.setTargetValue(decayParam->load());mutationSmooth.setTargetValue(mutationParam->load());wowSmooth.setTargetValue(wowParam->load());toneSmooth.setTargetValue(toneParam->load());driveSmooth.setTargetValue(driveParam->load());mixSmooth.setTargetValue(mixParam->load());outputSmooth.setTargetValue(juce::Decibels::decibelsToGain(outputParam->load()));float inPeak=0,outPeak=0;
        for(int n=0;n<main.getNumSamples();++n)
        {
            double ppq=ppqStart+n*ppqPerSample;if(pendingRecord&&ppq+1e-9>=pendingRecordPpq)beginRecording(bpm);float inputGain=inputSmooth.getNextValue(),overdubLevel=overdubSmooth.getNextValue(),decay=decaySmooth.getNextValue(),mutation=mutationSmooth.getNextValue(),wow=wowSmooth.getNextValue(),tone=toneSmooth.getNextValue(),drive=driveSmooth.getNextValue(),mix=mixSmooth.getNextValue(),output=outputSmooth.getNextValue();std::array<float,2>dry{};for(int c=0;c<channels;++c){dry[(size_t)c]=main.getSample(c,n);inPeak=juce::jmax(inPeak,std::abs(dry[(size_t)c]));}
            if(recording){for(int c=0;c<2;++c){float v=dry[(size_t)juce::jmin(c,channels-1)]*inputGain;loopBuffer[(size_t)c][(size_t)recordPosition]=v;}int bucket=recordPosition*waveformPoints/juce::jmax(1,targetRecordSamples);if(bucket<waveformPoints){float v=std::abs((float)loopBuffer[0][(size_t)recordPosition]);uiWaveform[(size_t)bucket].store(juce::jmax(v,uiWaveform[(size_t)bucket].load()));}if(++recordPosition>=targetRecordSamples)finishRecording();}
            std::array<float,2>wet{};if(playing&&loopLength>1){float direction=reverseParam->load()>.5f?-1.0f:1.0f;float speed=(halfSpeedParam->load()>.5f?.5f:1.0f);if(followTempoParam->load()>.5f)speed*=(float)(bpm/recordedBpm);speed*=(float)(sourceRate/sr);double phase=playPosition/(double)loopLength;double warp=std::sin(juce::MathConstants<double>::twoPi*(phase*7.0+(mutationSeed&255u)/255.0))*mutation*loopLength*.018;double wobble=std::sin(wowPhase)*wow*sourceRate*.0025;double readPosition=playPosition+warp+wobble;for(int c=0;c<2;++c)wet[(size_t)c]=readCubicWrapped(loopBuffer[(size_t)c],loopLength,readPosition)*playbackDecayGain;
                if(overdubbing){
                    const int index=juce::jlimit(0,loopLength-1,(int)std::floor(playPosition));
                    const bool newCell=(index!=lastBackupIndex);
                    const int stepSign=direction>=0.0f?1:-1;
                    // Cover stepped cells when speed > 1 and avoid double-decaying on repeated visits when speed < 1.
                    auto writeCell=[&](int cell,bool applyDecay,float weight){
                        if(applyDecay&&backupCount<loopLength){
                            for(int c=0;c<2;++c)undoBuffer[(size_t)c][(size_t)cell]=loopBuffer[(size_t)c][(size_t)cell];
                            if(++backupCount>=loopLength){undoAvailable=true;uiUndoAvailable.store(true);}
                        }
                        for(int c=0;c<2;++c){
                            const float in=dry[(size_t)juce::jmin(c,channels-1)]*inputGain;
                            const float base=applyDecay?(float)loopBuffer[(size_t)c][(size_t)cell]*decay:(float)loopBuffer[(size_t)c][(size_t)cell];
                            loopBuffer[(size_t)c][(size_t)cell]=protect(base+in*overdubLevel*weight);
                        }
                    };
                    if(newCell){
                        if(lastBackupIndex>=0){
                            int gap=(index-lastBackupIndex)*stepSign;
                            if(gap<0)gap+=loopLength;
                            if(gap>1&&gap<=8){
                                for(int s=1;s<gap;++s){
                                    int mid=(lastBackupIndex+s*stepSign)%loopLength;
                                    if(mid<0)mid+=loopLength;
                                    writeCell(mid,true,1.0f);
                                }
                            }
                        }
                        const float firstWeight=juce::jmin(1.0f,std::abs(speed));
                        writeCell(index,true,firstWeight);
                        lastBackupIndex=index;
                    }else{
                        writeCell(index,false,juce::jmin(1.0f,std::abs(speed)));
                    }
                }
                if(!overdubbing){float perSampleDecay=std::pow(juce::jmax(.5f,decay),std::abs(speed)/(float)loopLength);playbackDecayGain*=perSampleDecay;}
                playPosition+=direction*speed;while(playPosition>=loopLength)playPosition-=loopLength;while(playPosition<0)playPosition+=loopLength;wowPhase+=juce::MathConstants<double>::twoPi*.37/sr;if(wowPhase>juce::MathConstants<double>::twoPi)wowPhase-=juce::MathConstants<double>::twoPi;uiPosition.store((float)(playPosition/loopLength));}
            float toneCoeff=1-std::exp(-juce::MathConstants<float>::twoPi*tone/(float)sr);for(int c=0;c<channels;++c){toneState[(size_t)c]+=toneCoeff*(wet[(size_t)c]-toneState[(size_t)c]);float shaped=std::tanh(toneState[(size_t)c]*(1+drive*6))/(1+drive*.65f);float result;if(loopLength<=1||(!playing&&!recording))result=dry[(size_t)c]*output;else if(mix<=1e-6f)result=dry[(size_t)c]*output;else{/* What you play always comes through; the control sets how loud the loop is under it. (As a blend, its default of 1 muted the playing while a loop ran.) */ float combined=dry[(size_t)c]+shaped*mix;float blocked=combined-dcInput[(size_t)c]+outputDcCoefficient()*dcOutput[(size_t)c];dcInput[(size_t)c]=combined;dcOutput[(size_t)c]=blocked;result=blocked*output;}result=protect(result);main.setSample(c,n,result);outPeak=juce::jmax(outPeak,std::abs(result));}
        }
        internalPpq=ppqStart+main.getNumSamples()*ppqPerSample;int state=loopLength<=0&&!recording&&!pendingRecord?0:pendingRecord?1:recording?2:overdubbing?4:playing?3:5;uiState.store(state);uiInputLevel.store(juce::jmax(inPeak,uiInputLevel.load()*.84f));uiOutputLevel.store(juce::jmax(outPeak,uiOutputLevel.load()*.84f));uiUndoAvailable.store(undoAvailable);if(loopLength>0)uiRecordedSeconds.store((float)(loopLength/sourceRate));publishLoopMetadata();if(loopChangedThisBlock)revision.fetch_add(1);
    }
    LooperProcessor::Snapshot LooperProcessor::snapshotLoopLocked() const
    {
        Snapshot snapshot;
        const auto* storage = ownedStorage.get();
        if (storage == nullptr) return snapshot;
        const int bank = juce::jlimit (0, 1, storage->bank.load());
        const int length = juce::jlimit (0, (int) storage->banks[(size_t) bank][0].size(), storage->length.load());
        snapshot.bpm = storage->bpm.load();
        snapshot.position = storage->position.load();
        snapshot.decayGain = storage->decayGain.load();
        snapshot.play = storage->play.load();
        snapshot.seed = storage->seed.load();
        if (length < 256) return snapshot;
        snapshot.audio = { std::make_shared<juce::AudioBuffer<float>> (2, length),
                           storage->rate.load(), "Recorded Loop" };
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < length; ++i)
                snapshot.audio.buffer->setSample (channel, i, storage->banks[(size_t) bank][(size_t) channel][(size_t) i]);
        return snapshot;
    }

    void LooperProcessor::collectRetiredStorageLocked()
    {
        if (audioReaders.load() == 0) retiredStorage.clear();
    }

    void LooperProcessor::publishStorageLocked (std::unique_ptr<LoopStorage> next)
    {
        if (ownedStorage != nullptr) retiredStorage.push_back (std::move (ownedStorage));
        ownedStorage = std::move (next);
        publishedStorage.store (ownedStorage.get());
        collectRetiredStorageLocked();
    }

    void LooperProcessor::adoptPublishedStorage() noexcept
    {
        auto* next = publishedStorage.load();
        if (next == nullptr || next == audioStorage) return;
        audioStorage = next;
        activeBank = next->bank.load();
        loopLength = next->length.load();
        sourceRate = next->rate.load();
        recordedBpm = next->bpm.load();
        playPosition = loopLength > 0 ? std::fmod (next->position.load(), (double) loopLength) : 0;
        playbackDecayGain = next->decayGain.load();
        mutationSeed = next->seed.load();
        recording = pendingRecord = overdubbing = undoAvailable = false;
        playing = loopLength > 0 && next->play.load();
        recordPosition = targetRecordSamples = backupCount = 0;
        lastBackupIndex = -1;
        toneState = dcInput = dcOutput = {};
        for (size_t i = 0; i < lastTriggerState.size(); ++i)
            lastTriggerState[i] = triggerParams[i]->load() > .5f;
        uiUndoAvailable.store (false);
        uiMutationSeed.store ((int) (mutationSeed & 0x7fffffffu));
        uiRecordedSeconds.store ((float) (loopLength / sourceRate));
        uiPosition.store (loopLength > 0 ? (float) (playPosition / loopLength) : 0);
        uiState.store (loopLength == 0 ? 0 : playing ? 3 : 5);
        refreshWaveform();
    }

    void LooperProcessor::refreshWaveform() noexcept
    {
        // Bounded display sampling, not a full multi-second scan in a callback.
        for (int bucket = 0; bucket < waveformPoints; ++bucket)
        {
            float peak = 0;
            if (audioStorage != nullptr && loopLength > 0)
                for (int tap = 0; tap < 16; ++tap)
                {
                    const int sample = (int) ((std::int64_t) (bucket * 16 + tap) * loopLength / (waveformPoints * 16));
                    peak = std::max (peak, std::abs ((float) audioStorage->banks[(size_t) activeBank][0][(size_t) sample]));
                }
            uiWaveform[(size_t) bucket].store (peak);
        }
    }

    void LooperProcessor::publishLoopMetadata() noexcept
    {
        audioStorage->bank.store (activeBank);
        audioStorage->rate.store (sourceRate);
        audioStorage->bpm.store (recordedBpm);
        audioStorage->position.store (playPosition);
        audioStorage->decayGain.store (playbackDecayGain);
        audioStorage->play.store (playing || recording);
        audioStorage->seed.store (mutationSeed);
        audioStorage->length.store (recording ? recordPosition : loopLength);
    }

    void LooperProcessor::getStateInformation (juce::MemoryBlock& destination)
    {
        std::lock_guard<std::mutex> guard (stateMutex);
        const auto capturedRevision = revision.load();
        const auto snapshot = snapshotLoopLocked();
        auto xml = createParameterStateXml();
        if (xml == nullptr) return;
        xml->deleteAllChildElementsWithTagName ("LooperAudio");
        auto* audio = xml->createNewChildElement ("LooperAudio");
        audio->setAttribute ("version", 1);
        audio->setAttribute ("bpm", snapshot.bpm);
        audio->setAttribute ("position", snapshot.position);
        audio->setAttribute ("decayGain", snapshot.decayGain);
        audio->setAttribute ("playing", snapshot.play);
        audio->setAttribute ("seed", juce::String ((juce::int64) snapshot.seed));
        if (snapshot.audio.buffer != nullptr)
            audio->setAttribute ("wav", encodeAudioBase64 (*snapshot.audio.buffer, snapshot.audio.sampleRate));
        copyXmlToBinary (*xml, destination);
        // A live overdub may keep changing while this snapshot is copied. It
        // remains marked changed in that case; stop overdub for an exact take.
        savedRevision.store (capturedRevision);
        collectRetiredStorageLocked();
    }

    void LooperProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr || ! isValidParameterStateXml (*xml)) return;
        Snapshot snapshot;
        if (const auto* audio = xml->getChildByName ("LooperAudio"))
        {
            if (audio->getIntAttribute ("version") != 1) return;
            snapshot.bpm = audio->getDoubleAttribute ("bpm", 120);
            snapshot.position = audio->getDoubleAttribute ("position", 0);
            snapshot.decayGain = (float) audio->getDoubleAttribute ("decayGain", 1);
            snapshot.play = audio->getBoolAttribute ("playing", true);
            snapshot.seed = (std::uint32_t) audio->getStringAttribute ("seed", "1").getLargeIntValue();
            if (! std::isfinite (snapshot.bpm) || snapshot.bpm < 30 || snapshot.bpm > 300
                || ! std::isfinite (snapshot.position) || snapshot.position < 0
                || ! std::isfinite (snapshot.decayGain) || snapshot.decayGain < 0 || snapshot.decayGain > 1) return;
            const auto wav = audio->getStringAttribute ("wav");
            if (wav.isNotEmpty())
            {
                juce::AudioFormatManager formats; formats.registerBasicFormats();
                snapshot.audio = decodeAudioBase64 (formats, wav, 64.001, 2);
                if (snapshot.audio.buffer == nullptr || snapshot.audio.buffer->getNumSamples() < 256) return;
            }
        }
        std::lock_guard<std::mutex> guard (stateMutex);
        const int length = snapshot.audio.buffer != nullptr ? snapshot.audio.buffer->getNumSamples() : 0;
        auto next = std::make_unique<LoopStorage> (std::max (maximumSamples, length));
        if (length > 0)
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < length; ++i)
                {
                    const float value = snapshot.audio.buffer->getSample (
                        juce::jmin (channel, snapshot.audio.buffer->getNumChannels() - 1), i);
                    next->banks[0][(size_t) channel][(size_t) i] = std::isfinite (value) ? value : 0.0f;
                }
        next->length.store (length);
        next->rate.store (length > 0 ? snapshot.audio.sampleRate : sr);
        next->bpm.store (snapshot.bpm); next->position.store (snapshot.position);
        next->decayGain.store (snapshot.decayGain); next->play.store (snapshot.play); next->seed.store (snapshot.seed);
        xml->deleteAllChildElementsWithTagName ("LooperAudio");
        restoreParameterStateXml (*xml);
        publishStorageLocked (std::move (next));
        savedRevision.store (revision.fetch_add (1) + 1);
    }

    juce::Result LooperProcessor::exportLoop (const juce::File& destination)
    {
        Snapshot snapshot;
        {
            std::lock_guard<std::mutex> guard (stateMutex);
            snapshot = snapshotLoopLocked();
            collectRetiredStorageLocked();
        }
        if (snapshot.audio.buffer == nullptr) return juce::Result::fail ("Record a loop before exporting.");
        snapshot.audio.buffer->applyGain (snapshot.decayGain);
        juce::TemporaryFile temporary (destination);
        auto stream = std::unique_ptr<juce::OutputStream> (temporary.getFile().createOutputStream());
        if (stream == nullptr) return juce::Result::fail ("Cannot write to the selected folder.");
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
            .withSampleRate (snapshot.audio.sampleRate).withNumChannels (2).withBitsPerSample (32)
            .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (
                *snapshot.audio.buffer, 0, snapshot.audio.buffer->getNumSamples()))
            return juce::Result::fail ("The loop could not be written.");
        writer.reset();
        return temporary.overwriteTargetFileWithTemporary()
            ? juce::Result::ok() : juce::Result::fail ("Could not finish saving the WAV file.");
    }

    juce::AudioProcessorEditor*LooperProcessor::createEditor(){return new LooperEditor(*this);}
}
#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor*JUCE_CALLTYPE createPluginFilter(){return new dishsoap::LooperProcessor();}
#endif
