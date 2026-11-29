#pragma once

#include <juce_graphics/juce_graphics.h>

#include "Metrics.h"   // theme::metrics - control and shell sizes

// ─────────────────────────────────────────────────────────────────────────────
//  Dish Soap design tokens — the single source of truth for colour, spacing,
//  radius and type. The look:
//  neutral graphite (or paper) surfaces, one restrained violet accent, hairline
//  dividers instead of gradients and glows, and Inter for interface text.
//  Control sizes and the shell's layout are in Metrics.h.
//
//  Components never hard-code a hex value or a magic pixel number; they pull
//  from here, so swapping this table reskins the whole app.
//
//  juce::Colour(uint32) reads the value as 0xAARRGGBB, so 0xff... is opaque.
// ─────────────────────────────────────────────────────────────────────────────
namespace dishsoap::theme
{
    // ── Theme model ────────────────────────────────────────────────────────────
    // A theme = a colour Palette + a SurfaceStyle. Every shipped palette is
    // flat; `glossy` remains only because a few paint routines still branch on
    // chrome::glossy(), which is now always false.
    enum class SurfaceStyle { flat, glossy };

    // Saved settings store this as an int, so the order is load-bearing. The
    // first five ids are retired looks kept only so older settings files still
    // mean something; canonicalThemeId() maps them onto graphite / paper.
    enum class ThemeId      { indigo, daylight, ember, aqua, midnight, contrast, graphite, paper };

    // Map any stored theme id (including retired and unknown ones) onto a theme
    // that still ships: dark looks -> graphite, light looks -> paper.
    inline constexpr int canonicalThemeId (int stored) noexcept
    {
        switch (stored)
        {
            case (int) ThemeId::daylight:
            case (int) ThemeId::aqua:
            case (int) ThemeId::paper:    return (int) ThemeId::paper;
            case (int) ThemeId::contrast: return (int) ThemeId::contrast;
            default:                      return (int) ThemeId::graphite;
        }
    }

    // Every colour token, bundled so a whole look swaps at once. Field order is
    // load-bearing: the palettes below use positional init (C++17, no designators).
    struct Palette
    {
        juce::Colour bg, surface, surface2, surface3;   // window, panels, raised rows, troughs/controls
        juce::Colour line, lineSoft;                    // hairlines / dividers
        juce::Colour text, dim, faint;                  // text, bright → faint
        juce::Colour accent, accent2, accentInk;        // brand accent + ink on top of it
        juce::Colour rec, good;                         // status: armed / healthy
        juce::Colour tDrum, tBass, tKeys, tVox, tSyn;   // per-track-type accents
        juce::Colour glass, glassStrong;                // legacy chrome stops (flat: plain surfaces)
        juce::Colour green, green2;                     // positive level / meter greens
        juce::Colour sheen;                             // faint top highlight (translucent)
        juce::Colour shadow;                            // drop-shadow depth (translucent)
        SurfaceStyle style = SurfaceStyle::flat;
    };

    namespace palettes
    {
        // Graphite — the default face. Neutral near-black surfaces (no blue
        // cast), so track colours and the single violet accent carry meaning
        // instead of competing with tinted chrome. Steps between surfaces are
        // small; separation comes from hairlines, not gradients. Ink on the
        // accent is near-black: white on this violet would miss 4.5:1.
        inline const Palette graphite {
            juce::Colour (0xff0E0F11), juce::Colour (0xff15161A), juce::Colour (0xff1C1D21), juce::Colour (0xff26282D),
            juce::Colour (0xff2C2E33), juce::Colour (0x12FFFFFF),
            juce::Colour (0xffE7E8EB), juce::Colour (0xffA3A6AE), juce::Colour (0xff6E717A),
            juce::Colour (0xff8B7CF6), juce::Colour (0xffAA9FF8), juce::Colour (0xff0E0F11),
            juce::Colour (0xffE5645A), juce::Colour (0xff4CC38A),
            juce::Colour (0xffD9785F), juce::Colour (0xff4FB39A), juce::Colour (0xff5E9BD6), juce::Colour (0xffD9A441), juce::Colour (0xffB07CC6),
            juce::Colour (0xff1C1D21), juce::Colour (0xff26282D),   // glass / glassStrong (plain surfaces)
            juce::Colour (0xff4CC38A), juce::Colour (0xff7FD8A9),   // green / green2
            juce::Colour (0x08FFFFFF), juce::Colour (0x8C000000),   // sheen / shadow
            SurfaceStyle::flat };

