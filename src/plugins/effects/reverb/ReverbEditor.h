#pragma once

#include "Reverb.h"
#include "core/PluginUI.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual reverb. Left: Pre-delay / Size / Decay / Damping / Low cut / Modulation /
    // Width / Mix + Freeze. Right: the DECAY view. The curve is calculated from
    // the settings: the pre-delay gap, then a tail that takes the Decay time to
    // fall 60 dB (flat when frozen). Beside it a meter of the sound itself, in
    // dB: what is left of the dry sound, and what the reverb adds, so the tail
    // can be watched dying away after the dry sound has stopped.
    class ReverbEditor : public juce::AudioProcessorEditor,
                         private juce::Timer
    {
    public:
        explicit ReverbEditor (ReverbProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            freezeButton.setButtonText ("FREEZE");
            freezeButton.setClickingTogglesState (true);
            freezeButton.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            freezeButton.setColour (juce::TextButton::buttonOnColourId, pui::accent2);
            freezeButton.setColour (juce::TextButton::textColourOffId, pui::dim);
            freezeButton.setColour (juce::TextButton::textColourOnId, pui::bg0);
            addAndMakeVisible (freezeButton);
            freezeAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "freeze", freezeButton);

            const char* ids[8]    = { "predelay", "size", "decay", "damping", "lowcut", "mod", "width", "mix" };
            const char* labels[8] = { "Pre-delay", "Size", "Decay", "Damping", "Low cut", "Modulation", "Width", "Mix" };
            for (int i = 0; i < 8; ++i) addKnob (ids[i], labels[i]);

            // Read-outs with their units (after the attachments are made).
            pui::showUnit (dial ("predelay"), " ms");
            pui::showAsPercent (dial ("size"));
            pui::showAsPercent (dial ("mod"));
            pui::showAsPercent (dial ("width"));
            pui::showAsPercent (dial ("mix"));

            // Decay as the time the tail takes to fall 60 dB, the way the
            // reverb sets it (shared/dsp/FdnReverb.h): 0.2 s to 12 s.
            auto& decay = dial ("decay");
            decay.textFromValueFunction = [] (double value)
            {
                const double seconds = 0.2 * std::pow (60.0, value);
                return juce::String (seconds, seconds < 1.0 ? 2 : 1) + " s";
            };
            decay.valueFromTextFunction = [] (const juce::String& text)
            {
                const double seconds = juce::jlimit (0.2, 12.0, text.retainCharacters ("0123456789.").getDoubleValue());
                return std::log (seconds / 0.2) / std::log (60.0);
            };
            decay.updateText();

            // Damping as the frequency the tail is rolled off above, from
            // the same place: 12 kHz (open) down to 1.5 kHz (dark).
            auto& damping = dial ("damping");
            damping.textFromValueFunction = [] (double value)
            {
                const double hz = 12000.0 * std::pow (1500.0 / 12000.0, value);
                return juce::String (hz / 1000.0, hz < 10000.0 ? 2 : 1) + " kHz";
            };
            damping.valueFromTextFunction = [] (const juce::String& text)
            {
                double hz = text.retainCharacters ("0123456789.").getDoubleValue();
                if (text.containsIgnoreCase ("k") || hz < 100.0) hz *= 1000.0;
                hz = juce::jlimit (1500.0, 12000.0, hz);
                return std::log (hz / 12000.0) / std::log (1500.0 / 12000.0);
            };
            damping.updateText();

            // The low cut is switched out at 24 Hz and below.
            auto& lowcut = dial ("lowcut");
            pui::showAsFrequency (lowcut, 20.0);
            lowcut.textFromValueFunction = [] (double value)
            {
                return value <= 24.0 ? juce::String ("Off") : juce::String (juce::roundToInt (value)) + " Hz";
            };
            lowcut.updateText();

            dial ("predelay").setTooltip ("The gap between the dry sound and the start of the reverb.");
            dial ("size").setTooltip ("How big the room sounds.");
            lowcut.setTooltip ("Takes the lows out of the reverb so it does not muddy the bass. Off at the far left.");
            dial ("mod").setTooltip ("Slow movement inside the tail, which smooths out metallic ringing.");
            dial ("width").setTooltip ("How wide the reverb spreads across left and right.");
            dial ("mix").setTooltip ("How much reverb is heard against the dry sound.");
            decay.setTooltip ("How long the tail takes to die away. Used when FREEZE is off.");
            damping.setTooltip ("Where the tail loses its highs as it dies away. Used when FREEZE is off.");
            updateActive();

            setSize (720, 370);
            startTimerHz (30);
        }
        ~ReverbEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Reverb", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 SPACE"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, tailCard.toFloat());
            head (g, controlsCard, "SETTINGS");
            head (g, tailCard, "TAIL AND LEVELS");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }

            paintTail (g, tailCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (360); body.removeFromLeft (12);
            tailCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            auto frRow = cc.removeFromBottom (pui::knobgrid::control); cc.removeFromBottom (6);
            freezeButton.setBounds (frRow.reduced (90, 0));

            // Two rows of four: the name sits right on top of its dial and the
            // read-out right under it, with the row gap below.
            const juce::String order[8] = { "predelay", "size", "decay", "damping", "lowcut", "mod", "width", "mix" };
            const int cw = cc.getWidth() / 4, chh = cc.getHeight() / 2;
            for (int i = 0; i < 8; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % 4) * cw, cc.getY() + (i / 4) * chh, cw, chh);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                k.slider->setBounds (cell.withTrimmedBottom (pui::knobgrid::rowGap).reduced (4, 0));
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // A frozen tail goes round without loss: the decay and the damping
        // are both skipped.
        void updateActive()
        {
            const bool decaying = raw ("freeze") < 0.5f;
            pui::setActive (dial ("decay"), decaying);
            pui::setActive (dial ("damping"), decaying);
        }

        void paintTail (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            // What the colours mean: the calculated picture on the first row,
            // the meter of the sound itself on the second.
            auto legend = area.removeFromTop (16);
            auto meterLegend = area.removeFromTop (16);
            area.removeFromTop (4);
            const float predelayAlpha = 0.8f;
            legendKey (g, legend, accent, "Calculated tail");
            legendKey (g, legend, setPoint.withAlpha (predelayAlpha), "Pre-delay");
            legendKey (g, meterLegend, before, "Dry");
            legendKey (g, meterLegend, after, "Reverb");
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("levels now, on the meter", meterLegend, juce::Justification::centredLeft);

            paintMeter (g, area.removeFromRight (60));

            auto r = area.toFloat();
            displayPanel (g, r);

            const float decay = raw ("decay");
            const float predelayS = raw ("predelay") * 0.001f;
            const bool  frozen = raw ("freeze") > 0.5f;
            // The time the tail takes to fall 60 dB, as the reverb itself
            // sets it (shared/dsp/FdnReverb.h): 0.2 s to 12 s.
            const float rt = 0.2f * std::pow (60.0f, decay);
            // The time axis steps (1, 2, 4, 8, 16 s) instead of following the
            // decay, so a longer tail looks longer.
            float windowS = 1.0f;
            while (windowS < (frozen ? 2.0f : rt) * 1.1f && windowS < 16.0f)
                windowS *= 2.0f;
            const float tau = rt / 6.91f;      // 60 dB is e^-6.91

            const float baseY = r.getBottom() - 4.0f, topY = r.getY() + 6.0f, fullH = baseY - topY;
            g.setColour (line.withAlpha (0.4f)); g.drawHorizontalLine ((int) baseY, r.getX(), r.getRight());
            auto X = [&] (float s) { return r.getX() + s / windowS * r.getWidth(); };

            // Pre-delay marker.
            g.setColour (setPoint.withAlpha (predelayAlpha));
            g.drawVerticalLine ((int) X (predelayS), topY, baseY);
            // A tick every second, and the length of the axis at its end.
            g.setColour (line.withAlpha (0.55f));
            for (float second = 1.0f; second < windowS; second += 1.0f)
                g.drawVerticalLine ((int) X (second), baseY - 5.0f, baseY);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String ((int) windowS) + " s", (int) r.getRight() - 44, (int) baseY - 16, 34, 11,
                        juce::Justification::right);

            // Idealised tail envelope.
            juce::Path env; env.startNewSubPath (r.getX(), baseY);
            for (float x = r.getX(); x <= r.getRight(); x += 2.0f)
            {
                const float t = (x - r.getX()) / r.getWidth() * windowS;
                float e = 0.0f;
                if (t >= predelayS)
                {
                    const float td = t - predelayS;
                    const float attack = juce::jmin (1.0f, td / 0.012f);      // ~12 ms build
                    e = frozen ? 0.82f * attack : attack * std::exp (-td / tau);
                }
                env.lineTo (x, baseY - e * fullH);
            }
            env.lineTo (r.getRight(), baseY); env.closeSubPath();
            g.setColour (accent.withAlpha (0.18f)); g.fillPath (env);
            g.setColour (accent); g.strokePath (env, juce::PathStrokeType (1.8f));

            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText (frozen ? juce::String ("Frozen") : "Decay " + juce::String (rt, 1) + " s",
                        (int) r.getRight() - 124, (int) r.getY() + 3, 110, 12, juce::Justification::right);
        }

        // The two parts of the output, as levels on a dB scale: grey is what
        // Mix leaves of the dry sound, green is what the reverb adds. With the
        // dry sound stopped, the green bar falling is the tail itself.
        void paintMeter (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            area.removeFromLeft (6);
            auto labels = area.removeFromLeft (30);
            auto m = area.toFloat();
            displayPanel (g, m, 3.0f);

            static constexpr float floorDb = -60.0f;
            const auto y = [&m] (float db)
            {
                return m.getY() + 7.0f + juce::jlimit (0.0f, -floorDb, -db) / -floorDb * (m.getHeight() - 14.0f);
            };

            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= (int) floorDb; db -= 20)
            {
                g.setColour (line.withAlpha (db == 0 ? 0.8f : 0.45f));
                g.drawHorizontalLine ((int) y ((float) db), m.getX() + 1.0f, m.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (db == 0 ? juce::String ("0 dB") : juce::String (db), labels.getX(), (int) y ((float) db) - 6,
                            labels.getWidth() - 3, 12, juce::Justification::centredRight);
            }

            const auto bar = [&] (int index, float gain, juce::Colour colour)
            {
                const float top = y (juce::Decibels::gainToDecibels (gain, -100.0f));
                const float height = y (floorDb) - top;
                if (height < 0.5f)
                    return;
                g.setColour (colour);
                g.fillRoundedRectangle (m.getX() + 3.0f + (float) index * 10.0f, top, 8.0f, height, 1.5f);
            };
            bar (0, proc.uiDryLevel.load (std::memory_order_relaxed), before);
            bar (1, proc.uiWetLevel.load (std::memory_order_relaxed), after);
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
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 74, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        ReverbProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::TextButton freezeButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> freezeAttach;
        juce::Rectangle<int> controlsCard, tailCard;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbEditor)
    };
}
