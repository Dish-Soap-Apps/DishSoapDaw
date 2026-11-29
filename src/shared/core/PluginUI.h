#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

// Shared look for bespoke plugin editors — the portable Dish Soap studio skin.
// The shell app can change themes, but plugins also run in other hosts, so this
// self-contained dark face carries the brand through violet/cyan iridescence,
// precise desktop geometry and calm instrument-panel depth.
// Self-contained (no dependency on the host app's design tokens), so a plugin
// editor stays consistent in any host. Used by the SubSynth / Compressor / …
// custom editors.
namespace dishsoap::pui
{
    inline const juce::Colour bg0     { 0xff090B11 }, bg1   { 0xff10131B };
    inline const juce::Colour panel   { 0xff171B27 }, panelHi { 0xff222838 }, line { 0xff30384D };
    inline const juce::Colour text    { 0xffEEF3FF }, dim   { 0xff9CA9C1 }, faint { 0xff657089 };
    inline const juce::Colour accent  { 0xffAA68FF };   // brand violet
    inline const juce::Colour accent2 { 0xff48D7FF };   // soap-film cyan
    inline const juce::Colour warn    { 0xffFFB454 };
    inline const juce::Colour danger  { 0xffFF5C6C };

    // Full-window studio background + two extremely soft soap-film auras.
    inline void background (juce::Graphics& g, juce::Rectangle<float> b)
    {
        g.setGradientFill ({ bg1, b.getX(), b.getY(), bg0, b.getX(), b.getBottom(), false });
        g.fillRect (b);
        juce::ColourGradient glow (accent.withAlpha (0.12f), b.getWidth() * 0.85f, -40.0f,
                                   bg1.withAlpha (0.0f), b.getWidth() * 0.4f, b.getHeight() * 0.5f, true);
        g.setGradientFill (glow);
        g.fillRect (b);

        juce::ColourGradient coolGlow (accent2.withAlpha (0.07f), b.getX(), b.getBottom(),
                                       bg0.withAlpha (0.0f), b.getWidth() * 0.55f,
                                       b.getHeight() * 0.35f, true);
        g.setGradientFill (coolGlow);
        g.fillRect (b);

        g.setColour (text.withAlpha (0.018f));
        for (float y = 24.0f; y < b.getBottom(); y += 24.0f)
            for (float x = 24.0f; x < b.getRight(); x += 24.0f)
                g.fillEllipse (x - 0.65f, y - 0.65f, 1.3f, 1.3f);
    }

    // A rounded glass card with a top sheen.
    inline void card (juce::Graphics& g, juce::Rectangle<float> r)
    {
        g.setColour (juce::Colours::black.withAlpha (0.34f));
        g.fillRoundedRectangle (r.translated (0.0f, 2.0f), 6.0f);
        g.setGradientFill ({ panelHi, r.getX(), r.getY(), panel, r.getX(), r.getBottom(), false });
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (line);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
        auto sheen = r.withHeight (r.getHeight() * 0.4f).reduced (1.5f, 1.5f);
        g.setGradientFill ({ juce::Colours::white.withAlpha (0.035f), r.getX(), r.getY(),
                             juce::Colours::white.withAlpha (0.0f), r.getX(), sheen.getBottom(), false });
        g.fillRoundedRectangle (sheen, 5.0f);

        g.setGradientFill ({ accent2.withAlpha (0.75f), r.getX(), r.getY(),
                             accent.withAlpha (0.75f), r.getRight(), r.getY(), false });
        g.fillRoundedRectangle (r.getX() + 1.0f, r.getY() + 1.0f,
                                r.getWidth() - 2.0f, 2.0f, 1.0f);
    }

    // Recessed analytical display used by scopes, response graphs and meters.
    // It is intentionally quieter than `card`: no brand rail, just a calibrated
    // dark well, fine frame and a slight top reflection behind the data.
    inline void displayPanel (juce::Graphics& g, juce::Rectangle<float> r,
                              float radius = 5.0f)
    {
        g.setColour (juce::Colours::black.withAlpha (0.30f));
        g.fillRoundedRectangle (r.translated (0.0f, 1.5f), radius);
        g.setGradientFill ({ bg1.brighter (0.025f), r.getX(), r.getY(),
                             bg0, r.getX(), r.getBottom(), false });
        g.fillRoundedRectangle (r, radius);
        g.setColour (line.withAlpha (0.86f));
        g.drawRoundedRectangle (r.reduced (0.5f), radius, 1.0f);
        g.setColour (juce::Colours::white.withAlpha (0.025f));
        g.fillRoundedRectangle (r.reduced (1.5f).withHeight (2.0f), 1.0f);
    }