        // Paper — the light face. Warm-neutral off-white rather than blue-white,
        // with the same accent deepened so it holds contrast on light surfaces.
        inline const Palette paper {
            juce::Colour (0xffEAEAE7), juce::Colour (0xffF7F7F5), juce::Colour (0xffFFFFFF), juce::Colour (0xffE7E7E3),
            juce::Colour (0xffD6D6D1), juce::Colour (0x14141420),
            juce::Colour (0xff18191C), juce::Colour (0xff565961), juce::Colour (0xff8A8D95),
            juce::Colour (0xff6A58E8), juce::Colour (0xff8577F0), juce::Colour (0xffFFFFFF),
            juce::Colour (0xffCC4338), juce::Colour (0xff23955F),
            juce::Colour (0xffC8613F), juce::Colour (0xff1E9478), juce::Colour (0xff3F7FC0), juce::Colour (0xffB8862A), juce::Colour (0xff8E5BB0),
            juce::Colour (0xffFFFFFF), juce::Colour (0xffFFFFFF),   // glass / glassStrong
            juce::Colour (0xff23955F), juce::Colour (0xff4DB37F),   // green / green2
            juce::Colour (0x0AFFFFFF), juce::Colour (0x24000000),   // sheen / shadow
            SurfaceStyle::flat };

        // High contrast - the accessibility face. Pure black behind pure white,
        // hairlines promoted to VISIBLE lines (the soft 8%-white dividers the
        // other themes use vanish for anyone with reduced contrast sensitivity),
        // and a yellow accent, which is the highest-contrast hue on black and
        // is also the one hue no common colour-vision deficiency confuses.
        inline const Palette contrast {
            juce::Colour (0xff000000), juce::Colour (0xff0D0D0D), juce::Colour (0xff1A1A1A), juce::Colour (0xff262626),
            juce::Colour (0xff8A8A8A), juce::Colour (0xff5E5E5E),
            juce::Colour (0xffFFFFFF), juce::Colour (0xffD8D8D8), juce::Colour (0xffB0B0B0),
            juce::Colour (0xffFFD400), juce::Colour (0xffFFE866), juce::Colour (0xff000000),
            juce::Colour (0xffFF5252), juce::Colour (0xff00E676),
            juce::Colour (0xffFF7A3D), juce::Colour (0xff45E08A), juce::Colour (0xff5AC8FF), juce::Colour (0xffFF8ADF), juce::Colour (0xffFFD400),
            juce::Colour (0xff1A1A1A), juce::Colour (0xff262626),   // glass / glassStrong
            juce::Colour (0xff00E676), juce::Colour (0xff76FFB0),   // green / green2
            juce::Colour (0x0AFFFFFF), juce::Colour (0x99000000),   // sheen / shadow
            SurfaceStyle::flat };
    }

