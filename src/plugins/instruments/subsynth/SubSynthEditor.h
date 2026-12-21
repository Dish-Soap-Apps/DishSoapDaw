#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <map>
#include <vector>
#include <memory>
#include "core/PluginUI.h"
#include "core/ModMatrixUI.h"

namespace dishsoap
{
    // A bespoke, pro-looking editor for the SubSynth. Self-contained (plugins
    // must not depend on the host app's theme): a dark aqua-glass panel with
    // sectioned cards, modern arc knobs, waveform-icon oscillator selectors and
    // live ADSR envelope displays. Wires to the APVTS via attachments.
    class SubSynthEditor : public juce::AudioProcessorEditor
    {
    public:
        SubSynthEditor (juce::AudioProcessor& proc, juce::AudioProcessorValueTreeState& s)
            : AudioProcessorEditor (proc), state (s)
        {
            setLookAndFeel (&lnf);

            addKnob ("detune",  "Detune");
            addKnob ("oscmix",  "Mix");
            addKnob ("sublevel","Sub oscillator");
            addKnob ("noise",   "Noise");
            addKnob ("glide",   "Glide");
            addKnob ("cutoff",  "Cutoff");
            addKnob ("reso",    "Resonance");
            addKnob ("fenvamt", "Envelope amount");
            addKnob ("fatt", "Attack"); addKnob ("fdec", "Decay"); addKnob ("fsus", "Sustain"); addKnob ("frel", "Release");
            addKnob ("aatt", "Attack"); addKnob ("adec", "Decay"); addKnob ("asus", "Sustain"); addKnob ("arel", "Release");
            addKnob ("drive",   "Drive");
            addKnob ("drift",   "Drift");
            addKnob ("chorus",  "Chorus");
            addKnob ("level",   "Level");

            // What each number is, as the voice uses it: Detune in cents,
            // Glide in milliseconds, Cutoff in Hz, envelope times in seconds,
            // and Envelope amount as the octaves a full filter envelope opens the
            // cutoff by (the 0 to 1 parameter is four octaves). The rest are
            // amounts of the whole.
            auto dial = [this] (const char* id) -> juce::Slider& { return *knobs[id].slider; };
            pui::showUnit (dial ("detune"), " ct");
            pui::showUnit (dial ("glide"), " ms");
            pui::showAsFrequency (dial ("cutoff"));
            for (auto* id : { "oscmix", "sublevel", "noise", "reso", "fsus", "asus", "drive", "drift", "chorus", "level" })
                pui::showAsPercent (dial (id));
            for (auto* id : { "fatt", "fdec", "frel", "aatt", "adec", "arel" })
                pui::showUnit (dial (id), " s");
            {
                auto& amount = dial ("fenvamt");
                amount.textFromValueFunction = [] (double value)
                {
                    return juce::String (value * 4.0, 1) + " oct";
                };
                amount.valueFromTextFunction = [] (const juce::String& text)
                {
                    return text.retainCharacters ("-0123456789.").getDoubleValue() / 4.0;
                };
                amount.updateText();
            }
            dial ("oscmix").setTooltip ("Balance between oscillator 1 and oscillator 2.");
            dial ("sublevel").setTooltip ("Level of the sub oscillator, a square wave one octave below the note.");
            dial ("detune").setTooltip ("How far oscillator 2 is tuned away from oscillator 1, in cents.");
            dial ("fenvamt").setTooltip ("How far the filter envelope opens the cutoff, in octaves.");
            dial ("drive").setTooltip ("Pre-filter analog saturation warmth.");
            dial ("drift").setTooltip ("Organic per-voice pitch/filter micro-drift and subtle stereo voice spread.");
            dial ("chorus").setTooltip ("Built-in stereo BBD ensemble chorus for wide lush chords and pads.");

            osc1 = std::make_unique<WaveSelector> (state, "osc1");
            osc2 = std::make_unique<WaveSelector> (state, "osc2");
            addAndMakeVisible (*osc1);
            addAndMakeVisible (*osc2);

            ampEnv = std::make_unique<EnvDisplay> (state, "aatt", "adec", "asus", "arel", accent);
            filEnv = std::make_unique<EnvDisplay> (state, "fatt", "fdec", "fsus", "frel", accent2);
            addAndMakeVisible (*ampEnv);
            addAndMakeVisible (*filEnv);

            modMatrix = std::make_unique<ModMatrixPanel> (state,
                "lfo1shape", "lfo1rate", "lfo2shape", "lfo2rate");
            addAndMakeVisible (*modMatrix);
            // This synth's LFOs feed the matrix and nothing else, so one no
            // route reads does nothing.
            modMatrix->fadeUnroutedLfos();

            setSize (940, 650 + 12 + ModMatrixPanel::preferredHeight - 170);
        }

