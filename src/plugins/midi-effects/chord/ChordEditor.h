#pragma once

#include "Chord.h"
#include "core/PluginUI.h"

#include <array>
#include <memory>

namespace dishsoap
{
    class ChordEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
    {
    public:
        explicit ChordEditor (ChordProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            quality.addItemList ({ "Major", "Minor", "Power", "Sus 2", "Sus 4",
                                   "Major 7", "Minor 7", "Dominant 7", "Diminished", "Octaves" }, 1);
            quality.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            quality.setColour (juce::ComboBox::textColourId, pui::text);
            quality.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (quality);
            qualityAttachment = std::make_unique<ComboAttachment> (state, "quality", quality);

            addKnob (inversion, inversionAttachment, "inversion");
            addKnob (spread, spreadAttachment, "spread");
            addKnob (transpose, transposeAttachment, "transpose");
            addKnob (strum, strumAttachment, "strum");
            addKnob (falloff, falloffAttachment, "falloff");

            // What each number is. Transpose moves the whole chord in
            // semitones, Strum is the delay between one voice and the next,
            // Velocity falloff the share of the played velocity each later
            // voice loses. Inversion is a plain step count; Open voicing
            // reads as the voicing it gives.
            pui::showUnit (transpose, " st");
            pui::showUnit (strum, " ms");
            pui::showAsPercent (falloff);
            spread.textFromValueFunction = [] (double value)
            {
                const int steps = juce::roundToInt (value);
                return juce::String (steps <= 0 ? "Closed" : steps == 1 ? "Open" : "Wide");
            };
            spread.valueFromTextFunction = [] (const juce::String& text)
            {
                if (text.containsIgnoreCase ("wide")) return 2.0;
                if (text.containsIgnoreCase ("open")) return 1.0;
                if (text.containsIgnoreCase ("close")) return 0.0;
                return (double) text.getIntValue();
            };
            spread.updateText();

            quality.setTooltip ("The kind of chord each played note becomes.");
            inversion.setTooltip ("How many of the chord's lowest notes move up an octave.");
            spread.setTooltip ("Closed keeps the chord tight. Open moves its second note up an octave; "
                               "Wide moves it up two octaves and, in a four-note chord, the third note up one. "
                               "A two-note chord stays as it is.");
            transpose.setTooltip ("Moves the whole chord up or down, in semitones.");
            strum.setTooltip ("Delay between one voice of the chord and the next; negative plays them top down.");
            falloff.setTooltip ("How much softer each later voice of the chord is, as a share of the played velocity.");
            setSize (760, 420);
            startTimerHz (30);
        }

