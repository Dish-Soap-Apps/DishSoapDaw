#include "Glitch.h"
#include "GlitchEditor.h"

namespace dishsoap
{
    using APVTS = juce::AudioProcessorValueTreeState;
    namespace lane = dsp::glitch;

    namespace
    {
        // The values behind the stepped controls.
        constexpr int   stutterRepeatChoices[] { 2, 3, 4, 6, 8, 12, 16 };
        constexpr float reverseLengthChoices[] { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f };
        constexpr int   scatterSliceChoices[]  { 1, 2, 3, 4, 6, 8 };
        constexpr int   gateChopChoices[]      { 1, 2, 3, 4, 6, 8, 12, 16 };
        constexpr int   shuffleSliceChoices[]  { 2, 3, 4, 6, 8 };
        constexpr double stepRateBeats[]       { 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 1.0 / 6.0 };

        template <typename T, size_t N>
        T pick (const T (&table)[N], float index) noexcept
        {
            return table[(size_t) juce::jlimit (0, (int) N - 1, (int) std::lround (index))];
        }

        // Steps are numbered from 1 here, as they are on screen.
        float stepsOn (std::initializer_list<int> steps)
        {
            int mask = 0;
            for (const int step : steps)
                if (step >= 1 && step <= GlitchProcessor::maxSteps)
                    mask |= 1 << (step - 1);
            return (float) mask;
        }

        juce::String percentText (float value, int)   { return juce::String ((int) std::lround (value * 100.0f)) + "%"; }
        float percentValue (const juce::String& text) { return text.retainCharacters ("-0123456789.").getFloatValue() / 100.0f; }

        juce::String octaveSlideText (float value, int)
        {
            const float semitones = value * 12.0f;
            return (semitones > 0.05f ? "+" : "") + juce::String (semitones, 1) + " st";
        }
        float octaveSlideValue (const juce::String& text)
        {
            return text.retainCharacters ("-0123456789.").getFloatValue() / 12.0f;
        }

        std::unique_ptr<juce::AudioParameterFloat> percent (const char* id, const char* name,
                                                            float low, float high, float initial)
        {
            return std::make_unique<juce::AudioParameterFloat> (
                juce::ParameterID { id, 1 }, name, juce::NormalisableRange<float> (low, high, 0.001f), initial,
                juce::AudioParameterFloatAttributes().withStringFromValueFunction (percentText)
                                                     .withValueFromStringFunction (percentValue));
        }

        std::unique_ptr<juce::AudioParameterFloat> octaveSlide (const char* id, const char* name, float initial)
        {
            return std::make_unique<juce::AudioParameterFloat> (
                juce::ParameterID { id, 1 }, name, juce::NormalisableRange<float> (-1.0f, 1.0f, 0.001f), initial,
                juce::AudioParameterFloatAttributes().withStringFromValueFunction (octaveSlideText)
                                                     .withValueFromStringFunction (octaveSlideValue));
        }