    // ── Live colour tokens ──────────────────────────────────────────────────
    // Mutable on purpose: components read these every paint(), so writing a new
    // palette here (applyTheme) + repainting reskins the whole app. Seeded with
    // graphite so static init is correct before any theme is chosen.
    namespace colour
    {
        inline juce::Colour bg        = palettes::graphite.bg;
        inline juce::Colour surface   = palettes::graphite.surface;
        inline juce::Colour surface2  = palettes::graphite.surface2;
        inline juce::Colour surface3  = palettes::graphite.surface3;
        inline juce::Colour line      = palettes::graphite.line;
        inline juce::Colour lineSoft  = palettes::graphite.lineSoft;
        inline juce::Colour text      = palettes::graphite.text;
        inline juce::Colour dim       = palettes::graphite.dim;
        inline juce::Colour faint     = palettes::graphite.faint;
        inline juce::Colour accent    = palettes::graphite.accent;
        inline juce::Colour accent2   = palettes::graphite.accent2;
        inline juce::Colour accentInk = palettes::graphite.accentInk;
        inline juce::Colour rec       = palettes::graphite.rec;
        inline juce::Colour good      = palettes::graphite.good;
        inline juce::Colour warning   = palettes::graphite.tDrum.interpolatedWith (palettes::graphite.text, 0.10f);
        inline juce::Colour tDrum     = palettes::graphite.tDrum;
        inline juce::Colour tBass     = palettes::graphite.tBass;
        inline juce::Colour tKeys     = palettes::graphite.tKeys;
        inline juce::Colour tVox      = palettes::graphite.tVox;
        inline juce::Colour tSyn      = palettes::graphite.tSyn;
        inline juce::Colour glass       = palettes::graphite.glass;
        inline juce::Colour glassStrong = palettes::graphite.glassStrong;
        inline juce::Colour green       = palettes::graphite.green;
        inline juce::Colour green2      = palettes::graphite.green2;
        inline juce::Colour sheen       = palettes::graphite.sheen;
        inline juce::Colour shadow      = palettes::graphite.shadow;

        // ── Derived tokens ──────────────────────────────────────────────────
        // Computed from the palette in applyTheme() rather than stored per
        // palette — the Palette struct's positional init stays untouched and
        // every theme gets consistent focus/disabled/elevation treatment.
        inline juce::Colour focusRing       = palettes::graphite.accent.withAlpha (0.55f);
        inline juce::Colour textDisabled    = palettes::graphite.text.withAlpha (0.35f);
        inline juce::Colour surfaceDisabled = palettes::graphite.surface2.withAlpha (0.6f);
        inline juce::Colour shadowSm        = palettes::graphite.shadow.withMultipliedAlpha (0.5f);
        inline juce::Colour shadowMd        = palettes::graphite.shadow;
        inline juce::Colour shadowLg        = palettes::graphite.shadow.withMultipliedAlpha (1.5f);
    }

    // Default per-track colour when a track has no explicit override — cycles the
    // per-kind tints so new tracks read distinct (the colour-spine variety).
    inline juce::Colour trackDefaultColour (int index)
    {
        const juce::Colour palette[] = { colour::tKeys, colour::tBass, colour::tSyn,
                                         colour::tDrum, colour::tVox, colour::accent2 };
        return palette[(index < 0 ? 0 : index) % 6];
    }

    // The active surface style (read by the LookAndFeel when it paints).
    inline SurfaceStyle currentStyle = palettes::graphite.style;

    inline const Palette& paletteFor (ThemeId id)
    {
        switch ((ThemeId) canonicalThemeId ((int) id))
        {
            case ThemeId::paper:    return palettes::paper;
            case ThemeId::contrast: return palettes::contrast;
            default:                return palettes::graphite;
        }
    }

    // ── Colour-vision-safe overlay ──────────────────────────────────────────
    // Track KIND is encoded by hue alone (drums orange, bass green, keys blue,
    // and so on), and armed-vs-healthy is literally red-vs-green - the exact
    // pair ~8% of men cannot separate. When this is on, those hues are replaced
    // by the Okabe-Ito set, which stays distinguishable under protanopia,
    // deuteranopia and tritanopia. It is an OVERLAY, not a theme: it works on
    // top of whichever palette you actually like looking at.
    inline bool  colourSafe   = false;
    inline ThemeId activeTheme = ThemeId::graphite;