        ~ChordEditor() override
        {
            stopTimer();
            setLookAndFeel (nullptr);
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent2); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0); g.fillEllipse (20.0f, 16.0f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Chord", 38, 0, 260, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 MIDI"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlCard.toFloat());
            card (g, displayCard.toFloat());
            drawHeading (g, controlCard, "VOICING");
            drawHeading (g, displayCard, "NOTES PLAYED IN AND NOTES SENT OUT");
            drawChordDisplay (g, displayArea);

            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Chord", qualityLabel, juce::Justification::centredLeft);
            constexpr const char* names[] = { "Inversion", "Open voicing", "Transpose", "Strum", "Velocity falloff" };
            for (size_t i = 0; i < knobLabels.size(); ++i)
                g.drawText (names[i], knobLabels[i], juce::Justification::centred);
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlCard = body.removeFromLeft (270); body.removeFromLeft (12); displayCard = body;
            auto controls = controlCard.reduced (12); controls.removeFromTop (25);
            qualityLabel = controls.removeFromTop (14);
            quality.setBounds (controls.removeFromTop (36));
            controls.removeFromTop (16);
            // Each cell: the name, the dial straight under it, its read-out
            // straight under that; the rows share out what height is left.
            std::array<juce::Slider*, 5> sliders { &inversion, &spread, &transpose, &strum, &falloff };
            const int cellW = controls.getWidth() / 3;
            const int cellH = controls.getHeight() / 2;
            const int dialRoom = juce::jmin (66, cellW - 8, cellH - 15 - 15 - 12);
            for (size_t i = 0; i < sliders.size(); ++i)
            {
                auto cell = juce::Rectangle<int> (controls.getX() + (int) (i % 3) * cellW,
                                                  controls.getY() + (int) (i / 3) * cellH,
                                                  cellW, cellH);
                knobLabels[i] = cell.removeFromTop (15);
                sliders[i]->setBounds (cell.removeFromTop (dialRoom + 15).reduced (4, 0));
            }
            auto display = displayCard.reduced (12); display.removeFromTop (25);
            displayArea = display;
        }

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

        void addKnob (juce::Slider& slider, std::unique_ptr<SliderAttachment>& attachment,
                      const juce::String& parameter)
        {
            slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 15);
            slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
            slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (slider);
            attachment = std::make_unique<SliderAttachment> (state, parameter, slider);
        }

        static void drawHeading (juce::Graphics& g, juce::Rectangle<int> card,
                                 const juce::String& text)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (text, card.getX() + 12, card.getY() + 7, card.getWidth() - 24, 12,
                        juce::Justification::centredLeft);
        }

        // ── The display ──────────────────────────────────────────────────────
        // A five-octave keyboard with two lanes over it: the keys held coming
        // in ("before" grey) and the notes this plug-in is sounding going out
        // ("after" green), each as a bar over its key whose height is its
        // velocity. All of it is the processor's own state, so a released
        // chord clears and a strum is seen arriving voice by voice.
        static constexpr int keyboardSpan = 60;   // semitones shown

        static bool isBlackKey (int note) noexcept
        {
            const int pitchClass = note % 12;
            return pitchClass == 1 || pitchClass == 3 || pitchClass == 6 || pitchClass == 8 || pitchClass == 10;
        }

        // Where a note's key is centred, in white-key widths from the left of
        // the keyboard. A black key sits on the line between two white keys.
        float keyCentre (int note) const noexcept
        {
            static constexpr float inOctave[] { 0.5f, 1.0f, 1.5f, 2.0f, 2.5f, 3.5f, 4.0f, 4.5f, 5.0f, 5.5f, 6.0f, 6.5f };
            const int offset = note - keyboardLow;
            const int octave = offset >= 0 ? offset / 12 : -((11 - offset) / 12);
            return (float) (octave * 7) + inOctave[((offset % 12) + 12) % 12];
        }

        static bool keyHeld (const std::array<std::uint64_t, 2>& keys, int note) noexcept
        {
            return (keys[(size_t) (note >> 6)] >> (note & 63) & 1u) != 0;
        }

        static juce::String noteNames (const std::array<std::uint64_t, 2>& keys)
        {
            juce::String names;
            int listed = 0;
            for (int note = 0; note < 128; ++note)
                if (keyHeld (keys, note))
                {
                    if (++listed > 8) { names << " ..."; break; }
                    names << (names.isEmpty() ? "" : " ") << juce::MidiMessage::getMidiNoteName (note, true, true, 3);
                }
            return names;
        }

        void drawChordDisplay (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            displayPanel (g, area.toFloat(), 6.0f);
            g.saveState();
            g.reduceClipRegion (area);

            const std::array<std::uint64_t, 2> played { proc.uiPlayedKeys[0].load (std::memory_order_relaxed),
                                                        proc.uiPlayedKeys[1].load (std::memory_order_relaxed) };
            const std::array<std::uint64_t, 2> sent { proc.uiSentKeys[0].load (std::memory_order_relaxed),
                                                      proc.uiSentKeys[1].load (std::memory_order_relaxed) };
            const bool anyPlayed = (played[0] | played[1]) != 0, anySent = (sent[0] | sent[1]) != 0;

            // Keep the notes in view: the keyboard moves by whole octaves.
            int lowest = 128, highest = -1;
            for (int note = 0; note < 128; ++note)
                if (keyHeld (played, note) || keyHeld (sent, note))
                {
                    lowest = juce::jmin (lowest, note);
                    highest = juce::jmax (highest, note);
                }
            if (highest >= 0)
            {
                if (highest >= keyboardLow + keyboardSpan)
                    keyboardLow = ((highest - keyboardSpan + 12) / 12) * 12;
                if (lowest < keyboardLow)
                    keyboardLow = (lowest / 12) * 12;
                keyboardLow = juce::jlimit (0, 72, keyboardLow);
            }

            auto inner = area.reduced (10, 8);

            // The key, and the notes by name.
            auto legend = inner.removeFromTop (16);
            legendKey (g, legend, before, "Played");
            legendKey (g, legend, after, "Sent");
            g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
            if (anyPlayed || anySent)
            {
                g.setColour (text);
                g.drawText (noteNames (played) + juce::String::fromUTF8 ("  \xE2\x86\x92  ") + noteNames (sent),
                            legend, juce::Justification::centredRight, true);
            }
            else if (const int count = juce::jlimit (0, 6, proc.uiVoiceCount.load (std::memory_order_relaxed)); count > 0)
            {
                // Nothing held: the last chord is named, not shown as if it still sounded.
                juce::String last;
                for (int voice = 0; voice < count; ++voice)
                    last << " " << juce::MidiMessage::getMidiNoteName (
                                proc.uiNotes[(size_t) voice].load (std::memory_order_relaxed), true, true, 3);
                g.setColour (faint);
                g.drawText ("Last chord: "
                                + juce::MidiMessage::getMidiNoteName (proc.uiRoot.load (std::memory_order_relaxed), true, true, 3)
                                + juce::String::fromUTF8 ("  \xE2\x86\x92 ") + last,
                            legend, juce::Justification::centredRight, true);
            }
            inner.removeFromTop (4);

            auto octaveNames = inner.removeFromBottom (14);
            auto keyboard = inner.removeFromBottom (50);
            inner.removeFromBottom (4);
            auto sentLane = inner.removeFromBottom (inner.getHeight() / 2);
            auto playedLane = inner.withTrimmedBottom (4);

            const int scaleWidth = 28;   // the velocity scale's numbers
            const float keysLeft = (float) keyboard.getX() + (float) scaleWidth;
            const float whiteWidth = ((float) keyboard.getRight() - keysLeft) / 35.0f;
            const auto xOf = [&] (int note) { return keysLeft + keyCentre (note) * whiteWidth; };
            const auto inView = [this] (int note) { return note >= keyboardLow && note < keyboardLow + keyboardSpan; };

            // One lane: its name, a velocity scale, and a bar over each key.
            const auto lane = [&] (juce::Rectangle<int> bounds, const char* name, juce::Colour colour,
                                   const std::array<std::uint64_t, 2>& keys,
                                   const std::array<std::atomic<std::uint8_t>, 128>& velocities,
                                   const char* idleHint)
            {
                auto plot = bounds.withTrimmedLeft (scaleWidth).withTrimmedTop (15).toFloat();
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.setColour (dim);
                g.drawText (name, bounds.getX() + scaleWidth, bounds.getY(), bounds.getWidth() - scaleWidth, 13,
                            juce::Justification::centredLeft, false);
                g.setFont (juce::FontOptions (10.0f));
                for (const int velocity : { 127, 64, 0 })
                {
                    const float y = plot.getBottom() - (float) velocity / 127.0f * plot.getHeight();
                    g.setColour (line.withAlpha (velocity == 0 ? 0.8f : 0.4f));
                    g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
                    g.setColour (faint);
                    g.drawText (juce::String (velocity), bounds.getX(), (int) y - 6, scaleWidth - 5, 12,
                                juce::Justification::centredRight, false);
                }

                bool below = false, above = false, any = false;
                for (int note = 0; note < 128; ++note)
                {
                    if (! keyHeld (keys, note)) continue;
                    any = true;
                    if (! inView (note)) { (note < keyboardLow ? below : above) = true; continue; }
                    const float velocity = (float) juce::jlimit (1, 127, (int) velocities[(size_t) note].load (std::memory_order_relaxed));
                    const float height = juce::jmax (3.0f, velocity / 127.0f * plot.getHeight());
                    // Narrow enough that two notes a semitone apart stay two bars.
                    const float barWidth = juce::jlimit (3.0f, 7.0f, whiteWidth * 0.5f - 0.8f);
                    const juce::Rectangle<float> bar (xOf (note) - barWidth * 0.5f, plot.getBottom() - height, barWidth, height);
                    g.setColour (colour.withAlpha (0.92f));
                    g.fillRoundedRectangle (bar, 2.0f);
                }
                // A held note off either end of the keyboard is pointed to.
                g.setColour (colour);
                g.setFont (juce::FontOptions (11.0f).withStyle ("Bold"));
                if (below) g.drawText ("<", (int) plot.getX() + 2, (int) plot.getCentreY() - 7, 12, 14, juce::Justification::centred, false);
                if (above) g.drawText (">", (int) plot.getRight() - 14, (int) plot.getCentreY() - 7, 12, 14, juce::Justification::centred, false);
                if (! any)
                {
                    g.setColour (faint); g.setFont (juce::FontOptions (11.0f));
                    g.drawText (idleHint, plot.toNearestInt(), juce::Justification::centred, false);
                }
            };
            lane (playedLane, "PLAYED IN  (bar height = velocity)", before, played, proc.uiPlayedVelocity,
                  "Hold a note");
            lane (sentLane, "SENT OUT  (bar height = velocity)", after, sent, proc.uiSentVelocity,
                  anyPlayed ? "" : "The chord it becomes shows here while it sounds");

            // The keyboard: white keys, then black keys over them. A key
            // that is held or sounding is tinted with its lane's colour.
            const auto keyTop = (float) keyboard.getY();
            const auto keyHeight = (float) keyboard.getHeight();
            const auto tint = [&] (int note, juce::Colour plain)
            {
                if (keyHeld (sent, note))   return plain.interpolatedWith (after, 0.75f);
                if (keyHeld (played, note)) return plain.interpolatedWith (before, 0.75f);
                return plain;
            };
            for (int note = keyboardLow; note < keyboardLow + keyboardSpan && note < 128; ++note)
            {
                if (isBlackKey (note)) continue;
                const juce::Rectangle<float> key (xOf (note) - whiteWidth * 0.5f, keyTop, whiteWidth - 1.0f, keyHeight);
                g.setColour (tint (note, juce::Colour (0xffD6DBE8)));
                g.fillRoundedRectangle (key, 1.5f);
            }
            for (int note = keyboardLow; note < keyboardLow + keyboardSpan && note < 128; ++note)
            {
                if (! isBlackKey (note)) continue;
                const juce::Rectangle<float> key (xOf (note) - whiteWidth * 0.3f, keyTop, whiteWidth * 0.6f, keyHeight * 0.6f);
                g.setColour (tint (note, juce::Colour (0xff07090E)));
                g.fillRoundedRectangle (key, 1.5f);
                g.setColour (juce::Colour (0xff07090E));
                g.drawRoundedRectangle (key, 1.5f, 1.0f);
            }

            // Which octave each C is.
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
            for (int note = keyboardLow; note < keyboardLow + keyboardSpan && note < 128; note += 12)
                g.drawText (juce::MidiMessage::getMidiNoteName (note, true, true, 3),
                            (int) (xOf (note) - whiteWidth * 0.5f), octaveNames.getY() + 1, 34, 12,
                            juce::Justification::centredLeft, false);
            g.restoreState();
        }

        void timerCallback() override { repaint (displayArea); }

        ChordProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        juce::ComboBox quality;
        juce::Slider inversion, spread, transpose, strum, falloff;
        std::unique_ptr<ComboAttachment> qualityAttachment;
        std::unique_ptr<SliderAttachment> inversionAttachment, spreadAttachment, transposeAttachment,
                                           strumAttachment, falloffAttachment;
        juce::Rectangle<int> controlCard, displayCard, displayArea, qualityLabel;
        std::array<juce::Rectangle<int>, 5> knobLabels {};
        int keyboardLow = 36;   // the display keyboard's lowest note, always a C

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChordEditor)
    };
}
