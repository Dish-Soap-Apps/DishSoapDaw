#pragma once

#include "Radio.h"
#include "core/PluginUI.h"
#include <array>
#include <cmath>
#include <map>

namespace dishsoap
{
    class RadioEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
    {
    public:
        explicit RadioEditor (RadioProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            modelBox.addItemList ({ "AM Broadcast", "FM Broadcast", "CB", "Walkie-Talkie",
                                    "Shortwave", "Intercom", "Custom" }, 1);
            modelBox.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            modelBox.setColour (juce::ComboBox::textColourId, pui::text);
            modelBox.setColour (juce::ComboBox::outlineColourId, pui::line);
            modelBox.setTooltip ("Choose the radio receiver/channel architecture");
            addAndMakeVisible (modelBox);
            modelAttach = std::make_unique<BoxAttachment> (state, "model", modelBox);

            const std::array<std::pair<const char*, const char*>, 13> controls {{
                { "low", "Low Cut" }, { "high", "High Cut" }, { "drive", "Drive" },
                { "comp", "Compression" }, { "noise", "Noise" }, { "static", "Static" },
                { "hum", "Hum" }, { "flutter", "Flutter" }, { "tuning", "Tuning" },
                { "distance", "Distance" }, { "squelch", "Squelch" },
                { "mix", "Mix" }, { "output", "Output" }
            }};
            for (const auto& [id, label] : controls) addKnob (id, label);

            // Read-outs say what their number is.
            pui::showAsFrequency (*knobs["low"].slider);
            pui::showAsFrequency (*knobs["high"].slider);
            for (const auto* id : { "drive", "comp", "noise", "static", "hum", "flutter",
                                    "tuning", "distance", "mix" })
                pui::showAsPercent (*knobs[id].slider);
            pui::showUnit (*knobs["output"].slider, " dB");
            {
                // Squelch is the level the signal must reach to be let through:
                // off at zero, then from -72 dB up to -27 dB.
                auto& squelch = *knobs["squelch"].slider;
                squelch.textFromValueFunction = [] (double value)
                {
                    return value <= 0.001 ? juce::String ("Off")
                                          : juce::String (juce::roundToInt (-72.0 + value * 45.0)) + " dB";
                };
                squelch.valueFromTextFunction = [] (const juce::String& text)
                {
                    if (! text.containsAnyOf ("0123456789")) return 0.0;
                    const double db = -std::abs (text.retainCharacters ("-0123456789.").getDoubleValue());
                    return juce::jlimit (0.0, 1.0, (db + 72.0) / 45.0);
                };
                squelch.setTextValueSuffix ({});
                squelch.updateText();
            }
            setSize (880, 468);
            startTimerHz (30);
        }

        ~RadioEditor() override
        {
            stopTimer();
            setLookAndFeel (nullptr);
        }

        void timerCallback() override { repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0); g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Radio", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 TRANSMISSION"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, scopeCard.toFloat());
            head (g, controlsCard, "RADIO MODEL AND SOUND");
            head (g, scopeCard, "WAVEFORM AND SIGNAL STRENGTH");
            for (auto& [id, knob] : knobs)
            {
                juce::ignoreUnused (id);
                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Model", modelLabel, juce::Justification::centredLeft);
            paintScope (g, scopeCard.reduced (12).withTrimmedTop (16));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (450); body.removeFromLeft (12);
            scopeCard = body;

            // Five columns, three rows. The model drop-down takes the first two
            // cells of the top row, with its caption where a knob's name goes,
            // so every cell is used and nothing hangs alone on a last row.
            auto controls = controlsCard.reduced (10); controls.removeFromTop (20);
            const juce::String order[] { "low", "high", "tuning",
                                          "drive", "comp", "noise", "static", "hum",
                                          "flutter", "distance", "squelch", "mix", "output" };
            const int columns = 5;
            const int cellW = controls.getWidth() / columns;
            const int cellH = controls.getHeight() / 3;
            auto cellAt = [&] (int slot)
            {
                return juce::Rectangle<int> (controls.getX() + (slot % columns) * cellW,
                                             controls.getY() + (slot / columns) * cellH, cellW, cellH);
            };
            {
                auto cell = cellAt (0).getUnion (cellAt (1)).reduced (4, 0);
                cell.removeFromBottom (pui::knobgrid::rowGap);
                // Caption and box together, centred on the row's dials.
                auto block = cell.withSizeKeepingCentre (cell.getWidth(), pui::knobgrid::label + pui::knobgrid::control)
                                 .translated (0, pui::knobgrid::label / 2 - pui::knobgrid::value / 2);
                modelLabel = block.removeFromTop (pui::knobgrid::label);
                modelBox.setBounds (block);
            }
            for (int i = 0; i < 13; ++i)
            {
                auto cell = cellAt (i + 2);
                auto& knob = knobs[order[i]];
                knob.labelArea = cell.removeFromTop (pui::knobgrid::label);
                cell.removeFromBottom (pui::knobgrid::rowGap);
                knob.slider->setBounds (cell.reduced (3, 0));
            }
        }