        ~SubSynthEditor() override { setLookAndFeel (nullptr); }

        // ── Shared Dish Soap palette ──────────────────────────────────────────
        static inline const juce::Colour bg0 { pui::bg0 }, bg1 { pui::bg1 };
        static inline const juce::Colour panel { pui::panel }, panelHi { pui::panelHi }, line { pui::line };
        static inline const juce::Colour text { pui::text }, dim { pui::dim }, faint { pui::faint };
        static inline const juce::Colour accent { pui::accent }, accent2 { pui::accent2 };

        void paint (juce::Graphics& g) override
        {
            auto b = getLocalBounds().toFloat();
            g.setGradientFill ({ bg1, b.getX(), b.getY(), bg0, b.getX(), b.getBottom(), false });
            g.fillRect (b);
            // top-right aqua glow
            juce::ColourGradient glow (accent.withAlpha (0.18f), b.getWidth() * 0.85f, -40.0f,
                                       bg1.withAlpha (0.0f), b.getWidth() * 0.4f, b.getHeight() * 0.5f, true);
            g.setGradientFill (glow); g.fillRect (b);

            // Header.
            g.setColour (accent);
            g.fillEllipse (16.0f, 15.0f, 14.0f, 14.0f);
            g.setColour (bg0);
            g.fillEllipse (20.0f, 19.0f, 5.0f, 5.0f);
            g.setColour (text);
            g.setFont (juce::FontOptions (19.0f).withStyle ("Bold"));
            g.drawText ("SubSynth", 40, 0, 300, 44, juce::Justification::centredLeft);
            g.setColour (faint);
            g.setFont (juce::FontOptions (11.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 SUBTRACTIVE SYNTH"),
                        0, 0, getWidth() - 18, 44, juce::Justification::centredRight);

            // Section cards + headers.
            for (auto& s : sections)
            {
                card (g, s.bounds.toFloat());
                g.setColour (accent.withAlpha (0.9f));
                g.setFont (juce::FontOptions (10.5f).withStyle ("Bold"));
                g.drawText (s.title, s.bounds.getX() + 12, s.bounds.getY() + 8,
                            s.bounds.getWidth() - 24, 14, juce::Justification::centredLeft);
            }

            // Knob labels.
            g.setFont (juce::FontOptions (10.5f));
            for (auto& [id, k] : knobs)
            {
                g.setColour (dim);
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            // Small sub-labels for the osc selectors.
            g.setColour (dim);
            g.drawText ("Oscillator 1", osc1Label, juce::Justification::centredLeft);
            g.drawText ("Oscillator 2", osc2Label, juce::Justification::centredLeft);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            r.removeFromTop (44);
            r.reduce (12, 8);

            auto top = r.removeFromTop (212);
            r.removeFromTop (10);
            auto modC = r.removeFromBottom (ModMatrixPanel::preferredHeight);
            r.removeFromBottom (10);
            auto bottom = r;

            // Top row: Oscillators | Filter | Character & Output.
            auto oscC = top.removeFromLeft (330); top.removeFromLeft (10);
            auto outC = top.removeFromRight (224); top.removeFromRight (10);
            auto filC = top;
            setSection (0, oscC); setSection (1, filC); setSection (2, outC);

            // Bottom row: Amp Env | Filter Env.
            auto ampC = bottom.removeFromLeft (bottom.getWidth() / 2 - 5);
            bottom.removeFromLeft (10);
            auto filEnvC = bottom;
            setSection (3, ampC); setSection (4, filEnvC);

            // ── Oscillators ── (two short, full-width selector rows → landscape icons)
            auto oi = oscC.reduced (12); oi.removeFromTop (22);
            auto r1 = oi.removeFromTop (38);
            osc1Label = r1.removeFromLeft (62);
            osc1->setBounds (r1.reduced (2, 1));
            oi.removeFromTop (6);
            auto r2 = oi.removeFromTop (38);
            osc2Label = r2.removeFromLeft (62);
            osc2->setBounds (r2.reduced (2, 1));
            oi.removeFromTop (8);
            // Five knobs across the oscillator card: the two that shape the
            // pair, then the two that add weight, then glide.
            {
                const int kw = oi.getWidth() / 5;
                placeKnob ("detune",   oi.removeFromLeft (kw));
                placeKnob ("oscmix",   oi.removeFromLeft (kw));
                placeKnob ("sublevel", oi.removeFromLeft (kw));
                placeKnob ("noise",    oi.removeFromLeft (kw));
                placeKnob ("glide",    oi);
            }

            // ── Filter ── (big dials, the name and read-out close to each,
            // the three centred in the card's height)
            constexpr int bigDial = 88;
            auto fi = filC.reduced (12); fi.removeFromTop (22);
            const int bigPad = juce::jmax (0, (fi.getHeight() - (15 + bigDial + 15)) / 2);
            fi.removeFromTop (bigPad);
            const int fkw = fi.getWidth() / 3;
            placeKnob ("cutoff",  fi.removeFromLeft (fkw), bigDial);
            placeKnob ("reso",    fi.removeFromLeft (fkw), bigDial);
            placeKnob ("fenvamt", fi, bigDial);

            // ── Character & Output ── (2x2 grid: Drive, Drift / Chorus, Level)
            auto ou = outC.reduced (10); ou.removeFromTop (20);
            auto row1 = ou.removeFromTop (ou.getHeight() / 2);
            const int okw = row1.getWidth() / 2;
            placeKnob ("drive",  row1.removeFromLeft (okw));
            placeKnob ("drift",  row1);
            placeKnob ("chorus", ou.removeFromLeft (okw));
            placeKnob ("level",  ou);

            // ── Amp Env ── (display on top, ADSR row below)
            auto ae = ampC.reduced (12); ae.removeFromTop (22);
            ampEnv->setBounds (ae.removeFromTop (74).reduced (2));
            ae.removeFromTop (4);
            { const int kw = ae.getWidth() / 4;
              placeKnob ("aatt", ae.removeFromLeft (kw)); placeKnob ("adec", ae.removeFromLeft (kw));
              placeKnob ("asus", ae.removeFromLeft (kw)); placeKnob ("arel", ae); }

            // ── Filter Env ──
            auto fe = filEnvC.reduced (12); fe.removeFromTop (22);
            filEnv->setBounds (fe.removeFromTop (74).reduced (2));
            fe.removeFromTop (4);
            { const int kw = fe.getWidth() / 4;
              placeKnob ("fatt", fe.removeFromLeft (kw)); placeKnob ("fdec", fe.removeFromLeft (kw));
              placeKnob ("fsus", fe.removeFromLeft (kw)); placeKnob ("frel", fe); }

            modMatrix->setBounds (modC);
        }

    private:
        // ── Modern arc-knob LookAndFeel ───────────────────────────────────────
        struct SynthLNF : public juce::LookAndFeel_V4
        {
            void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h,
                                   float pos, float a0, float a1, juce::Slider&) override
            {
                auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
                const float r = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
                const auto c = bounds.getCentre();
                const float ang = a0 + pos * (a1 - a0);
                const float thick = juce::jmax (3.0f, r * 0.16f);

                // Track.
                juce::Path track;
                track.addCentredArc (c.x, c.y, r - thick, r - thick, 0.0f, a0, a1, true);
                g.setColour (panelHi);
                g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                // Value arc with a soft glow.
                juce::Path val;
                val.addCentredArc (c.x, c.y, r - thick, r - thick, 0.0f, a0, ang, true);
                g.setColour (accent.withAlpha (0.25f));
                g.strokePath (val, juce::PathStrokeType (thick + 4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour (accent);
                g.strokePath (val, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

                // Cap.
                const float cr = r - thick - 3.0f;
                g.setGradientFill ({ panelHi, c.x, c.y - cr, bg0, c.x, c.y + cr, false });
                g.fillEllipse (c.x - cr, c.y - cr, cr * 2.0f, cr * 2.0f);
                g.setColour (line);
                g.drawEllipse (c.x - cr, c.y - cr, cr * 2.0f, cr * 2.0f, 1.0f);

                // Pointer.
                const float px = c.x + std::sin (ang) * (cr - 4.0f);
                const float py = c.y - std::cos (ang) * (cr - 4.0f);
                g.setColour (text);
                g.fillEllipse (px - 2.2f, py - 2.2f, 4.4f, 4.4f);
            }
        };

        // ── Waveform-icon oscillator selector (4 shapes) ──────────────────────
        struct WaveSelector : public juce::Component
        {
            WaveSelector (juce::AudioProcessorValueTreeState& s, const juce::String& id)
            {
                hidden.addItemList ({ "Saw", "Square", "Triangle", "Sine" }, 1);
                attach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (s, id, hidden);
                hidden.onChange = [this] { repaint(); };
                addChildComponent (hidden);   // not visible; drives the param
            }

            void mouseDown (const juce::MouseEvent& e) override
            {
                const int idx = juce::jlimit (0, 3, (int) (e.position.x / ((float) getWidth() / 4.0f)));
                hidden.setSelectedItemIndex (idx, juce::sendNotificationSync);
            }

            void paint (juce::Graphics& g) override
            {
                const int sel = juce::jmax (0, hidden.getSelectedItemIndex());
                const float cw = (float) getWidth() / 4.0f;
                for (int i = 0; i < 4; ++i)
                {
                    auto cell = juce::Rectangle<float> ((float) i * cw, 0.0f, cw, (float) getHeight()).reduced (2.0f);
                    const bool on = i == sel;
                    g.setColour (on ? accent.withAlpha (0.18f) : panel);
                    g.fillRoundedRectangle (cell, 5.0f);
                    g.setColour (on ? accent : line);
                    g.drawRoundedRectangle (cell, 5.0f, on ? 1.4f : 1.0f);
                    drawWave (g, i, cell.reduced (6.0f, 8.0f), on ? accent : dim);
                }
            }

            static void drawWave (juce::Graphics& g, int type, juce::Rectangle<float> r, juce::Colour col)
            {
                juce::Path p;
                const float midY = r.getCentreY();
                const int N = 48;
                for (int i = 0; i <= N; ++i)
                {
                    const float ph = (float) i / N;                  // 0..1
                    float v;
                    switch (type)
                    {
                        case 0: v = 1.0f - 2.0f * ph; break;                       // saw
                        case 1: v = ph < 0.5f ? 1.0f : -1.0f; break;              // square
                        case 2: v = ph < 0.5f ? (1.0f - 4.0f * ph) : (4.0f * ph - 3.0f); break;  // triangle
                        default: v = std::sin (ph * juce::MathConstants<float>::twoPi); break;    // sine
                    }
                    const float px = r.getX() + ph * r.getWidth();
                    const float py = midY - v * r.getHeight() * 0.40f;
                    if (i == 0) p.startNewSubPath (px, py); else p.lineTo (px, py);
                }
                g.setColour (col);
                g.strokePath (p, juce::PathStrokeType (1.8f));
            }

            juce::ComboBox hidden;
            std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attach;
        };

        // ── Live ADSR envelope display ────────────────────────────────────────
        struct EnvDisplay : public juce::Component, private juce::Timer
        {
            EnvDisplay (juce::AudioProcessorValueTreeState& s, const char* a, const char* d,
                        const char* su, const char* r, juce::Colour col)
                : atk (s.getRawParameterValue (a)), dec (s.getRawParameterValue (d)),
                  sus (s.getRawParameterValue (su)), rel (s.getRawParameterValue (r)), colour (col)
            { startTimerHz (24); }

            void timerCallback() override { repaint(); }

            void paint (juce::Graphics& g) override
            {
                auto r = getLocalBounds().toFloat().reduced (1.0f);
                pui::displayPanel (g, r, 5.0f);

                auto in = r.reduced (8.0f, 7.0f);
                const float a = atk->load(), d = dec->load(), s = sus->load(), rl = rel->load();
                const float total = juce::jmax (0.2f, a + d + 0.6f + rl);   // 0.6s of "hold" for shape
                const float xA = in.getX() + (a / total) * in.getWidth();
                const float xD = in.getX() + ((a + d) / total) * in.getWidth();
                const float xH = in.getX() + ((a + d + 0.6f) / total) * in.getWidth();
                const float yTop = in.getY(), yBot = in.getBottom();
                const float yS = yBot - s * in.getHeight();

                juce::Path p;
                p.startNewSubPath (in.getX(), yBot);
                p.lineTo (xA, yTop);          // attack
                p.lineTo (xD, yS);            // decay → sustain
                p.lineTo (xH, yS);            // hold
                p.lineTo (in.getRight(), yBot);   // release

                g.setColour (colour.withAlpha (0.16f));
                juce::Path fill = p; fill.lineTo (in.getRight(), yBot); fill.closeSubPath();
                g.fillPath (fill);
                g.setColour (colour);
                g.strokePath (p, juce::PathStrokeType (1.8f));
            }

            std::atomic<float>* atk; std::atomic<float>* dec; std::atomic<float>* sus; std::atomic<float>* rel;
            juce::Colour colour;
        };

        // ── helpers ───────────────────────────────────────────────────────────
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k;
            k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                       juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 15);
            k.slider->setColour (juce::Slider::textBoxTextColourId, dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        // The name, then the dial straight under it (at most `maxDial` of
        // room, never more than the cell allows), then its read-out.
        void placeKnob (const juce::String& id, juce::Rectangle<int> cell, int maxDial = 1000)
        {
            auto it = knobs.find (id);
            if (it == knobs.end()) return;
            // The name may run a little past a narrow cell: its neighbours' are short.
            it->second.labelArea = cell.removeFromTop (15).expanded (6, 0);
            const int room = juce::jmin (maxDial, cell.getWidth() - 8, cell.getHeight() - 15);
            it->second.slider->setBounds (cell.removeFromTop (room + 15).reduced (4, 0));
        }

        struct Section { juce::String title; juce::Rectangle<int> bounds; };
        std::vector<Section> sections {
            { "OSCILLATORS", {} }, { "FILTER", {} }, { "CHARACTER & OUTPUT", {} },
            { "VOLUME ENVELOPE", {} }, { "FILTER ENVELOPE", {} } };
        void setSection (int i, juce::Rectangle<int> r) { sections[(size_t) i].bounds = r; }

        static void card (juce::Graphics& g, juce::Rectangle<float> r)
        {
            g.setGradientFill ({ panelHi, r.getX(), r.getY(), panel, r.getX(), r.getBottom(), false });
            g.fillRoundedRectangle (r, 9.0f);
            g.setColour (line);
            g.drawRoundedRectangle (r, 9.0f, 1.0f);
            // top sheen
            auto sheen = r.withHeight (r.getHeight() * 0.4f).reduced (1.5f, 1.5f);
            g.setGradientFill ({ juce::Colours::white.withAlpha (0.05f), r.getX(), r.getY(),
                                 juce::Colours::white.withAlpha (0.0f), r.getX(), sheen.getBottom(), false });
            g.fillRoundedRectangle (sheen, 8.0f);
        }

        juce::AudioProcessorValueTreeState& state;
        SynthLNF lnf;
        std::map<juce::String, Knob> knobs;
        std::unique_ptr<WaveSelector> osc1, osc2;
        std::unique_ptr<EnvDisplay> ampEnv, filEnv;
        std::unique_ptr<ModMatrixPanel> modMatrix;
        juce::Rectangle<int> osc1Label, osc2Label;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SubSynthEditor)
    };
}
