#pragma once

#include "Vocoder.h"
#include "core/PluginUI.h"
#include <array>
#include <memory>
#include <vector>

namespace dishsoap
{
    class VocoderEditor : public juce::AudioProcessorEditor,
                          private juce::Timer
    {
    public:
        explicit VocoderEditor (VocoderProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.state())
        {
            setLookAndFeel (&lnf);
            addChoice (sourceBox, sourceAttachment, "source", { "Internal synth", "External sidechain" },
                       "Choose the built-in MIDI/drone carrier or a key-track sidechain");
            addChoice (bandsBox, bandsAttachment, "bands", { "8 bands", "12 bands", "16 bands", "24 bands" },
                       "More bands improve speech detail; fewer bands sound more robotic");
            addChoice (waveBox, waveAttachment, "wave", { "Saw", "Pulse", "Saw + pulse" },
                       "Internal carrier waveform");

            const std::array<std::array<const char*, 2>, 14> controls {{
                {{ "low", "Lowest band" }}, {{ "high", "Highest band" }}, {{ "attack", "Attack" }},
                {{ "release", "Release" }}, {{ "formant", "Formant" }},
                {{ "bandwidth", "Band focus" }}, {{ "tilt", "Tilt" }},
                {{ "consonants", "Consonants" }}, {{ "sensitivity", "Sensitivity" }},
                {{ "pitch", "Drone note" }}, {{ "noise", "Noise" }},
                {{ "stereo", "Stereo width" }}, {{ "mix", "Mix" }}, {{ "output", "Output" }}
            }};
            for (const auto& control : controls) addKnob (control[0], control[1]);

            // Read-outs say what their number is.
            pui::showAsFrequency (sliderFor ("low"));
            pui::showAsFrequency (sliderFor ("high"));
            pui::showUnit (sliderFor ("attack"), " ms");
            pui::showUnit (sliderFor ("release"), " ms");
            pui::showUnit (sliderFor ("formant"), " st");
            pui::showUnit (sliderFor ("bandwidth"), "x");          // multiplies each band's sharpness
            pui::showUnit (sliderFor ("tilt"), " dB/oct");
            pui::showUnit (sliderFor ("sensitivity"), " dB");
            pui::showAsNote (sliderFor ("pitch"));                 // "A1", not "45"
            for (const auto* id : { "consonants", "noise", "stereo", "mix" })
                pui::showAsPercent (sliderFor (id));
            pui::showUnit (sliderFor ("output"), " dB");

            // These four shape the built-in carrier, so the sidechain carrier ignores them.
            waveBox.setTooltip ("Wave of the built-in carrier. It applies with the internal synth carrier.");
            sliderFor ("pitch").setTooltip ("Drone note: the note the built-in carrier holds while no MIDI notes are played. "
                                       "It applies with the internal synth carrier.");
            sliderFor ("noise").setTooltip ("Noise: hiss mixed into the built-in carrier. "
                                       "It applies with the internal synth carrier.");
            sliderFor ("stereo").setTooltip ("Stereo width: how wide the built-in carrier is spread. "
                                        "It applies with the internal synth carrier.");
            refreshActive();
            setSize (920, 540);
            // The processor measures the output's bands only while someone is looking.
            proc.uiEditorsOpen.fetch_add (1, std::memory_order_relaxed);
            startTimerHz (30);
        }

        ~VocoderEditor() override
        {
            stopTimer();
            proc.uiEditorsOpen.fetch_sub (1, std::memory_order_relaxed);
            setLookAndFeel (nullptr);
        }

        void timerCallback() override { refreshActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0); g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Vocoder", 38, 0, 250, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 SPECTRAL TRANSFER"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, monitorCard.toFloat());
            heading (g, controlsCard, "VOICE BANDS AND CARRIER");
            heading (g, monitorCard, "LEVEL IN EACH BAND");
            for (const auto& knob : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
            }
            // What each drop-down chooses.
            g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Carrier", sourceLabel, juce::Justification::centredLeft);
            g.drawText ("Bands", bandsLabel, juce::Justification::centredLeft);
            g.drawText ("Carrier wave", waveLabel, juce::Justification::centredLeft);
            paintMonitor (g, monitorCard.reduced (12).withTrimmedTop (20));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (544); body.removeFromLeft (12);
            monitorCard = body;