    // Copy a palette into the live tokens. The caller then refreshes the
    // LookAndFeel's cached colours and repaints (see MainComponent).
    inline void applyTheme (ThemeId id)
    {
        activeTheme = (ThemeId) canonicalThemeId ((int) id);
        const auto& p = paletteFor (activeTheme);
        colour::bg = p.bg;            colour::surface = p.surface;   colour::surface2 = p.surface2; colour::surface3 = p.surface3;
        colour::line = p.line;        colour::lineSoft = p.lineSoft;
        colour::text = p.text;        colour::dim = p.dim;           colour::faint = p.faint;
        colour::accent = p.accent;    colour::accent2 = p.accent2;   colour::accentInk = p.accentInk;
        colour::rec = p.rec;          colour::good = p.good;
        colour::warning = activeTheme == ThemeId::contrast ? p.accent
                                                   : p.tDrum.interpolatedWith (p.text, 0.10f);
        colour::tDrum = p.tDrum;      colour::tBass = p.tBass;        colour::tKeys = p.tKeys;
        colour::tVox = p.tVox;        colour::tSyn = p.tSyn;
        colour::glass = p.glass;      colour::glassStrong = p.glassStrong;
        colour::green = p.green;      colour::green2 = p.green2;
        colour::sheen = p.sheen;      colour::shadow = p.shadow;

        // Derived tokens (see their declarations above).
        colour::focusRing       = p.accent.withAlpha (0.55f);
        colour::textDisabled    = p.text.withAlpha (0.35f);
        colour::surfaceDisabled = p.surface2.withAlpha (0.6f);
        colour::shadowSm        = p.shadow.withMultipliedAlpha (0.5f);
        colour::shadowMd        = p.shadow;
        colour::shadowLg        = p.shadow.withMultipliedAlpha (1.5f);

        currentStyle = p.style;

        if (colourSafe)
        {
            // Okabe-Ito: vermillion, bluish green, sky blue, reddish purple,
            // orange. Chosen so ADJACENT tints differ in lightness too, which
            // is what actually carries the distinction when hue does not.
            colour::tDrum = juce::Colour (0xffD55E00);
            colour::tBass = juce::Colour (0xff009E73);
            colour::tKeys = juce::Colour (0xff56B4E9);
            colour::tVox  = juce::Colour (0xffCC79A7);
            colour::tSyn  = juce::Colour (0xffE69F00);
            // Armed / healthy stop being red vs green: vermillion vs sky blue
            // reads as two different things to everyone.
            colour::rec   = juce::Colour (0xffD55E00);
            colour::good  = juce::Colour (0xff56B4E9);
            colour::warning = juce::Colour (0xffE69F00);
        }
    }

    // Turn the overlay on or off and re-apply the current palette through it.
    inline void setColourSafe (bool on)
    {
        colourSafe = on;
        applyTheme (activeTheme);
    }

    // ── Chrome painting ──────────────────────────────────────────────────────
    // Shared "how chrome paints" helpers, so every bar, panel and window paints
    // the same calm way: a plain fill, separated from its neighbours by a
    // hairline. No gradients, glows or textures — hierarchy comes from the
    // small surface steps in the palette.
    namespace chrome
    {
        inline bool glossy() { return currentStyle == SurfaceStyle::glossy; }

        // A horizontal chrome bar (transport / shell / panel header): a plain
        // fill with a single hairline along its lower edge.
        inline void bar (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour base)
        {
            g.setColour (base);
            g.fillRect (r);
            g.setColour (colour::lineSoft);
            g.fillRect (r.getX(), r.getBottom() - 1.0f, r.getWidth(), 1.0f);
        }

        // The playback position marker: a crisp stem with a small cap at the
        // top of whichever ruler the surface has.
        //
        // The arrangement used to stretch a triangle through most of the ruler
        // height, which read as a big arrow pointing at nothing in particular.
        // A short cap says the same thing more quietly. Every surface that
        // shows a playback position draws through here, so the arrangement, the
        // piano roll, the drum grid and the score cannot drift apart in colour
        // or weight the way they had.
        //
        // This paints only. It deliberately has no bearing on seeking: the
        // ruler is the click/scrub target and is unchanged, so the smaller
        // shape costs nothing to hit.
        // Height the cap occupies above `lineTop`, so callers can check it fits
        // inside their ruler.
        inline constexpr float playheadCapHeight() { return 10.5f; }

