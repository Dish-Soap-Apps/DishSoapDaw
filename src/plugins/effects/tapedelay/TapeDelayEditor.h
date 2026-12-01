#pragma once

#include "TapeDelay.h"
#include "core/PluginUI.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual tape delay. Left: Sync / Note length / Playback heads, then Time /
    // Feedback / Tone / Wow / Flutter / Drive / Hiss / Mix. Right: tape reels that turn only while
    // sound is on the tape (faster for a shorter echo time), the echo time and a
    // labelled read-out of how far wow and flutter are pulling it; under that,
    // what one hit comes out as: the hit and its echoes in dB against time.
    class TapeDelayEditor : public juce::AudioProcessorEditor,
                            private juce::Timer
    {
    public:
        explicit TapeDelayEditor (TapeDelayProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            for (auto* c : { &divisionBox, &headsBox })
            {
                c->setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                c->setColour (juce::ComboBox::textColourId, pui::text);
                c->setColour (juce::ComboBox::outlineColourId, pui::line);
                addAndMakeVisible (*c);
            }
            divisionBox.addItemList ({ "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16", "1/16T" }, 1);
            headsBox.addItemList ({ "1 Head", "2 Heads", "3 Heads" }, 1);
            divAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "division", divisionBox);
            headsAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "heads", headsBox);

            syncButton.setButtonText ("SYNC");
            syncButton.setClickingTogglesState (true);
            syncButton.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            syncButton.setColour (juce::TextButton::buttonOnColourId, pui::accent);
            syncButton.setColour (juce::TextButton::textColourOffId, pui::dim);
            syncButton.setColour (juce::TextButton::textColourOnId, pui::bg0);
            addAndMakeVisible (syncButton);
            syncAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "sync", syncButton);

            const char* ids[8]    = { "time", "feedback", "tone", "wow", "flutter", "drive", "age", "mix" };
            const char* labels[8] = { "Time", "Feedback", "Tone", "Wow", "Flutter", "Drive", "Hiss", "Mix" };
            for (int i = 0; i < 8; ++i) addKnob (ids[i], labels[i]);

            // Read-outs with their units (after the attachments are made).
            pui::showUnit (dial ("time"), " ms");
            pui::showAsPercent (dial ("feedback"));
            pui::showAsFrequency (dial ("tone"));
            for (auto* id : { "wow", "flutter", "drive", "age", "mix" })
                pui::showAsPercent (dial (id));

            dial ("time").setTooltip ("Time between echoes. Used when SYNC is off.");
            divisionBox.setTooltip ("Note length between echoes. Used when SYNC is on.");
            syncButton.setTooltip ("On: the echoes follow the song's tempo at the note length beside it. Off: the Time dial sets the gap.");
            headsBox.setTooltip ("How many playback heads read the tape. With more than one, extra echoes fall evenly between the main ones.");
            dial ("feedback").setTooltip ("How much of each echo goes round the tape again, so how long the echoes go on.");
            dial ("tone").setTooltip ("The echoes lose treble above this frequency, so later echoes get darker.");
            dial ("wow").setTooltip ("Slow wavering of the echo time, as from an uneven tape speed.");
            dial ("flutter").setTooltip ("Fast wavering of the echo time, as from a worn tape transport.");
            dial ("drive").setTooltip ("How hard the sound is recorded onto the tape: more gives a warmer, rounder saturation.");
            dial ("age").setTooltip ("Tape hiss: the soft noise of old tape, recorded with the sound, so it fades away with the echoes.");
            updateActive();

            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (24 + controlsWidth + 12 + 336, 36 + 20 + 20 + 18 + 14 + pui::knobgrid::control + 8 + pui::knobgrid::height (gridRows));
            startTimerHz (24);
        }
        ~TapeDelayEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); advanceReels(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Tape Delay", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 ECHO"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, tapeCard.toFloat());
            head (g, controlsCard, "ECHOES AND TAPE");
            head (g, tapeCard, "TAPE, AND THE ECHOES OF ONE HIT");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            // What the button and each drop-down choose.
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Tempo", syncCaption, juce::Justification::centredLeft);
            g.drawText ("Note length", divisionCaption, juce::Justification::centredLeft);
            g.drawText ("Playback heads", headsCaption, juce::Justification::centredLeft);

            paintTape (g, tapeCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (controlsWidth); body.removeFromLeft (12);
            tapeCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            auto captions = cc.removeFromTop (14);
            auto row = cc.removeFromTop (pui::knobgrid::control); cc.removeFromTop (8);
            const int third = row.getWidth() / 3;
            syncCaption = captions.removeFromLeft (third).reduced (4, 0);
            divisionCaption = captions.removeFromLeft (third).reduced (4, 0);
            headsCaption = captions.reduced (4, 0);
            syncButton.setBounds (row.removeFromLeft (third).reduced (2, 0));
            divisionBox.setBounds (row.removeFromLeft (third).reduced (2, 0));
            headsBox.setBounds (row.reduced (2, 0));

            const juce::String order[8] = { "time", "feedback", "tone", "wow", "flutter", "drive", "age", "mix" };
            const int cw = cc.getWidth() / gridColumns, chh = cc.getHeight() / gridRows;
            for (int i = 0; i < 8; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % gridColumns) * cw, cc.getY() + (i / gridColumns) * chh, cw, chh);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // The echo time comes from Time or from the Division, never both.
        void updateActive()
        {
            const bool synced = raw ("sync") > 0.5f;
            pui::setActive (dial ("time"), ! synced);
            pui::setActive (divisionBox, synced);
        }

        void drawReel (juce::Graphics& g, float cx, float cy, float rad, float phase)
        {
            using namespace pui;
            g.setColour (panelHi); g.fillEllipse (cx - rad, cy - rad, rad * 2, rad * 2);
            g.setColour (line); g.drawEllipse (cx - rad, cy - rad, rad * 2, rad * 2, 1.0f);
            g.setColour (accent.withAlpha (0.7f));
            for (int s = 0; s < 3; ++s)
            {
                const float a = phase + (float) s * juce::MathConstants<float>::twoPi / 3.0f;
                g.drawLine (cx, cy, cx + std::sin (a) * rad * 0.8f, cy - std::cos (a) * rad * 0.8f, 1.6f);
            }
            g.setColour (dim); g.fillEllipse (cx - 2.5f, cy - 2.5f, 5.0f, 5.0f);
        }

        // The reels turn only while there is sound on the tape (input, or
        // echoes still dying away), and faster the shorter the echo time, as
        // a tape machine's echo gets shorter when its tape runs faster.
        void advanceReels()
        {
            const int blocks = proc.uiBlocks.load (std::memory_order_relaxed);
            const bool processing = blocks != lastBlocks;
            lastBlocks = blocks;
            tapeMoving = processing && proc.uiTapeActivity.load (std::memory_order_relaxed) > 0.001f;
            if (! tapeMoving)
                return;
            const float timeMs = juce::jmax (5.0f, proc.uiTimeMs.load (std::memory_order_relaxed));
            const float turnsPerSecond = juce::jlimit (0.08f, 2.5f, 150.0f / timeMs);
            reelPhase += juce::MathConstants<float>::twoPi * turnsPerSecond / 24.0f;      // the timer runs at 24 Hz
            // Ten turns of this reel are thirteen whole turns of the other (which runs 1.3 times as fast).
            const float wrap = 10.0f * juce::MathConstants<float>::twoPi;
            if (reelPhase > wrap) reelPhase -= wrap;
        }

        static constexpr float echoTopDb = 3.0f, echoBottomDb = -48.0f;

        void paintTape (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            const float timeMs = proc.uiTimeMs.load (std::memory_order_relaxed);

            // ── The tape: reels, echo time and how far wow and flutter are
            //    pulling that time right now ──────────────────────────────────
            auto tapeArea = area.removeFromTop (58);
            area.removeFromTop (4);
            const auto tr = tapeArea.toFloat();
            displayPanel (g, tr);
            const float rad = 22.0f;
            drawReel (g, tr.getX() + rad + 7.0f, tr.getCentreY(), rad, reelPhase);
            drawReel (g, tr.getRight() - rad - 7.0f, tr.getCentreY(), rad, reelPhase * 1.3f);

            auto middle = tapeArea.reduced (60, 4);
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Echo time " + juce::String (juce::roundToInt (timeMs)) + " ms",
                        middle.removeFromTop (14), juce::Justification::centred);

            // Wow and flutter pull on the echo time only while the tape is
            // carrying sound; at rest the read-out rests too.
            const bool wobbling = tapeMoving && (raw ("wow") > 0.0005f || raw ("flutter") > 0.0005f);
            const float driftMs = wobbling ? proc.uiWobbleMs.load (std::memory_order_relaxed) : 0.0f;
            constexpr float driftRangeMs = 8.0f;        // Wow reaches 6 ms and Flutter 1.8 ms, each way
            auto track = middle.removeFromTop (20).toFloat().reduced (22.0f, 0.0f);
            const float trackY = track.getCentreY();
            g.setColour (line);
            g.drawLine (track.getX(), trackY, track.getRight(), trackY, 2.0f);
            g.drawLine (track.getCentreX(), trackY - 5.0f, track.getCentreX(), trackY + 5.0f, 1.0f);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("-8", (int) track.getX() - 22, (int) trackY - 6, 19, 12, juce::Justification::centredRight);
            g.drawText ("+8", (int) track.getRight() + 3, (int) trackY - 6, 19, 12, juce::Justification::centredLeft);
            const float dotX = track.getCentreX()
                             + juce::jlimit (-1.0f, 1.0f, driftMs / driftRangeMs) * track.getWidth() * 0.5f;
            g.setColour (wobbling ? accent2 : faint);
            g.fillEllipse (dotX - 4.0f, trackY - 4.0f, 8.0f, 8.0f);
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText (wobbling ? "Wow + flutter now " + juce::String (driftMs >= 0.0f ? "+" : "") + juce::String (driftMs, 1) + " ms"
                                 : tapeMoving ? juce::String ("Wow + flutter off") : juce::String ("Tape at rest"),
                        middle.removeFromTop (14), juce::Justification::centred);

            // ── What one hit comes out as: the dry hit, then each echo, on a
            //    dB scale against time ─────────────────────────────────────────
            auto legend = area.removeFromTop (16);
            area.removeFromTop (2);
            auto footer = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (26);
            footer.removeFromLeft (26);
            const auto r = area.toFloat();
            displayPanel (g, r);

            static constexpr float span = echoTopDb - echoBottomDb;
            const auto y = [&r] (float db)
            {
                return r.getY() + (echoTopDb - juce::jlimit (echoBottomDb, echoTopDb, db)) / span * r.getHeight();
            };
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= -36; db -= 12)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) y ((float) db), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(), (int) y ((float) db) - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }

            const float fb  = raw ("feedback");
            const float mix = raw ("mix");
            const int   heads = juce::jlimit (1, 3, (int) raw ("heads") + 1);
            const float windowMs = juce::jmax (timeMs * 6.0f, 1.0f);
            const float x0 = r.getX() + 8.0f, plotW = r.getWidth() - 16.0f;
            auto X = [&] (float ms) { return x0 + ms / windowMs * plotW; };
            const auto bar = [&] (float ms, float gain, juce::Colour colour)
            {
                const float db = juce::Decibels::gainToDecibels (gain, -100.0f);
                if (db <= echoBottomDb) return;
                const float topY = y (db);
                g.setColour (colour);
                g.fillRoundedRectangle (X (ms) - 2.0f, topY, 4.0f, r.getBottom() - 1.0f - topY, 1.5f);
            };

            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            // The hit itself, as much of it as Mix lets through.
            bar (0.0f, 1.0f - mix, before);
            // Each head plays the hit once per pass round the loop; every pass
            // comes back Feedback times as loud, and the heads share the echo level.
            for (int rep = 0; rep < 6; ++rep)
                for (int hh = 1; hh <= heads; ++hh)
                {
                    const float ms = ((float) rep + (float) hh / (float) heads) * timeMs;
                    if (ms > windowMs + 0.5f) continue;
                    bar (ms, mix * std::pow (fb, (float) rep) / (float) heads,
                         after.withAlpha (hh == heads ? 1.0f : 0.65f));
                }
            g.restoreState();

            // The time axis, marked every two echo times.
            g.setColour (faint);
            g.setFont (juce::FontOptions (10.0f));
            for (int k = 0; k <= 6; k += 2)
            {
                const int ms = juce::roundToInt ((float) k * timeMs);
                const int tx = (int) X ((float) k * timeMs);
                if (k == 0)      g.drawText ("0", tx - 4, footer.getY() + 1, 30, 12, juce::Justification::centredLeft);
                else if (k == 6) g.drawText (juce::String (ms) + " ms", tx - 60, footer.getY() + 1, 66, 12, juce::Justification::centredRight);
                else             g.drawText (juce::String (ms), tx - 24, footer.getY() + 1, 48, 12, juce::Justification::centred);
            }

            // What the colours mean.
            g.drawText ("dB", legend.removeFromLeft (26).withTrimmedRight (4), juce::Justification::centredRight);
            legendKey (g, legend, before, "The hit");
            legendKey (g, legend, after, "Its echoes");
        }

        void head (juce::Graphics& g, juce::Rectangle<int> c, const juce::String& t)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (t, c.getX() + 12, c.getY() + 7, c.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        struct Knob { std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label; juce::Rectangle<int> labelArea; };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        TapeDelayProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox divisionBox, headsBox;
        juce::TextButton syncButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> divAttach, headsAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> syncAttach;
        juce::Rectangle<int> controlsCard, tapeCard, syncCaption, divisionCaption, headsCaption;
        float reelPhase = 0.0f;
        int   lastBlocks = 0;
        bool  tapeMoving = false;

        // The knob grid, and the width of the card that holds it.
        static constexpr int gridColumns = 4, gridRows = 2;
        static constexpr int controlsWidth = 20 + pui::knobgrid::width (gridColumns) + 16;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TapeDelayEditor)
    };
}