    // Modern arc knob: a glowing value arc, a gel cap and a pointer. The arc
    // colour is per-instance so a plugin can tint groups of knobs.
    // The sizes a grid of labelled knobs is built from, so that an editor's
    // window follows from how many knobs it has. A rotary slider is laid out
    // as a label, then the dial, then its value read-out. ArcKnobLNF draws the
    // dial 4 px inside the room it is given, so `dial` of room shows a 36 px
    // dial: the smallest control the app itself allows. An editor that fits
    // its window to its grid cannot squeeze a dial away by gaining a knob.
    namespace knobgrid
    {
        inline constexpr int dial = 44;          // room for the dial
        inline constexpr int label = 14;         // the name above it
        inline constexpr int value = 16;         // the read-out below it
        inline constexpr int rowGap = 12;        // between one row's value and the next row's label
        inline constexpr int cellWidth = 78;     // narrowest column that keeps labels and values readable
        inline constexpr int cellHeight = label + dial + value + rowGap;

        // The height `rows` rows of knobs need.
        inline constexpr int height (int rows) noexcept   { return rows * cellHeight; }
        // The width `columns` columns need.
        inline constexpr int width (int columns) noexcept { return columns * cellWidth; }

        // The height of a button or drop-down that sits among the knobs.
        inline constexpr int control = 36;

        // Where a knob goes in its cell once its name has been taken off the
        // top: the dial and its read-out, leaving the row gap underneath so a
        // value never sits against the next row's label.
        inline juce::Rectangle<int> knobArea (juce::Rectangle<int> underLabel) noexcept
        {
            return underLabel.removeFromTop (dial + value).reduced (4, 0);
        }
    }

    // ── Displays that show what the plug-in is doing ─────────────────────
    // The same colour means the same thing in every display: grey for the
    // sound going in, green for the sound coming out, red for what was taken
    // off, amber for a threshold or other set point.
    inline const juce::Colour before   { 0xff9CA9C1 };
    inline const juce::Colour after    { 0xff5EE08C };
    inline const juce::Colour takenOff { 0xffFF6B7A };
    inline const juce::Colour setPoint { 0xffFFB454 };

    // One entry of a display's key: a swatch and what it stands for. Takes
    // its width off the left of `row`, so entries can be drawn one after
    // another.
    inline void legendKey (juce::Graphics& g, juce::Rectangle<int>& row, juce::Colour colour,
                           const juce::String& name)
    {
        const juce::Font font (juce::FontOptions (10.5f));
        const int width = 10 + 5 + juce::GlyphArrangement::getStringWidthInt (font, name) + 14;
        auto item = row.removeFromLeft (juce::jmin (width, row.getWidth()));
        g.setColour (colour);
        g.fillRoundedRectangle (item.removeFromLeft (10).withSizeKeepingCentre (10, 10).toFloat(), 2.0f);
        g.setColour (dim);
        g.setFont (font);
        g.drawText (name, item.withTrimmedLeft (5), juce::Justification::centredLeft);
    }

    // ── Read-outs with their units ───────────────────────────────────────
    // A dial's read-out says what the number is: "-18.0 dB", "120 ms",
    // "70%", "850 Hz". Call these AFTER the slider's parameter attachment is
    // made: the attachment installs its own text functions, and these extend
    // or replace them.

    // The number as the parameter formats it, then the unit. Give the unit
    // with its leading space where one belongs: " dB", " ms", " s", " st",
    // " ct", ":1", "x".
    inline void showUnit (juce::Slider& slider, const juce::String& unit)
    {
        slider.setTextValueSuffix (unit);
        slider.updateText();
    }

    // An amount (mix, depth, feedback, width...) as a whole percentage:
    // "70%". `fullScale` is the parameter value that reads 100%.
    inline void showAsPercent (juce::Slider& slider, double fullScale = 1.0)
    {
        slider.textFromValueFunction = [fullScale] (double value)
        {
            return juce::String (juce::roundToInt (value / fullScale * 100.0)) + "%";
        };
        slider.valueFromTextFunction = [fullScale] (const juce::String& text)
        {
            return text.retainCharacters ("-0123456789.").getDoubleValue() * fullScale / 100.0;
        };
        slider.setTextValueSuffix ({});
        slider.updateText();
    }

