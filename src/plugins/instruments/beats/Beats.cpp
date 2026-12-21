#include "Beats.h"
#include "core/StarterContent.h"
#include "dsp/StepSequencer.h"
#include <cmath>
#include <vector>
#include <algorithm>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    struct PadDefault { int note; const char* name; int choke; };
    static const PadDefault kDefaults[kBeatsPads] = {
        { 36, "Kick",      0 }, { 38, "Snare",    0 }, { 37, "Rim",      0 }, { 39, "Clap",    0 },
        { 42, "ClosedHat", 1 }, { 46, "OpenHat",  1 }, { 44, "PedalHat", 1 }, { 54, "Tamb",    0 },
        { 45, "LowTom",    0 }, { 47, "MidTom",   0 }, { 48, "HiTom",    0 }, { 50, "HiTom2",  0 },
        { 49, "Crash",     0 }, { 51, "Ride",     0 }, { 55, "Splash",   0 }, { 53, "Bell",    0 },
    };

    // ── Factory grooves ──────────────────────────────────────────────────────
    // A groove is pure step data, so it works with WHATEVER kit is loaded - the
    // pads are addressed by index, and index means the same role in every kit
    // (see kDefaults above: 0 kick, 1 snare, 4 closed hat, and so on).
    //
    // Each row is one pad's steps, read left to right:
    //   'X' accent (vel 120) · 'x' normal (100) · 'o' ghost (55) · '.' or ' ' rest
    // A row may be shorter than the pattern (it just stops) and pads with no row
    // stay silent. `reso` matches the Resolution param: 0 = 1/8, 1 = 1/16, 2 = 1/32.
    struct FactoryGroove
    {
        const char* name;
        int steps;
        int reso;
        float swing;
        const char* rows[kBeatsPads];
    };

    static const FactoryGroove kGrooves[] = {
        //                          kick             snare            rim   clap             CH               OH               ped   tamb  toms(4)              crash ride             splash bell
        { "Four on the Floor", 16, 1, 0.0f,  { "X...x...X...x...", "....X.......X...", "", "....x.......x...", "..x...x...x...x.", "", "", "", "", "", "", "", "", "", "", "" } },
        { "House Shuffle",     16, 1, 0.18f, { "X...x...X...x...", "....X.......X...", "", "", "..x.x.x.x.x.x.x.", "......x.......x.", "", "", "", "", "", "", "", "", "", "" } },
        { "Techno",            16, 1, 0.0f,  { "X...X...X...X...", "", "", "....x.......x...", "..x...x...x...x.", "..........x.....", "", "", "", "", "", "", "", "", "", "" } },
        { "Disco",             16, 1, 0.0f,  { "X...x...X...x...", "....X.......X...", "", "", "x.x.x.x.x.x.x.x.", "..x...x...x...x.", "", "", "", "", "", "", "", "", "", "" } },
        { "Rock Beat",         16, 1, 0.0f,  { "X.......X..x....", "....X.......X...", "", "", "x.x.x.x.x.x.x.x.", "", "", "", "", "", "", "", "", "", "", "" } },
        { "Half Time",         16, 1, 0.0f,  { "X.......x.......", "........X.......", "", "", "x...x...x...x...", "", "", "", "", "", "", "", "", "", "", "" } },
        { "Boom Bap",          16, 1, 0.12f, { "X.....x...X.....", "....X.......X...", "", "", "x.x.x.x.x.x.x.x.", "", "", "", "", "", "", "", "", "", "", "" } },
        { "Funk Groove",       16, 1, 0.10f, { "X..x..x...x..x..", "....X..o....X..o", "", "", "x.xxx.xxx.xxx.xx", "", "", "", "", "", "", "", "", "", "", "" } },
        { "Breakbeat",         16, 1, 0.0f,  { "X.....x.....x...", "....X..o..X.X...", "", "", "x.x.x.x.x.x.x.x.", "..........x.....", "", "", "", "", "", "", "", "", "", "" } },
        { "Garage Swing",      16, 1, 0.55f, { "X.......X..x....", "....X.......X...", "", "", "x.x.x.x.x.x.x.x.", "......x.......x.", "", "", "", "", "", "", "", "", "", "" } },
        { "Reggaeton",         16, 1, 0.0f,  { "X.....x.X.....x.", "...x..x....x..x.", "", "", "x.x.x.x.x.x.x.x.", "", "", "", "", "", "", "", "", "", "", "" } },
        { "Latin Ride",        16, 1, 0.0f,  { "X.....x...X.....", "", "..x..x..x..x..x.", "", "", "", "", "", "", "", "", "", "", "x.xxx.xxx.xxx.xx", "", "" } },
        { "Trap Hats",         32, 2, 0.0f,  { "X...........x.........x.........", "........X...............X.......", "", "", "x.x.x.xxx.x.x.xxxx.x.x.x.xxxxxx.", "", "", "", "", "", "", "", "", "", "", "" } },
        { "Drum and Bass",     32, 2, 0.0f,  { "X.............x.......X.........", "........X...............X....o..", "", "", "x...x...x...x...x...x...x...x...", "..............x.................", "", "", "", "", "", "", "", "", "", "" } },
        { "Minimal Tick",      16, 1, 0.0f,  { "X.......X.......", "", "", "", "..x...x...x...x.", "", "", "....o.......o...", "", "", "", "", "", "", "", "" } },
        { "Tom Fill",          16, 1, 0.0f,  { "X...............", "....X...........", "", "", "", "", "", "", "........x.x.....", "..........x.x...", "............x.x.", "..............xX", "", "", "", "" } },
    };

    static constexpr int kNumGrooves = (int) (sizeof (kGrooves) / sizeof (kGrooves[0]));

    int BeatsProcessor::getNumFactoryGrooves()            { return kNumGrooves; }
    juce::String BeatsProcessor::factoryGrooveName (int i)
    {
        return juce::isPositiveAndBelow (i, kNumGrooves) ? juce::String (kGrooves[(size_t) i].name)
                                                         : juce::String();
    }

    void BeatsProcessor::loadFactoryGroove (int index)
    {
        if (! juce::isPositiveAndBelow (index, kNumGrooves)) return;
        const auto& g = kGrooves[(size_t) index];

        // Message thread only. The sequencer reads these steps on the audio
        // thread, exactly as it does while you click steps in the grid, so a
        // load that lands mid-bar can only mistime the step being read - it
        // never allocates or blocks. Clear first so the old groove can't show
        // through the new one's rests.
        auto& pat = patterns[(size_t) curEditPattern];
        for (auto& padRow : pat)
            for (auto& st : padRow)
                st = {};

        for (int p = 0; p < kBeatsPads; ++p)
        {
            const char* row = g.rows[(size_t) p];
            if (row == nullptr) continue;

            for (int s = 0; s < kBeatsSteps && row[s] != '\0'; ++s)
            {
                const char c = row[s];
                if (c == '.' || c == ' ') continue;
                pat[(size_t) p][(size_t) s].on  = true;
                pat[(size_t) p][(size_t) s].vel = (juce::uint8) (c == 'X' ? 120 : c == 'o' ? 55 : 100);
            }
        }

        // The groove only means what it says at its own length/resolution.
        if (auto* lp = apvts.getParameter ("length"))   lp->setValueNotifyingHost (lp->convertTo0to1 ((float) g.steps));
        setPatternLength (curEditPattern, g.steps, false);
        for (auto& cycle : padCycleLengths[(size_t) curEditPattern])
            cycle.store (0, std::memory_order_release);
        if (auto* rp = apvts.getParameter ("reso"))     rp->setValueNotifyingHost (rp->convertTo0to1 ((float) g.reso));
        if (auto* sp = apvts.getParameter ("swing"))    sp->setValueNotifyingHost (sp->convertTo0to1 (g.swing));

        sendChangeMessage();
    }

    APVTS::ParameterLayout BeatsProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "level", 1 }, "Level",
                   NormalisableRange<float> (-24.0f, 6.0f, 0.1f), -4.4f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "swing", 1 }, "Swing",
                   NormalisableRange<float> (0.0f, 0.75f, 0.01f), 0.0f));
        l.add (std::make_unique<AudioParameterInt>   (ParameterID { "length", 1 }, "Length", 1, kBeatsSteps, 16));
        l.add (std::make_unique<AudioParameterChoice>(ParameterID { "reso", 1 }, "Resolution",
                   StringArray { "1/8", "1/16", "1/32" }, 1));
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "play", 1 }, "Play", false));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "rvbdecay", 1 }, "Reverb Decay",
                   NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.55f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "dlytime", 1 }, "Delay Time",
                   NormalisableRange<float> (20.0f, 1000.0f, 1.0f, 0.4f), 300.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "dlyfb", 1 }, "Delay Feedback",
                   NormalisableRange<float> (0.0f, 0.9f, 0.001f), 0.4f));
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "song", 1 }, "Song", false));
        l.add (std::make_unique<AudioParameterBool>  (ParameterID { "record", 1 }, "Record", false));
        l.add (std::make_unique<AudioParameterChoice>(ParameterID { "recquant", 1 }, "Record Quantize",
                   StringArray { "Off", "50%", "100%" }, 2));
        return l;
    }

    BeatsProcessor::BeatsProcessor()
        : PluginBase ("Dish Soap Beats", layout(), true, false, kBeatsPads)
    {
        formats.registerBasicFormats();
        levelParam    = apvts.getRawParameterValue ("level");
        swingParam    = apvts.getRawParameterValue ("swing");
        lengthParam   = apvts.getRawParameterValue ("length");
        resoParam     = apvts.getRawParameterValue ("reso");
        playParam     = apvts.getRawParameterValue ("play");
        rvbDecayParam = apvts.getRawParameterValue ("rvbdecay");
        dlyTimeParam  = apvts.getRawParameterValue ("dlytime");
        dlyFbParam    = apvts.getRawParameterValue ("dlyfb");
        songParam     = apvts.getRawParameterValue ("song");
        recordParam   = apvts.getRawParameterValue ("record");
        recordQuantParam = apvts.getRawParameterValue ("recquant");

        for (auto& length : patternLengths) length.store (16, std::memory_order_relaxed);
        for (auto& pattern : padCycleLengths)
            for (auto& cycle : pattern) cycle.store (0, std::memory_order_relaxed);
        apvts.addParameterListener ("length", this);
        startTimerHz (30);

        for (int i = 0; i < kBeatsPads; ++i)
        {
            pads[(size_t) i].note = kDefaults[i].note;
            pads[(size_t) i].name = kDefaults[i].name;
            pads[(size_t) i].chokeGroup = kDefaults[i].choke;
            auto sound = starter::drum (i);
            pads[(size_t) i].layers.push_back ({ sound.buffer, sound.sampleRate, sound.name, true });
        }

        // Publish the groove library as real factory programs, including the
        // step grid that lives outside the APVTS parameter tree. These remain
        // kit-independent and therefore preserve any samples already loaded.
        factoryPresets.push_back ({ "Init Pattern",
                                   { { "level", -4.4f }, { "swing", 0.0f },
                                     { "length", 16.0f }, { "reso", 1.0f } },
                                   "beats-init-v1" });
        for (int i = 0; i < kNumGrooves; ++i)
        {
            const auto& groove = kGrooves[(size_t) i];
            FactoryPreset preset;
            preset.name = groove.name;
            preset.values = {
                { "level", -4.4f },
                { "swing", groove.swing },
                { "length", (float) groove.steps },
                { "reso", (float) groove.reso }
            };
            preset.extraState = "beats-groove-v1:" + juce::String (i);
            factoryPresets.push_back (std::move (preset));
        }
    }

    BeatsProcessor::~BeatsProcessor()
    {
        stopTimer();
        apvts.removeParameterListener ("length", this);
    }

    void BeatsProcessor::parameterChanged (const juce::String& parameterId, float value)
    {
        if (parameterId == "length")
        {
            const int pattern = juce::jlimit (0, kBeatsPatterns - 1,
                editPatternAtomic.load (std::memory_order_acquire));
            patternLengths[(size_t) pattern]
                .store (juce::jlimit (1, kBeatsSteps, juce::roundToInt (value)),
                        std::memory_order_release);
            const int newLength = juce::jlimit (1, kBeatsSteps, juce::roundToInt (value));
            for (auto& cycle : padCycleLengths[(size_t) pattern])
            {
                const int current = cycle.load (std::memory_order_relaxed);
                if (current > newLength) cycle.store (newLength, std::memory_order_release);
            }
        }
    }

    void BeatsProcessor::setPatternLength (int pattern, int steps, bool notifyHost)
    {
        pattern = juce::jlimit (0, kBeatsPatterns - 1, pattern);
        steps = juce::jlimit (1, kBeatsSteps, steps);
        patternLengths[(size_t) pattern].store (steps, std::memory_order_release);
        for (auto& cycle : padCycleLengths[(size_t) pattern])
        {
            const int current = cycle.load (std::memory_order_relaxed);
            if (current > steps) cycle.store (steps, std::memory_order_release);
        }
        if (notifyHost && pattern == curEditPattern)
            syncLengthParameterToEditPattern();
    }

    void BeatsProcessor::syncLengthParameterToEditPattern()
    {
        if (auto* parameter = apvts.getParameter ("length"))
        {
            const float normalized = parameter->convertTo0to1 ((float) patternLength (curEditPattern));
            if (std::abs (parameter->getValue() - normalized) > 1.0e-6f)
                parameter->setValueNotifyingHost (normalized);
        }
    }

    void BeatsProcessor::setPadCycleLength (int pattern, int padIndex, int steps)
    {
        pattern = juce::jlimit (0, kBeatsPatterns - 1, pattern);
        padIndex = juce::jlimit (0, kBeatsPads - 1, padIndex);
        padCycleLengths[(size_t) pattern][(size_t) padIndex]
            .store (steps <= 0 ? 0 : juce::jlimit (1, patternLength (pattern), steps),
                    std::memory_order_release);
        updateHostDisplay();
        sendChangeMessage();
    }

    void BeatsProcessor::applyRecordedHit (int pattern, int padIndex, int stepIndex,
                                           int velocity, int nudge)
    {
        pattern = juce::jlimit (0, kBeatsPatterns - 1, pattern);
        padIndex = juce::jlimit (0, kBeatsPads - 1, padIndex);
        stepIndex = juce::jlimit (0, kBeatsSteps - 1, stepIndex);
        auto& recorded = patterns[(size_t) pattern][(size_t) padIndex][(size_t) stepIndex];
        recorded.on = true;
        recorded.vel = (juce::uint8) juce::jlimit (1, 127, velocity);
        recorded.nudge = (std::int8_t) juce::jlimit (-50, 50, nudge);
    }

    void BeatsProcessor::queueRecordedHit (int pattern, int padIndex, int stepIndex,
                                           int velocity, int nudge) noexcept
    {
        const unsigned int write = recordedWrite.load (std::memory_order_relaxed);
        const unsigned int next = (write + 1u) % (unsigned int) recordedHitQueue.size();
        if (next == recordedRead.load (std::memory_order_acquire)) return;
        recordedHitQueue[(size_t) write] = { pattern, padIndex, stepIndex, velocity, nudge };
        recordedWrite.store (next, std::memory_order_release);
    }

    void BeatsProcessor::timerCallback()
    {
        flushRecordedHits();
    }

    void BeatsProcessor::flushRecordedHits()
    {
        int applied = 0;
        unsigned int read = recordedRead.load (std::memory_order_relaxed);
        const unsigned int write = recordedWrite.load (std::memory_order_acquire);
        while (read != write)
        {
            const auto hit = recordedHitQueue[(size_t) read];
            applyRecordedHit (hit.pattern, hit.pad, hit.step, hit.velocity, hit.nudge);
            read = (read + 1u) % (unsigned int) recordedHitQueue.size();
            ++applied;
        }
        recordedRead.store (read, std::memory_order_release);
        if (applied > 0)
        {
            recordedHitPulse.fetch_add (applied, std::memory_order_relaxed);
            updateHostDisplay();
            sendChangeMessage();
        }
    }

    void BeatsProcessor::applyFactoryPresetExtraState (const juce::String& payload)
    {
        if (payload == "beats-init-v1")
        {
            auto& pattern = patterns[(size_t) curEditPattern];
            for (auto& padRow : pattern)
                for (auto& step : padRow)
                    step = {};
            for (auto& cycle : padCycleLengths[(size_t) curEditPattern])
                cycle.store (0, std::memory_order_release);
            sendChangeMessage();
            return;
        }

        static constexpr auto prefix = "beats-groove-v1:";
        if (! payload.startsWith (prefix))
            return;

        for (int i = 0; i < kNumGrooves; ++i)
            if (payload == juce::String (prefix) + juce::String (i))
            {
                loadFactoryGroove (i);
                return;
            }
    }

    void BeatsProcessor::prepareToPlay (double sampleRate, int maxBlock)
    {
        hostRate = sampleRate;
        for (auto& v : voices) { v.voice.setOutputRate (sampleRate); v.active = false; }

        const int mb = juce::jmax (16, maxBlock);
        preparedBlockSize = mb;
        panicSamples.assign ((size_t) mb, 0);
        for (auto& b : padBuf) b.setSize (2, mb);
        for (auto& padStages : padSaturation)
            for (auto& saturation : padStages) saturation.reset();
        revBus.setSize (2, mb); delBus.setSize (2, mb);

        sendReverb.prepare (sampleRate); sendReverb.reset();
        const int maxDelay = (int) (1.1 * sampleRate) + 4;
        for (int ch = 0; ch < 2; ++ch)
        {
            dl[ch].prepare (maxDelay); dl[ch].reset();
            dlTone[ch].makeLowpass (sampleRate, 6000.0f, 0.707f); dlTone[ch].reset();
        }

        internalPpq = 0.0;
        pendingTriggerCount = 0;
        lastStepScheduled = -2000000000L;
        lastBlockEndPpq = 0.0;
        wasRunning = false;
        patternOriginStep = 0;
        lastPatternBoundary = -2000000000L;
        chainPos.store (-1, std::memory_order_relaxed);
        uiStep.store (-1, std::memory_order_relaxed);
        for (auto& step : uiPadStep) step.store (-1, std::memory_order_relaxed);
        recordedRead.store (0, std::memory_order_relaxed);
        recordedWrite.store (0, std::memory_order_relaxed);
        uiTriggerRead.store (0, std::memory_order_relaxed);
        uiTriggerWrite.store (0, std::memory_order_relaxed);
        recordedHitPulse.store (0, std::memory_order_relaxed);
    }

    bool BeatsProcessor::anySolo() const noexcept
    {
        for (auto& p : pads) if (p.soloed) return true;
        return false;
    }

    void BeatsProcessor::startPad (int padIndex, float velocity, float stepPitch,
                                   const dsp::StepLocks* locks)
    {
        auto& p = pads[(size_t) padIndex];
        if (! p.hasSample()) return;
        const auto& layer = p.layers[(size_t) p.pickLayer (velocity)];
        if (layer.sample == nullptr) return;

        if (p.chokeGroup != 0)
            for (auto& v : voices)
                if (v.active && v.chokeGroup == p.chokeGroup)
                    v.active = false;

        VoiceSlot* slot = nullptr;
        for (auto& v : voices) if (! v.active) { slot = &v; break; }
        if (slot == nullptr)
        {
            slot = &voices[0];
            for (auto& v : voices) if (v.age < slot->age) slot = &v;
        }

        dsp::SampleSettings s;
        s.rootNote      = p.note;
        s.tuneSemitones = p.tune + juce::jlimit (-24.0f, 24.0f, stepPitch);
        const dsp::StepLocks noLocks;
        const auto& hitLocks = locks != nullptr ? *locks : noLocks;
        s.gain          = juce::Decibels::decibelsToGain (
                            dsp::lockedGainDb (hitLocks, p.gainDb));
        s.pan           = dsp::lockedPan (hitLocks, p.pan);
        s.velSens       = p.velSens;
        s.reverse       = p.reverse;
        s.loop          = false;
        s.playStart01   = p.start01;
        s.playEnd01     = p.end01;
        s.env           = { p.attack, p.decay, 0.0f, 0.01f };
        if (p.filterType > 0)
        {
            s.filterOn = true; s.filterType = p.filterType - 1;
            s.filterCutoff = dsp::lockedCutoff (hitLocks, p.cutoff);
            s.filterReso = dsp::lockedResonance (hitLocks, p.reso);
        }

        slot->held = layer.sample;
        slot->chokeGroup = p.chokeGroup;
        slot->padIndex = padIndex;
        slot->age = ++ageCounter;
        slot->active = true;
        slot->voice.start (slot->held.get(), layer.sampleRate, p.note, velocity, s);
        padFlash[(size_t) padIndex].store (1.0f, std::memory_order_relaxed);
    }

    void BeatsProcessor::renderVoices (int start, int num)
    {
        if (num <= 0) return;
        for (auto& v : voices)
        {
            if (! v.active) continue;
            v.voice.renderAdd (padBuf[(size_t) v.padIndex], start, num);
            if (! v.voice.isActive()) v.active = false;
        }
    }

    void BeatsProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        buffer.clear();

        const int totalSamples = buffer.getNumSamples();
        if (totalSamples <= 0 || preparedBlockSize <= 0)
        {
            midi.clear();
            return;
        }

        // Transport: follow the host when it's playing, else our own Play button.
        double bpm = 120.0, hostPpq = 0.0;
        bool hostPlaying = false;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
            {
                if (auto b = pos->getBpm()) bpm = *b;
                if (auto q = pos->getPpqPosition()) hostPpq = *q;
                hostPlaying = pos->getIsPlaying();
            }

        for (int start = 0; start < totalSamples; start += preparedBlockSize)
        {
            const int chunkSamples = juce::jmin (preparedBlockSize, totalSamples - start);
            juce::AudioBuffer<float> chunk (buffer.getArrayOfWritePointers(),
                                            buffer.getNumChannels(), start, chunkSamples);
            processChunk (chunk, midi, start, totalSamples, bpm, hostPpq, hostPlaying);
        }
        midi.clear();
    }

    void BeatsProcessor::processChunk (juce::AudioBuffer<float>& buffer,
                                       const juce::MidiBuffer& midi,
                                       int chunkStart, int totalSamples,
                                       double bpm, double hostPpq, bool hostPlaying)
    {
        const int numSamples = buffer.getNumSamples();
        const int chunkEnd = chunkStart + numSamples;
        const bool isLastChunk = chunkEnd >= totalSamples;
        std::fill_n (panicSamples.begin(), numSamples, (std::uint8_t) 0);
        for (int p = 0; p < kBeatsPads; ++p) padBuf[(size_t) p].clear (0, numSamples);
        revBus.clear (0, numSamples); delBus.clear (0, numSamples);

        const int spb        = stepsPerBeat();
        const float swing    = juce::jlimit (0.0f, 0.75f, swingParam->load());

        const bool play = playParam->load() > 0.5f;
        const bool running = hostPlaying || play;

        const bool freshRun = running && ! wasRunning;
        if (freshRun)
        {
            pendingTriggerCount = 0;
            lastStepScheduled = -2000000000L;
            chainPos.store (-1, std::memory_order_relaxed);
            lastPatternBoundary = -2000000000L;
        }
        runningFlag.store (running, std::memory_order_relaxed);

        const double ppqPerSample = (bpm / 60.0) / hostRate;
        const double startPpq = hostPlaying ? (hostPpq + (double) chunkStart * ppqPerSample) : internalPpq;
        const double endPpq   = startPpq + (double) numSamples * ppqPerSample;
        const double sequencerStepLength = 1.0 / (double) spb;

        const bool clockJump = running && wasRunning
            && std::abs (startPpq - lastBlockEndPpq) > juce::jmax (1.0e-5, ppqPerSample * 2.0);
        if (clockJump)
        {
            pendingTriggerCount = 0;
            lastStepScheduled = -2000000000L;
            chainPos.store (-1, std::memory_order_relaxed);
            lastPatternBoundary = -2000000000L;
        }
        wasRunning = running;

        // Collect this block's triggers (sequencer + live MIDI), sorted by offset.
        struct Ev
        {
            int off = 0, pad = 0;
            float vel = 0.0f, pitch = 0.0f;
            dsp::StepLocks locks;
        };
        std::array<Ev, 2048> evs {};
        int nev = 0;
        const bool solo = anySolo();

        if (running && ppqPerSample > 0.0)
        {
            const double stepLen = sequencerStepLength;
            if (freshRun || clockJump)
            {
                if (songParam->load() > 0.5f)
                {
                    const int chainLength = songLen.load (std::memory_order_relaxed);
                    if (chainLength > 0)
                    {
                        chainPos.store (0, std::memory_order_relaxed);
                        curPlayPattern.store (songChain[0], std::memory_order_relaxed);
                    }
                }
                const long transportStep = (long) std::floor (startPpq / stepLen);
                const int activeLength = patternLength (
                    curPlayPattern.load (std::memory_order_relaxed));
                patternOriginStep = transportStep
                    - dsp::beatpattern::positiveModulo (transportStep, activeLength);
                lastPatternBoundary = patternOriginStep;
            }
            const long mS = juce::jmax (0L, (long) std::floor (startPpq / stepLen) - 2);
            const long mE = (long) std::floor (endPpq / stepLen) + 2;
            for (long m = mS; m <= mE; ++m)
            {
                double nominal = (double) m * stepLen;
                if (dsp::beatpattern::positiveModulo (m, 2) != 0)
                    nominal += (double) swing * 0.5 * stepLen;
                const double scheduleAt = nominal - stepLen * 0.5;
                const bool entersLookahead = scheduleAt >= startPpq && scheduleAt < endPpq;
                const bool firstAtTransport = (freshRun || clockJump)
                    && nominal >= startPpq && nominal < startPpq + stepLen;
                if ((! entersLookahead && ! firstAtTransport) || m == lastStepScheduled)
                    continue;

                // A pattern's own master length owns queued/song transitions.
                // Pad cycles do not reset while the same pattern repeats, so a
                // 15-step hat can phase naturally against a 16-step master.
                int playingPattern = curPlayPattern.load (std::memory_order_relaxed);
                int masterSteps = patternLength (playingPattern);
                const long relativeBeforeSwitch = m - patternOriginStep;
                const bool masterBoundary = relativeBeforeSwitch > 0
                    && dsp::beatpattern::positiveModulo (relativeBeforeSwitch, masterSteps) == 0;
                if (masterBoundary && m != lastPatternBoundary)
                {
                    lastPatternBoundary = m;
                    bool enteredPattern = false;
                    if (songParam->load() > 0.5f)
                    {
                        const int sl = songLen.load (std::memory_order_relaxed);
                        if (sl > 0)
                        {
                            const int cp = (chainPos.load (std::memory_order_relaxed) + 1) % sl;
                            chainPos.store (cp, std::memory_order_relaxed);
                            curPlayPattern.store (songChain[(size_t) cp], std::memory_order_relaxed);
                            enteredPattern = true;
                        }
                    }
                    else
                    {
                        const int q = queuedPat.load (std::memory_order_relaxed);
                        if (q >= 0)
                        {
                            curPlayPattern.store (q, std::memory_order_relaxed);
                            queuedPat.store (-1, std::memory_order_relaxed);
                            enteredPattern = true;
                        }
                    }
                    if (enteredPattern) patternOriginStep = m;
                }

                playingPattern = curPlayPattern.load (std::memory_order_relaxed);
                masterSteps = patternLength (playingPattern);
                const auto& pat = patterns[(size_t) playingPattern];
                const long relativeStep = m - patternOriginStep;
                const auto cycle = (std::int64_t) std::floor (
                    (double) relativeStep / (double) masterSteps);
                for (int p = 0; p < kBeatsPads; ++p)
                {
                    const int padStep = dsp::beatpattern::positiveModulo (
                        relativeStep, padCycleLength (playingPattern, p));
                    const auto& st = pat[(size_t) p][(size_t) padStep];
                    if (! st.on || pads[(size_t) p].muted) continue;
                    if (solo && ! pads[(size_t) p].soloed) continue;
                    if (! dsp::stepseq::fires ((int) st.probability, cycle,
                                               playingPattern, p, padStep))
                        continue;

                    const int ratchets = juce::jlimit (1, 8, (int) st.ratchet);
                    for (int sub = 0; sub < ratchets; ++sub)
                    {
                        if (pendingTriggerCount >= (int) pendingTriggers.size()) break;
                        auto& pending = pendingTriggers[(size_t) pendingTriggerCount++];
                        pending.ppq = dsp::stepseq::eventQuarter (
                            nominal, stepLen, (int) st.nudge, sub, ratchets);
                        if ((freshRun || clockJump) && pending.ppq < startPpq)
                            pending.ppq = startPpq;
                        pending.pad = p;
                        pending.velocity = (float) st.vel / 127.0f;
                        pending.pitch = (float) juce::jlimit (-24, 24, (int) st.pitch);
                        pending.locks = st.locks;
                    }
                }
                lastStepScheduled = m;
            }

            int keep = 0;
            for (int i = 0; i < pendingTriggerCount; ++i)
            {
                const auto pending = pendingTriggers[(size_t) i];
                if (pending.ppq < startPpq - 1.0e-7)
                    continue;
                if (pending.ppq < endPpq)
                {
                    if (nev < (int) evs.size())
                    {
                        const int off = juce::jlimit (0, numSamples - 1,
                            (int) std::floor ((pending.ppq - startPpq) / ppqPerSample));
                        evs[(size_t) nev++] = { off, pending.pad,
                                               pending.velocity, pending.pitch,
                                               pending.locks };
                    }
                }
                else
                {
                    pendingTriggers[(size_t) keep++] = pending;
                }
            }
            pendingTriggerCount = keep;
        }
        else
        {
            pendingTriggerCount = 0;
            lastStepScheduled = -2000000000L;
        }

        // Editor pad audition triggers queued from the message thread.
        if (chunkStart == 0)
        {
            unsigned int read = uiTriggerRead.load (std::memory_order_relaxed);
            const unsigned int write = uiTriggerWrite.load (std::memory_order_acquire);
            while (read != write)
            {
                const auto trig = uiTriggerQueue[(size_t) read];
                if (nev < (int) evs.size())
                    evs[(size_t) nev++] = { 0, trig.pad, trig.velocity, 0.0f, {} };
                read = (read + 1u) % (unsigned int) uiTriggerQueue.size();
            }
            uiTriggerRead.store (read, std::memory_order_release);
        }

        // Live MIDI pad input (respects mute/solo).
        for (const auto meta : midi)
        {
            if (chunkStart > 0 && meta.samplePosition < chunkStart) continue;
            if (! isLastChunk && meta.samplePosition >= chunkEnd) break;
            const int localPos = juce::jlimit (0, numSamples - 1, meta.samplePosition - chunkStart);
            const auto msg = meta.getMessage();
            if (msg.isAllSoundOff())
                panicSamples[(size_t) localPos] = 1;
            if (! msg.isNoteOn()) continue;
            for (int p = 0; p < kBeatsPads; ++p)
                if (pads[(size_t) p].note == msg.getNoteNumber())
                {
                    if (pads[(size_t) p].muted || (solo && ! pads[(size_t) p].soloed)) break;
                    if (nev < (int) evs.size())
                        evs[(size_t) nev++] = { localPos, p,
                                               msg.getFloatVelocity(), 0.0f, {} };
                    if (running && recordParam->load() > 0.5f)
                    {
                        const int playingPattern = curPlayPattern.load (std::memory_order_relaxed);
                        const double eventPpq = startPpq
                            + (double) localPos * ppqPerSample;
                        const auto mapped = dsp::beatpattern::mapRecordedHit (
                            eventPpq, (double) patternOriginStep * sequencerStepLength,
                            sequencerStepLength, padCycleLength (playingPattern, p),
                            juce::jlimit (0, 2, (int) recordQuantParam->load()));
                        queueRecordedHit (playingPattern, p, mapped.index,
                            juce::jlimit (1, 127, juce::roundToInt (msg.getFloatVelocity() * 127.0f)),
                            mapped.nudgePercent);
                    }
                    break;
                }
        }

        // Sort by sample offset (small n; insertion sort).
        for (int i = 1; i < nev; ++i)
        {
            Ev key = evs[(size_t) i]; int j = i - 1;
            while (j >= 0 && evs[(size_t) j].off > key.off)
            {
                evs[(size_t) (j + 1)] = evs[(size_t) j]; --j;
            }
            evs[(size_t) (j + 1)] = key;
        }

        int pos = 0, event = 0;
        for (int sample = 0; sample < numSamples; ++sample)
        {
            if (! panicSamples[(size_t) sample] && (event >= nev || evs[(size_t) event].off > sample)) continue;
            renderVoices (pos, sample - pos);
            pos = sample;
            while (event < nev && evs[(size_t) event].off <= sample)
            {
                const auto& hit = evs[(size_t) event++];
                startPad (hit.pad, hit.vel, hit.pitch, &hit.locks);
            }
            if (panicSamples[(size_t) sample])
            {
                for (auto& voice : voices) voice.active = false;
                pendingTriggerCount = 0;
            }
        }
        renderVoices (pos, numSamples - pos);

        // ── Per-pad insert (Drive) + dry to output + reverb/delay sends ──────────
        auto main = getBusBuffer (buffer, false, 0);
        const int nch = juce::jmin (2, main.getNumChannels());
        for (int p = 0; p < kBeatsPads; ++p)
        {
            auto& pb = padBuf[(size_t) p];
            const auto& pad = pads[(size_t) p];

            if (pad.drive > 0.0f)
            {
                const float k = 1.0f + pad.drive * 5.0f;
                const float norm = 1.0f / std::tanh (k);
                for (int ch = 0; ch < nch; ++ch)
                {
                    auto* d = pb.getWritePointer (ch);
                    auto& saturation = padSaturation[(size_t) p][(size_t) ch];
                    for (int n = 0; n < numSamples; ++n)
                    {
                        if (panicSamples[(size_t) n]) saturation.reset();
                        d[n] = saturation.process (d[n], k, norm);
                    }
                }
            }
            else
                for (auto& saturation : padSaturation[(size_t) p]) saturation.reset();
            const int busIndex = juce::jlimit (0, getBusCount (false) - 1, pad.outputBus);
            auto* outputBus = getBus (false, busIndex);
            auto output = outputBus != nullptr && outputBus->isEnabled()
                            ? getBusBuffer (buffer, false, busIndex)
                            : getBusBuffer (buffer, false, 0);
            if (output.getNumChannels() == 1)
            {
                output.addFrom (0, 0, pb, 0, 0, numSamples, 0.5f);
                output.addFrom (0, 0, pb, 1, 0, numSamples, 0.5f);
            }
            else
                for (int ch = 0; ch < juce::jmin (2, output.getNumChannels()); ++ch)
                    output.addFrom (ch, 0, pb, ch, 0, numSamples);
            for (int ch = 0; ch < nch; ++ch)
            {
                if (pad.revSend > 0.0f) revBus.addFrom (ch, 0, pb, ch, 0, numSamples, pad.revSend);
                if (pad.delSend > 0.0f) delBus.addFrom (ch, 0, pb, ch, 0, numSamples, pad.delSend);
            }
        }

        // ── Shared reverb send (fully wet, added back) ───────────────────────────
        sendReverb.setParams (rvbDecayParam->load(), 0.3f, 1.0f, 1.0f);
        sendReverb.setRoomSize (0.7f);
        sendReverb.setModulation (4.0f);
        {
            auto* rl = revBus.getWritePointer (0); auto* rr = revBus.getWritePointer (nch > 1 ? 1 : 0);
            auto* ol = main.getWritePointer (0);  auto* orr = main.getWritePointer (nch > 1 ? 1 : 0);
            for (int n = 0; n < numSamples; ++n)
            {
                float l = rl[n], r = rr[n];
                if (panicSamples[(size_t) n]) sendReverb.reset();
                sendReverb.process (l, r);
                ol[n] += l; if (nch > 1) orr[n] += r;
            }
        }

        // ── Shared stereo delay send (wet added back) ────────────────────────────
        const float dt = juce::jlimit (1.0f, (float) (hostRate * 1.05),
                                       dlyTimeParam->load() * 0.001f * (float) hostRate);
        const float dfb = dlyFbParam->load();
        for (int ch = 0; ch < nch; ++ch)
        {
            auto* in  = delBus.getWritePointer (ch);
            auto* out = main.getWritePointer (ch);
            for (int n = 0; n < numSamples; ++n)
            {
                if (panicSamples[(size_t) n]) { dl[(size_t) ch].reset(); dlTone[(size_t) ch].reset(); }
                const float wet = dl[(size_t) ch].read (dt);
                dl[(size_t) ch].write (in[n] + dlTone[(size_t) ch].process (wet) * dfb);
                out[n] += wet;
            }
        }

        // Advance / publish the clock. Free-run and host-follow both track endPpq;
        // when stopped, rewind to the pattern start so Play begins on step 1.
        internalPpq = running ? endPpq : 0.0;
        lastBlockEndPpq = running ? endPpq : 0.0;

        if (running)
        {
            const int playingPattern = curPlayPattern.load (std::memory_order_relaxed);
            const long absoluteStep = (long) std::floor (endPpq / sequencerStepLength);
            const long relativeStep = absoluteStep - patternOriginStep;
            uiStep.store (dsp::beatpattern::positiveModulo (
                              relativeStep, patternLength (playingPattern)),
                          std::memory_order_relaxed);
            for (int pad = 0; pad < kBeatsPads; ++pad)
                uiPadStep[(size_t) pad].store (dsp::beatpattern::positiveModulo (
                    relativeStep, padCycleLength (playingPattern, pad)),
                    std::memory_order_relaxed);
            publishedPpq.store (endPpq, std::memory_order_relaxed);
            publishedOriginPpq.store ((double) patternOriginStep * sequencerStepLength,
                                      std::memory_order_relaxed);
        }
        else
        {
            uiStep.store (-1, std::memory_order_relaxed);
            for (auto& step : uiPadStep) step.store (-1, std::memory_order_relaxed);
        }

        buffer.applyGain (juce::Decibels::decibelsToGain (levelParam->load()));
    }

    // ── Sample loading / audition ────────────────────────────────────────────────
    void BeatsProcessor::loadPadSample (int padIndex, const juce::File& file)
    {
        auto loaded = loadAudioFile (formats, file);
        if (loaded.buffer == nullptr) return;
        auto& p = pads[(size_t) padIndex];
        suspendProcessing (true);
        // The starter sound only stands in until a sample is loaded: the first
        // one replaces it instead of playing as a second layer behind it.
        if (! p.layers.empty() && std::all_of (p.layers.begin(), p.layers.end(),
                                               [] (const PadLayer& layer) { return layer.starter; }))
        {
            p.layers.clear();
            p.rrIndex = 0;
        }
        if (p.layers.empty()) p.name = loaded.name;   // first layer names the pad
        p.layers.push_back ({ loaded.buffer, loaded.sampleRate, loaded.name });
        suspendProcessing (false);
        sendChangeMessage();
    }

    // Slice boundaries (0..1) for a buffer: equal divisions, or onset-detected.
    static std::vector<double> sliceBounds (const juce::AudioBuffer<float>& buf, double rate, int numSlices, bool transient)
    {
        std::vector<double> bounds;
        const int len = buf.getNumSamples();
        if (len <= 0 || numSlices < 1) return { 0.0, 1.0 };
        if (! transient)
        {
            for (int i = 0; i <= numSlices; ++i) bounds.push_back ((double) i / (double) numSlices);
            return bounds;
        }

        // Energy envelope (per hop) → flux → onset peaks.
        const int hop = 256, nch = buf.getNumChannels();
        std::vector<float> env;
        for (int i = 0; i < len; i += hop)
        {
            float e = 0.0f; int cnt = 0;
            for (int j = i; j < i + hop && j < len; ++j) { for (int c = 0; c < nch; ++c) e += std::abs (buf.getSample (c, j)); ++cnt; }
            env.push_back (cnt > 0 ? e / (float) cnt : 0.0f);
        }
        const int ne = (int) env.size();
        float maxF = 0.0f; std::vector<float> flux ((size_t) ne, 0.0f);
        for (int i = 1; i < ne; ++i) { flux[(size_t) i] = std::max (0.0f, env[(size_t) i] - env[(size_t) i - 1]); maxF = std::max (maxF, flux[(size_t) i]); }

        struct Pk { int pos; float v; };
        std::vector<Pk> peaks;
        const float thr = maxF * 0.18f;
        for (int i = 1; i < ne - 1; ++i)
            if (flux[(size_t) i] > thr && flux[(size_t) i] >= flux[(size_t) i - 1] && flux[(size_t) i] > flux[(size_t) i + 1])
                peaks.push_back ({ i * hop, flux[(size_t) i] });

        std::sort (peaks.begin(), peaks.end(), [] (const Pk& a, const Pk& b) { return a.v > b.v; });
        const int minGap = (int) (0.04 * rate);
        std::vector<int> chosen;
        for (auto& p : peaks)
        {
            if ((int) chosen.size() >= numSlices - 1) break;
            bool ok = true;
            for (int c : chosen) if (std::abs (c - p.pos) < minGap) { ok = false; break; }
            if (ok) chosen.push_back (p.pos);
        }
        std::sort (chosen.begin(), chosen.end());

        bounds.push_back (0.0);
        for (int c : chosen) bounds.push_back ((double) c / (double) len);
        bounds.push_back (1.0);
        return bounds;
    }

    void BeatsProcessor::chopSample (const juce::File& file, int numSlices, bool transient, int firstPad)
    {
        auto loaded = loadAudioFile (formats, file);
        if (loaded.buffer == nullptr) return;
        const auto bounds = sliceBounds (*loaded.buffer, loaded.sampleRate, numSlices, transient);
        const int nslices = (int) bounds.size() - 1;

        suspendProcessing (true);
        for (int s = 0; s < nslices; ++s)
        {
            const int pi = firstPad + s;
            if (pi >= kBeatsPads) break;
            auto& pad = pads[(size_t) pi];
            pad.layers.clear();
            pad.layers.push_back ({ loaded.buffer, loaded.sampleRate, "slice " + juce::String (s + 1) });
            pad.layerMode = 0;
            pad.start01 = (float) bounds[(size_t) s];
            pad.end01   = (float) bounds[(size_t) (s + 1)];
            pad.name    = "Slice " + juce::String (s + 1);
        }
        suspendProcessing (false);
        sendChangeMessage();
    }

    void BeatsProcessor::clearPadLayers (int padIndex)
    {
        auto& p = pads[(size_t) padIndex];
        suspendProcessing (true);
        p.layers.clear();
        p.rrIndex = 0;
        suspendProcessing (false);
        sendChangeMessage();
    }

    void BeatsProcessor::triggerPad (int padIndex, float velocity)
    {
        if (! juce::isPositiveAndBelow (padIndex, kBeatsPads))
            return;
        const float clampedVel = juce::jlimit (0.0f, 1.0f, velocity);
        const unsigned int write = uiTriggerWrite.load (std::memory_order_relaxed);
        const unsigned int next = (write + 1u) % (unsigned int) uiTriggerQueue.size();
        if (next != uiTriggerRead.load (std::memory_order_acquire))
        {
            uiTriggerQueue[(size_t) write] = { padIndex, clampedVel };
            uiTriggerWrite.store (next, std::memory_order_release);
        }
        if (recordParam->load() <= 0.5f
            || ! runningFlag.load (std::memory_order_relaxed))
            return;

        const int playingPattern = curPlayPattern.load (std::memory_order_relaxed);
        const double stepLength = 1.0 / (double) stepsPerBeat();
        const auto mapped = dsp::beatpattern::mapRecordedHit (
            publishedPpq.load (std::memory_order_relaxed),
            publishedOriginPpq.load (std::memory_order_relaxed),
            stepLength, padCycleLength (playingPattern, padIndex),
            juce::jlimit (0, 2, (int) recordQuantParam->load()));
        applyRecordedHit (playingPattern, padIndex, mapped.index,
                          juce::jlimit (1, 127, juce::roundToInt (clampedVel * 127.0f)),
                          mapped.nudgePercent);
        recordedHitPulse.fetch_add (1, std::memory_order_relaxed);
        updateHostDisplay();
        sendChangeMessage();
    }

    // ── State ────────────────────────────────────────────────────────────────────
    void BeatsProcessor::getStateInformation (juce::MemoryBlock& dest)
    {
        flushRecordedHits();
        juce::XmlElement root ("DishSoapBeats");
        if (auto params = createParameterStateXml())
            root.addChildElement (new juce::XmlElement (*params));

        for (int i = 0; i < kBeatsPads; ++i)
        {
            auto& p = pads[(size_t) i];
            auto* e = root.createNewChildElement ("Pad");
            e->setAttribute ("note", p.note);  e->setAttribute ("name", p.name);
            e->setAttribute ("gain", p.gainDb); e->setAttribute ("pan", p.pan);
            e->setAttribute ("tune", p.tune);  e->setAttribute ("attack", p.attack);
            e->setAttribute ("decay", p.decay); e->setAttribute ("start", p.start01);
            e->setAttribute ("end", p.end01);  e->setAttribute ("reverse", p.reverse);
            e->setAttribute ("choke", p.chokeGroup); e->setAttribute ("mute", p.muted);
            e->setAttribute ("solo", p.soloed); e->setAttribute ("velsens", p.velSens);
            e->setAttribute ("ftype", p.filterType); e->setAttribute ("cutoff", p.cutoff);
            e->setAttribute ("reso", p.reso);  e->setAttribute ("layermode", p.layerMode);
            e->setAttribute ("drive", p.drive); e->setAttribute ("revsend", p.revSend);
            e->setAttribute ("delsend", p.delSend);
            e->setAttribute ("output", p.outputBus);

            for (const auto& layer : p.layers)
                if (layer.sample != nullptr)
                {
                    auto* le = e->createNewChildElement ("Layer");
                    le->setAttribute ("name", layer.name);
                    le->setAttribute ("rate", layer.sampleRate);
                    if (layer.starter) le->setAttribute ("starter", true);
                    le->addTextElement (encodeAudioBase64 (*layer.sample, layer.sampleRate));
                }
        }

        // Pattern grids.
        root.setAttribute ("patternVersion", 4);
        root.setAttribute ("editpat", curEditPattern);
        for (int pt = 0; pt < kBeatsPatterns; ++pt)
        {
            auto* pe = root.createNewChildElement ("Pattern");
            pe->setAttribute ("length", patternLength (pt));
            for (int i = 0; i < kBeatsPads; ++i)
            {
                pe->setAttribute ("cycle" + juce::String (i),
                                  storedPadCycleLength (pt, i));
                juce::String steps;
                for (int s = 0; s < kBeatsSteps; ++s)
                {
                    const auto& st = patterns[(size_t) pt][(size_t) i][(size_t) s];
                    steps += juce::String (st.on ? 1 : 0) + "/"
                           + juce::String ((int) st.vel) + "/"
                           + juce::String ((int) st.probability) + "/"
                           + juce::String ((int) st.ratchet) + "/"
                           + juce::String ((int) st.nudge) + "/"
                           + juce::String ((int) st.pitch) + "/"
                           + juce::String ((int) st.locks.mask) + "/"
                           + juce::String ((int) st.locks.gainDeciDb) + "/"
                           + juce::String ((int) st.locks.panPercent) + "/"
                           + juce::String ((int) st.locks.cutoffHz) + "/"
                           + juce::String ((int) st.locks.resonancePercent) + ",";
                }
                pe->setAttribute ("p" + juce::String (i), steps);
            }
        }

        // Song chain.
        auto* ce = root.createNewChildElement ("Chain");
        const int sl = songLen.load (std::memory_order_relaxed);
        juce::String seq;
        for (int c = 0; c < sl; ++c) seq += juce::String (songChain[(size_t) c]) + ",";
        ce->setAttribute ("seq", seq);

        copyXmlToBinary (root, dest);
    }

    void BeatsProcessor::setStateInformation (const void* data, int size)
    {
        auto xml = getXmlFromBinary (data, size);
        if (xml == nullptr) return;
        if (auto* params = xml->getChildByName ("PARAMS"))
            if (! restoreParameterStateXml (*params)) return;

        suspendProcessing (true);
        int i = 0;
        for (auto* e : xml->getChildWithTagNameIterator ("Pad"))
        {
            if (i >= kBeatsPads) break;
            auto& p = pads[(size_t) i];
            p.note   = e->getIntAttribute ("note", p.note);
            p.name   = e->getStringAttribute ("name", p.name);
            p.gainDb = (float) e->getDoubleAttribute ("gain", 0.0);
            p.pan    = (float) e->getDoubleAttribute ("pan", 0.0);
            p.tune   = (float) e->getDoubleAttribute ("tune", 0.0);
            p.attack = (float) e->getDoubleAttribute ("attack", 0.001);
            p.decay  = (float) e->getDoubleAttribute ("decay", 4.0);
            p.start01 = (float) e->getDoubleAttribute ("start", 0.0);
            p.end01   = (float) e->getDoubleAttribute ("end", 1.0);
            p.reverse = e->getBoolAttribute ("reverse", false);
            p.chokeGroup = e->getIntAttribute ("choke", 0);
            p.muted  = e->getBoolAttribute ("mute", false);
            p.soloed = e->getBoolAttribute ("solo", false);
            p.velSens = (float) e->getDoubleAttribute ("velsens", 1.0);
            p.filterType = e->getIntAttribute ("ftype", 0);
            p.cutoff = (float) e->getDoubleAttribute ("cutoff", 20000.0);
            p.reso   = (float) e->getDoubleAttribute ("reso", 0.0);
            p.layerMode = e->getIntAttribute ("layermode", 0);
            p.drive   = (float) e->getDoubleAttribute ("drive", 0.0);
            p.revSend = (float) e->getDoubleAttribute ("revsend", 0.0);
            p.delSend = (float) e->getDoubleAttribute ("delsend", 0.0);
            p.outputBus = juce::jlimit (0, kBeatsPads - 1,
                                        e->getIntAttribute ("output", 0));

            p.layers.clear();
            for (auto* le : e->getChildWithTagNameIterator ("Layer"))
            {
                auto loaded = decodeAudioBase64 (formats, le->getAllSubText());
                if (loaded.buffer != nullptr)
                    p.layers.push_back ({ loaded.buffer, le->getDoubleAttribute ("rate", 44100.0),
                                          le->getStringAttribute ("name", "-"),
                                          le->getBoolAttribute ("starter", false) });
            }
            ++i;
        }

        // Pattern grids.
        for (auto& pat : patterns) for (auto& row : pat) for (auto& st : row) st = BeatStep{};
        const int legacyLength = juce::jlimit (1, kBeatsSteps, (int) lengthParam->load());
        for (auto& length : patternLengths) length.store (legacyLength, std::memory_order_relaxed);
        for (auto& pattern : padCycleLengths)
            for (auto& cycle : pattern) cycle.store (0, std::memory_order_relaxed);
        curEditPattern = juce::jlimit (0, kBeatsPatterns - 1, xml->getIntAttribute ("editpat", 0));
        editPatternAtomic.store (curEditPattern, std::memory_order_release);
        curPlayPattern.store (curEditPattern, std::memory_order_relaxed);
        int pt = 0;
        for (auto* pe : xml->getChildWithTagNameIterator ("Pattern"))
        {
            if (pt >= kBeatsPatterns) break;
            patternLengths[(size_t) pt].store (
                juce::jlimit (1, kBeatsSteps, pe->getIntAttribute ("length", legacyLength)),
                std::memory_order_relaxed);
            for (int pad2 = 0; pad2 < kBeatsPads; ++pad2)
            {
                padCycleLengths[(size_t) pt][(size_t) pad2].store (
                    juce::jlimit (0, patternLength (pt),
                        pe->getIntAttribute ("cycle" + juce::String (pad2), 0)),
                    std::memory_order_relaxed);
                auto toks = juce::StringArray::fromTokens (pe->getStringAttribute ("p" + juce::String (pad2)), ",", "");
                for (int s = 0; s < kBeatsSteps && s < toks.size(); ++s)
                {
                    const auto& tk = toks[s];
                    if (tk.isEmpty()) continue;
                    auto& st = patterns[(size_t) pt][(size_t) pad2][(size_t) s];
                    if (tk.containsChar ('/'))
                    {
                        const auto fields = juce::StringArray::fromTokens (tk, "/", "");
                        if (fields.size() >= 2)
                        {
                            st.on = fields[0].getIntValue() != 0;
                            st.vel = (juce::uint8) juce::jlimit (1, 127, fields[1].getIntValue());
                            if (fields.size() > 2) st.probability = (juce::uint8) juce::jlimit (0, 100, fields[2].getIntValue());
                            if (fields.size() > 3) st.ratchet = (juce::uint8) juce::jlimit (1, 8, fields[3].getIntValue());
                            if (fields.size() > 4) st.nudge = (std::int8_t) juce::jlimit (-50, 50, fields[4].getIntValue());
                            if (fields.size() > 5) st.pitch = (std::int8_t) juce::jlimit (-24, 24, fields[5].getIntValue());
                            if (fields.size() > 6) st.locks.mask = (std::uint8_t) juce::jlimit (0, 15, fields[6].getIntValue());
                            if (fields.size() > 7) st.locks.gainDeciDb = (std::int16_t) juce::jlimit (-240, 120, fields[7].getIntValue());
                            if (fields.size() > 8) st.locks.panPercent = (std::int8_t) juce::jlimit (-100, 100, fields[8].getIntValue());
                            if (fields.size() > 9) st.locks.cutoffHz = (std::uint16_t) juce::jlimit (20, 20000, fields[9].getIntValue());
                            if (fields.size() > 10) st.locks.resonancePercent = (std::uint8_t) juce::jlimit (0, 100, fields[10].getIntValue());
                        }
                    }
                    else
                    {
                        // v1 migration: compact "<on><velocity>" tokens.
                        st.on = tk.substring (0, 1) == "1";
                        st.vel = (juce::uint8) juce::jlimit (1, 127,
                                                            tk.substring (1).getIntValue());
                    }
                }
            }
            ++pt;
        }
        // Song chain.
        if (auto* ce = xml->getChildByName ("Chain"))
        {
            auto toks = juce::StringArray::fromTokens (ce->getStringAttribute ("seq"), ",", "");
            int n = 0;
            for (int c = 0; c < toks.size() && n < kBeatsChain; ++c)
                if (toks[c].isNotEmpty()) songChain[(size_t) n++] = juce::jlimit (0, kBeatsPatterns - 1, toks[c].getIntValue());
            songLen.store (n, std::memory_order_relaxed);
        }
        suspendProcessing (false);
        syncLengthParameterToEditPattern();
        sendChangeMessage();
    }
}

#include "BeatsEditor.h"

namespace dishsoap
{
    juce::AudioProcessorEditor* BeatsProcessor::createEditor() { return new BeatsEditor (*this); }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::BeatsProcessor();
}
#endif
