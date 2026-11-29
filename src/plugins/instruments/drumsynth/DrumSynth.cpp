#include "DrumSynth.h"
#include "DrumSynthEditor.h"

namespace dishsoap
{
    // ── Parameters ───────────────────────────────────────────────────────────
    DrumSynthProcessor::APVTS::ParameterLayout DrumSynthProcessor::layout()
    {
        using namespace juce;
        APVTS::ParameterLayout l;
        auto f = [&l] (const char* id, const char* name,
                       float lo, float hi, float step, float skew, float def)
        {
            l.add (std::make_unique<AudioParameterFloat> (
                       ParameterID { id, 1 }, name,
                       NormalisableRange<float> (lo, hi, step, skew), def));
        };
        auto level = [&f] (const char* id, const char* name) { f (id, name, -24.0f, 6.0f, 0.1f, 1.0f, 0.0f); };
        auto pan   = [&f] (const char* id, const char* name) { f (id, name,  -1.0f, 1.0f, 0.01f, 1.0f, 0.0f); };

        // Kick
        f ("kicktune",  "Kick Tune",   30.0f, 100.0f, 0.1f, 0.6f, 48.0f);      // Hz
        f ("kickpunch", "Kick Punch",   0.0f, 1.0f, 0.001f, 1.0f, 0.6f);
        f ("kickdecay", "Kick Decay",   0.05f, 1.5f, 0.001f, 0.5f, 0.4f);      // s
        f ("kickclick", "Kick Click",   0.0f, 1.0f, 0.001f, 1.0f, 0.35f);
        f ("kickdrive", "Kick Drive",   0.0f, 1.0f, 0.001f, 1.0f, 0.2f);
        level ("kicklevel", "Kick Level");  pan ("kickpan", "Kick Pan");

        // Snare
        f ("snaretune",  "Snare Tune", 120.0f, 350.0f, 0.1f, 0.6f, 185.0f);    // Hz
        f ("snaresnap",  "Snare Snap",   0.0f, 1.0f, 0.001f, 1.0f, 0.6f);
        f ("snaretone",  "Snare Tone", 500.0f, 8000.0f, 1.0f, 0.4f, 2800.0f);  // Hz
        f ("snaredecay", "Snare Decay",  0.05f, 0.8f, 0.001f, 0.5f, 0.22f);    // s
        level ("snarelevel", "Snare Level");  pan ("snarepan", "Snare Pan");

        // Hats (shared bank; separate closed/open decay + level)
        f ("hattune",  "Hat Tune",  0.5f, 2.0f, 0.001f, 0.5f, 1.0f);           // ratio
        f ("hatmetal", "Hat Metal", 0.0f, 1.0f, 0.001f, 1.0f, 0.8f);
        f ("chdecay",  "Closed Hat Decay",  0.02f, 0.3f, 0.001f, 0.5f, 0.07f);         // s
        f ("ohdecay",  "Open Hat Decay",  0.1f, 1.5f, 0.001f, 0.5f, 0.45f);          // s
        level ("chlevel", "Closed Hat Level");  level ("ohlevel", "Open Hat Level");
        pan ("hatpan", "Hat Pan");

        // Toms (one engine, low/mid/high notes pitch it)
        f ("tomtune",  "Tom Tune",  60.0f, 250.0f, 0.1f, 0.6f, 105.0f);        // Hz (mid)
        f ("tombend",  "Tom Bend",   0.0f, 1.0f, 0.001f, 1.0f, 0.45f);
        f ("tomdecay", "Tom Decay",  0.08f, 1.2f, 0.001f, 0.5f, 0.35f);        // s
        level ("tomlevel", "Tom Level");  pan ("tompan", "Tom Pan");

        // Clap
        f ("claptone",   "Clap Tone", 400.0f, 4000.0f, 1.0f, 0.4f, 1100.0f);   // Hz
        f ("clapspread", "Clap Spread", 0.0f, 1.0f, 0.001f, 1.0f, 0.5f);
        f ("clapdecay",  "Clap Decay",  0.05f, 0.8f, 0.001f, 0.5f, 0.25f);     // s
        level ("claplevel", "Clap Level");  pan ("clappan", "Clap Pan");

        // Click / rim
        f ("clicktune",  "Click Tune", 500.0f, 4000.0f, 1.0f, 0.4f, 1700.0f);  // Hz
        f ("clickdecay", "Click Decay", 0.005f, 0.08f, 0.001f, 0.5f, 0.018f);  // s
        level ("clicklevel", "Click Level");  pan ("clickpan", "Click Pan");

        // Master
        f ("velsens", "Velocity Sensitivity", 0.0f, 1.0f, 0.001f, 1.0f, 0.7f);
        f ("drive",   "Drive",    0.0f, 1.0f, 0.001f, 1.0f, 0.15f);
        f ("level", "Level", -24.0f, 6.0f, 0.1f, 1.0f, -12.5f);
        return l;
    }