            auto controls = controlsCard.reduced (10); controls.removeFromTop (22);
            // The two choices that shape everything: each with its caption above.
            auto choices = controls.removeFromTop (pui::knobgrid::label + pui::knobgrid::control).reduced (3, 0);
            const int gap = 10;
            auto sourceArea = choices.removeFromLeft ((choices.getWidth() - gap) / 2);
            choices.removeFromLeft (gap);
            sourceLabel = sourceArea.removeFromTop (pui::knobgrid::label); sourceBox.setBounds (sourceArea);
            bandsLabel = choices.removeFromTop (pui::knobgrid::label); bandsBox.setBounds (choices);
            controls.removeFromTop (8);

            // Four by four. The bands and how they follow the voice, then the
            // built-in carrier (its wave drop-down takes two cells), then the
            // overall sound and output: every cell is used.
            const int columns = 4;
            const int rows = 4;
            const int cellW = controls.getWidth() / columns;
            const int cellH = controls.getHeight() / rows;
            auto cellAt = [&] (int slot)
            {
                return juce::Rectangle<int> (controls.getX() + (slot % columns) * cellW,
                                             controls.getY() + (slot / columns) * cellH, cellW, cellH);
            };
            const char* order[] { "low", "high", "bandwidth", "sensitivity",
                                  "attack", "release", "consonants", "formant",
                                  "wave", "pitch", "noise",
                                  "tilt", "stereo", "mix", "output" };
            int slot = 0;
            for (const auto* id : order)
            {
                if (juce::String (id) == "wave")
                {
                    auto cell = cellAt (slot).getUnion (cellAt (slot + 1)).reduced (6, 0);
                    cell.removeFromBottom (pui::knobgrid::rowGap);
                    // Caption and box together, level with the row's dials.
                    auto block = cell.withSizeKeepingCentre (cell.getWidth(),
                                                             pui::knobgrid::label + pui::knobgrid::control);
                    // Same left and right edges as the Carrier box above it.
                    block = block.withX (sourceBox.getX()).withWidth (sourceBox.getWidth());
                    waveLabel = block.removeFromTop (pui::knobgrid::label);
                    waveBox.setBounds (block);
                    slot += 2;
                    continue;
                }
                auto cell = cellAt (slot++);
                for (auto& knob : knobs)
                    if (knob.id == id)
                    {
                        knob.labelArea = cell.removeFromTop (pui::knobgrid::label);
                        cell.removeFromBottom (pui::knobgrid::rowGap);
                        knob.slider->setBounds (cell.reduced (3, 0));
                    }
            }
        }

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using BoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        struct Knob
        {
            juce::String id, label;
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<SliderAttachment> attachment;
            juce::Rectangle<int> labelArea;
        };

        void addChoice (juce::ComboBox& box, std::unique_ptr<BoxAttachment>& attachment,
                        const juce::String& id, const juce::StringArray& items,
                        const juce::String& tooltip)
        {
            box.addItemList (items, 1);
            box.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            box.setColour (juce::ComboBox::textColourId, pui::text);
            box.setColour (juce::ComboBox::outlineColourId, pui::line);
            box.setTooltip (tooltip);
            addAndMakeVisible (box);
            attachment = std::make_unique<BoxAttachment> (state, id, box);
        }

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob knob;
            knob.id = id; knob.label = label;
            knob.slider = std::make_unique<juce::Slider> (
                juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            knob.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 100, pui::knobgrid::value);
            knob.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            knob.slider->setTooltip (label + " vocoder control");
            addAndMakeVisible (*knob.slider);
            knob.attachment = std::make_unique<SliderAttachment> (state, id, *knob.slider);
            knobs.push_back (std::move (knob));
        }

        juce::Slider& sliderFor (const juce::String& id)
        {
            for (auto& candidate : knobs)
                if (candidate.id == id) return *candidate.slider;
            jassertfalse;
            return *knobs.front().slider;
        }

        // Fades the controls the processor is ignoring right now: with the
        // sidechain chosen as the carrier, the built-in carrier is never made.
        void refreshActive()
        {
            const bool internal = state.getRawParameterValue ("source")->load() < 0.5f;
            pui::setActive (waveBox, internal);
            pui::setActive (sliderFor ("pitch"), internal);
            pui::setActive (sliderFor ("noise"), internal);
            pui::setActive (sliderFor ("stereo"), internal);
        }

        static void heading (juce::Graphics& g, juce::Rectangle<int> bounds,
                             const juce::String& title)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (title, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        static float meterHeight (float value) noexcept
        {
            const float db = juce::Decibels::gainToDecibels (value, -60.0f);
            return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        }

        static juce::String hertz (float hz)
        {
            return hz < 1000.0f ? juce::String (juce::roundToInt (hz)) + " Hz"
                                : juce::String (hz / 1000.0f, 1) + " kHz";
        }

        // A level as the meters below the graph say it.
        static juce::String decibels (float value)
        {
            const float db = juce::Decibels::gainToDecibels (value, -100.0f);
            return db <= -60.0f ? juce::String ("under -60 dB") : juce::String (juce::roundToInt (db)) + " dB";
        }

        // One slot per band, low on the left. In each slot the wide grey bar
        // is the voice's level in that band (what the vocoder follows) and the
        // narrow green bar is the level of the finished output measured in the
        // same band, so Formant, Tilt, Mix and the carrier all show. Both are
        // on the dB scale at the left. Under the graph: the voice, carrier and
        // vocoded levels, and where the carrier is coming from.
        void paintMonitor (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto status = area.removeFromBottom (70);
            auto keyRow = area.removeFromTop (16);
            area.removeFromTop (3);
            auto hzRow = area.removeFromBottom (14);
            auto scale = area.removeFromLeft (28);
            hzRow.removeFromLeft (28);
            auto graph = area;
            displayPanel (g, graph.toFloat(), 5.0f);

            // The dB scale: the top edge is 0 dB, the bottom -60.
            const float graphHeight = (float) graph.getHeight();
            g.setFont (juce::FontOptions (10.0f));
            for (int db = 0; db >= -48; db -= 12)
            {
                const int y = graph.getY() + (int) ((float) -db / 60.0f * graphHeight);
                if (db != 0)
                {
                    g.setColour (line.withAlpha (0.5f));
                    g.drawHorizontalLine (y, (float) graph.getX() + 1.0f, (float) graph.getRight() - 1.0f);
                }
                g.setColour (faint);
                g.drawText (juce::String (db), scale.getX(), db == 0 ? y : y - 6, scale.getWidth() - 4, 12,
                            juce::Justification::centredRight);
            }

            const int bands = juce::jlimit (1, VocoderProcessor::displayBands,
                                             proc.uiBands.load (std::memory_order_relaxed));
            const float slot = (float) graph.getWidth() / (float) bands;
            g.saveState();
            g.reduceClipRegion (graph.reduced (1));
            for (int b = 0; b < bands; ++b)
            {
                const float voice = meterHeight (
                    proc.uiEnvelope[(size_t) b].load (std::memory_order_relaxed));
                const float output = meterHeight (
                    proc.uiOutput[(size_t) b].load (std::memory_order_relaxed));
                const float x = (float) graph.getX() + slot * (float) b + 1.0f;
                const float w = juce::jmax (2.0f, slot - 2.0f);
                g.setColour (before.withAlpha (0.42f));
                g.fillRoundedRectangle (x, (float) graph.getBottom() - voice * graphHeight,
                                        w, voice * graphHeight, 2.0f);
                g.setColour (after);
                g.fillRoundedRectangle (x + w * 0.25f,
                                        (float) graph.getBottom() - output * graphHeight,
                                        w * 0.5f, output * graphHeight, 1.5f);
            }
            g.restoreState();

            // The bands run from Low to High, evenly spaced by pitch.
            const float low = state.getRawParameterValue ("low")->load();
            const float high = juce::jmax (low * 1.5f, state.getRawParameterValue ("high")->load());
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (hertz (low), hzRow, juce::Justification::centredLeft);
            g.drawText (hertz (std::sqrt (low * high)), hzRow, juce::Justification::centred);
            g.drawText (hertz (high), hzRow, juce::Justification::centredRight);

            // The key.
            g.drawText ("dB", keyRow.removeFromLeft (28).withTrimmedRight (4), juce::Justification::centredRight);
            legendKey (g, keyRow, before.withAlpha (0.7f), "Voice");
            legendKey (g, keyRow, after, "Output");

            status.reduce (4, 6);
            const std::array<std::pair<const char*, float>, 3> meters {{
                { "VOICE", proc.uiModLevel.load (std::memory_order_relaxed) },
                { "CARRIER", proc.uiCarrierLevel.load (std::memory_order_relaxed) },
                { "VOCODED", proc.uiWetLevel.load (std::memory_order_relaxed) }
            }};
            const juce::Colour meterColours[] { before, accent2, accent };
            auto meterRow = status.removeFromTop (36);
            const int meterW = meterRow.getWidth() / 3;
            for (int i = 0; i < 3; ++i)
            {
                auto meter = meterRow.removeFromLeft (meterW).reduced (4, 0);
                g.setColour (faint); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText (meters[(size_t) i].first, meter.removeFromTop (13), juce::Justification::centred);
                auto rail = meter.removeFromTop (7).toFloat();
                g.setColour (line); g.fillRoundedRectangle (rail, 3.5f);
                auto fill = rail.withWidth (rail.getWidth() * meterHeight (meters[(size_t) i].second));
                g.setColour (meterColours[i]);
                g.fillRoundedRectangle (fill, 3.5f);
                g.setColour (dim); g.setFont (juce::FontOptions (10.0f));
                g.drawText (decibels (meters[(size_t) i].second), meter.removeFromBottom (13),
                            juce::Justification::centred);
            }

            // Where the carrier comes from, and whether there is one at all.
            const bool external = proc.uiExternalCarrier.load (std::memory_order_relaxed);
            const bool wantsExternal = proc.uiExternalSelected.load (std::memory_order_relaxed);
            const bool midi = proc.uiMidiActive.load (std::memory_order_relaxed);
            const bool carrierHeard = meters[1].second > 0.001f;
            const bool noCarrier = wantsExternal && ! (external && carrierHeard);
            g.setColour (noCarrier ? warn : accent2);
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            const juce::String statusText = ! wantsExternal ? (midi ? "CARRIER: NOTES PLAYED BY MIDI"
                                                                   : "CARRIER: BUILT-IN DRONE NOTE")
                                          : ! external      ? "NO SIDECHAIN CONNECTED: NO CARRIER"
                                          : ! carrierHeard  ? "SIDECHAIN IS SILENT: NO CARRIER"
                                                            : "CARRIER: SIDECHAIN";
            g.drawText (statusText, status.removeFromBottom (14), juce::Justification::centred);
        }

        VocoderProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::vector<Knob> knobs;
        juce::ComboBox sourceBox, bandsBox, waveBox;
        std::unique_ptr<BoxAttachment> sourceAttachment, bandsAttachment, waveAttachment;
        juce::Rectangle<int> controlsCard, monitorCard, sourceLabel, bandsLabel, waveLabel;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocoderEditor)
    };
}