    // A frequency: "850 Hz", "1.25 kHz", "12.0 kHz". `offAt`, if given, is
    // the value that means the filter is doing nothing, shown as "Off".
    inline void showAsFrequency (juce::Slider& slider, double offAt = -1.0)
    {
        slider.textFromValueFunction = [offAt] (double value)
        {
            if (offAt >= 0.0 && std::abs (value - offAt) < 0.5)
                return juce::String ("Off");
            if (value < 1000.0)
                return juce::String (juce::roundToInt (value)) + " Hz";
            return juce::String (value / 1000.0, value < 10000.0 ? 2 : 1) + " kHz";
        };
        slider.valueFromTextFunction = [offAt] (const juce::String& text)
        {
            if (offAt >= 0.0 && text.trim().equalsIgnoreCase ("off"))
                return offAt;
            const double number = text.retainCharacters ("-0123456789.").getDoubleValue();
            return text.containsIgnoreCase ("k") ? number * 1000.0 : number;
        };
        slider.setTextValueSuffix ({});
        slider.updateText();
    }

    // A MIDI note number as its name: "A1", "C3".
    inline void showAsNote (juce::Slider& slider)
    {
        slider.textFromValueFunction = [] (double value)
        {
            return juce::MidiMessage::getMidiNoteName (juce::roundToInt (value), true, true, 3);
        };
        slider.valueFromTextFunction = [] (const juce::String& text)
        {
            const auto trimmed = text.trim();
            if (trimmed.containsOnly ("0123456789"))
                return (double) trimmed.getIntValue();
            static const char* names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            const auto letters = trimmed.retainCharacters ("ABCDEFGabcdefg#").toUpperCase();
            const int octave = trimmed.retainCharacters ("-0123456789").getIntValue();
            for (int i = 0; i < 12; ++i)
                if (letters == names[i])
                    return (double) ((octave + 2) * 12 + i);
            return 60.0;
        };
        slider.setTextValueSuffix ({});
        slider.updateText();
    }

    // ── Controls that do nothing right now ───────────────────────────────
    // A control the current mode ignores is disabled and faded, so it does
    // not look live. Call it whenever the thing it depends on may have
    // changed (a timer or a parameter callback, on the message thread).
    inline void setActive (juce::Component& control, bool active)
    {
        if (control.isEnabled() != active)
        {
            control.setEnabled (active);
            control.setAlpha (active ? 1.0f : 0.55f);
        }
    }

    struct ArcKnobLNF : public juce::LookAndFeel_V4
    {
        juce::Colour arc = accent;

        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h,
                               float pos, float a0, float a1, juce::Slider& slider) override
        {
            // A dial that does nothing right now looks like it: faded.
            const float alive = slider.isEnabled() ? 1.0f : 0.45f;
            auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
            const float r = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
            if (r < 4.0f) return;                       // too small to draw a knob — bail (avoids negative radii)
            const auto c = bounds.getCentre();
            const float ang = a0 + pos * (a1 - a0);
            const float thick = juce::jmax (2.0f, juce::jmin (r * 0.16f, r * 0.5f));
            const float ar = juce::jmax (1.0f, r - thick);   // arc radius, never negative

            juce::Path track;
            track.addCentredArc (c.x, c.y, ar, ar, 0.0f, a0, a1, true);
            g.setColour (panelHi.darker (0.10f));
            g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            juce::Path val;
            val.addCentredArc (c.x, c.y, ar, ar, 0.0f, a0, ang, true);
            g.setColour (arc.withAlpha (0.25f * alive));
            g.strokePath (val, juce::PathStrokeType (thick + 4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (arc.withAlpha (alive));
            g.strokePath (val, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            const float cr = juce::jmax (1.0f, r - thick - 3.0f);
            g.setGradientFill ({ panelHi.brighter (0.07f), c.x, c.y - cr,
                                 bg1.darker (0.04f), c.x, c.y + cr, false });
            g.fillEllipse (c.x - cr, c.y - cr, cr * 2.0f, cr * 2.0f);
            g.setColour (line);
            g.drawEllipse (c.x - cr, c.y - cr, cr * 2.0f, cr * 2.0f, 1.0f);

            g.setColour (juce::Colours::white.withAlpha (0.06f));
            juce::Path capSheen;
            capSheen.addCentredArc (c.x, c.y, cr - 2.0f, cr - 2.0f,
                                    0.0f, 4.0f, 5.35f, true);
            g.strokePath (capSheen, juce::PathStrokeType (1.0f));

            const float px = c.x + std::sin (ang) * (cr - 4.0f);
            const float py = c.y - std::cos (ang) * (cr - 4.0f);
            g.setColour (text.withAlpha (alive));
            g.fillEllipse (px - 2.2f, py - 2.2f, 4.4f, 4.4f);
        }

        juce::Slider::SliderLayout getSliderLayout (juce::Slider& s) override
        {
            return juce::LookAndFeel_V4::getSliderLayout (s);
        }
    };
}