    // ── Factory presets ──────────────────────────────────────────────────────
    // Each preset lists EVERY parameter (built from the default set + a diff)
    // so switching programs never leaks values from the previous one.
    DrumSynthProcessor::DrumSynthProcessor()
        : PluginBase ("Dish Soap DrumSynth", layout(), true)
    {
        tailSeconds = 2.0f;

        using KV = std::pair<juce::String, float>;
        const std::vector<KV> defaults = {
            { "kicktune", 48 }, { "kickpunch", 0.6f }, { "kickdecay", 0.4f },
            { "kickclick", 0.35f }, { "kickdrive", 0.2f }, { "kicklevel", 0 }, { "kickpan", 0 },
            { "snaretune", 185 }, { "snaresnap", 0.6f }, { "snaretone", 2800 },
            { "snaredecay", 0.22f }, { "snarelevel", 0 }, { "snarepan", 0 },
            { "hattune", 1.0f }, { "hatmetal", 0.8f }, { "chdecay", 0.07f },
            { "ohdecay", 0.45f }, { "chlevel", 0 }, { "ohlevel", 0 }, { "hatpan", 0 },
            { "tomtune", 105 }, { "tombend", 0.45f }, { "tomdecay", 0.35f },
            { "tomlevel", 0 }, { "tompan", 0 },
            { "claptone", 1100 }, { "clapspread", 0.5f }, { "clapdecay", 0.25f },
            { "claplevel", 0 }, { "clappan", 0 },
            { "clicktune", 1700 }, { "clickdecay", 0.018f }, { "clicklevel", 0 }, { "clickpan", 0 },
            { "velsens", 0.7f }, { "drive", 0.15f }, { "level", -12.5f },
        };
        auto preset = [&defaults] (juce::String name, std::vector<KV> diff)
        {
            FactoryPreset p; p.name = std::move (name); p.values = defaults;
            for (auto& d : diff)
                for (auto& v : p.values)
                    if (v.first == d.first) { v.second = d.second; break; }
            return p;
        };

        // Program levels below are relative to the bank's calibrated default
        // (-12.5 dB, the -12 dBFS peak reference). They were written against the
        // old 0 dB default and were left 12.5 dB hot when it moved.
        factoryPresets.push_back (preset ("Init", {}));
        factoryPresets.push_back (preset ("Eight Boom", {
            { "kicktune", 44 }, { "kickpunch", 0.3f }, { "kickdecay", 0.9f }, { "kickclick", 0.1f },
            { "kickdrive", 0.1f }, { "snaretune", 175 }, { "snaresnap", 0.5f }, { "snaredecay", 0.18f },
            { "hatmetal", 0.95f }, { "chdecay", 0.05f }, { "ohdecay", 0.5f },
            { "clapspread", 0.6f }, { "tombend", 0.3f }, { "tomdecay", 0.5f } }));
        factoryPresets.push_back (preset ("Nine Knock", {
            { "kicktune", 55 }, { "kickpunch", 0.85f }, { "kickdecay", 0.28f }, { "kickclick", 0.6f },
            { "kickdrive", 0.35f }, { "snaretune", 200 }, { "snaresnap", 0.75f }, { "snaretone", 4200 },
            { "snaredecay", 0.16f }, { "hatmetal", 0.55f }, { "chdecay", 0.06f }, { "ohdecay", 0.35f },
            { "claptone", 1400 }, { "clapspread", 0.35f } }));
        factoryPresets.push_back (preset ("Boom Bap", {
            { "kicktune", 40 }, { "kickpunch", 0.5f }, { "kickdecay", 0.5f }, { "kickdrive", 0.5f },
            { "snaretune", 165 }, { "snaresnap", 0.7f }, { "snaretone", 2200 },
            { "chdecay", 0.09f }, { "drive", 0.35f }, { "clicktune", 1200 } }));
        factoryPresets.push_back (preset ("Warehouse", {
            { "kicktune", 50 }, { "kickpunch", 0.7f }, { "kickdecay", 0.32f }, { "kickclick", 0.5f },
            { "kickdrive", 0.45f }, { "snaresnap", 0.85f }, { "snaredecay", 0.12f },
            { "hattune", 1.15f }, { "ohdecay", 0.3f }, { "clapdecay", 0.35f },
            { "drive", 0.3f } }));
        factoryPresets.push_back (preset ("Lo-Fi Crunch", {
            { "kickdrive", 0.7f }, { "kickdecay", 0.55f }, { "snaretone", 1500 },
            { "snaresnap", 0.5f }, { "hatmetal", 0.6f }, { "hattune", 0.8f },
            { "claptone", 800 }, { "clicktune", 900 }, { "drive", 0.55f }, { "velsens", 0.4f } }));
        factoryPresets.push_back (preset ("Trap Tight", {
            { "kicktune", 52 }, { "kickpunch", 0.85f }, { "kickdecay", 0.25f },
            { "kickclick", 0.7f }, { "kickdrive", 0.3f }, { "snaretune", 205 },
            { "snaresnap", 0.8f }, { "snaretone", 5200 }, { "snaredecay", 0.12f },
            { "snarelevel", -1 }, { "hattune", 1.3f }, { "hatmetal", 0.65f },
            { "chdecay", 0.035f }, { "ohdecay", 0.22f }, { "chlevel", 1 },
            { "claplevel", -2 }, { "clapdecay", 0.15f }, { "drive", 0.18f } }));
        factoryPresets.push_back (preset ("Electro Snap", {
            { "kicktune", 60 }, { "kickpunch", 0.7f }, { "kickdecay", 0.32f },
            { "kickclick", 0.45f }, { "snaretune", 230 }, { "snaresnap", 0.5f },
            { "snaretone", 3300 }, { "snaredecay", 0.18f }, { "hattune", 1.15f },
            { "hatmetal", 0.9f }, { "claptone", 1500 }, { "clapspread", 0.8f },
            { "clapdecay", 0.18f }, { "clicktune", 2200 }, { "drive", 0.22f } }));
        factoryPresets.push_back (preset ("Synthwave Chrome", {
            { "kicktune", 42 }, { "kickpunch", 0.45f }, { "kickdecay", 0.65f },
            { "kickclick", 0.2f }, { "kickdrive", 0.35f }, { "snaretune", 190 },
            { "snaresnap", 0.75f }, { "snaretone", 4600 }, { "snaredecay", 0.28f },
            { "hattune", 0.9f }, { "hatmetal", 0.95f }, { "ohdecay", 0.65f },
            { "tomtune", 95 }, { "tombend", 0.65f }, { "tomdecay", 0.5f },
            { "claptone", 1900 }, { "clapspread", 0.75f }, { "clapdecay", 0.42f },
            { "drive", 0.4f }, { "hatpan", -0.25f }, { "clappan", 0.25f } }));
        factoryPresets.push_back (preset ("Minimal Tick", {
            { "kicktune", 56 }, { "kickpunch", 0.5f }, { "kickdecay", 0.22f },
            { "kickclick", 0.65f }, { "kicklevel", 1 }, { "snarelevel", -4 },
            { "snaredecay", 0.1f }, { "hattune", 1.4f }, { "chdecay", 0.025f },
            { "ohdecay", 0.15f }, { "ohlevel", -5 }, { "tomlevel", -5 },
            { "claplevel", -5 }, { "clicktune", 2800 }, { "clickdecay", 0.01f },
            { "clicklevel", 2 }, { "drive", 0.08f } }));
        factoryPresets.push_back (preset ("Tribal Toms", {
            { "kicktune", 45 }, { "kickpunch", 0.4f }, { "kickdecay", 0.55f },
            { "snarelevel", -3 }, { "chlevel", -4 }, { "ohlevel", -4 },
            { "tomtune", 88 }, { "tombend", 0.8f }, { "tomdecay", 0.75f },
            { "tomlevel", 3 }, { "tompan", 0.2f }, { "claplevel", -2 },
            { "clicklevel", -3 }, { "velsens", 0.9f }, { "drive", 0.2f } }));
        factoryPresets.push_back (preset ("Wide Percussion", {
            { "kickpan", 0 }, { "snarepan", -0.12f }, { "hatpan", -0.55f },
            { "tompan", 0.35f }, { "clappan", 0.65f }, { "clickpan", -0.65f },
            { "hattune", 1.1f }, { "ohdecay", 0.7f }, { "tomdecay", 0.55f },
            { "clapspread", 0.85f }, { "clapdecay", 0.35f }, { "clicktune", 2300 },
            { "velsens", 0.85f }, { "level", -13.5f } }));
        factoryPresets.push_back (preset ("Industrial Drive", {
            { "kicktune", 46 }, { "kickpunch", 0.9f }, { "kickdecay", 0.45f },
            { "kickclick", 0.8f }, { "kickdrive", 0.95f }, { "snaretune", 170 },
            { "snaresnap", 0.9f }, { "snaretone", 1800 }, { "snaredecay", 0.35f },
            { "hatmetal", 0.45f }, { "claptone", 650 }, { "clapspread", 0.9f },
            { "clapdecay", 0.5f }, { "clicktune", 750 }, { "drive", 0.8f },
            { "level", -14.5f } }));
        factoryPresets.push_back (preset ("Soft Vintage", {
            { "kicktune", 40 }, { "kickpunch", 0.2f }, { "kickdecay", 0.7f },
            { "kickclick", 0.05f }, { "kickdrive", 0.08f }, { "snaretune", 160 },
            { "snaresnap", 0.35f }, { "snaretone", 1300 }, { "snaredecay", 0.3f },
            { "hattune", 0.75f }, { "hatmetal", 0.45f }, { "chdecay", 0.09f },
            { "ohdecay", 0.6f }, { "tombend", 0.2f }, { "tomdecay", 0.6f },
            { "claptone", 700 }, { "clapspread", 0.4f }, { "velsens", 0.9f },
            { "drive", 0.08f }, { "level", -11.5f } }));
        factoryPresets.push_back (preset ("House Club", {
            { "kicktune", 50 }, { "kickpunch", 0.72f }, { "kickdecay", 0.42f },
            { "kickclick", 0.28f }, { "kickdrive", 0.38f }, { "kicklevel", 1 },
            { "snarelevel", -3 }, { "hattune", 1.18f }, { "hatmetal", 0.88f },
            { "chdecay", 0.045f }, { "ohdecay", 0.42f }, { "claptone", 1650 },
            { "clapspread", 0.72f }, { "clapdecay", 0.24f }, { "claplevel", 1 },
            { "drive", 0.24f }, { "level", -13.5f } }));
        factoryPresets.push_back (preset ("Drum and Bass", {
            { "kicktune", 63 }, { "kickpunch", 0.92f }, { "kickdecay", 0.20f },
            { "kickclick", 0.82f }, { "snaretune", 245 }, { "snaresnap", 0.92f },
            { "snaretone", 6100 }, { "snaredecay", 0.16f }, { "snarelevel", 2 },
            { "hattune", 1.42f }, { "chdecay", 0.028f }, { "ohdecay", 0.18f },
            { "tomlevel", -5 }, { "claplevel", -4 }, { "drive", 0.28f },
            { "level", -14.5f } }));
        factoryPresets.push_back (preset ("Cinematic Low", {
            { "kicktune", 32 }, { "kickpunch", 0.25f }, { "kickdecay", 1.25f },
            { "kickclick", 0.04f }, { "kickdrive", 0.42f }, { "snaretune", 140 },
            { "snaretone", 1100 }, { "snaredecay", 0.52f }, { "hattune", 0.62f },
            { "chlevel", -7 }, { "ohlevel", -7 }, { "tomtune", 68 },
            { "tombend", 0.35f }, { "tomdecay", 1.05f }, { "tomlevel", 2 },
            { "claptone", 520 }, { "clapdecay", 0.62f }, { "clicklevel", -8 },
            { "drive", 0.38f }, { "level", -15.5f } }));
        factoryPresets.push_back (preset ("Brush Circuit", {
            { "kicktune", 43 }, { "kickpunch", 0.18f }, { "kickdecay", 0.34f },
            { "kickclick", 0.02f }, { "kicklevel", -2 }, { "snaretune", 155 },
            { "snaresnap", 0.28f }, { "snaretone", 1750 }, { "snaredecay", 0.34f },
            { "hattune", 0.82f }, { "hatmetal", 0.22f }, { "chdecay", 0.13f },
            { "ohdecay", 0.78f }, { "claptone", 750 }, { "clapspread", 0.28f },
            { "drive", 0.04f }, { "velsens", 1.0f }, { "level", -13.5f } }));
        factoryPresets.push_back (preset ("Latin Electro", {
            { "kickdecay", 0.28f }, { "kicklevel", -1 }, { "snarelevel", -2 },
            { "hattune", 1.25f }, { "chdecay", 0.04f }, { "ohdecay", 0.32f },
            { "hatpan", -0.32f }, { "tomtune", 122 }, { "tombend", 0.68f },
            { "tomdecay", 0.42f }, { "tomlevel", 2 }, { "tompan", 0.28f },
            { "claptone", 1350 }, { "clapspread", 0.58f }, { "claplevel", 1 },
            { "clappan", 0.45f }, { "clicktune", 2450 }, { "clicklevel", 1 },
            { "clickpan", -0.55f }, { "velsens", 0.92f }, { "level", -13.5f } }));
        jassert (factoryPresets.size() == 19);
        jassert (validateFactoryPrograms().wasOk());
    }

