#pragma once

#include "DrumSynth.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    // DrumSynth editor: one card per voice (kick / snare / hats / tom / clap /
    // click) plus a master card. Each card header is a pad: pressing it plays
    // the drum, and says so. The pad carries the MIDI notes that play that
    // drum and a lamp that lights when it fires (from a press or from MIDI).
    // The hats have two pads, closed and open, because they are two voices.
    class DrumSynthEditor : public juce::AudioProcessorEditor,
                            public juce::TooltipClient,
                            private juce::Timer
    {
    public:
        explicit DrumSynthEditor (DrumSynthProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.apvts)
        {
            setLookAndFeel (&lnf);

            // A pad is { name, the MIDI notes that play it, the note a press
            // plays, its trigger counter in the processor, tooltip }. The
            // notes are the processor's own map (DrumSynthProcessor::triggerNote).
            cards.push_back ({ "KICK",  { { "", "35  36", 36, 0, "Press to hear the kick", {} } },
                               { "kicktune", "kickpunch", "kickdecay", "kickclick", "kickdrive", "kicklevel", "kickpan" },
                               { "Tune", "Punch", "Decay", "Click", "Drive", "Level", "Pan" }, {} });
            cards.push_back ({ "SNARE", { { "", "38  40", 38, 1, "Press to hear the snare", {} } },
                               { "snaretune", "snaresnap", "snaretone", "snaredecay", "snarelevel", "snarepan" },
                               { "Tune", "Snap", "Tone", "Decay", "Level", "Pan" }, {} });
            cards.push_back ({ "HATS",  { { "Closed", "42  44", 42, 2, "Press to hear the closed hat", {} },
                                          { "Open", "46   cymbals 49 51 55 57 59", 46, 3,
                                            "Press to hear the open hat. The cymbal notes play it too, ringing twice as long", {} } },
                               { "hattune", "hatmetal", "chdecay", "ohdecay", "chlevel", "ohlevel", "hatpan" },
                               { "Tune", "Metal", "Closed decay", "Open decay", "Closed level", "Open level", "Pan" }, {} });
            cards.push_back ({ "TOM",   { { "", "41 43 low   45 47 mid   48 50 high", 45, 4, "Press to hear the mid tom", {} } },
                               { "tomtune", "tombend", "tomdecay", "tomlevel", "tompan" },
                               { "Tune", "Bend", "Decay", "Level", "Pan" }, {} });
            cards.push_back ({ "CLAP",  { { "", "39", 39, 5, "Press to hear the clap", {} } },
                               { "claptone", "clapspread", "clapdecay", "claplevel", "clappan" },
                               { "Tone", "Spread", "Decay", "Level", "Pan" }, {} });
            cards.push_back ({ "CLICK", { { "", "33  37", 37, 6, "Press to hear the click", {} } },
                               { "clicktune", "clickdecay", "clicklevel", "clickpan" },
                               { "Tune", "Decay", "Level", "Pan" }, {} });
            cards.push_back ({ "OUTPUT", {},
                               { "velsens", "drive", "level" },
                               { "Velocity", "Drive", "Level" }, {} });

            for (auto& c : cards)
                for (auto* id : c.ids)
                    addKnob (id);

            knobs["hattune"].slider->setTooltip ("Pitch of both hats, in semitones up or down from their normal tuning");
            knobs["hatmetal"].slider->setTooltip ("How metallic and clangy the hats sound");
            knobs["velsens"].slider->setTooltip ("Velocity sensitivity: how much softer gentle hits play. 0% plays every hit at full level");

            for (auto& n : lastTrig) n = 0;
            setSize (940, 452 + 3 * (headHeight - 26));
            startTimerHz (30);
        }

        ~DrumSynthEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void timerCallback() override
        {
            bool dirty = false;
            for (int v = 0; v < 7; ++v)
            {
                const int c = proc.uiTrig[v].load (std::memory_order_relaxed);
                if (c != lastTrig[v]) { lastTrig[v] = c; flash[v] = 1.0f; dirty = true; }
                if (flash[v] > 0.01f) { flash[v] *= 0.82f; dirty = true; }
                else flash[v] = 0.0f;
            }
            if (dirty) repaint();
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());

            // Header, matching the family style.
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("DrumSynth", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText ("SYNTHESIZED DRUMS  |  The numbers on a card are the MIDI notes that play it. "
                        "Its lamp lights when it plays.",
                        150, 0, getWidth() - 166, 36, juce::Justification::centredRight);

            for (auto& c : cards)
            {
                card (g, c.bounds.toFloat());

                // Card head: the title, then its pad or pads.
                const juce::Font titleFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                const juce::Font plainFont (juce::FontOptions (10.0f));
                g.setColour (accent.withAlpha (0.9f));
                g.setFont (titleFont);
                g.drawText (c.title, c.bounds.getX() + 12, c.bounds.getY(),
                            c.bounds.getWidth() - 24, headHeight, juce::Justification::centredLeft);
                const int titleEnd = c.bounds.getX() + 12
                                   + juce::GlyphArrangement::getStringWidthInt (titleFont, c.title) + 12;

                // "Press to hear" where every pad of the card has room for
                // it beside its notes, otherwise the shorter "Hear".
                const auto textWidth = [] (const juce::Font& font, const juce::String& words)
                {
                    return juce::GlyphArrangement::getStringWidthInt (font, words);
                };
                const auto nameWidth = [&] (const Pad& pad)
                {
                    return pad.name.isEmpty() ? 0 : textWidth (titleFont, pad.name) + 10;
                };
                juce::String hintWords ("Press to hear");
                for (size_t pi = 0; pi < c.pads.size(); ++pi)
                {
                    const auto& pad = c.pads[pi];
                    const int start = pi == 0 ? titleEnd : pad.area.getX() + 10;
                    const int room = pad.area.getRight() - 14 - 14 - 8 - (13 + textWidth (plainFont, "Press to hear") + 4) - 8 - start;
                    if (room < nameWidth (pad) + textWidth (plainFont, pad.notes))
                        hintWords = "Hear";
                }
                const int hintWidth = 13 + textWidth (plainFont, hintWords) + 4;

                for (size_t pi = 0; pi < c.pads.size(); ++pi)
                {
                    const auto& pad = c.pads[pi];
                    auto row = pad.area;
                    if (pi == 0)
                        row.setLeft (titleEnd);
                    else
                    {
                        // A second pad starts at a divider.
                        g.setColour (line);
                        g.drawVerticalLine (row.getX(), (float) row.getY() + 8.0f, (float) row.getBottom() - 8.0f);
                        row.removeFromLeft (10);
                    }

                    // From the right: the lamp, then what a press does.
                    const float fl = flash[pad.voice];
                    row.removeFromRight (14);
                    const auto dot = row.removeFromRight (14).withSizeKeepingCentre (14, 14).toFloat();
                    if (fl > 0.0f)
                    {
                        g.setColour (accent.withAlpha (fl * 0.55f));
                        g.fillEllipse (dot.expanded (3.0f + 4.0f * fl));
                    }
                    g.setColour (fl > 0.0f ? accent2.interpolatedWith (accent, 1.0f - fl)
                                           : panelHi.brighter (0.25f));
                    g.fillEllipse (dot);
                    g.setColour (line);
                    g.drawEllipse (dot, 1.0f);

                    row.removeFromRight (8);
                    auto hint = row.removeFromRight (hintWidth);
                    juce::Path play;
                    const float py = (float) hint.getCentreY(), px = (float) hint.getX();
                    play.addTriangle (px, py - 4.5f, px, py + 4.5f, px + 8.0f, py);
                    g.setColour (dim);
                    g.fillPath (play);
                    g.setFont (plainFont);
                    g.drawText (hintWords, hint.withTrimmedLeft (13), juce::Justification::centredLeft);
                    row.removeFromRight (8);

                    // The pad's name, if the card has more than one, then its notes.
                    if (pad.name.isNotEmpty())
                    {
                        g.setColour (text.withAlpha (0.9f));
                        g.setFont (titleFont);
                        g.drawText (pad.name, row.removeFromLeft (juce::jmin (row.getWidth(), nameWidth (pad))),
                                    juce::Justification::centredLeft);
                    }
                    g.setColour (dim);
                    g.setFont (plainFont);
                    g.drawText (pad.notes, row, juce::Justification::centredLeft);
                }

                for (auto* id : c.ids)
                {
                    auto& k = knobs[id];
                    g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                    g.drawText (k.label, k.labelArea, juce::Justification::centred);
                }
            }
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (36); body.reduce (12, 10);
            const int gap = 10;
            const int rowH = (body.getHeight() - 2 * gap) / 3;

            // Rows: (kick, snare) / (hats, tom) / (clap, click, out) — widths
            // proportional to knob count so every knob cell is the same size.
            layoutRow (body.removeFromTop (rowH), { 0, 1 }, gap);
            body.removeFromTop (gap);
            layoutRow (body.removeFromTop (rowH), { 2, 3 }, gap);
            body.removeFromTop (gap);
            layoutRow (body, { 4, 5, 6 }, gap);
        }

        // Pressing the head of a drum's card auditions it, so the head is a
        // full-size control.
        static constexpr int headHeight = pui::knobgrid::control;

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (const auto* pad = padAt (e.getPosition()))
                proc.preview (pad->note);
        }

        // What a press on the pad under the pointer does.
        juce::String getTooltip() override
        {
            if (const auto* pad = padAt (getMouseXYRelative()))
                return pad->tip;
            return {};
        }

    private:
        // A pressable part of a card's head.
        struct Pad
        {
            juce::String name;        // shown only where a card has two pads
            juce::String notes;       // the MIDI notes that play this voice
            int note = 36;            // the note a press plays
            int voice = 0;            // uiTrig index for the lamp
            juce::String tip;
            juce::Rectangle<int> area;
        };

        struct Card
        {
            juce::String title;
            std::vector<Pad> pads;    // none for the master card
            std::vector<const char*> ids;
            std::vector<const char*> labels;
            juce::Rectangle<int> bounds;
        };

        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        const Pad* padAt (juce::Point<int> position) const
        {
            for (auto& c : cards)
                for (auto& pad : c.pads)
                    if (pad.area.contains (position))
                        return &pad;
            return nullptr;
        }

        void addKnob (const juce::String& id)
        {
            Knob k;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                       juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 62, 13);   // room for the unit; the narrowest dial is 63 wide
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            showUnits (id, *k.slider);
            knobs[id] = std::move (k);
        }

        // What each read-out's number is, as the voices use it. Called once
        // the attachment exists, since that installs the plain number.
        static void showUnits (const juce::String& id, juce::Slider& slider)
        {
            if (id.endsWith ("level"))                          pui::showUnit (slider, " dB");
            else if (id.endsWith ("decay"))                     pui::showUnit (slider, " s");
            else if (id == "hattune")                           showRatioAsSemitones (slider);  // a ratio of the bank's pitch
            else if (id == "snaretone" || id == "claptone" || id == "clicktune")
                                                                pui::showAsFrequency (slider);  // these reach the kHz range
            else if (id.endsWith ("tune"))                      pui::showUnit (slider, " Hz");  // drum pitches, to 0.1 Hz
            else if (id.endsWith ("pan"))                       showAsPan (slider);
            else                                                pui::showAsPercent (slider);
        }

        // A pitch ratio as the semitones it moves the pitch: "+3.5 st",
        // "0.0 st". Only the read-out changes; the parameter stays a ratio.
        static void showRatioAsSemitones (juce::Slider& slider)
        {
            slider.textFromValueFunction = [] (double ratio)
            {
                const double semitones = 12.0 * std::log2 (juce::jmax (1.0e-6, ratio));
                const double shown = std::round (semitones * 10.0) / 10.0;
                return (shown > 0.0 ? "+" : "") + juce::String (shown == 0.0 ? 0.0 : shown, 1) + " st";
            };
            slider.valueFromTextFunction = [] (const juce::String& text)
            {
                return std::pow (2.0, text.retainCharacters ("-0123456789.").getDoubleValue() / 12.0);
            };
            slider.setTextValueSuffix ({});
            slider.updateText();
        }

        // A pan position: "L40", "C", "R40".
        static void showAsPan (juce::Slider& slider)
        {
            slider.textFromValueFunction = [] (double value)
            {
                const int amount = juce::roundToInt (std::abs (value) * 100.0);
                if (amount == 0) return juce::String ("C");
                return juce::String (value < 0.0 ? "L" : "R") + juce::String (amount);
            };
            slider.valueFromTextFunction = [] (const juce::String& text)
            {
                const double number = text.retainCharacters ("-0123456789.").getDoubleValue();
                if (text.containsIgnoreCase ("l")) return -std::abs (number) / 100.0;
                if (text.containsIgnoreCase ("r")) return std::abs (number) / 100.0;
                if (text.containsIgnoreCase ("c")) return 0.0;
                return std::abs (number) > 1.0 ? number / 100.0 : number;
            };
            slider.setTextValueSuffix ({});
            slider.updateText();
        }

        void layoutRow (juce::Rectangle<int> row, std::initializer_list<int> which, int gap)
        {
            int units = 0;
            for (int ci : which) units += (int) cards[(size_t) ci].ids.size();
            const int gaps = ((int) which.size() - 1) * gap;
            const float unitW = (float) (row.getWidth() - gaps) / (float) juce::jmax (1, units);

            int i = 0;
            for (int ci : which)
            {
                auto& c = cards[(size_t) ci];
                const int w = (int) std::round (unitW * (float) c.ids.size());
                c.bounds = (i == (int) which.size() - 1) ? row : row.removeFromLeft (w);
                row.removeFromLeft (gap);

                // The head is the pad; two pads share it, the first taking
                // the title's side.
                auto head = c.bounds.withHeight (headHeight);
                if (c.pads.size() == 1)
                    c.pads[0].area = head;
                else if (c.pads.size() == 2)
                {
                    c.pads[0].area = head.removeFromLeft (head.getWidth() * 45 / 100);
                    c.pads[1].area = head;
                }

                auto cc = c.bounds.reduced (8);
                cc.removeFromTop (headHeight - 8);   // head
                const int kw = cc.getWidth() / (int) c.ids.size();
                for (size_t ki = 0; ki < c.ids.size(); ++ki)
                {
                    auto cell = juce::Rectangle<int> (cc.getX() + (int) ki * kw, cc.getY(), kw, cc.getHeight());
                    auto& k = knobs[c.ids[ki]];
                    k.label = c.labels[ki];
                    k.labelArea = cell.removeFromTop (13);
                    k.slider->setBounds (cell.reduced (2));
                }
                ++i;
            }
        }

        DrumSynthProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::vector<Card> cards;
        std::map<juce::String, Knob> knobs;
        int   lastTrig[7] { };
        float flash[7] { };

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrumSynthEditor)
    };
}
