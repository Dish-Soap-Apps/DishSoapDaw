#include "Arpeggiator.h"
#include "ArpeggiatorEditor.h"
#include "dsp/ArpPattern.h"

#include <cmath>
#include <optional>

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;

    // Note divisions (in beats) for the Rate parameter.
    static const double kDivisionBeats[9] =
        { 1.0, 2.0 / 3.0, 0.5, 0.375, 1.0 / 3.0, 0.25, 0.1875, 1.0 / 6.0, 0.125 };

    // Song position (beats) of grid line k, counted from beat 0. Swing moves
    // every odd line late, the same long/short pairs the free-running arp plays.
    static double gridLine (juce::int64 k, double division, double swing) noexcept
    {
        return ((double) k + ((k & 1) != 0 ? swing : 0.0)) * division;
    }

    // The last grid line at or before `ppq`; rounding error counts as on it.
    static juce::int64 gridLineAtOrBefore (double ppq, double division, double swing) noexcept
    {
        const double tolerance = division * 1.0e-9;
        auto k = (juce::int64) std::floor ((ppq + tolerance) / division);
        if (gridLine (k, division, swing) > ppq + tolerance) --k;
        return k;
    }

    // The grid slot a step starting at `ppq` stands for: the nearer line. A
    // chord that arrives between lines plays at once, and a step is never
    // shorter than half a grid step (no sliver before the next line).
    static juce::int64 nearestGridSlot (double ppq, double division, double swing) noexcept
    {
        const auto k = gridLineAtOrBefore (ppq, division, swing);
        return ppq - gridLine (k, division, swing) < gridLine (k + 1, division, swing) - ppq ? k : k + 1;
    }

    APVTS::ParameterLayout ArpeggiatorProcessor::layout()
    {
        APVTS::ParameterLayout l;
        l.add (std::make_unique<juce::AudioParameterChoice> (
                   juce::ParameterID { "rate", 1 }, "Rate",
                   juce::StringArray { "1/4", "1/4T", "1/8", "1/8.", "1/8T", "1/16", "1/16.", "1/16T", "1/32" }, 5));
        l.add (std::make_unique<juce::AudioParameterChoice> (
                   juce::ParameterID { "mode", 1 }, "Mode",
                   juce::StringArray { "Up", "Down", "Up-Down", "Down-Up", "As Played", "Random" }, 0));
        l.add (std::make_unique<juce::AudioParameterInt> (
                   juce::ParameterID { "octaves", 1 }, "Octaves", 1, 4, 1));
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "gate", 1 }, "Gate",
                   juce::NormalisableRange<float> (0.05f, 1.0f, 0.01f), 0.9f));
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "swing", 1 }, "Swing",
                   juce::NormalisableRange<float> (0.0f, 0.75f, 0.01f), 0.0f));
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "velocity", 1 }, "Velocity",
                   juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f), 1.0f));
        l.add (std::make_unique<juce::AudioParameterBool> (
                   juce::ParameterID { "hold", 1 }, "Hold", false));
        // Euclidean gate: `steps` slots with `pulses` hits spread as evenly as
        // possible; the misses are rests. 1/1 means every step fires, which is
        // the default and is exactly the old behaviour.
        l.add (std::make_unique<juce::AudioParameterInt> (
                   juce::ParameterID { "esteps", 1 }, "Euclid Steps", 1, 16, 1));
        l.add (std::make_unique<juce::AudioParameterInt> (
                   juce::ParameterID { "epulses", 1 }, "Euclid Pulses", 1, 16, 1));
        l.add (std::make_unique<juce::AudioParameterInt> (
                   juce::ParameterID { "ratchet", 1 }, "Ratchet", 1, 4, 1));
        // Appended parameters preserve the meaning and defaults of every older
        // state. Step Edit off + one voice + zero strum is the original arp.
        l.add (std::make_unique<juce::AudioParameterBool> (
                   juce::ParameterID { "stepedit", 1 }, "Step Edit", false));
        l.add (std::make_unique<juce::AudioParameterInt> (
                   juce::ParameterID { "steplen", 1 }, "Step Length", 1, 16, 16));
        l.add (std::make_unique<juce::AudioParameterInt> (
                   juce::ParameterID { "chord", 1 }, "Chord Voices", 1, 4, 1));
        l.add (std::make_unique<juce::AudioParameterFloat> (
                   juce::ParameterID { "strum", 1 }, "Strum",
                   juce::NormalisableRange<float> (-80.0f, 80.0f, 1.0f), 0.0f));
        for (int i = 0; i < editSteps; ++i)
        {
            const auto suffix = juce::String (i + 1).paddedLeft ('0', 2);
            l.add (std::make_unique<juce::AudioParameterBool> (
                       juce::ParameterID { "step_on_" + suffix, 1 }, "Step " + suffix + " On", true));
            l.add (std::make_unique<juce::AudioParameterInt> (
                       juce::ParameterID { "step_pitch_" + suffix, 1 }, "Step " + suffix + " Pitch", -12, 12, 0));
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { "step_vel_" + suffix, 1 }, "Step " + suffix + " Velocity",
                       juce::NormalisableRange<float> (0.25f, 1.5f, 0.01f), 1.0f));
            l.add (std::make_unique<juce::AudioParameterFloat> (
                       juce::ParameterID { "step_gate_" + suffix, 1 }, "Step " + suffix + " Gate",
                       juce::NormalisableRange<float> (0.1f, 1.0f, 0.01f), 1.0f));
        }
        return l;
    }

    ArpeggiatorProcessor::ArpeggiatorProcessor()
        : PluginBase ("Dish Soap Arp", layout(), Kind::midiEffect)
    {
        rateParam = apvts.getRawParameterValue ("rate");
        modeParam = apvts.getRawParameterValue ("mode");
        octParam  = apvts.getRawParameterValue ("octaves");
        gateParam = apvts.getRawParameterValue ("gate");
        swingParam = apvts.getRawParameterValue ("swing");
        velParam  = apvts.getRawParameterValue ("velocity");
        holdParam = apvts.getRawParameterValue ("hold");
        estepsParam  = apvts.getRawParameterValue ("esteps");
        epulsesParam = apvts.getRawParameterValue ("epulses");
        ratchetParam = apvts.getRawParameterValue ("ratchet");
        stepEditParam = apvts.getRawParameterValue ("stepedit");
        stepLengthParam = apvts.getRawParameterValue ("steplen");
        chordParam = apvts.getRawParameterValue ("chord");
        strumParam = apvts.getRawParameterValue ("strum");
        for (int i = 0; i < editSteps; ++i)
        {
            const auto suffix = juce::String (i + 1).paddedLeft ('0', 2);
            stepOnParam[(size_t) i] = apvts.getRawParameterValue ("step_on_" + suffix);
            stepPitchParam[(size_t) i] = apvts.getRawParameterValue ("step_pitch_" + suffix);
            stepVelocityParam[(size_t) i] = apvts.getRawParameterValue ("step_vel_" + suffix);
            stepGateParam[(size_t) i] = apvts.getRawParameterValue ("step_gate_" + suffix);
        }

        factoryPresets = {
            { "Up 1/16",     { { "rate", 5.0f }, { "mode", 0.0f }, { "octaves", 1.0f }, { "gate", 0.9f }, { "swing", 0.0f } } },
            { "Octave Up",   { { "rate", 5.0f }, { "mode", 0.0f }, { "octaves", 2.0f }, { "gate", 0.6f }, { "swing", 0.0f } } },
            { "Down 1/8",    { { "rate", 2.0f }, { "mode", 1.0f }, { "octaves", 1.0f }, { "gate", 0.9f }, { "swing", 0.0f } } },
            { "Swung 1/8",   { { "rate", 2.0f }, { "mode", 0.0f }, { "octaves", 1.0f }, { "gate", 0.6f }, { "swing", 0.55f } } },
            { "As Played",   { { "rate", 5.0f }, { "mode", 4.0f }, { "octaves", 1.0f }, { "gate", 0.8f }, { "swing", 0.0f } } },
            { "Random 2oct", { { "rate", 5.0f }, { "mode", 5.0f }, { "octaves", 2.0f }, { "gate", 0.5f }, { "swing", 0.0f } } },
            { "Strummed Triad", { { "rate", 2.0f }, { "mode", 0.0f }, { "gate", 0.72f }, { "chord", 3.0f }, { "strum", 18.0f } } },
            { "Reverse Strum", { { "rate", 2.0f }, { "mode", 1.0f }, { "gate", 0.7f }, { "chord", 4.0f }, { "strum", -16.0f } } },
            { "Step Motion", { { "rate", 5.0f }, { "mode", 0.0f }, { "stepedit", 1.0f }, { "steplen", 8.0f },
                                 { "step_pitch_02", 7.0f }, { "step_pitch_03", 12.0f }, { "step_pitch_04", 7.0f },
                                 { "step_pitch_06", -5.0f }, { "step_pitch_07", -12.0f }, { "step_pitch_08", -5.0f },
                                 { "step_vel_03", 1.3f }, { "step_vel_07", 0.65f }, { "step_gate_04", 0.35f } } },
        };
    }

    juce::AudioProcessorEditor* ArpeggiatorProcessor::createEditor() { return new ArpeggiatorEditor (*this); }

    void ArpeggiatorProcessor::prepareToPlay (double sampleRate, int)
    {
        hostRate = sampleRate;
        heldVel.fill (0);
        keysDown.fill (false);
        keysDownCount = 0;
        holdWasOn = false;
        orderLen = 0;
        patternLen = 0;
        stepIndex = 0;
        editStepIndex = -1;
        stepCountdown = 0.0;       // first held note fires immediately
        voices.fill ({});
        longStep = true;
        ratchetLeft = 0;
        euclidIndex = 0;
        songLocked = false;
        expectedPpq = nextBoundaryPpq = stepEndPpq = ratchetBeats = 0.0;
        passthrough.ensureSize (2048);
        passthrough.clear();
    }

    void ArpeggiatorProcessor::rebuildPattern (int octaves, int mode)
    {
        patternLen = 0;
        randomMode = (mode == 5);

        // Base notes: press order for As Played, else ascending.
        int  bases[128];
        juce::uint8 baseVel[128];
        int  nb = 0;
        if (mode == 4)   // As Played
        {
            for (int i = 0; i < orderLen; ++i)
            {
                const int n = orderList[(size_t) i];
                if (n >= 0 && n < 128 && heldVel[(size_t) n] > 0)
                { bases[nb] = n; baseVel[nb] = heldVel[(size_t) n]; ++nb; }
            }
        }
        else
        {
            for (int n = 0; n < 128; ++n)
                if (heldVel[(size_t) n] > 0) { bases[nb] = n; baseVel[nb] = heldVel[(size_t) n]; ++nb; }
        }
        if (nb == 0) { uiPatternLen.store (0, std::memory_order_relaxed); return; }

        // Expand across octaves, preserving the base order.
        int  up[512];
        juce::uint8 upV[512];
        int  nu = 0;
        for (int o = 0; o < octaves && nu < 512; ++o)
            for (int i = 0; i < nb && nu < 512; ++i)
            {
                const int note = bases[i] + 12 * o;
                if (note > 127) continue;
                up[nu] = note; upV[nu] = baseVel[i]; ++nu;
            }
        if (nu == 0) { uiPatternLen.store (0, std::memory_order_relaxed); return; }

        auto put = [&] (int from) { pattern[(size_t) patternLen] = up[from]; patternVel[(size_t) patternLen] = upV[from]; ++patternLen; };

        if (mode == 1)              // Down
            for (int i = nu - 1; i >= 0; --i) put (i);
        else if (mode == 2)         // Up-Down (no repeated endpoints)
        {
            for (int i = 0; i < nu; ++i) put (i);
            for (int i = nu - 2; i >= 1 && patternLen < 512; --i) put (i);
        }
        else if (mode == 3)         // Down-Up
        {
            for (int i = nu - 1; i >= 0; --i) put (i);
            for (int i = 1; i <= nu - 2 && patternLen < 512; ++i) put (i);
        }
        else                        // Up / As Played / Random — keep the built order
            for (int i = 0; i < nu; ++i) put (i);

        if (stepIndex >= patternLen) stepIndex = 0;

        // Publish a snapshot for the editor.
        int lo = 127, hi = 0;
        const int uiN = juce::jmin (patternLen, uiMax);
        for (int i = 0; i < uiN; ++i)
        {
            uiPattern[(size_t) i].store (pattern[(size_t) i], std::memory_order_relaxed);
            lo = juce::jmin (lo, pattern[(size_t) i]); hi = juce::jmax (hi, pattern[(size_t) i]);
        }
        uiLow.store (lo, std::memory_order_relaxed);
        uiHigh.store (hi, std::memory_order_relaxed);
        uiPatternLen.store (uiN, std::memory_order_relaxed);
    }

    void ArpeggiatorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        // Pure MIDI effect: leave the audio buffer untouched (it's silent before
        // the instrument anyway; staying transparent avoids wiping the built-in
        // synth in the no-instrument edge case).
        juce::ignoreUnused (buffer);

        const int   numSamples = buffer.getNumSamples();
        const int   mode    = (int) modeParam->load();
        const int   octaves = juce::jlimit (1, 4, (int) octParam->load());
        const float gate    = juce::jlimit (0.05f, 1.0f, gateParam->load());
        const float swing   = juce::jlimit (0.0f, 0.75f, swingParam->load());
        const float velScale = juce::jlimit (0.0f, 1.0f, velParam->load());
        const bool  hold    = holdParam->load() > 0.5f;
        const int   rateIdx = juce::jlimit (0, 8, (int) rateParam->load());
        const int   eSteps  = juce::jlimit (1, 16, (int) estepsParam->load());
        const int   ePulses = juce::jlimit (1, 16, (int) epulsesParam->load());
        const int   ratchet = juce::jlimit (1, 4,  (int) ratchetParam->load());
        const bool  stepEdit = stepEditParam->load() > 0.5f;
        const int   stepLength = juce::jlimit (1, editSteps, (int) stepLengthParam->load());
        const int   requestedVoices = juce::jlimit (1, 4, (int) chordParam->load());
        const float strumMs = juce::jlimit (-80.0f, 80.0f, strumParam->load());
        uiVoices.store (requestedVoices, std::memory_order_relaxed);

        // Tempo → step length. Host play-head when available, else 120 BPM.
        double bpm = 120.0;
        std::optional<double> songPpq;
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
            {
                if (auto b = pos->getBpm())
                    bpm = *b;
                if (const auto ppq = pos->getPpqPosition(); ppq && pos->getIsPlaying()
                    && std::isfinite (*ppq) && std::abs (*ppq) < 1.0e9)
                    songPpq = *ppq;
            }
        const double division = kDivisionBeats[rateIdx];
        samplesPerStep = juce::jmax (32.0, division * (60.0 / bpm) * hostRate);

        // While the song plays, steps sit on the division's grid counted from
        // beat 0 (as Duck and Beats do), wherever playback started. Stopped,
        // or with no song position, the arp runs free from the first note as
        // before. A jump in the position (loop, relocation) re-places the
        // next step on the grid at the new position, as Beats resyncs.
        const double beatsPerSample = bpm / 60.0 / hostRate;
        const bool locked = songPpq.has_value() && std::isfinite (beatsPerSample)
                         && beatsPerSample > 0.0
                         && division / beatsPerSample >= 32.0;   // the free step's floor
        const double blockPpq = locked ? *songPpq : 0.0;
        const bool jumped = locked && songLocked
            && std::abs (blockPpq - expectedPpq) > juce::jmax (1.0e-5, beatsPerSample * 2.0);
        const bool resync = locked && (! songLocked || jumped);
        songLocked = locked;
        if (locked)
            expectedPpq = blockPpq + (double) numSamples * beatsPerSample;

        // Turning Hold off releases every latched note whose key is no longer
        // down. Without this the arp kept playing the latched chord forever.
        if (holdWasOn && ! hold)
            for (int nn = 0; nn < 128; ++nn)
                if (heldVel[(size_t) nn] > 0 && ! keysDown[(size_t) nn])
                {
                    heldVel[(size_t) nn] = 0;
                    removeOrder (nn);
                }
        holdWasOn = hold;

        // 1) Fold incoming events into the held-note table, then drop them — we
        //    emit our own stream. A note-on that finds nothing held (or, with
        //    Hold, every key up) begins a new chord: it plays the pattern from
        //    step 1, starting at that note's sample. Notes added to a chord
        //    that is still held join it where it is.
        int heldCount = 0;
        for (const auto v : heldVel) heldCount += v > 0 ? 1 : 0;
        int chordStart = -1;
        auto keyUp = [&] (int nn)
        {
            if (keysDown[(size_t) nn]) { keysDown[(size_t) nn] = false; --keysDownCount; }
            if (! hold)
            {
                if (heldVel[(size_t) nn] > 0) --heldCount;
                heldVel[(size_t) nn] = 0;
                removeOrder (nn);
            }
        };
        passthrough.clear();
        std::array<juce::uint8, 128> transientVel {};
        std::array<int, 128> transientOrder {};
        int transientOrderLen = 0;
        int transientReleaseAt = -1;
        // Events on one sample are one moment, and PlaybackEngine sends a
        // clip's back-to-back notes with the new note-ons first. So at each
        // sample, keys that were down let go first: a chord that starts where
        // the last one ends is a new chord, and a note repeated there stays
        // held. (A note that starts and ends on the same sample still ends.)
        for (auto group = midi.cbegin(); group != midi.cend();)
        {
            const int when = (*group).samplePosition;
            auto groupEnd = group;
            while (groupEnd != midi.cend() && (*groupEnd).samplePosition == when) ++groupEnd;

            std::array<bool, 128> releasedFirst {};
            for (auto it = group; it != groupEnd; ++it)
            {
                const auto m = (*it).getMessage();
                if (! m.isNoteOff())
                    continue;
                const int nn = m.getNoteNumber();
                if (keysDown[(size_t) nn] && ! releasedFirst[(size_t) nn])
                {
                    if (chordStart >= 0 && when > chordStart && heldCount == 1
                        && heldVel[(size_t) nn] > 0 && transientOrderLen == 0)
                    {
                        transientVel = heldVel;
                        transientOrder = orderList;
                        transientOrderLen = orderLen;
                        transientReleaseAt = juce::jlimit (0, juce::jmax (0, numSamples - 1), when);
                    }
                    keyUp (nn);
                    releasedFirst[(size_t) nn] = true;
                }
            }

            for (auto it = group; it != groupEnd; ++it)
            {
                const auto m = (*it).getMessage();
                if (m.isNoteOn())
                {
                    const int nn = m.getNoteNumber();
                    bool newChord = heldCount == 0;
                    // With Hold on, the first key after all keys were released
                    // starts a new latched chord rather than adding to the old one.
                    if (hold && keysDownCount == 0)
                    {
                        heldVel.fill (0);
                        orderLen = 0;
                        heldCount = 0;
                        newChord = true;
                    }
                    if (! keysDown[(size_t) nn]) { keysDown[(size_t) nn] = true; ++keysDownCount; }
                    if (heldVel[(size_t) nn] == 0) { addOrder (nn); ++heldCount; }
                    heldVel[(size_t) nn] = (juce::uint8) juce::jmax (1, (int) m.getVelocity());
                    if (newChord)
                    {
                        chordStart = juce::jlimit (0, juce::jmax (0, numSamples - 1), when);
                        transientOrderLen = 0;
                        transientReleaseAt = -1;
                    }
                }
                else if (m.isNoteOff())
                {
                    const int nn = m.getNoteNumber();
                    if (releasedFirst[(size_t) nn])
                        releasedFirst[(size_t) nn] = false;   // already let go above
                    else
                    {
                        if (chordStart >= 0 && when > chordStart && heldCount == 1
                            && heldVel[(size_t) nn] > 0 && transientOrderLen == 0)
                        {
                            transientVel = heldVel;
                            transientOrder = orderList;
                            transientOrderLen = orderLen;
                            transientReleaseAt = juce::jlimit (0, juce::jmax (0, numSamples - 1), when);
                        }
                        keyUp (nn);
                    }
                }
                else if (m.isAllNotesOff() || m.isAllSoundOff())
                {
                    heldVel.fill (0); orderLen = 0;
                    keysDown.fill (false); keysDownCount = 0;
                    heldCount = 0;
                    transientOrderLen = 0;
                    transientReleaseAt = -1;
                }
                else
                {
                    passthrough.addEvent (m, juce::jlimit (0, juce::jmax (0, numSamples - 1), when));
                }
            }
            group = groupEnd;
        }
        midi.clear();

        rebuildPattern (octaves, mode);

        if (patternLen == 0)
        {
            for (auto& voice : voices)
            {
                if (voice.sounding)
                    midi.addEvent (juce::MidiMessage::noteOff (1, voice.note), 0);
                voice = {};
            }
            // A short note that started and ended within this single block
            // (with strictly positive duration) should still trigger step 1
            // and release cleanly rather than being silently swallowed.
            if (chordStart >= 0 && transientReleaseAt > chordStart && transientOrderLen > 0)
            {
                heldVel = transientVel;
                orderList = transientOrder;
                orderLen = transientOrderLen;
                rebuildPattern (octaves, mode);
                if (patternLen > 0)
                {
                    const bool fires = euclidHit (0, eSteps, ePulses);
                    const bool editFires = ! stepEdit || stepOnParam[0]->load() > 0.5f;
                    if (fires && editFires)
                    {
                        const int startIdx = randomMode ? (int) (nextRandom() % (juce::uint32) patternLen) : 0;
                        const float sv = stepEdit ? stepVelocityParam[0]->load() : 1.0f;
                        const float sg = stepEdit ? stepGateParam[0]->load() : 1.0f;
                        const int pitch = stepEdit ? (int) stepPitchParam[0]->load() : 0;
                        const double stepDur = samplesPerStep * (1.0 + swing) / (double) ratchet;
                        const int count = juce::jmin (requestedVoices, patternLen);
                        for (int v = 0; v < count; ++v)
                        {
                            const int source = dsp::arp::wrapIndex (startIdx + v, patternLen);
                            const int outNote = dsp::arp::transposedNote (pattern[(size_t) source], pitch);
                            const auto outVel = (juce::uint8) dsp::arp::scaledVelocity (
                                patternVel[(size_t) source], velScale, sv);
                            const double strumDelay = dsp::arp::strumDelaySamples (
                                v, count, strumMs, hostRate, stepDur);
                            const int onSample = chordStart + juce::roundToInt (strumDelay);
                            if (onSample < transientReleaseAt)
                            {
                                const int gateSamples = juce::jmax (1, juce::roundToInt (stepDur * (double) gate * (double) sg));
                                const int offSample = juce::jmin (transientReleaseAt, onSample + gateSamples);
                                midi.addEvent (juce::MidiMessage::noteOn (1, outNote, outVel), onSample);
                                midi.addEvent (juce::MidiMessage::noteOff (1, outNote), offSample);
                            }
                        }
                    }
                }
                heldVel.fill (0);
                orderLen = 0;
                patternLen = 0;
                uiPatternLen.store (0, std::memory_order_relaxed);
            }
            if (! passthrough.isEmpty())
                midi.addEvents (passthrough, 0, numSamples, 0);
            stepCountdown = 0.0;   // re-trigger immediately when a chord returns
            ratchetLeft   = 0;
            euclidIndex   = 0;     // a new chord starts the rhythm from its downbeat
            editStepIndex = -1;
            return;
        }

        if (chordStart >= 0)
        {
            // A new chord starts the pattern, the rhythm lanes and the swing
            // pair from step 1 (the note index used to carry on from the last
            // chord, and the very first chord began on step 2).
            stepIndex     = -1;
            editStepIndex = -1;
            euclidIndex   = 0;
            ratchetLeft   = 0;
            longStep      = true;
            stepCountdown = (double) chordStart;
            nextBoundaryPpq = blockPpq + (double) chordStart * beatsPerSample;
        }
        else if (locked)
        {
            double ahead = (nextBoundaryPpq - blockPpq) / beatsPerSample;
            // After a transport start or a jump, or if the next boundary is
            // not where it can be (the rate changed), the next step goes on
            // the first grid line from here; the note sounding keeps going.
            const double longest = 2.0 * division * (1.0 + swing) / beatsPerSample + 2.0;
            if (resync || ahead < -2.0 || ahead > longest)
            {
                const double from = blockPpq - beatsPerSample;
                const auto k = gridLineAtOrBefore (from, division, swing);
                nextBoundaryPpq = gridLine (k, division, swing);
                if (nextBoundaryPpq < from - division * 1.0e-9)
                    nextBoundaryPpq = gridLine (k + 1, division, swing);
                ratchetLeft = 0;
                ahead = (nextBoundaryPpq - blockPpq) / beatsPerSample;
            }
            stepCountdown = ahead;
        }

        auto silenceVoices = [&] (int at)
        {
            for (auto& voice : voices)
            {
                if (voice.sounding)
                    midi.addEvent (juce::MidiMessage::noteOff (1, voice.note), at);
                voice = {};
            }
        };

        auto triggerVoices = [&] (int at, double subdivision, float stepVel, float stepGate, int pitch)
        {
            const int count = juce::jmin (requestedVoices, patternLen);
            for (int v = 0; v < count; ++v)
            {
                auto& voice = voices[(size_t) v];
                const int source = dsp::arp::wrapIndex (stepIndex + v, patternLen);
                voice.note = dsp::arp::transposedNote (pattern[(size_t) source], pitch);
                voice.velocity = (juce::uint8) dsp::arp::scaledVelocity (
                    patternVel[(size_t) source], velScale, stepVel);
                voice.onCountdown = dsp::arp::strumDelaySamples (
                    v, count, strumMs, hostRate, subdivision);
                voice.offCountdown = juce::jmax (1.0, subdivision * (double) gate * (double) stepGate);
                if (voice.onCountdown <= 0.5)
                {
                    midi.addEvent (juce::MidiMessage::noteOn (1, voice.note, voice.velocity), at);
                    voice.sounding = true;
                    voice.onCountdown = -1.0;
                }
            }
        };

        // 2) Walk the block, merging step boundaries, delayed strum onsets and
        //    per-voice gates into one sample-accurate fixed-size scheduler.
        int pos = 0;
        int guard = 0;
        while (pos < numSamples && guard++ < 4096)
        {
            double d = stepCountdown;
            for (const auto& voice : voices)
            {
                if (! voice.sounding && voice.onCountdown >= 0.0) d = juce::jmin (d, voice.onCountdown);
                if (voice.sounding && voice.offCountdown >= 0.0) d = juce::jmin (d, voice.offCountdown);
            }

            const int adv = juce::jmin (numSamples - pos,
                d > 0.5 ? juce::jmax (1, juce::roundToInt (d)) : 0);
            pos += adv;
            stepCountdown -= adv;
            for (auto& voice : voices)
            {
                if (! voice.sounding && voice.onCountdown >= 0.0) voice.onCountdown -= adv;
                if (voice.sounding && voice.offCountdown >= 0.0) voice.offCountdown -= adv;
            }

            if (pos >= numSamples)
                break;

            const int at = juce::jmin (pos, numSamples - 1);

            // Note-offs always win ties, including a full-gate note landing on
            // the next boundary. This keeps repeated pitches retriggerable.
            for (auto& voice : voices)
            {
                if (voice.sounding && voice.offCountdown <= 0.5)
                {
                    midi.addEvent (juce::MidiMessage::noteOff (1, voice.note), at);
                    voice.sounding = false;
                    voice.offCountdown = -1.0;
                    voice.note = -1;
                }
            }

            if (stepCountdown <= 0.5)
            {
                silenceVoices (at);
                const double boundary = nextBoundaryPpq;   // song position, when locked

                // A ratchet retriggers the SAME note inside the step it belongs
                // to, so the pattern position and the euclidean cycle both stay
                // put - the step is being subdivided, not repeated.
                if (ratchetLeft > 0)
                {
                    --ratchetLeft;
                    double subdivision = ratchetDur;
                    if (locked)
                    {
                        nextBoundaryPpq = ratchetLeft > 0 ? boundary + ratchetBeats : stepEndPpq;
                        subdivision = (nextBoundaryPpq - boundary) / beatsPerSample;
                    }
                    const int edit = juce::jlimit (0, editSteps - 1, editStepIndex);
                    const float sv = stepEdit ? stepVelocityParam[(size_t) edit]->load() : 1.0f;
                    const float sg = stepEdit ? stepGateParam[(size_t) edit]->load() : 1.0f;
                    const int pitch = stepEdit ? (int) stepPitchParam[(size_t) edit]->load() : 0;
                    triggerVoices (at, subdivision, sv, sg, pitch);
                    stepCountdown += subdivision;
                    continue;
                }

                stepIndex = randomMode ? (int) (nextRandom() % (juce::uint32) patternLen)
                                       : (stepIndex + 1) % patternLen;
                editStepIndex = (editStepIndex + 1) % stepLength;

                double dur = 0.0;
                if (locked)
                {
                    // The step stands for the grid line nearest where it
                    // starts and ends on the line after it.
                    const auto slot = nearestGridSlot (boundary, division, swing);
                    stepEndPpq = gridLine (slot + 1, division, swing);
                    dur = (stepEndPpq - boundary) / beatsPerSample;
                    nextBoundaryPpq = stepEndPpq;
                    longStep = ((slot + 1) & 1) == 0;   // the swing pair a stop carries on from
                }
                else
                {
                    dur = samplesPerStep * (longStep ? (1.0 + swing) : (1.0 - swing));   // swing
                    longStep = ! longStep;
                }

                // Euclidean gate: a miss is a REST - the step passes silently
                // and the pattern still advances, which is what turns a run of
                // notes into a rhythm rather than just thinning it.
                const bool fires = euclidHit (euclidIndex, eSteps, ePulses);
                euclidIndex = (euclidIndex + 1) % juce::jmax (1, eSteps);
                const bool editFires = ! stepEdit || stepOnParam[(size_t) editStepIndex]->load() > 0.5f;
                uiStep.store (stepIndex, std::memory_order_relaxed);
                uiEditStep.store (editStepIndex, std::memory_order_relaxed);

                if (! fires || ! editFires)
                {
                    stepCountdown += dur;
                    continue;
                }

                ratchetDur    = dur / (double) ratchet;
                ratchetLeft   = ratchet - 1;
                if (locked && ratchet > 1)
                {
                    ratchetBeats    = (stepEndPpq - boundary) / (double) ratchet;
                    nextBoundaryPpq = boundary + ratchetBeats;
                }
                const double thisDur = ratchet > 1 ? ratchetDur : dur;
                const float sv = stepEdit ? stepVelocityParam[(size_t) editStepIndex]->load() : 1.0f;
                const float sg = stepEdit ? stepGateParam[(size_t) editStepIndex]->load() : 1.0f;
                const int pitch = stepEdit ? (int) stepPitchParam[(size_t) editStepIndex]->load() : 0;
                triggerVoices (at, thisDur, sv, sg, pitch);
                stepCountdown += thisDur;
            }

            // Start delayed chord voices after the boundary code has had a
            // chance to cancel stale pending notes.
            for (auto& voice : voices)
            {
                if (! voice.sounding && voice.note >= 0 && voice.onCountdown >= 0.0
                    && voice.onCountdown <= 0.5)
                {
                    midi.addEvent (juce::MidiMessage::noteOn (1, voice.note, voice.velocity), at);
                    voice.sounding = true;
                    voice.onCountdown = -1.0;
                }
            }

        }
        if (! passthrough.isEmpty())
            midi.addEvents (passthrough, 0, numSamples, 0);
    }
}

// The plugin entry point JUCE's wrappers call.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::ArpeggiatorProcessor();
}