        inline void playhead (juce::Graphics& g, float x, float lineTop, float lineBottom,
                              juce::Colour tint = colour::accent, bool withCap = true)
        {
            constexpr float stem = 1.5f;

            // A dark hairline either side keeps the stem readable over pale
            // waveforms and busy grids without making the stem itself heavier.
            g.setColour (colour::bg.withAlpha (0.40f));
            g.fillRect (x - stem, lineTop, stem * 2.0f, lineBottom - lineTop);
            g.setColour (tint);
            g.fillRect (x - stem * 0.5f, lineTop, stem, lineBottom - lineTop);

            if (! withCap)
                return;

            // The cap sits directly ON TOP of the stem rather than at the top of
            // the ruler: floating it up there leaves a gap and reads as two
            // unrelated marks instead of one playhead.
            constexpr float capW = 11.0f, capH = 7.0f, nib = 3.5f;
            const float capTop = lineTop - (capH + nib);
            juce::Path cap;
            cap.addRoundedRectangle (x - capW * 0.5f, capTop, capW, capH, 2.0f);
            cap.addTriangle (x - nib, capTop + capH,
                             x + nib, capTop + capH,
                             x,       capTop + capH + nib);
            g.setColour (colour::bg.withAlpha (0.35f));
            g.strokePath (cap, juce::PathStrokeType (2.0f));
            g.setColour (tint);
            g.fillPath (cap);
        }

        // A panel bed (browsers, editors, mixer): a plain surface fill.
        inline void panel (juce::Graphics& g, juce::Rectangle<float> r,
                           juce::Colour base = colour::surface)
        {
            g.setColour (base);
            g.fillRect (r);
        }

        // Background for dialogs and secondary windows. Formerly textured; now
        // the same plain panel so empty space stays quiet.
        inline void studioBed (juce::Graphics& g, juce::Rectangle<float> r)
        {
            panel (g, r, colour::surface);
        }

        // The whole-window canvas.
        inline void windowBackground (juce::Graphics& g, juce::Rectangle<float> r)
        {
            g.setColour (colour::bg);
            g.fillRect (r);
        }
    }

    // ── Spacing (px) — a small, consistent scale ──────────────────────────────
    namespace space
    {
        inline constexpr int xs = 4;
        inline constexpr int sm = 8;
        inline constexpr int md = 12;
        inline constexpr int lg = 16;
        inline constexpr int xl = 24;
    }

    // ── Radius (px) ───────────────────────────────────────────────────────────
    namespace radius
    {
        // Compact desktop geometry: 6 px for controls and cards, 10 px for
        // floating surfaces (palettes, dialogs).
        inline constexpr float sm  = 4.0f;
        inline constexpr float md  = 6.0f;
        inline constexpr float lg  = 10.0f;
        inline constexpr float pill = 999.0f;
    }

    // ── Type ──────────────────────────────────────────────────────────────────
    // Inter for every interface string; Space Mono only for numeric readouts
    // that must not jitter (clock, tempo, dB values).
    namespace type
    {
        // Defined in Fonts.cpp, which builds these from the embedded Inter
        // (UI) and Space Mono (numeric readouts) typefaces.
        juce::Font ui   (float height, bool bold = false);
        juce::Font mono (float height);

        // The UI typeface itself, so the LookAndFeel can hand it to every default
        // JUCE component (labels, combo boxes, menus) — not just our own widgets.
        juce::Typeface::Ptr typeface (bool bold = false);

        // ── Semantic scale ──────────────────────────────────────────────────
        // Five roles instead of ad-hoc point sizes, so panels agree on type:
        //   display  — big readouts and window titles                 16 semibold
        //   heading  — panel/section titles, track names              13 semibold
        //   body     — general labels, list rows, buttons             11
        //   caption  — small labels (section tags, badges, VOL / PAN) 10.5
        //   meta     — smallest metadata (units, helper text)         10
        // Captions and metadata are labels, not numbers, so they use the UI
        // face; call mono() directly for figures that need fixed widths.
        inline juce::Font display() { return ui (16.0f, true); }
        inline juce::Font heading() { return ui (13.0f, true); }
        inline juce::Font body()    { return ui (11.0f); }
        inline juce::Font caption() { return ui (10.5f); }
        inline juce::Font meta()    { return ui (10.0f); }
    }
}