    void DrumSynthProcessor::prepareToPlay (double sampleRate, int)
    {
        sr = sampleRate;
        kick.prepare (sr); snare.prepare (sr);
        chat.prepare (sr); ohat.prepare (sr);
        for (auto& tm : toms) tm.prepare (sr);
        clap.prepare (sr); click.prepare (sr);
        for (auto& saturation : masterSaturation) saturation.reset();
        masterGain.reset (sr, 0.02);
        masterGain.setCurrentAndTargetValue (
            juce::Decibels::decibelsToGain (P ("level")->load()));
    }

    // ── Note routing (GM drum map) ───────────────────────────────────────────
    void DrumSynthProcessor::triggerNote (int note, float vel01) noexcept
    {
        // Velocity sensitivity: 0 = every hit full volume, 1 = full range.
        const float sens = P ("velsens")->load();
        const float v = 1.0f - sens * (1.0f - juce::jlimit (0.0f, 1.0f, vel01));
        auto bump = [this] (int i) { uiTrig[i].fetch_add (1, std::memory_order_relaxed); };

        switch (note)
        {
            case 35: case 36:   // kick
                kick.trigger (P ("kicktune")->load(), P ("kickpunch")->load(),
                              P ("kickdecay")->load(), P ("kickclick")->load(),
                              P ("kickdrive")->load(), v);
                bump (0); break;

            case 38: case 40:   // snare
                snare.trigger (P ("snaretune")->load(), P ("snaresnap")->load(),
                               P ("snaretone")->load(), P ("snaredecay")->load(), v);
                bump (1); break;

            case 42: case 44:   // closed hat (44 = pedal) — chokes the open hat
                ohat.choke();
                chat.trigger (P ("hattune")->load(), P ("hatmetal")->load(),
                              P ("chdecay")->load(), v);
                bump (2); break;

            case 46:            // open hat
                ohat.trigger (P ("hattune")->load(), P ("hatmetal")->load(),
                              P ("ohdecay")->load(), v);
                bump (3); break;

            case 49: case 51: case 55: case 57: case 59:   // cymbals -> long open hat
                ohat.trigger (P ("hattune")->load(), P ("hatmetal")->load(),
                              P ("ohdecay")->load() * 2.0f, v);
                bump (3); break;

            case 41: case 43:   // low tom
                toms[0].trigger (P ("tomtune")->load() * 0.7f, P ("tombend")->load(),
                                 P ("tomdecay")->load() * 1.2f, v);
                bump (4); break;
            case 45: case 47:   // mid tom
                toms[1].trigger (P ("tomtune")->load(), P ("tombend")->load(),
                                 P ("tomdecay")->load(), v);
                bump (4); break;
            case 48: case 50:   // high tom
                toms[2].trigger (P ("tomtune")->load() * 1.45f, P ("tombend")->load(),
                                 P ("tomdecay")->load() * 0.85f, v);
                bump (4); break;

            case 39:            // clap
                clap.trigger (P ("claptone")->load(), P ("clapspread")->load(),
                              P ("clapdecay")->load(), v);
                bump (5); break;

            case 37: case 33:   // rim / click
                click.trigger (P ("clicktune")->load(), P ("clickdecay")->load(), v);
                bump (6); break;

            default: break;     // unmapped notes are silent (drums, not chromatic)
        }
    }