    private:
        using BoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        struct Knob
        {
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<SliderAttachment> attachment;
            juce::String label;
            juce::Rectangle<int> labelArea;
        };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob knob;
            knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (
                juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, pui::knobgrid::value);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId,
                                    juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId,
                                    juce::Colours::transparentBlack);
            knob.slider->setTooltip (label + " radio-channel control");
            addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<SliderAttachment> (state, id, *knob.slider);
            knobs[id] = std::move (knob);
        }

        void head (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& title)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (title, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        // The oscilloscope: the waveform going in (grey) and coming out
        // (green) over the same few milliseconds, each division up or down a
        // third of full scale. Nothing on it moves unless the sound does.
        // Under it, the receiver's signal-strength meter on a 0 to 10 scale
        // (the level arriving, less what Distance takes), the model, and
        // whether anything is being received.
        void paintScope (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            const juce::Colour brass (0xff8C6B38), phosphor (0xff7CFF8A), amber (0xffE8B35A);
            auto cabinet = area.toFloat();
            g.setGradientFill ({ juce::Colour (0xff5B4328), cabinet.getX(), cabinet.getY(),
                                 juce::Colour (0xff211A13), cabinet.getRight(), cabinet.getBottom(), false });
            g.fillRoundedRectangle (cabinet, 8.0f);
            g.setColour (brass.withAlpha (0.8f)); g.drawRoundedRectangle (cabinet, 8.0f, 1.2f);

            auto screen = area.reduced (14, 16);
            screen.removeFromBottom (62);
            auto sr = screen.toFloat();
            g.setColour (juce::Colour (0xff020A05)); g.fillRoundedRectangle (sr, 18.0f);
            g.setColour (juce::Colour (0xff29462C)); g.drawRoundedRectangle (sr, 18.0f, 2.0f);

            // Eight divisions up the screen: three of them are full scale.
            const float centre = (float) screen.getCentreY();
            const float division = (float) screen.getHeight() / 8.0f;
            const float fullScale = division * 3.0f;

            g.saveState();
            g.reduceClipRegion (screen);
            g.setColour (phosphor.withAlpha (0.10f));
            for (int i = 1; i < 10; ++i)
                g.drawVerticalLine (screen.getX() + i * screen.getWidth() / 10,
                                    (float) screen.getY(), (float) screen.getBottom());
            for (int i = 1; i < 8; ++i)
                g.drawHorizontalLine ((int) ((float) screen.getY() + (float) i * division),
                                      (float) screen.getX(), (float) screen.getRight());
            g.setColour (phosphor.withAlpha (0.18f));
            g.drawHorizontalLine ((int) centre, (float) screen.getX(), (float) screen.getRight());
            g.drawVerticalLine (screen.getCentreX(), (float) screen.getY(), (float) screen.getBottom());
            // The two full-scale lines, named at the left.
            g.setFont (juce::FontOptions (10.0f));
            for (int sign : { 1, -1 })
            {
                const float y = centre - (float) sign * fullScale;
                g.setColour (phosphor.withAlpha (0.26f));
                g.drawHorizontalLine ((int) y, (float) screen.getX(), (float) screen.getRight());
                g.setColour (dim);
                g.drawText (sign > 0 ? "+1" : "-1", screen.getX() + 8, (int) y - (sign > 0 ? 14 : -2), 24, 12,
                            juce::Justification::centredLeft);
            }

            const int n = RadioProcessor::scopeN;
            const int w = proc.scopeWrite.load (std::memory_order_acquire);
            auto makeTrace = [&] (bool output)
            {
                juce::Path path;
                for (int i = 0; i < n; ++i)
                {
                    const int index = (w + i) % n;
                    const float sample = (output ? proc.scopeOut[(size_t) index]
                                                 : proc.scopeIn[(size_t) index])
                                                   .load (std::memory_order_relaxed);
                    const float x = (float) screen.getX()
                        + (float) i / (float) (n - 1) * (float) screen.getWidth();
                    const float y = centre - juce::jlimit (-1.1f, 1.1f, sample) * fullScale;
                    if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
                }
                return path;
            };
            g.setColour (before.withAlpha (0.8f));
            g.strokePath (makeTrace (false), juce::PathStrokeType (1.1f));
            const auto outputTrace = makeTrace (true);
            for (int glow = 7; glow >= 2; --glow)
            {
                g.setColour (after.withAlpha (0.012f * (float) (8 - glow)));
                g.strokePath (outputTrace, juce::PathStrokeType ((float) glow));
            }
            g.setColour (after.withAlpha (0.94f));
            g.strokePath (outputTrace, juce::PathStrokeType (1.6f));

            juce::ColourGradient glass (juce::Colours::white.withAlpha (0.07f), sr.getX(), sr.getY(),
                                        juce::Colours::transparentBlack, sr.getCentreX(), sr.getCentreY(), true);
            g.setGradientFill (glass); g.fillRoundedRectangle (sr.reduced (2.0f), 16.0f);
            g.restoreState();

            // The key, across the top of the screen where the traces never reach.
            auto keyRow = screen.reduced (16, 0).withTrimmedTop (5).removeFromTop (16);
            legendKey (g, keyRow, before, "Input");
            legendKey (g, keyRow, after, "Output");
            double rate = getAudioProcessor()->getSampleRate();
            if (rate <= 0.0) rate = 48000.0;
            const juce::String window (1000.0 * (double) n / rate, 1);
            const juce::String scaleNote = juce::String::fromUTF8 ("\xC2\xB1" "1 = full scale");
            const juce::Font captionFont (juce::FontOptions (10.0f));
            for (const auto& caption : { window + " ms across, " + scaleNote, window + " ms, " + scaleNote,
                                         window + " ms" })
                if (juce::GlyphArrangement::getStringWidthInt (captionFont, caption) <= keyRow.getWidth())
                {
                    g.setColour (dim); g.setFont (captionFont);
                    g.drawText (caption, keyRow, juce::Justification::centredRight);
                    break;
                }

            // Under the screen: the signal-strength meter, then the model and the status.
            juce::Rectangle<int> panel (area.getX() + 18, screen.getBottom() + 6, area.getWidth() - 36, 62);
            const float signal = juce::jlimit (0.0f, 1.0f,
                proc.uiSignal.load (std::memory_order_relaxed));
            auto caption = panel.removeFromTop (13);
            g.setColour (amber); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("SIGNAL STRENGTH", caption, juce::Justification::centredLeft);
            g.drawText (juce::String (signal * 10.0f, 1), caption, juce::Justification::centredRight);
            panel.removeFromTop (2);
            auto meter = panel.removeFromTop (14);
            g.setColour (juce::Colour (0xff15120D)); g.fillRoundedRectangle (meter.toFloat(), 3.0f);
            for (int i = 0; i <= 10; ++i)
            {
                const int x = juce::jlimit (meter.getX() + 1, meter.getRight() - 2,
                                            meter.getX() + i * meter.getWidth() / 10);
                g.setColour (brass.withAlpha (0.5f));
                g.drawVerticalLine (x, (float) meter.getY() + 2.0f,
                                    (float) meter.getY() + (i % 5 == 0 ? 10.0f : 7.0f));
            }
            const float needleX = juce::jlimit ((float) meter.getX() + 1.0f, (float) meter.getRight() - 1.0f,
                                                (float) meter.getX() + signal * (float) meter.getWidth());
            g.setColour (phosphor);
            g.drawLine (needleX, (float) meter.getY(), needleX, (float) meter.getBottom(), 2.0f);
            auto numbers = panel.removeFromTop (12);
            g.setColour (amber.withAlpha (0.85f)); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("0", numbers, juce::Justification::centredLeft);
            g.drawText ("5", numbers, juce::Justification::centred);
            g.drawText ("10", numbers, juce::Justification::centredRight);
            panel.removeFromTop (3);

            auto readout = panel.removeFromTop (16);
            const int model = juce::jlimit (0, 6,
                (int) state.getRawParameterValue ("model")->load());
            static const char* modelNames[] { "AM", "FM", "CB", "WALKIE-TALKIE", "SHORTWAVE", "INTERCOM", "CUSTOM" };
            g.setColour (amber); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (modelNames[model], readout.removeFromLeft (110), juce::Justification::centredLeft);
            // Squelch shut, something arriving, or nothing arriving at all.
            const bool squelched = proc.uiSquelched.load (std::memory_order_relaxed);
            const bool arriving = signal > 0.003f;
            g.setColour (squelched ? danger : (arriving ? after : dim));
            g.drawText (squelched ? "SQUELCHED: BELOW SQUELCH LEVEL" : (arriving ? "RECEIVING" : "NO SIGNAL"),
                        readout, juce::Justification::centredRight);
        }

        RadioProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox modelBox;
        std::unique_ptr<BoxAttachment> modelAttach;
        juce::Rectangle<int> controlsCard, scopeCard, modelLabel;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RadioEditor)
    };
}