        std::unique_ptr<juce::AudioParameterChoice> choice (const char* id, const char* name,
                                                            juce::StringArray items, int initial)
        {
            return std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { id, 1 }, name,
                                                                 std::move (items), initial);
        }
    }

    const std::array<GlitchLaneInfo, GlitchProcessor::numLanes>& GlitchProcessor::lanes() noexcept
    {
        // In the order of dsp::glitch::Lane.
        static const std::array<GlitchLaneInfo, numLanes> info {{
            { "stutter", "Stutter", "Repeats the start of the step, like a skipping record.",
              { "stutterRepeats", "stutterSlide", "stutterFade" }, { "Repeats", "Pitch slide", "Fade" } },
            { "reverse", "Reverse", "Plays what came just before, backwards.",
              { "reverseLength", "reverseFade", nullptr }, { "Length", "Swell", nullptr } },
            { "scatter", "Scatter", "Jumps to slices from earlier in the music.",
              { "scatterReach", "scatterSlices", "scatterBackwards" }, { "Reach", "Slices", "Backwards" } },
            { "tape", "Tape Stop", "Slows down to a halt, like a tape machine switched off.",
              { "tapeTime", "tapeSpin", nullptr }, { "Stop time", "Spin back", nullptr } },
            { "gate", "Gate", "Chops the sound into short bursts.",
              { "gateChops", "gateWidth", "gateSoft" }, { "Chops", "Width", "Softness" } },
            { "chaos", "Chaos", "Switches on one to three other effects, picked for you.",
              { "chaosWild", nullptr, nullptr }, { "Wildness", nullptr, nullptr } },
            { "pitch", "Repitch", "Replays the sound higher or lower.",
              { "pitchSemis", "pitchGlide", nullptr }, { "Semitones", "Glide", nullptr } },
            { "crush", "Crush", "Lowers the bit depth and sample rate for grit.",
              { "crushBits", "crushRate", nullptr }, { "Bits", "Rate cut", nullptr } },
            { "filter", "Filter Sweep", "Sweeps a filter closed or open across the event.",
              { "filterDirection", "filterReso", nullptr }, { "Direction", "Resonance", nullptr } },
            { "freeze", "Freeze", "Holds a tiny grain of sound as a buzzing tone.",
              { "freezeGrain", "freezeDrift", nullptr }, { "Grain", "Pitch drift", nullptr } },
            { "shuffle", "Shuffle", "Plays the step before in a different order.",
              { "shuffleSlices", "shuffleOrder", nullptr }, { "Slices", "Order", nullptr } },
        }};
        return info;
    }

    juce::String GlitchProcessor::stepsToText (int mask)
    {
        juce::String text;
        for (int step = 0; step < maxSteps; ++step)
            text << (((mask >> step) & 1) != 0 ? 'x' : '-');
        return text;
    }

    int GlitchProcessor::textToSteps (const juce::String& text)
    {
        const auto trimmed = text.trim();
        if (trimmed.containsOnly ("0123456789"))
            return juce::jlimit (0, 0xffff, trimmed.getIntValue());
        int mask = 0, step = 0;
        for (const auto character : trimmed)
        {
            if (character == ' ' || character == '|')
                continue;                       // grouping only
            if (step >= maxSteps)
                break;
            if (character == 'x' || character == 'X' || character == '1' || character == '#')
                mask |= 1 << step;
            ++step;
        }
        return mask;
    }

    APVTS::ParameterLayout GlitchProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;

        l.add (choice ("playMode", "Play", { "Pattern", "Random" }, 0));
        l.add (choice ("stepRate", "Step", { "1/4", "1/8", "1/16", "1/32", "1/8T", "1/16T" }, 2));
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "length", 1 }, "Length", 1, maxSteps, maxSteps,
            AudioParameterIntAttributes().withStringFromValueFunction ([] (int value, int)
            {
                return String (value) + (value == 1 ? " step" : " steps");
            })));
        l.add (percent ("amount", "Random Amount", 0.0f, 1.0f, 0.3f));
        l.add (percent ("mix", "Mix", 0.0f, 1.0f, 1.0f));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "output", 1 }, "Output",
            NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
            AudioParameterFloatAttributes().withLabel ("dB")
                .withStringFromValueFunction ([] (float value, int) { return String (value, 1) + " dB"; })
                .withValueFromStringFunction ([] (const String& text) { return text.retainCharacters ("-0123456789.").getFloatValue(); })));

        // A new Glitch starts with a small pattern, so it does something the
        // moment the music plays.
        const std::array<float, numLanes> starter {
            stepsOn ({ 7, 8 }), stepsOn ({ 12 }), 0.0f, 0.0f, stepsOn ({ 15, 16 }), 0.0f,
            0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        for (int i = 0; i < numLanes; ++i)
        {
            const auto& info = lanes()[(size_t) i];
            l.add (std::make_unique<AudioParameterInt> (ParameterID { stepsId (i), 1 },
                String (info.name) + " Steps", 0, 0xffff, (int) starter[(size_t) i],
                AudioParameterIntAttributes()
                    .withStringFromValueFunction ([] (int value, int) { return stepsToText (value); })
                    .withValueFromStringFunction ([] (const String& text) { return textToSteps (text); })));
            l.add (percent (chanceId (i).toRawUTF8(), (String (info.name) + " Chance").toRawUTF8(), 0.0f, 1.0f, 1.0f));
        }

        l.add (choice ("stutterRepeats", "Stutter Repeats", { "2", "3", "4", "6", "8", "12", "16" }, 2));
        l.add (octaveSlide ("stutterSlide", "Stutter Pitch Slide", 0.0f));
        l.add (percent ("stutterFade", "Stutter Fade", 0.0f, 1.0f, 0.2f));

        l.add (choice ("reverseLength", "Reverse Length",
                       { "1/4 step", "1/2 step", "1 step", "2 steps", "4 steps" }, 2));
        l.add (percent ("reverseFade", "Reverse Swell", 0.0f, 1.0f, 0.3f));

        l.add (percent ("scatterReach", "Scatter Reach", 0.0f, 1.0f, 0.6f));
        l.add (choice ("scatterSlices", "Scatter Slices", { "1", "2", "3", "4", "6", "8" }, 1));
        l.add (percent ("scatterBackwards", "Scatter Backwards", 0.0f, 1.0f, 0.35f));

        l.add (percent ("tapeTime", "Tape Stop Time", 0.1f, 1.0f, 1.0f));
        l.add (percent ("tapeSpin", "Tape Stop Spin Back", 0.0f, 1.0f, 0.0f));

        l.add (choice ("gateChops", "Gate Chops", { "1", "2", "3", "4", "6", "8", "12", "16" }, 1));
        l.add (percent ("gateWidth", "Gate Width", 0.1f, 0.9f, 0.5f));
        l.add (percent ("gateSoft", "Gate Softness", 0.0f, 1.0f, 0.1f));

        l.add (percent ("chaosWild", "Chaos Wildness", 0.0f, 1.0f, 0.6f));

        l.add (std::make_unique<AudioParameterInt> (ParameterID { "pitchSemis", 1 }, "Repitch Semitones", -24, 24, 12,
            AudioParameterIntAttributes().withStringFromValueFunction ([] (int value, int)
            {
                return (value > 0 ? "+" : "") + String (value) + " st";
            })));
        l.add (percent ("pitchGlide", "Repitch Glide", 0.0f, 1.0f, 0.0f));

        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "crushBits", 1 }, "Crush Bits",
            NormalisableRange<float> (2.0f, 16.0f, 0.1f), 6.0f,
            AudioParameterFloatAttributes().withLabel ("bit")
                .withStringFromValueFunction ([] (float value, int) { return String (value, 1) + " bit"; })
                .withValueFromStringFunction ([] (const String& text) { return text.retainCharacters ("0123456789.").getFloatValue(); })));
        l.add (percent ("crushRate", "Crush Rate Cut", 0.0f, 1.0f, 0.3f));

        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "filterDirection", 1 }, "Filter Direction",
            NormalisableRange<float> (-1.0f, 1.0f, 0.001f), -1.0f,
            AudioParameterFloatAttributes()
                .withStringFromValueFunction ([] (float value, int)
                {
                    const int amount = (int) std::lround (std::abs (value) * 100.0f);
                    return amount == 0 ? String ("Off")
                                       : String (value < 0.0f ? "Close " : "Open ") + String (amount) + "%";
                })
                .withValueFromStringFunction ([] (const String& text)
                {
                    const float amount = text.retainCharacters ("0123456789.").getFloatValue() / 100.0f;
                    return text.containsIgnoreCase ("open") || (! text.containsIgnoreCase ("close")
                                                                 && ! text.contains ("-")) ? amount : -amount;
                })));
        l.add (percent ("filterReso", "Filter Resonance", 0.0f, 1.0f, 0.4f));

        l.add (std::make_unique<AudioParameterFloat> (ParameterID { "freezeGrain", 1 }, "Freeze Grain",
            NormalisableRange<float> (5.0f, 100.0f, 0.1f, 0.5f), 20.0f,
            AudioParameterFloatAttributes().withLabel ("ms")
                .withStringFromValueFunction ([] (float value, int) { return String (value, 1) + " ms"; })
                .withValueFromStringFunction ([] (const String& text) { return text.retainCharacters ("0123456789.").getFloatValue(); })));
        l.add (octaveSlide ("freezeDrift", "Freeze Pitch Drift", 0.0f));

        l.add (choice ("shuffleSlices", "Shuffle Slices", { "2", "3", "4", "6", "8" }, 2));
        l.add (std::make_unique<AudioParameterInt> (ParameterID { "shuffleOrder", 1 }, "Shuffle Order", 1, 8, 3));
        return l;
    }

    GlitchProcessor::GlitchProcessor()
        : PluginBase ("Dish Soap Glitch", layout(), false)
    {
        const auto raw = [this] (const juce::String& id) { return apvts.getRawParameterValue (id); };
        for (int i = 0; i < numLanes; ++i)
        {
            stepsParams[(size_t) i] = raw (stepsId (i));
            chanceParams[(size_t) i] = raw (chanceId (i));
        }
        playParam = raw ("playMode");       rateParam = raw ("stepRate");
        lengthParam = raw ("length");       amountParam = raw ("amount");
        mixParam = raw ("mix");             outputParam = raw ("output");
        stutterRepeats = raw ("stutterRepeats"); stutterSlide = raw ("stutterSlide"); stutterFade = raw ("stutterFade");
        reverseLength = raw ("reverseLength");   reverseFade = raw ("reverseFade");
        scatterReach = raw ("scatterReach");     scatterSlices = raw ("scatterSlices");
        scatterBackwards = raw ("scatterBackwards");
        tapeTime = raw ("tapeTime");             tapeSpin = raw ("tapeSpin");
        gateChops = raw ("gateChops");           gateWidth = raw ("gateWidth");   gateSoft = raw ("gateSoft");
        chaosWild = raw ("chaosWild");
        pitchSemis = raw ("pitchSemis");         pitchGlide = raw ("pitchGlide");
        crushBits = raw ("crushBits");           crushRate = raw ("crushRate");
        filterDirection = raw ("filterDirection"); filterReso = raw ("filterReso");
        freezeGrain = raw ("freezeGrain");       freezeDrift = raw ("freezeDrift");
        shuffleSlices = raw ("shuffleSlices");   shuffleOrder = raw ("shuffleOrder");
        tailSeconds = 0.5f;

        // A program starts from an empty pattern, not from the starter one,
        // and then lists the steps and settings it wants.
        using Values = std::vector<std::pair<juce::String, float>>;
        const auto program = [this] (const char* name, Values values)
        {
            Values all;
            for (int i = 0; i < numLanes; ++i)
            {
                const auto id = stepsId (i);
                const bool listed = std::any_of (values.begin(), values.end(),
                                                 [&id] (const auto& v) { return v.first == id; });
                if (! listed)
                    all.emplace_back (id, 0.0f);
            }
            all.insert (all.end(), values.begin(), values.end());
            factoryPresets.emplace_back (name, std::move (all));
        };

        // The first program is what a new Glitch loads: the starter pattern.
        // "Empty" is the blank grid to build on.
        factoryPresets.emplace_back ("Starter", Values {});
        program ("Empty", {});
        program ("Beat Repeat",   { { "stutterSteps", stepsOn ({ 7, 8, 15, 16 }) }, { "stutterRepeats", 2 }, { "stutterFade", 0.1f } });
        program ("Reverse Cuts",  { { "stepRate", 1 }, { "length", 8 }, { "reverseSteps", stepsOn ({ 4, 8 }) }, { "reverseFade", 0.3f } });
        program ("Scatter Shots", { { "scatterSteps", stepsOn ({ 3, 4, 7, 11, 12, 15 }) }, { "scatterSlices", 3 },
                                    { "scatterReach", 0.9f }, { "scatterBackwards", 0.35f } });
        program ("Vinyl Stop",    { { "tapeSteps", stepsOn ({ 13, 14, 15, 16 }) }, { "tapeTime", 1.0f } });
        program ("Gated Transmission", { { "gateSteps", (float) 0xffff }, { "gateChops", 1 }, { "gateWidth", 0.5f },
                                         { "crushSteps", stepsOn ({ 9, 10, 11, 12 }) }, { "crushBits", 8.0f }, { "crushRate", 0.45f } });
        program ("Subtle Edits",  { { "playMode", 1 }, { "amount", 0.2f }, { "mix", 0.6f },
                                    { "reverseChance", 0.6f }, { "gateChance", 0.5f }, { "scatterChance", 0.0f },
                                    { "tapeChance", 0.0f }, { "chaosChance", 0.0f }, { "pitchChance", 0.0f },
                                    { "crushChance", 0.0f }, { "filterChance", 0.3f }, { "freezeChance", 0.0f },
                                    { "shuffleChance", 0.3f } });
        program ("Drum Fill",     { { "stutterSteps", stepsOn ({ 13, 14, 15, 16 }) }, { "stutterRepeats", 2 },
                                    { "stutterSlide", 0.5f }, { "stutterFade", 0.0f }, { "gateSteps", stepsOn ({ 15, 16 }) },
                                    { "gateChops", 1 } });
        program ("Vocal Fracture", { { "scatterSteps", stepsOn ({ 5, 6, 13, 14 }) }, { "scatterSlices", 1 }, { "scatterReach", 0.7f },
                                     { "pitchSteps", stepsOn ({ 7, 8 }) }, { "pitchSemis", -12 }, { "reverseSteps", stepsOn ({ 15, 16 }) },
                                     { "mix", 0.8f } });
        program ("Destroyed Buffer", { { "playMode", 1 }, { "amount", 0.9f }, { "chaosWild", 1.0f }, { "crushBits", 5.0f },
                                       { "crushRate", 0.5f }, { "scatterReach", 1.0f }, { "output", -4.0f } });
        program ("Circuit",       { { "stutterSteps", stepsOn ({ 1, 5, 11 }) }, { "reverseSteps", stepsOn ({ 3 }) },
                                    { "scatterSteps", stepsOn ({ 7 }) }, { "tapeSteps", stepsOn ({ 9 }) },
                                    { "gateSteps", stepsOn ({ 13 }) }, { "chaosSteps", stepsOn ({ 15 }) } });
        program ("Data Mosh",     { { "stepRate", 3 }, { "chaosSteps", stepsOn ({ 1, 15 }) }, { "scatterSteps", stepsOn ({ 2, 10 }) },
                                    { "stutterSteps", stepsOn ({ 4, 6, 12 }) }, { "reverseSteps", stepsOn ({ 5, 14 }) },
                                    { "tapeSteps", stepsOn ({ 8 }) }, { "gateSteps", stepsOn ({ 11, 16 }) },
                                    { "crushSteps", stepsOn ({ 3, 4, 9, 10 }) }, { "crushBits", 5.0f },
                                    { "scatterReach", 0.85f }, { "output", -2.0f } });
        program ("Minimal",       { { "length", 8 }, { "stutterSteps", stepsOn ({ 3 }) }, { "reverseSteps", stepsOn ({ 7 }) }, { "mix", 0.8f } });
        program ("Bit Rot",       { { "crushSteps", stepsOn ({ 5, 6, 7, 8, 13, 14, 15, 16 }) }, { "crushBits", 5.0f }, { "crushRate", 0.55f },
                                    { "filterSteps", stepsOn ({ 13, 14, 15, 16 }) }, { "filterDirection", -1.0f }, { "filterReso", 0.5f } });
        program ("Pitch Ladder",  { { "stutterSteps", stepsOn ({ 9, 10, 11, 12 }) }, { "stutterRepeats", 2 }, { "stutterSlide", 1.0f },
                                    { "stutterFade", 0.0f }, { "pitchSteps", stepsOn ({ 15, 16 }) }, { "pitchSemis", -12 },
                                    { "pitchGlide", 0.6f } });
        program ("Freeze Frame",  { { "freezeSteps", stepsOn ({ 4, 8, 15, 16 }) }, { "freezeGrain", 30.0f }, { "freezeDrift", -0.5f } });
        program ("Shuffle Deck",  { { "shuffleSteps", stepsOn ({ 5, 6, 7, 8, 13, 14, 15, 16 }) }, { "shuffleSlices", 2 }, { "shuffleOrder", 3 } });
        program ("Filter Dive",   { { "filterSteps", stepsOn ({ 9, 10, 11, 12, 13, 14, 15, 16 }) }, { "filterDirection", -1.0f },
                                    { "filterReso", 0.6f }, { "tapeSteps", stepsOn ({ 16 }) } });
        jassert (validateFactoryProgramValues().wasOk());
    }

    int GlitchProcessor::laneSteps (int laneIndex) const noexcept
    {
        if (! juce::isPositiveAndBelow (laneIndex, numLanes)) return 0;
        return juce::jlimit (0, 0xffff, (int) std::lround (stepsParams[(size_t) laneIndex]->load()));
    }

    void GlitchProcessor::setLaneSteps (int laneIndex, int mask)
    {
        if (! juce::isPositiveAndBelow (laneIndex, numLanes)) return;
        if (auto* param = apvts.getParameter (stepsId (laneIndex)))
        {
            const float wanted = param->convertTo0to1 ((float) juce::jlimit (0, 0xffff, mask));
            if (std::abs (wanted - param->getValue()) < 1.0e-9f)
                return;
            param->beginChangeGesture();
            param->setValueNotifyingHost (wanted);
            param->endChangeGesture();
        }
    }

    void GlitchProcessor::setStep (int laneIndex, int step, bool on)
    {
        if (! juce::isPositiveAndBelow (step, maxSteps)) return;
        const int mask = laneSteps (laneIndex);
        setLaneSteps (laneIndex, on ? mask | (1 << step) : mask & ~(1 << step));
    }

    int GlitchProcessor::patternLength() const noexcept
    {
        return juce::jlimit (1, maxSteps, (int) std::lround (lengthParam->load()));
    }

    bool GlitchProcessor::rollsItsPattern() const noexcept { return playParam->load() > 0.5f; }

    void GlitchProcessor::setHeld (int laneIndex, bool held) noexcept
    {
        if (! juce::isPositiveAndBelow (laneIndex, numLanes)) return;
        if (held) heldLanes.fetch_or (lane::bit (laneIndex), std::memory_order_relaxed);
        else      heldLanes.fetch_and (~lane::bit (laneIndex), std::memory_order_relaxed);
    }

    double GlitchProcessor::stepBeats() const noexcept { return pick (stepRateBeats, rateParam->load()); }

    dsp::GlitchSettings GlitchProcessor::settingsNow() const noexcept
    {
        dsp::GlitchSettings s;
        for (int i = 0; i < numLanes; ++i)
        {
            s.steps[(size_t) i] = (uint16_t) laneSteps (i);
            s.chance[(size_t) i] = chanceParams[(size_t) i]->load();
        }
        s.length = patternLength();
        s.random = rollsItsPattern();
        s.amount = amountParam->load();
        s.held = heldLanes.load (std::memory_order_relaxed);

        s.stutterRepeats = pick (stutterRepeatChoices, stutterRepeats->load());
        s.stutterSlide = stutterSlide->load();
        s.stutterFade = stutterFade->load();
        s.reverseSteps = pick (reverseLengthChoices, reverseLength->load());
        s.reverseFade = reverseFade->load();
        s.scatterReach = scatterReach->load();
        s.scatterSlices = pick (scatterSliceChoices, scatterSlices->load());
        s.scatterBackwards = scatterBackwards->load();
        s.tapeTime = tapeTime->load();
        s.tapeSpin = tapeSpin->load();
        s.gateChops = pick (gateChopChoices, gateChops->load());
        s.gateWidth = gateWidth->load();
        s.gateSoft = gateSoft->load();
        s.chaosWild = chaosWild->load();
        s.pitchSemitones = pitchSemis->load();
        s.pitchGlide = pitchGlide->load();
        s.crushBits = crushBits->load();
        s.crushRate = crushRate->load();
        s.filterDirection = filterDirection->load();
        s.filterReso = filterReso->load();
        s.freezeMs = freezeGrain->load();
        s.freezeDrift = freezeDrift->load();
        s.shuffleSlices = pick (shuffleSliceChoices, shuffleSlices->load());
        s.shuffleOrder = (int) std::lround (shuffleOrder->load());
        return s;
    }

    void GlitchProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        internalPpq = 0.0;
        glitch.prepare (sampleRate);
        mixSmooth.reset (sampleRate, 0.02);
        outputSmooth.reset (sampleRate, 0.02);
        mixSmooth.setCurrentAndTargetValue (mixParam->load());
        outputSmooth.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));
        uiStep.store (-1, std::memory_order_relaxed);
        uiActive.store (0, std::memory_order_relaxed);
    }

    void GlitchProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
    {
        juce::ScopedNoDenormals noDenormals;
        const int channels = juce::jmin (2, buffer.getNumChannels());
        if (channels <= 0) return;

        // The pattern follows the song. With the transport stopped it keeps
        // its own time, so live playing still gets glitched.
        double bpm = 120.0, hostPpq = 0.0;
        bool hostPlaying = false, hostHasPpq = false;
        if (auto* playhead = getPlayHead())
            if (auto position = playhead->getPosition())
            {
                if (auto hostBpm = position->getBpm()) bpm = *hostBpm;
                if (auto ppq = position->getPpqPosition())
                {
                    hostPpq = *ppq;
                    hostHasPpq = true;
                }
                hostPlaying = position->getIsPlaying();
            }
        bpm = juce::jmax (1.0, bpm);

        const double ppqPerSample = bpm / 60.0 / sr;
        const double startPpq = hostPlaying && hostHasPpq ? hostPpq : internalPpq;
        const double beats = stepBeats();
        const double stepSamples = beats * 60.0 / bpm * sr;
        const auto settings = settingsNow();
        mixSmooth.setTargetValue (mixParam->load());
        outputSmooth.setTargetValue (juce::Decibels::decibelsToGain (outputParam->load()));

        juce::int64 tick = 0;
        uint32_t active = 0;
        auto* left = buffer.getWritePointer (0);
        auto* right = channels > 1 ? buffer.getWritePointer (1) : nullptr;
        for (int n = 0; n < buffer.getNumSamples(); ++n)
        {
            const double position = (startPpq + (double) n * ppqPerSample) / beats;
            const double whole = std::floor (position + 1.0e-9);
            tick = (juce::int64) whole;

            const float inL = left[n];
            const float inR = right != nullptr ? right[n] : inL;
            const auto wet = glitch.process (inL, inR, settings, tick, stepSamples,
                                             juce::jmax (0.0, position - whole));
            const float mix = mixSmooth.getNextValue();
            const float gain = outputSmooth.getNextValue();
            left[n] = (inL + (wet.left - inL) * mix) * gain;
            if (right != nullptr)
                right[n] = (inR + (wet.right - inR) * mix) * gain;
            active |= wet.active;
        }
        internalPpq = startPpq + (double) buffer.getNumSamples() * ppqPerSample;

        const int length = settings.length;
        int step = (int) (tick % length);
        if (step < 0) step += length;
        uiStep.store (step, std::memory_order_relaxed);
        uiActive.store (active, std::memory_order_relaxed);
    }

    // ── Sessions from the first Glitch ───────────────────────────────────────
    bool GlitchProcessor::isLegacyState (const juce::XmlElement& xml)
    {
        if (! xml.hasTagName ("PARAMS")) return false;
        bool old = false, current = false;
        for (const auto* child : xml.getChildIterator())
        {
            const auto id = child->getStringAttribute ("id");
            old = old || id == "density" || id == "matrix";
            current = current || id == "playMode";
        }
        return old && ! current;
    }

    std::unique_ptr<juce::XmlElement> GlitchProcessor::upgradeLegacyState (const juce::XmlElement& xml)
    {
        const auto old = [&xml] (const char* id, double fallback)
        {
            for (const auto* child : xml.getChildIterator())
                if (child->getStringAttribute ("id") == id)
                    return child->getDoubleAttribute ("value", fallback);
            return fallback;
        };

        auto upgraded = std::make_unique<juce::XmlElement> ("PARAMS");
        upgraded->setAttribute ("dishsoapFactoryProgram", 0);
        const auto set = [&upgraded] (const juce::String& id, double value)
        {
            for (auto* child : upgraded->getChildIterator())
                if (child->getStringAttribute ("id") == id)
                {
                    child->setAttribute ("value", value);
                    return;
                }
            auto* child = upgraded->createNewChildElement ("PARAM");
            child->setAttribute ("id", id);
            child->setAttribute ("value", value);
        };

        for (int i = 0; i < numLanes; ++i)
            set (stepsId (i), 0.0);
        set ("mix", old ("mix", 0.75));
        set ("output", old ("output", 0.0));
        // The old stutter repeated a third of the step; the old gate chopped
        // each step into eight; the old scatter reached far and often ran
        // backwards.
        set ("stutterRepeats", 1.0);                                   // "3"
        set ("gateChops", 5.0);                                        // "8"
        set ("scatterReach", juce::jmax (0.8, old ("scatter", 0.18)));
        set ("scatterBackwards", juce::jmax (0.35, old ("reverse", 0.18)));

        if (old ("matrix", 0.0) > 0.5)
        {
            // The step matrix: one effect per step becomes that lane's step.
            static constexpr int rates[] { 1, 2, 3, 4, 5 };            // 1/8, 1/16, 1/32, 1/8T, 1/16T
            static constexpr int lengths[] { 4, 8, 12, 16 };
            static constexpr int effectLane[] { -1, lane::stutter, lane::reverse, lane::scatter,
                                                lane::tapeStop, lane::gate, lane::chaos };
            set ("playMode", 0.0);
            set ("stepRate", rates[juce::jlimit (0, 4, (int) std::lround (old ("matrixRate", 1.0)))]);
            set ("length", lengths[juce::jlimit (0, 3, (int) std::lround (old ("matrixLength", 3.0)))]);
            std::array<int, numLanes> masks {};
            for (int step = 0; step < maxSteps; ++step)
            {
                const auto id = "matrixStep" + juce::String (step + 1).paddedLeft ('0', 2);
                const int effect = juce::jlimit (0, 6, (int) std::lround (old (id.toRawUTF8(), 0.0)));
                if (effect > 0)
                    masks[(size_t) effectLane[effect]] |= 1 << step;
            }
            for (int i = 0; i < numLanes; ++i)
                set (stepsId (i), masks[(size_t) i]);
        }
        else
        {
            // Random edits: Density becomes the amount, and the mode decides
            // which effects may be picked.
            static constexpr int rates[] { 0, 0, 1, 2, 3, 4, 5 };      // 1/2 and 1/4 both become 1/4
            set ("playMode", 1.0);
            set ("stepRate", old ("sync", 1.0) > 0.5
                                 ? rates[juce::jlimit (0, 6, (int) std::lround (old ("division", 3.0)))] : 2);
            set ("amount", juce::jlimit (0.0, 1.0, old ("density", 0.35) * 1.2));
            std::array<double, numLanes> chance {};
            switch (juce::jlimit (0, 5, (int) std::lround (old ("mode", 0.0))))
            {
                case 1: chance[lane::stutter] = 1.0; break;
                case 2: chance[lane::reverse] = 1.0; break;
                case 3: chance[lane::scatter] = 1.0; break;
                case 4: chance[lane::tapeStop] = 1.0; break;
                case 5: chance[lane::gate] = 1.0; break;
                default:
                    chance[lane::stutter] = old ("repeat", 0.45);
                    chance[lane::reverse] = old ("reverse", 0.18);
                    chance[lane::scatter] = old ("scatter", 0.18);
                    chance[lane::gate] = old ("gate", 0.0);
                    if (chance[lane::stutter] + chance[lane::reverse] + chance[lane::scatter] + chance[lane::gate] < 0.05)
                        chance[lane::stutter] = 1.0;
                    break;
            }
            for (int i = 0; i < numLanes; ++i)
                set (chanceId (i), juce::jlimit (0.0, 1.0, chance[(size_t) i]));
        }
        return upgraded;
    }

    void GlitchProcessor::setStateInformation (const void* data, int size)
    {
        if (auto xml = getXmlFromBinary (data, size))
        {
            if (isLegacyState (*xml))
            {
                if (auto upgraded = upgradeLegacyState (*xml))
                    restoreParameterStateXml (*upgraded);
            }
            else
                restoreParameterStateXml (*xml);
        }
    }

    juce::AudioProcessorEditor* GlitchProcessor::createEditor()
    {
        return new GlitchEditor (*this);
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::GlitchProcessor();
}
#endif