    // ── Render ───────────────────────────────────────────────────────────────
    void DrumSynthProcessor::renderSegment (float* l, float* r, int start, int end) noexcept
    {
        if (start >= end) return;

        // Resolve level+pan per segment (params are block-rate for a drum;
        // triggers re-snapshot per hit anyway).
        auto mixFor = [this] (const char* lv, const char* pn) noexcept
        {
            const float g = juce::Decibels::decibelsToGain (P (lv)->load());
            const float p = P (pn)->load();
            const float a = (p + 1.0f) * 0.25f * juce::MathConstants<float>::pi;
            return Mix { g * std::cos (a), g * std::sin (a) };   // constant power
        };
        mKick  = mixFor ("kicklevel",  "kickpan");
        mSnare = mixFor ("snarelevel", "snarepan");
        mChat  = mixFor ("chlevel",    "hatpan");
        mOhat  = mixFor ("ohlevel",    "hatpan");
        mTom   = mixFor ("tomlevel",   "tompan");
        mClap  = mixFor ("claplevel",  "clappan");
        mClick = mixFor ("clicklevel", "clickpan");
        driveAmt = P ("drive")->load();
        masterGain.setTargetValue (juce::Decibels::decibelsToGain (P ("level")->load()));

        const float satG    = 0.9f + 3.5f * driveAmt;
        const float satNorm = 1.0f / std::tanh (satG);

        for (int i = start; i < end; ++i)
        {
            float sl = 0.0f, sr2 = 0.0f;
            auto add = [&sl, &sr2] (float s, const Mix& m) noexcept { sl += s * m.l; sr2 += s * m.r; };

            if (kick.active)    add (kick.render(),    mKick);
            if (snare.active)   add (snare.render(),   mSnare);
            if (chat.active)    add (chat.render(),    mChat);
            if (ohat.active)    add (ohat.render(),    mOhat);
            for (auto& tm : toms)
                if (tm.active)  add (tm.render(),      mTom);
            if (clap.active)    add (clap.render(),    mClap);
            if (click.active)   add (click.render(),   mClick);

            // Master bus: normalized tanh glue (drive = tone, not loudness)
            // that doubles as output protection when everything hits at once.
            const float g = masterGain.getNextValue();
            const float left = masterSaturation[0].process (sl, satG, satNorm) * g;
            const float right = masterSaturation[1].process (sr2, satG, satNorm) * g;
            if (l == r) l[i] += 0.5f * (left + right);
            else { l[i] += left; r[i] += right; }
        }
    }

