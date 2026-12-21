#include "Guitar.h"
#include "GuitarEditor.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace dishsoap
{
    juce::AudioProcessorValueTreeState::ParameterLayout GuitarProcessor::layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout result;
        auto choice = [&] (const char* id, const char* name, StringArray values, int initial)
        {
            result.add (std::make_unique<AudioParameterChoice> (
                ParameterID { id, 1 }, name, std::move (values), initial));
        };
        auto value = [&] (const char* id, const char* name, float low, float high,
                          float step, float skew, float initial)
        {
            result.add (std::make_unique<AudioParameterFloat> (
                ParameterID { id, 1 }, name,
                NormalisableRange<float> (low, high, step, skew), initial));
        };

        choice ("mode", "Performance", { "Direct", "Strum", "Chug" }, 0);
        choice ("direction", "Direction", { "Auto", "Down", "Up" }, 0);
        choice ("articulation", "Articulation", { "Sustain", "Palm Mute", "Dead Note", "Harmonic" }, 0);
        choice ("tuning", "Tuning", { "Standard", "Drop D", "Half Step Down", "D Standard" }, 0);
        choice ("legato", "Legato", { "Off", "Auto", "Hammer / Pull", "Slide" }, 1);
        value ("strum", "Strum", 0.0f, 120.0f, 0.1f, 0.55f, 42.0f);
        value ("humanize", "Humanize", 0.0f, 1.0f, 0.001f, 1.0f, 0.12f);
        value ("slidetime", "Slide Time", 8.0f, 250.0f, 0.1f, 0.55f, 72.0f);
        value ("pickpos", "Pick Position", 0.05f, 0.95f, 0.001f, 1.0f, 0.22f);
        value ("pickhard", "Pick Hardness", 0.0f, 1.0f, 0.001f, 1.0f, 0.68f);
        value ("palmtight", "Palm Pressure", 0.0f, 1.0f, 0.001f, 1.0f, 0.82f);
        value ("palmpos", "Palm Position", 0.025f, 0.24f, 0.001f, 1.0f, 0.05f);
        value ("pickup", "Pickup Position", 0.03f, 0.48f, 0.001f, 1.0f, 0.13f);
        value ("pickupamt", "Pickup Colour", 0.0f, 1.0f, 0.001f, 1.0f, 0.68f);
        value ("brightness", "Brightness", 0.0f, 1.0f, 0.001f, 1.0f, 0.72f);
        value ("decay", "Decay", 0.05f, 8.0f, 0.001f, 0.45f, 3.8f);
        value ("release", "Release", 0.025f, 1.2f, 0.001f, 0.45f, 0.22f);
        value ("stiffness", "String Stiffness", 0.0f, 1.0f, 0.001f, 1.0f, 0.10f);
        value ("body", "Body", 0.0f, 1.0f, 0.001f, 1.0f, 0.42f);
        value ("bodysize", "Body Size", 0.0f, 1.0f, 0.001f, 1.0f, 0.58f);
        value ("material", "Body Material", 0.0f, 1.0f, 0.001f, 1.0f, 0.62f);
        value ("coupling", "Sympathetic", 0.0f, 1.0f, 0.001f, 1.0f, 0.40f);
        value ("width", "Width", 0.0f, 1.0f, 0.001f, 1.0f, 0.68f);
        value ("double", "Double Track", 0.0f, 1.0f, 0.001f, 1.0f, 0.0f);
        result.add (std::make_unique<AudioParameterInt> (
            ParameterID { "bendrange", 1 }, "Bend Range", 1, 24, 2));
        value ("level", "Level", -24.0f, 6.0f, 0.1f, 1.0f, -3.0f);
        // Append, rather than resize the original choice range: saved normalized automation
        // for Standard/Drop D/Half Step Down/D Standard must keep its meaning.
        choice ("lowtuning", "Low Tuning Override",
                { "Use Original Tuning", "Drop C", "Drop B", "Baritone B", "Drop A" }, 0);
        choice ("pickupvoice", "Pickup Voice", { "Classic", "Humbucker", "Single Coil" }, 0);
        value ("doublefeel", "Double Variation", 0.0f, 1.0f, 0.001f, 1.0f, 0.0f);
        // Appended, like the entries above: a saved project stores the normalized
        // choice, so inserting this anywhere earlier would rewrite what an
        // existing part plays. Off keeps the plugin's original MIDI behaviour.
        choice ("chord", "Chord", { "Off", "Power 5", "Power 5 + Octave",
                                    "Major", "Minor", "Sus2", "Sus4" }, 0);
        // Appended realism & expression parameters (indices 30..33).
        value ("bloom",     "Pluck Bloom",    0.0f, 1.0f, 0.001f, 1.0f, 0.0f);
        value ("fretnoise", "Fret & Slide",   0.0f, 1.0f, 0.001f, 1.0f, 0.0f);
        value ("shimmer",   "String Shimmer", 0.0f, 1.0f, 0.001f, 1.0f, 0.0f);
        value ("vibrato",   "Vibrato",        0.0f, 1.0f, 0.001f, 1.0f, 0.0f);
        return result;
    }

    GuitarProcessor::GuitarProcessor()
        : PluginBase ("Dish Soap Guitar", layout(), true)
    {
        tailSeconds = 8.0f;
        using KV = std::pair<juce::String, float>;
        const std::vector<KV> defaults {
            { "mode", 0 }, { "direction", 0 }, { "articulation", 0 }, { "tuning", 0 },
            { "legato", 1 }, { "strum", 42 }, { "humanize", 0.12f }, { "slidetime", 72 },
            { "pickpos", 0.22f }, { "pickhard", 0.68f },
            { "palmtight", 0.82f }, { "palmpos", 0.05f },
            { "pickup", 0.13f }, { "pickupamt", 0.68f }, { "brightness", 0.72f },
            { "decay", 3.8f }, { "release", 0.22f }, { "stiffness", 0.10f },
            { "body", 0.42f }, { "bodysize", 0.58f }, { "material", 0.62f },
            { "coupling", 0.40f }, { "width", 0.68f }, { "double", 0.0f },
            { "bendrange", 2 }, { "level", -3.0f }, { "lowtuning", 0 },
            { "pickupvoice", 0 }, { "doublefeel", 0 }, { "chord", 0 },
            { "bloom", 0.0f }, { "fretnoise", 0.0f }, { "shimmer", 0.0f }, { "vibrato", 0.0f }
        };
        auto preset = [&defaults] (juce::String name, std::vector<KV> changes)
        {
            FactoryPreset result { std::move (name), defaults };
            for (const auto& change : changes)
            {
                const auto stored = std::find_if (result.values.begin(), result.values.end(),
                    [&change] (const KV& value) { return value.first == change.first; });
                // A setting missing from the defaults above used to be dropped
                // without a word, so keep it; validateFactoryPrograms() below
                // still rejects an id that is not a parameter.
                if (stored != result.values.end())
                    stored->second = change.second;
                else
                    result.values.push_back (change);
            }
            return result;
        };

        factoryPresets = {
            preset ("Init", {}),
            preset ("Clean: Fingerstyle", { { "pickpos", 0.30f }, { "brightness", 0.62f },
                { "body", 0.55f }, { "decay", 4.8f }, { "release", 0.38f } }),
            preset ("Clean: Open Strum", { { "mode", 1 }, { "strum", 58 }, { "humanize", 0.18f },
                { "body", 0.62f }, { "width", 0.76f }, { "decay", 5.2f } }),
            preset ("Clean: Wide Double", { { "mode", 1 }, { "strum", 48 }, { "double", 0.72f },
                { "humanize", 0.24f }, { "width", 0.92f }, { "level", -6.0f } }),
            preset ("Electric: Bridge DI", { { "pickup", 0.075f }, { "pickupamt", 0.86f },
                { "body", 0.12f }, { "brightness", 0.84f }, { "coupling", 0.16f } }),
            preset ("Electric: Dark Neck", { { "pickup", 0.31f }, { "pickupamt", 0.72f },
                { "brightness", 0.47f }, { "body", 0.28f }, { "material", 0.38f } }),
            preset ("Rhythm: Muted Funk", { { "articulation", 1 }, { "decay", 0.38f },
                { "brightness", 0.70f }, { "release", 0.06f }, { "body", 0.18f },
                { "palmtight", 0.52f }, { "palmpos", 0.14f }, { "pickhard", 0.54f } }),
            preset ("Rhythm: Tight Chugs", { { "mode", 2 }, { "strum", 5.0f }, { "humanize", 0.08f },
                { "pickup", 0.065f }, { "brightness", 0.76f }, { "decay", 0.30f },
                { "body", 0.07f }, { "coupling", 0.05f }, { "palmtight", 0.88f },
                { "palmpos", 0.045f }, { "pickhard", 0.90f }, { "level", -6.0f } }),
            preset ("Rhythm: Thrash Double", { { "mode", 2 }, { "strum", 4.0f }, { "double", 0.82f },
                { "humanize", 0.16f }, { "pickup", 0.06f }, { "brightness", 0.80f },
                { "decay", 0.24f }, { "body", 0.05f }, { "palmtight", 0.92f },
                { "palmpos", 0.038f }, { "pickhard", 0.95f }, { "width", 1.0f }, { "level", -8.0f } }),
            preset ("Drop D: Modern Tight", { { "mode", 2 }, { "tuning", 1 }, { "strum", 5.0f },
                { "double", 0.58f }, { "pickup", 0.055f }, { "brightness", 0.78f },
                { "decay", 0.25f }, { "body", 0.05f }, { "palmtight", 0.90f },
                { "palmpos", 0.041f }, { "pickhard", 0.93f }, { "level", -7.0f } }),
            preset ("Texture: Natural Harmonics", { { "articulation", 3 }, { "mode", 1 },
                { "strum", 68 }, { "brightness", 0.88f }, { "decay", 5.5f },
                { "body", 0.52f }, { "width", 0.85f } }),
            preset ("Texture: Dead Percussion", { { "articulation", 2 }, { "mode", 1 },
                { "strum", 24 }, { "decay", 0.08f }, { "release", 0.035f },
                { "body", 0.24f }, { "brightness", 0.64f } }),

            // Familiar, plainly named starting points follow the original bank so existing
            // program indices remain stable for sessions that already reference them.
            preset ("Picked: Soft Pick", { { "mode", 0 }, { "pickpos", 0.34f },
                { "pickup", 0.22f }, { "pickupamt", 0.54f }, { "brightness", 0.54f },
                { "body", 0.54f }, { "decay", 4.6f }, { "release", 0.34f } }),
            preset ("Picked: Hard Pick", { { "mode", 0 }, { "pickpos", 0.12f },
                { "pickup", 0.075f }, { "pickupamt", 0.84f }, { "brightness", 0.90f },
                { "body", 0.22f }, { "decay", 3.2f }, { "release", 0.16f },
                { "level", -5.0f } }),
            preset ("Strum: Gentle Downstrokes", { { "mode", 1 }, { "direction", 1 },
                { "strum", 76 }, { "humanize", 0.20f }, { "pickpos", 0.31f },
                { "brightness", 0.58f }, { "body", 0.68f }, { "decay", 5.6f },
                { "width", 0.74f } }),
            preset ("Strum: Driving Up-Down", { { "mode", 1 }, { "direction", 0 },
                { "strum", 34 }, { "humanize", 0.10f }, { "pickpos", 0.18f },
                { "brightness", 0.76f }, { "body", 0.46f }, { "decay", 4.1f },
                { "width", 0.70f }, { "level", -4.5f } }),
            preset ("Palm Mute: Single Notes", { { "mode", 0 }, { "articulation", 1 },
                { "pickup", 0.085f }, { "brightness", 0.72f }, { "decay", 0.34f },
                { "release", 0.055f }, { "body", 0.15f }, { "coupling", 0.10f },
                { "palmtight", 0.78f }, { "palmpos", 0.060f }, { "pickhard", 0.78f } }),
            preset ("Palm Mute: Tight Strum", { { "mode", 1 }, { "articulation", 1 },
                { "direction", 1 }, { "strum", 20 }, { "humanize", 0.06f },
                { "pickup", 0.07f }, { "brightness", 0.75f }, { "decay", 0.31f },
                { "release", 0.05f }, { "body", 0.09f }, { "palmtight", 0.86f },
                { "palmpos", 0.047f }, { "pickhard", 0.86f }, { "level", -6.0f } }),
            preset ("Chug: Power Chords", { { "mode", 2 }, { "direction", 1 },
                { "strum", 7 }, { "humanize", 0.055f }, { "pickup", 0.06f },
                { "pickupamt", 0.92f }, { "brightness", 0.86f }, { "decay", 0.26f },
                { "body", 0.06f }, { "coupling", 0.03f }, { "palmtight", 0.88f },
                { "palmpos", 0.043f }, { "pickhard", 0.92f },
                { "double", 0.22f }, { "level", -7.0f } }),
            preset ("Chug: Metal Gallop", { { "mode", 2 }, { "direction", 1 },
                { "tuning", 1 }, { "strum", 3.5f }, { "humanize", 0.035f },
                { "pickpos", 0.10f }, { "pickup", 0.05f }, { "pickupamt", 0.92f },
                { "brightness", 0.90f }, { "decay", 0.20f }, { "release", 0.040f },
                { "body", 0.03f }, { "coupling", 0.025f }, { "palmtight", 0.96f },
                { "palmpos", 0.034f }, { "pickhard", 0.98f }, { "double", 0.54f },
                { "width", 0.94f }, { "level", -8.0f } }),

            // New colours/performance profiles are opt-in and appended after the original 20.
            preset ("Drop C: Precision Chugs", { { "lowtuning", 1 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 3 }, { "humanize", 0.04f },
                { "pickpos", 0.12f }, { "pickhard", 0.94f }, { "pickup", 0.06f },
                { "pickupamt", 0.88f }, { "palmtight", 0.92f }, { "palmpos", 0.038f },
                { "brightness", 0.86f }, { "decay", 0.24f }, { "release", 0.04f },
                { "body", 0.04f }, { "coupling", 0.03f }, { "level", -7.0f } }),
            preset ("Drop C: Twin Gallops", { { "lowtuning", 1 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 3 }, { "humanize", 0.05f },
                { "pickpos", 0.11f }, { "pickhard", 0.98f }, { "pickup", 0.05f },
                { "palmtight", 0.96f }, { "palmpos", 0.035f }, { "brightness", 0.92f },
                { "decay", 0.20f }, { "release", 0.035f }, { "body", 0.03f },
                { "coupling", 0.02f }, { "double", 0.8f }, { "doublefeel", 0.32f },
                { "width", 1 }, { "level", -9.0f } }),
            preset ("Drop C: Loose Groove", { { "lowtuning", 1 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 9 }, { "humanize", 0.23f },
                { "pickhard", 0.76f }, { "pickup", 0.10f }, { "palmtight", 0.62f },
                { "palmpos", 0.095f }, { "brightness", 0.78f }, { "decay", 0.42f },
                { "release", 0.085f }, { "body", 0.14f }, { "coupling", 0.08f },
                { "double", 0.35f }, { "doublefeel", 0.65f }, { "level", -8.0f } }),
            preset ("Drop B: Machine Rhythm", { { "lowtuning", 2 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 2 }, { "humanize", 0.025f },
                { "pickpos", 0.09f }, { "pickhard", 0.96f }, { "pickup", 0.055f },
                { "palmtight", 0.94f }, { "palmpos", 0.032f }, { "brightness", 0.90f },
                { "decay", 0.22f }, { "release", 0.03f }, { "body", 0.03f },
                { "coupling", 0.02f }, { "double", 0.65f }, { "doublefeel", 0.18f },
                { "width", 0.95f }, { "level", -9.0f } }),
            preset ("Drop B: Open Wall", { { "lowtuning", 2 }, { "pickupvoice", 1 },
                { "mode", 1 }, { "legato", 0 }, { "strum", 14 }, { "humanize", 0.14f },
                { "pickhard", 0.90f }, { "pickup", 0.07f }, { "brightness", 0.83f },
                { "decay", 3.4f }, { "release", 0.14f }, { "body", 0.10f },
                { "coupling", 0.06f }, { "double", 0.85f }, { "doublefeel", 0.5f },
                { "width", 1 }, { "level", -10.0f } }),
            preset ("Baritone B: Heavy Hands", { { "lowtuning", 3 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 6 }, { "humanize", 0.10f },
                { "pickhard", 0.88f }, { "pickup", 0.09f }, { "palmtight", 0.78f },
                { "palmpos", 0.065f }, { "brightness", 0.81f }, { "decay", 0.32f },
                { "release", 0.06f }, { "body", 0.10f }, { "coupling", 0.06f },
                { "double", 0.45f }, { "doublefeel", 0.50f }, { "level", -8.0f } }),
            preset ("Drop A: Modern Pulse", { { "lowtuning", 4 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 3.5f }, { "humanize", 0.05f },
                { "pickpos", 0.10f }, { "pickhard", 0.98f }, { "pickup", 0.05f },
                { "pickupamt", 0.94f }, { "palmtight", 0.93f }, { "palmpos", 0.03f },
                { "brightness", 0.94f }, { "decay", 0.23f }, { "release", 0.04f },
                { "body", 0.025f }, { "coupling", 0.02f }, { "double", 0.75f },
                { "doublefeel", 0.28f }, { "width", 1 }, { "level", -9.0f } }),
            preset ("Drop A: Slow Crusher", { { "lowtuning", 4 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 12 }, { "humanize", 0.19f },
                { "pickhard", 0.81f }, { "pickup", 0.12f }, { "palmtight", 0.57f },
                { "palmpos", 0.11f }, { "brightness", 0.75f }, { "decay", 0.48f },
                { "release", 0.12f }, { "body", 0.16f }, { "coupling", 0.08f },
                { "double", 0.6f }, { "doublefeel", 0.75f }, { "level", -9.0f } }),
            preset ("Humbucker: Singing Lead", { { "pickupvoice", 1 }, { "legato", 1 },
                { "pickup", 0.23f }, { "pickupamt", 0.75f }, { "pickpos", 0.25f },
                { "pickhard", 0.72f }, { "brightness", 0.82f }, { "decay", 5.2f },
                { "release", 0.28f }, { "body", 0.16f }, { "coupling", 0.08f },
                { "width", 0 }, { "bendrange", 2 }, { "level", -6.0f } }),
            preset ("Humbucker: Neck Velvet", { { "pickupvoice", 1 }, { "pickup", 0.34f },
                { "pickpos", 0.35f }, { "pickhard", 0.40f }, { "brightness", 0.59f },
                { "body", 0.32f }, { "material", 0.30f }, { "decay", 4.6f },
                { "release", 0.35f }, { "width", 0.20f }, { "level", -5.0f } }),
            preset ("Single Coil: Glass Arpeggio", { { "pickupvoice", 2 }, { "mode", 0 },
                { "pickup", 0.18f }, { "pickupamt", 0.78f }, { "pickpos", 0.27f },
                { "pickhard", 0.58f }, { "brightness", 0.85f }, { "decay", 5.8f },
                { "release", 0.45f }, { "body", 0.26f }, { "coupling", 0.20f },
                { "width", 0.35f }, { "level", -6.0f } }),
            preset ("Single Coil: Dry Funk", { { "pickupvoice", 2 }, { "articulation", 1 },
                { "legato", 0 }, { "pickup", 0.08f }, { "pickpos", 0.15f },
                { "pickhard", 0.72f }, { "palmtight", 0.45f }, { "palmpos", 0.17f },
                { "brightness", 0.84f }, { "decay", 0.32f }, { "release", 0.035f },
                { "body", 0.06f }, { "coupling", 0.025f }, { "width", 0 }, { "level", -6.0f } }),
            preset ("Single Coil: Airy Strum", { { "pickupvoice", 2 }, { "mode", 1 },
                { "strum", 62 }, { "humanize", 0.24f }, { "pickup", 0.21f },
                { "pickpos", 0.32f }, { "pickhard", 0.52f }, { "brightness", 0.76f },
                { "body", 0.38f }, { "decay", 5.4f }, { "release", 0.38f },
                { "double", 0.55f }, { "doublefeel", 0.8f }, { "width", 0.9f }, { "level", -9.0f } }),
            preset ("Double: Human Rhythm", { { "pickupvoice", 1 }, { "mode", 1 },
                { "legato", 0 }, { "strum", 22 }, { "humanize", 0.18f }, { "pickup", 0.10f },
                { "pickhard", 0.82f }, { "brightness", 0.81f }, { "body", 0.16f },
                { "coupling", 0.12f }, { "decay", 3.6f }, { "release", 0.17f },
                { "double", 0.90f }, { "doublefeel", 0.85f }, { "width", 1 }, { "level", -10.0f } }),
            preset ("Baritone B: Midnight Clean", { { "lowtuning", 3 }, { "pickupvoice", 2 },
                { "pickup", 0.28f }, { "pickpos", 0.34f }, { "pickhard", 0.48f },
                { "brightness", 0.68f }, { "body", 0.36f }, { "material", 0.38f },
                { "decay", 6.0f }, { "release", 0.52f }, { "width", 0.25f }, { "level", -6.0f } }),
            preset ("Texture: Twin Harmonics", { { "pickupvoice", 2 }, { "articulation", 3 },
                { "mode", 1 }, { "strum", 85 }, { "humanize", 0.28f }, { "pickup", 0.17f },
                { "brightness", 0.91f }, { "body", 0.35f }, { "coupling", 0.18f },
                { "decay", 6.5f }, { "release", 0.65f }, { "double", 0.7f },
                { "doublefeel", 0.7f }, { "width", 1 }, { "level", -9.0f } }),
            // APPENDED, like the parameters above. PluginBase restores a saved
            // project's factory program by INDEX, so inserting these anywhere
            // earlier would silently load a different preset in existing work.
            // They exist because "Chug: Power Chords" is only a tone - it still
            // needs you to play both notes - which is the confusion the chord
            // parameter clears up.
            preset ("Chord: One-Finger Power", { { "mode", 2 }, { "chord", 1 },
                { "direction", 1 }, { "strum", 6 }, { "humanize", 0.05f },
                { "pickup", 0.06f }, { "pickupamt", 0.92f }, { "brightness", 0.84f },
                { "decay", 0.28f }, { "body", 0.06f }, { "coupling", 0.03f },
                { "palmtight", 0.88f }, { "palmpos", 0.043f }, { "pickhard", 0.9f },
                { "double", 0.24f }, { "level", -7.0f } }),
            preset ("Chord: Clean Open Major", { { "mode", 1 }, { "chord", 3 },
                { "direction", 0 }, { "strum", 62 }, { "humanize", 0.2f },
                { "pickpos", 0.3f }, { "brightness", 0.66f }, { "body", 0.58f },
                { "decay", 4.6f }, { "release", 0.34f }, { "width", 0.78f },
                { "level", -6.0f } }),
            // Studio / Metal / Acoustic presets showcasing RLC pickups, pluck bloom,
            // fret & slide noise, two-plane shimmer and finger vibrato.
            preset ("Studio: Strat Glass", { { "pickupvoice", 2 }, { "pickup", 0.19f },
                { "pickupamt", 0.80f }, { "pickpos", 0.26f }, { "pickhard", 0.58f },
                { "brightness", 0.86f }, { "decay", 5.4f }, { "release", 0.40f },
                { "body", 0.28f }, { "coupling", 0.24f }, { "bloom", 0.35f },
                { "fretnoise", 0.25f }, { "shimmer", 0.55f }, { "vibrato", 0.10f },
                { "width", 0.42f }, { "level", -6.0f } }),
            preset ("Studio: Tele Twang", { { "pickupvoice", 2 }, { "pickup", 0.085f },
                { "pickupamt", 0.88f }, { "pickpos", 0.14f }, { "pickhard", 0.84f },
                { "brightness", 0.90f }, { "decay", 4.2f }, { "release", 0.22f },
                { "body", 0.22f }, { "coupling", 0.16f }, { "bloom", 0.48f },
                { "fretnoise", 0.32f }, { "shimmer", 0.30f },
                { "width", 0.28f }, { "level", -6.0f } }),
            preset ("Studio: LP Vintage Rock", { { "pickupvoice", 1 }, { "pickup", 0.12f },
                { "pickupamt", 0.78f }, { "pickpos", 0.19f }, { "pickhard", 0.78f },
                { "brightness", 0.80f }, { "decay", 4.6f }, { "release", 0.24f },
                { "body", 0.20f }, { "coupling", 0.14f }, { "double", 0.30f },
                { "doublefeel", 0.40f }, { "bloom", 0.45f }, { "fretnoise", 0.30f },
                { "shimmer", 0.38f }, { "width", 0.72f }, { "level", -7.0f } }),
            preset ("Studio: Expressive Lead", { { "pickupvoice", 1 }, { "legato", 1 },
                { "slidetime", 65.0f }, { "pickup", 0.24f }, { "pickupamt", 0.76f },
                { "pickpos", 0.24f }, { "pickhard", 0.72f }, { "brightness", 0.84f },
                { "decay", 5.6f }, { "release", 0.30f }, { "body", 0.18f },
                { "coupling", 0.10f }, { "bloom", 0.38f }, { "fretnoise", 0.35f },
                { "shimmer", 0.42f }, { "vibrato", 0.24f },
                { "width", 0.15f }, { "level", -6.0f } }),
            preset ("Metal: Modern Djent DI", { { "lowtuning", 1 }, { "pickupvoice", 1 },
                { "mode", 2 }, { "articulation", 1 }, { "legato", 0 }, { "strum", 3.0f },
                { "humanize", 0.04f }, { "pickpos", 0.11f }, { "pickhard", 0.96f },
                { "pickup", 0.055f }, { "pickupamt", 0.90f }, { "palmtight", 0.93f },
                { "palmpos", 0.036f }, { "brightness", 0.88f }, { "decay", 0.24f },
                { "release", 0.038f }, { "body", 0.04f }, { "coupling", 0.025f },
                { "double", 0.72f }, { "doublefeel", 0.35f }, { "bloom", 0.68f },
                { "fretnoise", 0.42f }, { "width", 0.95f }, { "level", -9.0f } }),
            preset ("Acoustic: Shimmer Strum", { { "pickupvoice", 0 }, { "mode", 1 },
                { "strum", 56.0f }, { "humanize", 0.22f }, { "pickpos", 0.31f },
                { "pickhard", 0.52f }, { "pickup", 0.26f }, { "pickupamt", 0.42f },
                { "brightness", 0.74f }, { "decay", 5.8f }, { "release", 0.42f },
                { "body", 0.74f }, { "bodysize", 0.68f }, { "material", 0.56f },
                { "coupling", 0.48f }, { "double", 0.35f }, { "doublefeel", 0.65f },
                { "bloom", 0.28f }, { "fretnoise", 0.38f }, { "shimmer", 0.68f },
                { "width", 0.84f }, { "level", -7.0f } })
        };
        jassert (factoryPresets.size() == 44);
        jassert (validateFactoryPrograms().wasOk());
    }

    juce::AudioProcessorEditor* GuitarProcessor::createEditor()
    {
        return new GuitarEditor (*this);
    }

    void GuitarProcessor::prepareToPlay (double sampleRate, int)
    {
        hostRate = std::max (8000.0, sampleRate);
        scheduledCount = 0;
        seedCounter = 0x47554954u;
        sustainPedal = false;
        nextAutoDown = true;
        midiLegatoEnabled = midiForceSlide = false;
        midiSlideMilliseconds = -1.0f;
        heldMidiNotes.fill (false);
        pedalMidiNotes.fill (false);
        heldKeyCounts.fill (0);
        heldNoteOrder.fill (0);
        heldOrderCounter = 0;
        keyswitchArticulation = -1;
        lastParameterArticulation = -1;
        uiLegatoGesture.store (-1, std::memory_order_relaxed);
        uiInputNoteCount.store (0, std::memory_order_relaxed);
        uiVoicedNoteCount.store (0, std::memory_order_relaxed);
        for (auto& energy : uiStringEnergy)
            energy.store (0.0f, std::memory_order_relaxed);
        for (auto& energy : uiOutputEnergy)
            energy.store (0.0f, std::memory_order_relaxed);
        for (auto& fret : uiFret)
            fret.store (-1, std::memory_order_relaxed);
        currentPitchWheel = modWheel = channelPressure = 0.0f;
        vibratoPhase = 0.0f;
        for (auto& bank : banks)
            bank.prepare (hostRate);
        for (auto& body : bodies)
            body.prepare (hostRate);
        for (auto& bank : pickupColours)
            for (auto& channel : bank)
                channel.prepare (hostRate, (int) apvts.getRawParameterValue ("pickupvoice")->load());
        for (auto& bank : activeNotes)
            for (auto& note : bank)
                note = {};
        tuningIndex = -1;
        previousMixWidth = previousMixDouble = -1.0f;
        updateModelParameters();
        auto prime = [this] (GainRamp& gain)
        {
            const float target = gain.getTargetValue();
            gain.reset (hostRate, 0.01);
            gain.setCurrentAndTargetValue (target);
        };
        prime (levelGain); prime (doubleGain); prime (vibratoDepthRamp);
        for (auto& bank : panGains)
            for (auto& string : bank)
                for (auto& gain : string) prime (gain);
    }

    void GuitarProcessor::applyTuning (int index) noexcept
    {
        index = juce::jlimit (0, (int) dsp::guitarTunings.size() - 1, index);
        if (index == tuningIndex)
            return;
        tuningIndex = index;
        // Finish already sounding MIDI pitches unchanged; waiting strums were voiced against
        // the old fretboard and must not appear later on incompatible strings.
        scheduledCount = 0;
        fretboard.setTuning (dsp::guitarTunings[(size_t) index]);
        previousFrets.fill (-1);
        for (auto& bank : banks)
            bank.setOpenTuning (dsp::guitarTunings[(size_t) index]);
        for (int string = 0; string < 6; ++string)
        {
            const int note = activeNotes[0][(size_t) string].midiNote;
            const int fret = note - dsp::guitarTunings[(size_t) index][(size_t) string];
            uiFret[(size_t) string].store (note >= 0 && fret >= 0 && fret <= 24 ? fret : -1,
                                           std::memory_order_relaxed);
        }
    }

    void GuitarProcessor::updateModelParameters()
    {
        auto get = [&] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
        performanceMode = (int) get ("mode");
        chordShape = (int) get ("chord");
        directionMode = (int) get ("direction");
        const int parameterArticulation = (int) get ("articulation");
        if (lastParameterArticulation >= 0 && parameterArticulation != lastParameterArticulation)
            keyswitchArticulation = -1;
        articulationMode = lastParameterArticulation = parameterArticulation;
        legatoMode = (int) get ("legato");
        strumMilliseconds = get ("strum");
        humanize = get ("humanize");
        slideMilliseconds = get ("slidetime");
        brightness = get ("brightness");
        releaseSeconds = get ("release");
        stereoWidth = get ("width");
        doubleAmount = get ("double");
        doubleVariation = get ("doublefeel");
        bendRange = (int) get ("bendrange");
        outputGain = juce::Decibels::decibelsToGain (get ("level"));
        bodyAmount = get ("body");
        bodySize = get ("bodysize");
        bodyMaterial = get ("material");

        baseExcitation.articulation = (dsp::GuitarArticulation) juce::jlimit (0, 3, articulationMode);
        baseExcitation.pickPosition = get ("pickpos");
        baseExcitation.pickHardness = get ("pickhard");
        baseExcitation.palmPressure = get ("palmtight");
        baseExcitation.palmPosition = get ("palmpos");
        baseExcitation.pickupPosition = get ("pickup");
        baseExcitation.pickupAmount = get ("pickupamt");
        baseExcitation.brightness = brightness;
        baseExcitation.decaySeconds = get ("decay");
        baseExcitation.stiffness = get ("stiffness");
        baseExcitation.pluckBloom = get ("bloom");
        baseExcitation.fretNoise = get ("fretnoise");
        baseExcitation.shimmer = get ("shimmer");
        vibratoAmount = get ("vibrato");
        vibratoDepthRamp.setTargetValue (
            juce::jlimit (0.0f, 1.0f, vibratoAmount + modWheel * 0.65f) * 0.35f);
        uiEffectiveArticulation.store ((int) effectiveArticulation(), std::memory_order_relaxed);

        updateActiveBrightness();
        for (auto& bank : banks)
            for (int string = 0; string < 6; ++string)
                bank.string (string).setPickup (baseExcitation.pickupPosition, baseExcitation.pickupAmount);
        for (auto& bank : pickupColours)
            for (auto& channel : bank)
                channel.setProfile ((int) get ("pickupvoice"));

        applyTuning (dsp::guitarTuningIndex ((int) get ("tuning"), (int) get ("lowtuning")));
        const float coupling = get ("coupling");
        for (auto& bank : banks)
            bank.setCoupling (coupling);
        for (auto& body : bodies)
            body.setCharacter (bodySize, bodyMaterial, bodyAmount);
        updateMixTargets();
    }

    void GuitarProcessor::updateMixTargets() noexcept
    {
        levelGain.setTargetValue (outputGain);
        doubleGain.setTargetValue (doubleAmount);
        if (std::abs (previousMixWidth - stereoWidth) <= 0.0f
            && std::abs (previousMixDouble - doubleAmount) <= 0.0f) return;
        previousMixWidth = stereoWidth;
        previousMixDouble = doubleAmount;
        for (int bank = 0; bank < 2; ++bank)
            for (int string = 0; string < 6; ++string)
            {
                // Keep the six-string spread, but only offset the main take when a double is
                // being mixed in. Compute trigonometry at control changes, not for every sample.
                const float bankPan = (bank == 0 ? -0.24f * doubleAmount : 0.24f) * stereoWidth;
                const float stringPan = ((float) string - 2.5f) * 0.045f * stereoWidth;
                const float pan = juce::jlimit (-0.9f, 0.9f, bankPan + stringPan);
                const float angle = (pan + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
                panGains[(size_t) bank][(size_t) string][0].setTargetValue (std::cos (angle));
                panGains[(size_t) bank][(size_t) string][1].setTargetValue (std::sin (angle));
            }
    }

    void GuitarProcessor::addEvent (ScheduledEvent event) noexcept
    {
        // Only delayed string triggers use this queue. Reclaim cancelled/superseded notes
        // before admitting new work; key releases and panic never compete for its capacity.
        int retained = 0;
        for (int i = 0; i < scheduledCount; ++i)
            if (isPendingNoteLive (scheduled[(size_t) i]))
                scheduled[(size_t) retained++] = scheduled[(size_t) i];
        scheduledCount = retained;
        if (scheduledCount >= maxScheduledEvents)
            return;
        event.samplesRemaining = std::max (0, event.samplesRemaining);
        int position = scheduledCount++;
        while (position > 0
               && scheduled[(size_t) (position - 1)].samplesRemaining > event.samplesRemaining)
        {
            scheduled[(size_t) position] = scheduled[(size_t) (position - 1)];
            --position;
        }
        scheduled[(size_t) position] = event;
    }

    bool GuitarProcessor::isPendingNoteLive (const ScheduledEvent& event) const noexcept
    {
        const auto note = (size_t) event.note;
        return event.noteGeneration == heldNoteOrder[note]
            && (heldMidiNotes[note] || pedalMidiNotes[note]);
    }

    int GuitarProcessor::effectiveLegatoMode() const noexcept
    {
        if (midiForceSlide)
            return 3;
        if (midiLegatoEnabled && legatoMode == 0)
            return 1;
        return legatoMode;
    }

    dsp::GuitarArticulation GuitarProcessor::effectiveArticulation() const noexcept
    {
        if (performanceMode == 2)
            return dsp::GuitarArticulation::palmMute;
        const int value = keyswitchArticulation >= 0 ? keyswitchArticulation : articulationMode;
        return (dsp::GuitarArticulation) juce::jlimit (0, 3, value);
    }

    int GuitarProcessor::findLegatoString (int bank, int midiNote,
                                            dsp::GuitarArticulation articulation) const noexcept
    {
        int candidate = -1;
        int activeHeldCount = 0;
        const auto& tuning = fretboard.getTuning();
        for (int string = 0; string < 6; ++string)
        {
            const auto& active = activeNotes[(size_t) bank][(size_t) string];
            if (active.midiNote < 0 || active.heldByPedal
                || ! heldMidiNotes[(size_t) active.midiNote])
                continue;
            ++activeHeldCount;
            const int fret = midiNote - tuning[(size_t) string];
            if (fret >= 0 && fret <= 24
                && midiNote != active.midiNote
                && std::abs (midiNote - active.midiNote) <= 12
                && active.articulation == articulation)
                candidate = string;
        }
        return activeHeldCount == 1 ? candidate : -1;
    }

    int GuitarProcessor::findHeldFallback (int string, int exceptNote) const noexcept
    {
        const int openNote = fretboard.getTuning()[(size_t) string];
        int candidate = -1;
        std::uint64_t newest = 0;
        for (int note = openNote; note <= openNote + 24; ++note)
            if (note != exceptNote && heldMidiNotes[(size_t) note]
                && heldNoteOrder[(size_t) note] >= newest)
            {
                newest = heldNoteOrder[(size_t) note];
                candidate = note;
            }
        return candidate;
    }

    void GuitarProcessor::performLegato (int bank, int string, int midiNote, float velocity,
                                          dsp::GuitarArticulation articulation) noexcept
    {
        auto& active = activeNotes[(size_t) bank][(size_t) string];
        const int previousNote = active.midiNote;
        const int mode = effectiveLegatoMode();
        auto gesture = dsp::GuitarLegatoGesture::slide;
        if (mode == 2 || (mode == 1 && std::abs (midiNote - previousNote) <= 2))
            gesture = midiNote >= previousNote ? dsp::GuitarLegatoGesture::hammerOn
                                               : dsp::GuitarLegatoGesture::pullOff;

        float frequency = dsp::guitarMidiFrequency (midiNote);
        if (articulation == dsp::GuitarArticulation::harmonic)
            frequency *= 2.0f;
        frequency *= std::pow (2.0f, currentPitchWheel * (float) bendRange / 12.0f);
        const float glide = midiSlideMilliseconds >= 0.0f
            ? midiSlideMilliseconds : slideMilliseconds;
        banks[(size_t) bank].string (string).articulateLegato (
            frequency, gesture, velocity, glide);
        // A delayed double may execute after key-up while sustain is holding its note.
        active = { midiNote, string, ! heldMidiNotes[(size_t) midiNote], articulation };
        uiFret[(size_t) string].store (
            midiNote - fretboard.getTuning()[(size_t) string], std::memory_order_relaxed);
        uiLegatoGesture.store ((int) gesture, std::memory_order_relaxed);
    }

    void GuitarProcessor::scheduleGroup (const NoteGroup& group)
    {
        std::array<int, 128> notes {};
        int noteCount = 0;
        for (int note = 0; note < (int) group.velocities.size(); ++note)
            if (group.velocities[(size_t) note] > 0.0f)
                notes[(size_t) noteCount++] = note;

        // Chord mode turns ONE held root into a chord. It deliberately does
        // nothing when the incoming group is already a chord: if the part plays
        // three notes, those three notes are what was meant, and expanding them
        // would rewrite existing MIDI. Everything downstream is unchanged - the
        // fretboard voicer still places the tones on real strings for the
        // current tuning, and the strum scheduler still spreads them.
        std::array<float, 128> velocities = group.velocities;
        if (chordShape != dsp::guitarChordOff && noteCount == 1)
        {
            const int root = notes[0];
            std::array<int, dsp::maxGuitarChordTones> tones {};
            const int toneCount = dsp::expandGuitarChord (
                root, chordShape, tones.data(), (int) tones.size());
            if (toneCount > 1)
            {
                const float rootVelocity = velocities[(size_t) root];
                noteCount = 0;
                for (int i = 0; i < toneCount; ++i)
                {
                    notes[(size_t) noteCount++] = tones[(size_t) i];
                    // Generated tones inherit the root's velocity; scheduleGuitarStrum
                    // still applies its own per-string velocity scaling on top.
                    velocities[(size_t) tones[(size_t) i]] =
                        std::max (velocities[(size_t) tones[(size_t) i]], rootVelocity);
                }
                chordShapeForRoot[(size_t) root] = (std::uint8_t) chordShape;
            }
        }

        const auto voicing = fretboard.voicePlayableChord (
            notes.data(), noteCount, previousFrets);
        uiInputNoteCount.store (noteCount, std::memory_order_relaxed);
        uiVoicedNoteCount.store (voicing.valid ? voicing.count : 0, std::memory_order_relaxed);
        if (! voicing.valid)
            return;

        for (int i = 0; i < voicing.count; ++i)
        {
            previousFrets[(size_t) voicing.notes[(size_t) i].stringIndex]
                = voicing.notes[(size_t) i].fret;
            const auto note = (size_t) voicing.notes[(size_t) i].midiNote;
            heldKeyCounts[note] = (std::uint16_t) std::min (65535, (int) heldKeyCounts[note] + 1);
            heldMidiNotes[note] = true;
            pedalMidiNotes[note] = false;
            heldNoteOrder[note] = ++heldOrderCounter;
        }

        dsp::StrumDirection direction = dsp::StrumDirection::down;
        if (directionMode == 2 || (directionMode == 0 && ! nextAutoDown))
            direction = dsp::StrumDirection::up;
        if (directionMode == 0)
            nextAutoDown = ! nextAutoDown;

        const int spread = performanceMode == 0 ? 0
            : (int) std::lround (strumMilliseconds * 0.001 * hostRate);
        const auto triggers = dsp::scheduleGuitarStrum (
            voicing, spread, direction, humanize, ++seedCounter);
        // For the fretboard picture only: the stroke that was just scheduled.
        if (triggers.count > 0)
        {
            const auto& first = triggers.triggers[0];
            const auto& last = triggers.triggers[(size_t) (triggers.count - 1)];
            uiStrokeDown.store (direction == dsp::StrumDirection::down ? 1 : 0, std::memory_order_relaxed);
            uiStrokeStrings.store (triggers.count, std::memory_order_relaxed);
            uiStrokeFirstString.store (first.note.stringIndex, std::memory_order_relaxed);
            uiStrokeLastString.store (last.note.stringIndex, std::memory_order_relaxed);
            uiStrokeMilliseconds.store ((float) ((double) (last.sampleOffset - first.sampleOffset)
                                                 * 1000.0 / hostRate), std::memory_order_relaxed);
            uiStrokeCount.fetch_add (1, std::memory_order_relaxed);
        }
        for (int i = 0; i < triggers.count; ++i)
        {
            const auto& trigger = triggers.triggers[(size_t) i];
            const float velocity = velocities[(size_t) trigger.note.midiNote];

            auto excitation = baseExcitation;
            excitation.articulation = effectiveArticulation();
            excitation.velocity = juce::jlimit (0.01f, 1.0f, velocity * trigger.velocityScale);
            excitation.brightness = juce::jlimit (0.0f, 1.0f,
                brightness + modWheel * 0.18f + channelPressure * 0.12f);
            excitation.stiffness = juce::jlimit (0.0f, 1.0f,
                baseExcitation.stiffness + (float) (5 - trigger.note.stringIndex) * 0.012f);
            excitation.stringGauge = 1.0f - (float) trigger.note.stringIndex / 5.0f;
            excitation.pickDirection = direction == dsp::StrumDirection::down ? 1.0f : -1.0f;
            if (excitation.articulation == dsp::GuitarArticulation::palmMute)
                excitation.palmPressure = juce::jlimit (
                    0.0f, 1.0f, excitation.palmPressure + channelPressure * 0.22f);
            excitation.seed = ++seedCounter;
            addEvent ({ group.sampleOffset + trigger.sampleOffset, EventType::trigger,
                        0, trigger.note.stringIndex, trigger.note.midiNote, 0, excitation,
                        noteCount == 1, heldNoteOrder[(size_t) trigger.note.midiNote] });

            if (doubleAmount > 0.001f)
            {
                const auto variation = dsp::guitarDoubleVariation (excitation.seed, doubleVariation);
                excitation.velocity *= 0.94f + variation.velocity;
                excitation.pickPosition = juce::jlimit (0.05f, 0.95f,
                    excitation.pickPosition + 0.018f + humanize * 0.02f + variation.pickPosition);
                excitation.pickHardness = juce::jlimit (0.0f, 1.0f,
                    excitation.pickHardness + variation.hardness);
                excitation.seed = ++seedCounter;
                const int doubleDelay = (int) std::lround (
                    hostRate * 0.001 * (7.0 + humanize * 15.0 + variation.milliseconds));
                addEvent ({ group.sampleOffset + trigger.sampleOffset + doubleDelay,
                            EventType::trigger, 1, trigger.note.stringIndex,
                            trigger.note.midiNote, 0, excitation, noteCount == 1,
                            heldNoteOrder[(size_t) trigger.note.midiNote] });
            }
        }
    }

    void GuitarProcessor::releaseChordOrNote (int midiNote) noexcept
    {
        if (midiNote < 0 || midiNote > 127)
            return;

        // Release with the shape the root was TRIGGERED with, not the shape the
        // parameter happens to hold now. Changing Chord while a note is down
        // would otherwise strand its tones with nothing left to release them.
        const int shape = (int) chordShapeForRoot[(std::size_t) midiNote];
        chordShapeForRoot[(std::size_t) midiNote] = 0;

        if (shape == dsp::guitarChordOff)
        {
            releaseMidiNote (midiNote);
            return;
        }

        std::array<int, dsp::maxGuitarChordTones> tones {};
        const int toneCount = dsp::expandGuitarChord (
            midiNote, shape, tones.data(), (int) tones.size());
        for (int i = 0; i < toneCount; ++i)
            releaseMidiNote (tones[(std::size_t) i]);
    }

    void GuitarProcessor::releaseMidiNote (int midiNote) noexcept
    {
        const auto note = (size_t) midiNote;
        if (heldKeyCounts[note] > 0)
            --heldKeyCounts[note];
        if (heldKeyCounts[note] > 0)
            return; // The newest same-pitch pick still belongs to a held key press.
        pedalMidiNotes[note] = sustainPedal && (heldMidiNotes[note] || pedalMidiNotes[note]);
        heldMidiNotes[note] = false;
        for (int bank = 0; bank < 2; ++bank)
            for (int string = 0; string < 6; ++string)
            {
                auto& active = activeNotes[(size_t) bank][(size_t) string];
                if (active.midiNote != midiNote)
                    continue;
                if (sustainPedal)
                    active.heldByPedal = true;
                else
                {
                    const int fallback = effectiveLegatoMode() > 0
                        ? findHeldFallback (string, midiNote) : -1;
                    if (fallback >= 0 && std::abs (fallback - midiNote) <= 12)
                        performLegato (bank, string, fallback, 0.68f, active.articulation);
                    else
                    {
                        banks[(size_t) bank].string (string).release (releaseSeconds);
                        active = {};
                    }
                }
            }
    }

    void GuitarProcessor::releasePedalNotes() noexcept
    {
        pedalMidiNotes.fill (false);
        for (int bank = 0; bank < 2; ++bank)
            for (int string = 0; string < 6; ++string)
            {
                auto& active = activeNotes[(size_t) bank][(size_t) string];
                if (! active.heldByPedal)
                    continue;
                banks[(size_t) bank].string (string).release (releaseSeconds);
                active = {};
            }
    }

    void GuitarProcessor::allNotesOff() noexcept
    {
        for (size_t note = 0; note < heldMidiNotes.size(); ++note)
            pedalMidiNotes[note] = sustainPedal && (heldMidiNotes[note] || pedalMidiNotes[note]);
        heldMidiNotes.fill (false);
        heldKeyCounts.fill (0);
        for (int bank = 0; bank < 2; ++bank)
            for (int string = 0; string < 6; ++string)
            {
                auto& active = activeNotes[(size_t) bank][(size_t) string];
                if (active.midiNote < 0)
                    continue;
                if (sustainPedal)
                    active.heldByPedal = true;
                else
                {
                    banks[(size_t) bank].string (string).release (releaseSeconds);
                    active = {};
                }
            }
    }

    void GuitarProcessor::allSoundOff() noexcept
    {
        // Hard panic silences sympathetic strings and body tails too, but retains controllers.
        scheduledCount = 0;
        heldMidiNotes.fill (false);
        pedalMidiNotes.fill (false);
        heldKeyCounts.fill (0);
        // Nothing is held after a panic, so no root owns generated tones either.
        chordShapeForRoot.fill (0);
        for (auto& bank : banks)
        {
            bank.reset();
            for (int string = 0; string < 6; ++string)
                bank.string (string).setPickup (baseExcitation.pickupPosition, baseExcitation.pickupAmount);
        }
        updateActiveBrightness();
        vibratoPhase = 0.0f;
        vibratoDepthRamp.setCurrentAndTargetValue (
            juce::jlimit (0.0f, 1.0f, vibratoAmount + modWheel * 0.65f) * 0.35f);
        for (auto& body : bodies)
            body.reset();
        for (auto& bank : pickupColours)
            for (auto& channel : bank)
                channel.reset();
        for (auto& bank : activeNotes)
            for (auto& note : bank)
                note = {};
        for (auto& fret : uiFret)
            fret.store (-1, std::memory_order_relaxed);
        for (auto& energy : uiStringEnergy)
            energy.store (0.0f, std::memory_order_relaxed);
        for (auto& energy : uiOutputEnergy)
            energy.store (0.0f, std::memory_order_relaxed);
        uiLegatoGesture.store (-1, std::memory_order_relaxed);
        uiInputNoteCount.store (0, std::memory_order_relaxed);
        uiVoicedNoteCount.store (0, std::memory_order_relaxed);
    }

    void GuitarProcessor::updateActivePitch() noexcept
    {
        for (int bank = 0; bank < 2; ++bank)
            for (int string = 0; string < 6; ++string)
            {
                const auto& active = activeNotes[(size_t) bank][(size_t) string];
                if (active.midiNote < 0)
                    continue;
                const float harmonic = active.articulation == dsp::GuitarArticulation::harmonic
                    ? 2.0f : 1.0f;
                const float frequency = dsp::guitarMidiFrequency (active.midiNote) * harmonic
                                      * std::pow (2.0f, currentPitchWheel * (float) bendRange / 12.0f);
                banks[(size_t) bank].string (string).setTargetFrequency (frequency, 7.0f);
            }
    }

    void GuitarProcessor::updateActiveBrightness() noexcept
    {
        const float value = juce::jlimit (0.0f, 1.0f,
            brightness + modWheel * 0.18f + channelPressure * 0.12f);
        for (auto& bank : banks)
            for (int string = 0; string < 6; ++string)
            {
                bank.string (string).setBrightness (value);
                bank.string (string).setPalmContact (
                    juce::jlimit (0.0f, 1.0f,
                                  baseExcitation.palmPressure + channelPressure * 0.22f),
                    baseExcitation.palmPosition);
            }
    }

    void GuitarProcessor::executeEvent (const ScheduledEvent& event) noexcept
    {
        switch (event.type)
        {
            case EventType::trigger:
            {
                if (! isPendingNoteLive (event))
                    break;
                auto excitation = event.excitation;
                excitation.articulation = effectiveArticulation();
                uiEffectiveArticulation.store ((int) excitation.articulation,
                                               std::memory_order_relaxed);
                excitation.brightness = juce::jlimit (0.0f, 1.0f,
                    brightness + modWheel * 0.18f + channelPressure * 0.12f);
                // Pickup knobs are live controls. A delayed pick must start with their current
                // values, not briefly restore its old snapshot until the next host callback.
                excitation.pickupPosition = baseExcitation.pickupPosition;
                excitation.pickupAmount = baseExcitation.pickupAmount;
                if (excitation.articulation == dsp::GuitarArticulation::palmMute)
                    excitation.palmPressure = juce::jlimit (
                        0.0f, 1.0f, baseExcitation.palmPressure + channelPressure * 0.22f);

                const int legatoString = event.allowLegato && effectiveLegatoMode() > 0
                    ? findLegatoString (event.bank, event.note, excitation.articulation) : -1;
                if (legatoString >= 0)
                {
                    performLegato (event.bank, legatoString, event.note,
                                   excitation.velocity, excitation.articulation);
                    previousFrets[(size_t) legatoString]
                        = event.note - fretboard.getTuning()[(size_t) legatoString];
                    break;
                }

                int pickedString = event.string;
                if (event.allowLegato)
                    for (int string = 0; string < 6; ++string)
                        if (activeNotes[(size_t) event.bank][(size_t) string].midiNote == event.note)
                        {
                            pickedString = string;
                            break;
                        }
                auto& active = activeNotes[(size_t) event.bank][(size_t) pickedString];
                active = { event.note, pickedString, ! heldMidiNotes[(size_t) event.note],
                           excitation.articulation };
                const float frequency = dsp::guitarMidiFrequency (event.note)
                    * std::pow (2.0f, currentPitchWheel * (float) bendRange / 12.0f);
                // trigger() applies the harmonic multiplier itself, once, after this bend.
                banks[(size_t) event.bank].string (pickedString).trigger (frequency, excitation);
                uiLegatoGesture.store (-1, std::memory_order_relaxed);
                previousFrets[(size_t) pickedString]
                    = event.note - fretboard.getTuning()[(size_t) pickedString];
                uiFret[(size_t) pickedString].store (
                    event.note - fretboard.getTuning()[(size_t) pickedString],
                    std::memory_order_relaxed);
                break;
            }
            case EventType::release: releaseChordOrNote (event.note); break;
            case EventType::pitchWheel:
            {
                currentPitchWheel = ((float) event.value - 8192.0f) / 8192.0f;
                updateActivePitch();
                break;
            }
            case EventType::controller:
                if (event.note == 1)
                {
                    modWheel = (float) event.value / 127.0f;
                    updateActiveBrightness();
                    vibratoDepthRamp.setTargetValue (
                        juce::jlimit (0.0f, 1.0f, vibratoAmount + modWheel * 0.65f) * 0.35f);
                }
                else if (event.note == 64)
                {
                    const bool wasDown = sustainPedal;
                    sustainPedal = event.value >= 64;
                    if (wasDown && ! sustainPedal)
                        releasePedalNotes();
                }
                else if (event.note == 5)
                    midiSlideMilliseconds = juce::jmap ((float) event.value / 127.0f,
                                                        8.0f, 250.0f);
                else if (event.note == 65)
                    midiForceSlide = event.value >= 64;
                else if (event.note == 68)
                    midiLegatoEnabled = event.value >= 64;
                else if (event.note == 120)
                    allSoundOff();
                else if (event.note == 123)
                    allNotesOff();
                else if (event.note == 121)
                {
                    sustainPedal = midiLegatoEnabled = midiForceSlide = false;
                    currentPitchWheel = modWheel = channelPressure = 0.0f;
                    vibratoPhase = 0.0f;
                    midiSlideMilliseconds = -1.0f;
                    releasePedalNotes();
                    updateActivePitch();
                    updateActiveBrightness();
                    vibratoDepthRamp.setTargetValue (
                        juce::jlimit (0.0f, 1.0f, vibratoAmount + modWheel * 0.65f) * 0.35f);
                }
                break;
            case EventType::pressure:
                channelPressure = (float) event.value / 127.0f;
                updateActiveBrightness();
                break;
            case EventType::keyswitch:
                keyswitchArticulation = juce::jlimit (0, 3, event.value);
                uiEffectiveArticulation.store ((int) effectiveArticulation(),
                                                std::memory_order_relaxed);
                break;
        }
    }

    void GuitarProcessor::renderSegment (juce::AudioBuffer<float>& buffer,
                                          int start, int count) noexcept
    {
        if (count <= 0)
            return;
        std::array<float, 6> stringMeters;
        for (size_t string = 0; string < stringMeters.size(); ++string)
            stringMeters[string] = uiStringEnergy[string].load (std::memory_order_relaxed);
        float meterLeft = uiOutputEnergy[0].load (std::memory_order_relaxed);
        float meterRight = uiOutputEnergy[1].load (std::memory_order_relaxed);
        for (int sample = start; sample < start + count; ++sample)
        {
            float left = 0.0f, right = 0.0f;
            const float currentDoubleGain = doubleGain.getNextValue();
            const float vibSemitones = vibratoDepthRamp.getNextValue();
            float vibRatio = 1.0f;
            if (vibSemitones > 1.0e-6f)
            {
                vibratoPhase += 6.28318530718f * 5.55f / (float) hostRate;
                if (vibratoPhase >= 6.28318530718f) vibratoPhase -= 6.28318530718f;
                const float cents = std::sin (vibratoPhase) * vibSemitones * 100.0f;
                vibRatio = 1.0f - cents * 0.00057762265f;
            }
            for (int bank = 0; bank < 2; ++bank)
            {
                const auto strings = banks[(size_t) bank].render (vibRatio);
                float bankLeft = 0.0f, bankRight = 0.0f;
                for (int string = 0; string < 6; ++string)
                {
                    bankLeft += strings[(size_t) string] * panGains[(size_t) bank][(size_t) string][0].getNextValue();
                    bankRight += strings[(size_t) string] * panGains[(size_t) bank][(size_t) string][1].getNextValue();
                    auto& meter = stringMeters[(size_t) string];
                    meter += (std::abs (strings[(size_t) string]) - meter) * 0.02f;
                }
                bankLeft = pickupColours[(size_t) bank][0].process (bankLeft);
                bankRight = pickupColours[(size_t) bank][1].process (bankRight);
                const float mid = (bankLeft + bankRight) * 0.5f;
                const float delta = bodies[(size_t) bank].process (mid) - mid;
                const float bankGain = bank == 0 ? 1.0f : currentDoubleGain;
                left += (bankLeft + delta) * bankGain;
                right += (bankRight + delta) * bankGain;
            }
            const float currentLevel = levelGain.getNextValue();
            left *= currentLevel;
            right *= currentLevel;
            meterLeft += (std::abs (left) - meterLeft) * (std::abs (left) > meterLeft ? 0.08f : 0.0015f);
            meterRight += (std::abs (right) - meterRight) * (std::abs (right) > meterRight ? 0.08f : 0.0015f);
            if (buffer.getNumChannels() == 1)
                buffer.setSample (0, sample, (left + right) * 0.70710678f);
            else
            {
                buffer.setSample (0, sample, left);
                buffer.setSample (1, sample, right);
            }
        }
        for (size_t string = 0; string < stringMeters.size(); ++string)
            uiStringEnergy[string].store (stringMeters[string], std::memory_order_relaxed);
        uiOutputEnergy[0].store (meterLeft, std::memory_order_relaxed);
        uiOutputEnergy[1].store (meterRight, std::memory_order_relaxed);
    }

    void GuitarProcessor::renderUntil (juce::AudioBuffer<float>& buffer, int& cursor,
                                       int end, bool includeEnd) noexcept
    {
        while (scheduledCount > 0
               && (scheduled[0].samplesRemaining < end
                   || (includeEnd && scheduled[0].samplesRemaining == end)))
        {
            const int due = juce::jmax (cursor, scheduled[0].samplesRemaining);
            renderSegment (buffer, cursor, due - cursor);
            cursor = due;
            const auto event = scheduled[0];
            for (int i = 1; i < scheduledCount; ++i)
                scheduled[(size_t) (i - 1)] = scheduled[(size_t) i];
            --scheduledCount;
            executeEvent (event);
        }
        renderSegment (buffer, cursor, end - cursor);
        cursor = end;
    }

    void GuitarProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                         juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        buffer.clear();
        updateModelParameters();

        int cursor = 0;
        NoteGroup group;
        auto flushGroup = [&]
        {
            if (group.count == 0)
                return;
            scheduleGroup (group);
            renderUntil (buffer, cursor, group.sampleOffset, true);
            group = {};
        };

        // Consume host MIDI at its actual sample, in wire order, instead of queueing it behind
        // delayed picks. Consecutive simultaneous note-ons still form one order-independent chord.
        // Only string triggers occupy bounded storage; releases/controllers cannot be dropped.
        for (const auto metadata : midi)
        {
            // No SysEx protocol is supported here. Reject long payloads before getMessage(),
            // which would otherwise allocate a copy on the audio thread.
            if (metadata.numBytes < 1 || metadata.numBytes > 3)
                continue;
            const auto message = metadata.getMessage();
            // Some hosts flush MIDI in an empty audio callback. Apply those messages at zero
            // without advancing the delayed-pick clock or losing note-offs/panic.
            const int offset = juce::jlimit (0, std::max (0, buffer.getNumSamples() - 1),
                                             metadata.samplePosition);
            const int note = message.isNoteOnOrOff() ? message.getNoteNumber() : -1;
            const bool keyswitch = note >= 24 && note <= 27;
            const bool musicalNoteOn = message.isNoteOn() && ! keyswitch;
            if (group.count > 0 && (offset != group.sampleOffset || ! musicalNoteOn))
                flushGroup();
            if (group.count == 0)
                renderUntil (buffer, cursor, offset, true);

            if (musicalNoteOn)
            {
                group.sampleOffset = offset;
                if (group.velocities[(size_t) note] <= 0.0f)
                    ++group.count;
                group.velocities[(size_t) note] = std::max (
                    group.velocities[(size_t) note], message.getFloatVelocity());
            }
            else if (message.isNoteOn() && keyswitch)
                executeEvent ({ offset, EventType::keyswitch, 0, 0, note, note - 24, {} });
            else if (message.isNoteOff() && ! keyswitch)
                executeEvent ({ offset, EventType::release, 0, 0, note, 0, {} });
            else if (message.isPitchWheel())
                executeEvent ({ offset, EventType::pitchWheel, 0, 0, 0,
                                message.getPitchWheelValue(), {} });
            else if (message.isController())
                executeEvent ({ offset, EventType::controller, 0, 0,
                                message.getControllerNumber(), message.getControllerValue(), {} });
            else if (message.isChannelPressure())
                executeEvent ({ offset, EventType::pressure, 0, 0, 0,
                                message.getChannelPressureValue(), {} });
        }
        flushGroup();
        renderUntil (buffer, cursor, buffer.getNumSamples(), false);
        for (int event = 0; event < scheduledCount; ++event)
            scheduled[(size_t) event].samplesRemaining -= buffer.getNumSamples();
    }
}

#ifndef DISHSOAP_NO_PLUGIN_ENTRY
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
 {
     return new dishsoap::GuitarProcessor();
 }
#endif
