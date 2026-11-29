#include <catch2/catch_test_macros.hpp>
#include "hosting/PluginRoles.h"

using namespace dishsoap::plugin_roles;

namespace
{
    MidiTraits traits (bool reports, bool in, bool out) { return { reports, in, out }; }
}

TEST_CASE ("A plug-in is a MIDI effect when it takes and sends MIDI", "[plugin-roles]")
{
    CHECK (isMidiProcessor (traits (true, false, false)));    // Audio Units say so outright
    CHECK (isMidiProcessor (traits (false, true, true)));     // hosted VST3 MIDI effects
    CHECK_FALSE (isMidiProcessor (traits (false, true, false)));   // vocoder: notes in, audio out
    CHECK_FALSE (isMidiProcessor (traits (false, false, false)));  // EQ, delay
}

TEST_CASE ("What a plug-in showed when loaded beats its name", "[plugin-roles]")
{
    // The old guess, still used before a plug-in has ever loaded.
    CHECK (nameSuggestsMidiEffect ("Dish Soap Arp", "Fx"));
    CHECK (nameSuggestsMidiEffect ("Chord Memory", "Fx"));
    CHECK (nameSuggestsMidiEffect ("Anything", "Fx|MIDI"));
    CHECK_FALSE (nameSuggestsMidiEffect ("Dish Soap Note Filter", "Fx"));
    CHECK_FALSE (nameSuggestsMidiEffect ("Dish Soap Chorus", "Fx"));

    CHECK (isMidiEffect (false, "Dish Soap Note Filter", "Fx", true));
    CHECK_FALSE (isMidiEffect (false, "Chord Reverb", "Fx", false));
    CHECK (isMidiEffect (false, "Chord Reverb", "Fx", std::nullopt));
    CHECK_FALSE (isMidiEffect (true, "Arp Synth", "Instrument", true));   // instruments never are
}

TEST_CASE ("Bundled MIDI effects are known before they ever load", "[plugin-roles]")
{
    const juce::String declared ("Dish Soap Arp|Dish Soap Note Filter|Dish Soap Humanize");
    CHECK (isBundledMidiEffect ("Dish Soap", "Dish Soap Note Filter", declared));
    CHECK_FALSE (isBundledMidiEffect ("Someone Else", "Dish Soap Note Filter", declared));
    CHECK_FALSE (isBundledMidiEffect ("Dish Soap", "Dish Soap EQ", declared));
    CHECK_FALSE (isBundledMidiEffect ("Dish Soap", "Dish Soap Note", declared));   // whole names only
    CHECK_FALSE (isBundledMidiEffect ("Dish Soap", "Dish Soap Note Filter", {}));

    // The build's declaration wins over the name guess and over a stale learned role.
    CHECK (isMidiEffect (false, "Dish Soap Note Filter", "Fx", std::nullopt, true));
    CHECK (isMidiEffect (false, "Dish Soap Note Filter", "Fx", false, true));
}

TEST_CASE ("A new insert settles into the slot its MIDI buses call for", "[plugin-roles]")
{
    const auto noteFilter = traits (false, true, true);
    const auto vocoder = traits (false, true, false);
    const auto eq = traits (false, false, false);

    // Misfiled as an audio effect: moved before the instrument on a MIDI track...
    CHECK (settledSlot (audioEffectSlot, noteFilter, true) == midiEffectSlot);
    // ...but there is no MIDI stage to move it to anywhere else.
    CHECK (settledSlot (audioEffectSlot, noteFilter, false) == audioEffectSlot);

    // Guessed MIDI by name but takes no MIDI: an audio effect.
    CHECK (settledSlot (midiEffectSlot, eq, true) == audioEffectSlot);

    // Already right, or not ours to judge: unchanged.
    CHECK (settledSlot (midiEffectSlot, noteFilter, true) == midiEffectSlot);
    CHECK (settledSlot (midiEffectSlot, vocoder, true) == midiEffectSlot);   // takes MIDI: plausible either way
    CHECK (settledSlot (audioEffectSlot, vocoder, true) == audioEffectSlot);
    CHECK (settledSlot (audioEffectSlot, eq, true) == audioEffectSlot);
    CHECK (settledSlot (instrumentSlot, noteFilter, true) == instrumentSlot);
}

TEST_CASE ("Learned roles survive a settings round trip", "[plugin-roles]")
{
    LearnedRoles roles;
    roles["VST3-Dish Soap Note Filter-1-2"] = true;
    roles["VST3-Dish Soap EQ-3-4"] = false;
    roles["bad\tidentifier"] = true;   // never written: it would break the format

    const auto text = serialiseLearnedRoles (roles);
    const auto parsed = parseLearnedRoles (text);
    REQUIRE (parsed.size() == 2);
    CHECK (parsed.at ("VST3-Dish Soap Note Filter-1-2"));
    CHECK_FALSE (parsed.at ("VST3-Dish Soap EQ-3-4"));

    // Malformed or foreign lines are ignored rather than misread.
    const auto messy = parseLearnedRoles ("midi\tA\nnonsense\n\tB\nmaybe\tC\naudio\tD\n");
    REQUIRE (messy.size() == 2);
    CHECK (messy.at ("A"));
    CHECK_FALSE (messy.at ("D"));
    CHECK (parseLearnedRoles ({}).empty());
}
