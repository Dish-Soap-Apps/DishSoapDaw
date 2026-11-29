#pragma once

#include <juce_core/juce_core.h>
#include <map>
#include <optional>

// ─────────────────────────────────────────────────────────────────────────────
//  Which chain slot an effect belongs in.
//
//  A track runs MIDI effects before its instrument and audio effects after it.
//  Telling the two apart is harder than it looks: plug-in scans record no
//  MIDI-effect flag (every bundled effect is stored as plain "Fx"), and JUCE
//  only reports AudioProcessor::isMidiEffect() for Audio Units, never for
//  hosted VST3s. What a loaded plug-in does reveal is its MIDI buses: a MIDI
//  effect takes MIDI in and sends MIDI out; an audio effect sends no MIDI.
//
//  So the rules here are:
//   - before a plug-in has ever loaded, guess from its name (the old rule);
//   - once one has loaded, remember what its buses said and trust that;
//   - right after inserting one, check the loaded instance and move it if the
//     guess put it in the wrong slot.
//  Slots already saved in a project are never second-guessed.
// ─────────────────────────────────────────────────────────────────────────────
namespace dishsoap::plugin_roles
{
    // The model's slot tags (see pluginslot in model/ProjectModel.h).
    inline constexpr const char* instrumentSlot = "instrument";
    inline constexpr const char* midiEffectSlot = "midifx";
    inline constexpr const char* audioEffectSlot = "audiofx";

    struct MidiTraits
    {
        bool reportsMidiEffect = false;   // AudioProcessor::isMidiEffect()
        bool acceptsMidi = false;
        bool producesMidi = false;
    };

    // MIDI in and MIDI out (or an explicit claim) makes a MIDI effect. MIDI in
    // with audio out is an audio effect that listens to notes (a vocoder).
    inline bool isMidiProcessor (const MidiTraits& traits) noexcept
    {
        return traits.reportsMidiEffect || (traits.acceptsMidi && traits.producesMidi);
    }

    // The name/category guess used before a plug-in has ever been loaded.
    inline bool nameSuggestsMidiEffect (const juce::String& name, const juce::String& category)
    {
        return category.containsIgnoreCase ("midi")
            || name.containsIgnoreCase ("arp")
            || name.containsIgnoreCase ("chord")
            || name.containsIgnoreCase ("midi");
    }

    // Dish Soap's own MIDI effects, as declared to the build ("A|B|C").
    // Authoritative for them, so they are listed correctly before first use.
    inline bool isBundledMidiEffect (const juce::String& manufacturer, const juce::String& name,
                                     const juce::String& bundledList)
    {
        return manufacturer == "Dish Soap"
            && juce::StringArray::fromTokens (bundledList, "|", {}).contains (name);
    }

    // `learned` is what an earlier load of this plug-in showed, if any;
    // `bundled` is whether the build declared it a MIDI effect.
    inline bool isMidiEffect (bool isInstrument, const juce::String& name,
                              const juce::String& category, std::optional<bool> learned,
                              bool bundled = false)
    {
        if (isInstrument) return false;
        if (bundled) return true;
        if (learned.has_value()) return *learned;
        return nameSuggestsMidiEffect (name, category);
    }

    // Where a just-inserted plug-in belongs, given the slot it was put in and
    // what the loaded instance reports. Returns `slot` when nothing should
    // move. A MIDI effect is only moved before the instrument on a MIDI track;
    // elsewhere there is no MIDI stage to move it to.
    inline juce::String settledSlot (const juce::String& slot, const MidiTraits& traits,
                                     bool onMidiTrack)
    {
        if (slot == audioEffectSlot && isMidiProcessor (traits) && onMidiTrack)
            return midiEffectSlot;
        if (slot == midiEffectSlot && ! traits.reportsMidiEffect && ! traits.acceptsMidi)
            return audioEffectSlot;   // takes no MIDI, so it cannot be a MIDI effect
        return slot;
    }

    // Learned roles, keyed by PluginDescription::createIdentifierString().
    // Stored as one "midi|audio<TAB>identifier" line per plug-in.
    using LearnedRoles = std::map<juce::String, bool>;

    inline LearnedRoles parseLearnedRoles (const juce::String& text)
    {
        LearnedRoles roles;
        for (const auto& line : juce::StringArray::fromLines (text))
        {
            const auto tab = line.indexOfChar ('\t');
            if (tab <= 0) continue;
            const auto role = line.substring (0, tab);
            const auto identifier = line.substring (tab + 1).trim();
            if (identifier.isNotEmpty() && (role == "midi" || role == "audio"))
                roles[identifier] = role == "midi";
        }
        return roles;
    }

    inline juce::String serialiseLearnedRoles (const LearnedRoles& roles)
    {
        juce::StringArray lines;
        for (const auto& [identifier, midi] : roles)
            if (identifier.isNotEmpty() && ! identifier.containsAnyOf ("\r\n\t"))
                lines.add (juce::String (midi ? "midi" : "audio") + "\t" + identifier);
        return lines.joinIntoString ("\n");
    }
}