    void DrumSynthProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
    {
        juce::ScopedNoDenormals noDenormals;
        buffer.clear();

        const int n = buffer.getNumSamples();
        float* l = buffer.getWritePointer (0);
        float* r = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : l;

        // Editor audition pad (atomic hand-over from the message thread).
        const int pn = previewNote.exchange (-1);
        if (pn >= 0) triggerNote (pn, 0.9f);

        // Sample-accurate triggers: render up to each event, then fire it.
        int pos = 0;
        for (const auto meta : midi)
        {
            const auto msg = meta.getMessage();
            const int at = juce::jlimit (0, n, meta.samplePosition);
            renderSegment (l, r, pos, at);
            pos = at;
            if (msg.isNoteOn())
                triggerNote (msg.getNoteNumber(), msg.getFloatVelocity());
            else if (msg.isAllSoundOff())
            {
                kick.active = snare.active = chat.active = ohat.active = clap.active = click.active = false;
                for (auto& tom : toms) tom.active = false;
                for (auto& saturation : masterSaturation) saturation.reset();
            }
            // note-offs are ignored: drums are one-shots
        }
        renderSegment (l, r, pos, n);
        midi.clear();
    }

    juce::AudioProcessorEditor* DrumSynthProcessor::createEditor()
    {
        return new DrumSynthEditor (*this);
    }
}

#if ! defined (DISHSOAP_NO_PLUGIN_ENTRY) && ! defined (DISHSOAP_DISABLE_PLUGIN_ENTRY_POINT)
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dishsoap::DrumSynthProcessor();
}
#endif
