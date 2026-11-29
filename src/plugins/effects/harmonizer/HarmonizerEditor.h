#pragma once

#include "Harmonizer.h"
#include "core/PluginUI.h"
#include <array>
#include <memory>
#include <vector>

namespace dishsoap
{
    class HarmonizerEditor : public juce::AudioProcessorEditor,
                             private juce::Timer
    {
    public:
        explicit HarmonizerEditor (HarmonizerProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.state())
        {
            setLookAndFeel (&lnf);
            for (int v = 0; v < HarmonizerProcessor::numVoices; ++v)
                voiceLnfs[(size_t) v].arc = voiceColour (v);
            static const char* fields[] { "interval", "level", "pan", "formant", "delay" };
            static const char* labels[] { "Interval", "Level", "Pan", "Formant", "Delay" };
            for (int v = 0; v < HarmonizerProcessor::numVoices; ++v)
            {
                auto& voice = voiceUi[(size_t) v];
                voice.on.setButtonText ("VOICE " + juce::String (v + 1));
                voice.on.setColour (juce::ToggleButton::textColourId, voiceColour (v));
                voice.on.setTooltip ("Enable harmony voice " + juce::String (v + 1));
                addAndMakeVisible (voice.on);
                voice.onAttachment = std::make_unique<ButtonAttachment> (
                    state, id (v, "on"), voice.on);
                for (int k = 0; k < 5; ++k)
                    voice.knobs[(size_t) k] = addKnob (id (v, fields[k]), labels[k], v);
            }

            const std::array<std::array<const char*, 2>, 6> globals {{
                {{ "dry", "Dry" }}, {{ "humanize", "Humanize" }}, {{ "width", "Width" }},
                {{ "low", "Low cut" }}, {{ "high", "High cut" }}, {{ "output", "Output" }}
            }};
            for (const auto& item : globals)
                globalKnobs.push_back (addKnob (item[0], item[1], -1));
            setSize (980, 590);
            refreshActive();
            startTimerHz (30);
        }

        ~HarmonizerEditor() override
        {
            stopTimer();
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
            g.drawText ("Harmonizer", 38, 0, 260, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 FOUR VOICE PITCH"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, voicesCard.toFloat()); card (g, visualCard.toFloat()); card (g, globalCard.toFloat());
            heading (g, voicesCard, "HARMONY VOICES");
            heading (g, visualCard, "VOICES BY PITCH AND PAN");
            heading (g, globalCard, "MIX, TONE AND OUTPUT");

            for (int v = 0; v < HarmonizerProcessor::numVoices; ++v)
            {
                auto row = voiceRows[(size_t) v].toFloat();
                g.setColour (voiceColour (v).withAlpha (0.055f)); g.fillRoundedRectangle (row, 6.0f);
                g.setColour (voiceColour (v).withAlpha (0.20f)); g.drawRoundedRectangle (row, 6.0f, 1.0f);
                for (const auto* knob : voiceUi[(size_t) v].knobs)
                    drawKnobLabel (g, *knob);
            }
            for (const auto* knob : globalKnobs) drawKnobLabel (g, *knob);
            paintPanAxis (g);
            paintPitchMap (g, pitchArea);
            paintScope (g, scopeArea);
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            globalCard = body.removeFromBottom (132); body.removeFromBottom (12);
            voicesCard = body.removeFromLeft (650); body.removeFromLeft (12); visualCard = body;

            auto voicesBounds = voicesCard.reduced (10); voicesBounds.removeFromTop (22);
            const int rowH = voicesBounds.getHeight() / HarmonizerProcessor::numVoices;
            for (int v = 0; v < HarmonizerProcessor::numVoices; ++v)
            {
                auto row = voicesBounds.removeFromTop (rowH).reduced (2, 3);
                voiceRows[(size_t) v] = row;
                voiceUi[(size_t) v].on.setBounds (row.removeFromLeft (82).reduced (5, 0).withSizeKeepingCentre (72, 36));
                const int cellW = row.getWidth() / 5;
                for (int k = 0; k < 5; ++k)
                {
                    auto cell = row.removeFromLeft (cellW);
                    auto* knob = voiceUi[(size_t) v].knobs[(size_t) k];
                    knob->labelArea = cell.removeFromTop (13);
                    // A little room under the read-out, off the row's border.
                    knob->slider->setBounds (cell.reduced (4, 0).withTrimmedBottom (3));
                }
            }

            auto globals = globalCard.reduced (10); globals.removeFromTop (22);
            const int globalW = globals.getWidth() / (int) globalKnobs.size();
            for (auto* knob : globalKnobs)
            {
                auto cell = globals.removeFromLeft (globalW);
                knob->labelArea = cell.removeFromTop (13);
                knob->slider->setBounds (cell.reduced (6, 0));
            }

            auto visual = visualCard.reduced (12); visual.removeFromTop (22);
            panAxis = visual.removeFromTop (14);
            pitchArea = visual.removeFromTop ((int) ((float) (visual.getHeight() + 14) * 0.62f) - 14);
            visual.removeFromTop (8); scopeArea = visual;
        }

    private:
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
        struct Knob
        {
            juce::String label;
            std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<SliderAttachment> attachment;
            juce::Rectangle<int> labelArea;
            int voice = -1;
        };
        struct VoiceUi
        {
            juce::ToggleButton on;
            std::unique_ptr<ButtonAttachment> onAttachment;
            std::array<Knob*, 5> knobs {};
        };

        static juce::String id (int voice, const char* suffix)
        {
            return "v" + juce::String (voice + 1) + "_" + suffix;
        }

        static juce::Colour voiceColour (int voice)
        {
            static const juce::Colour colours[] {
                pui::accent, pui::accent2, pui::warn, pui::danger
            };
            return colours[juce::jlimit (0, 3, voice)];
        }

        Knob* addKnob (const juce::String& parameter, const juce::String& label, int voice)
        {
            auto knob = std::make_unique<Knob>();
            knob->label = label; knob->voice = voice;
            knob->slider = std::make_unique<juce::Slider> (
                juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
            knob->slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 14);
            knob->slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            knob->slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            knob->slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            if (label == "Interval" || label == "Formant") knob->slider->setTextValueSuffix (" st");
            else if (label == "Level" || label == "Dry" || label == "Output") knob->slider->setTextValueSuffix (" dB");
            else if (label == "Delay") knob->slider->setTextValueSuffix (" ms");
            else if (label == "Humanize") knob->slider->setTextValueSuffix (" ct");
            if (voice >= 0) knob->slider->setLookAndFeel (&voiceLnfs[(size_t) voice]);
            if (voice >= 0)
                knob->slider->setTooltip (label + " for harmony voice " + juce::String (voice + 1)
                                          + ". It applies when Voice " + juce::String (voice + 1) + " is on.");
            else
                knob->slider->setTooltip (label + " harmonizer control"
                                          + juce::String (shapesHarmonyOnly (label)
                                                ? ". It applies when at least one voice is on." : ""));
            addAndMakeVisible (*knob->slider);
            knob->attachment = std::make_unique<SliderAttachment> (state, parameter, *knob->slider);
            // These replace the attachment's own text functions, so they come after it.
            if (label == "Low cut" || label == "High cut") pui::showAsFrequency (*knob->slider);
            else if (label == "Width") pui::showAsPercent (*knob->slider);      // 100% leaves the voices as panned
            else if (label == "Pan") showAsPan (*knob->slider);
            auto* result = knob.get();
            ownedKnobs.push_back (std::move (knob));
            return result;
        }

        // A pan position, saying which side: "Centre", "Left 35%", "Right 35%".
        static void showAsPan (juce::Slider& slider)
        {
            slider.textFromValueFunction = [] (double value)
            {
                const int percent = juce::roundToInt (std::abs (value) * 100.0);
                if (percent == 0) return juce::String ("Centre");
                return juce::String (value < 0.0 ? "Left " : "Right ") + juce::String (percent) + "%";
            };
            slider.valueFromTextFunction = [] (const juce::String& text)
            {
                const double amount = std::abs (text.retainCharacters ("-0123456789.").getDoubleValue()) / 100.0;
                if (text.containsIgnoreCase ("l")) return -amount;
                if (text.containsIgnoreCase ("r")) return amount;
                return text.contains ("-") ? -amount : amount;     // a bare number: negative is left
            };
            slider.setTextValueSuffix ({});
            slider.updateText();
        }

        // The global controls that only act on the harmony voices, not on the dry signal.
        static bool shapesHarmonyOnly (const juce::String& label)
        {
            return label == "Humanize" || label == "Width" || label == "Low cut" || label == "High cut";
        }

        // Fades the dials the processor is ignoring right now: a voice that is
        // off is silent whatever its dials say, and with every voice off there
        // is no harmony for Humanize, Width and the two cuts to act on.
        void refreshActive()
        {
            bool anyVoice = false;
            for (int v = 0; v < HarmonizerProcessor::numVoices; ++v)
            {
                const bool on = raw (v, "on") > 0.5f;
                anyVoice = anyVoice || on;
                for (auto* knob : voiceUi[(size_t) v].knobs)
                    pui::setActive (*knob->slider, on);
            }
            for (auto* knob : globalKnobs)
                if (shapesHarmonyOnly (knob->label))
                    pui::setActive (*knob->slider, anyVoice);
        }

        static void heading (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& title)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (title, bounds.getX() + 12, bounds.getY() + 7,
                        bounds.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        static void drawKnobLabel (juce::Graphics& g, const Knob& knob)
        {
            g.setColour (knob.voice >= 0 ? voiceColour (knob.voice).withAlpha (0.82f) : pui::dim);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (knob.label, knob.labelArea, juce::Justification::centred);
        }

        float raw (int voice, const char* suffix) const
        {
            return state.getRawParameterValue (id (voice, suffix))->load();
        }

        // Above the pitch map: across is pan, from hard left to hard right
        // (the same 0.32 of the map's width each way that the voices use).
        void paintPanAxis (juce::Graphics& g)
        {
            const auto r = pitchArea.toFloat();
            const float centreX = r.getCentreX(), reach = r.getWidth() * 0.32f;
            const int y = panAxis.getY(), h = panAxis.getHeight();
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Left", (int) (centreX - reach) - 30, y, 60, h, juce::Justification::centred);
            g.drawText ("Pan: centre", (int) centreX - 40, y, 80, h, juce::Justification::centred);
            g.drawText ("Right", (int) (centreX + reach) - 30, y, 60, h, juce::Justification::centred);
            g.setColour (pui::line.withAlpha (0.6f));
            g.drawHorizontalLine (y + h / 2, centreX - reach + 18.0f, centreX - 34.0f);
            g.drawHorizontalLine (y + h / 2, centreX + 34.0f, centreX + reach - 20.0f);
        }

        void paintPitchMap (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto r = area.toFloat();
            displayPanel (g, r, 7.0f);
            const float centreX = r.getCentreX(), centreY = r.getCentreY();
            g.setColour (line.withAlpha (0.55f));
            g.drawVerticalLine ((int) centreX, r.getY() + 9.0f, r.getBottom() - 9.0f);
            for (int semis : { -24, -12, 0, 12, 24 })
            {
                const float y = juce::jmap ((float) semis, -24.0f, 24.0f,
                                            r.getBottom() - 12.0f, r.getY() + 12.0f);
                g.setColour (semis == 0 ? accent.withAlpha (0.35f) : line.withAlpha (0.35f));
                // The line starts after its label, so it does not strike the label through.
                g.drawHorizontalLine ((int) y, r.getX() + 42.0f, r.getRight() - 9.0f);
                g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
                g.drawText ((semis > 0 ? "+" : "") + juce::String (semis) + " st",
                            (int) r.getX() + 4, (int) y - 7, 44, 14, juce::Justification::centredLeft);
            }
            g.setColour (text); g.fillEllipse (centreX - 4.0f, centreY - 4.0f, 8.0f, 8.0f);
            for (int v = 0; v < HarmonizerProcessor::numVoices; ++v)
            {
                const bool on = raw (v, "on") > 0.5f;
                const float interval = raw (v, "interval");
                const float pan = raw (v, "pan");
                const float x = centreX + pan * r.getWidth() * 0.32f;
                const float y = juce::jmap (interval, -24.0f, 24.0f,
                                            r.getBottom() - 12.0f, r.getY() + 12.0f);
                const auto colour = voiceColour (v).withAlpha (on ? 1.0f : 0.22f);
                g.setColour (colour.withAlpha (on ? 0.40f : 0.12f));
                g.drawLine (centreX, centreY, x, y, on ? 1.5f : 0.7f);
                const float meter = juce::jlimit (0.0f, 1.0f,
                    proc.uiVoiceLevel[(size_t) v].load (std::memory_order_relaxed) * 3.0f);
                g.setColour (colour.withAlpha (0.18f)); g.fillEllipse (x - 10.0f - meter * 6.0f,
                    y - 10.0f - meter * 6.0f, 20.0f + meter * 12.0f, 20.0f + meter * 12.0f);
                g.setColour (colour); g.fillEllipse (x - 5.0f, y - 5.0f, 10.0f, 10.0f);
                g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
                g.drawText ((interval > 0 ? "+" : "") + juce::String ((int) interval),
                            (int) x - 20, (int) y - 23, 40, 14, juce::Justification::centred);
            }
            // The pitch shifting takes this long; the host is told, and lines the track up.
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            const float sampleRate = juce::jmax (1.0f, (float) getAudioProcessor()->getSampleRate());
            const float ms = 1000.0f * (float) proc.uiLatency.load (std::memory_order_relaxed)
                           / sampleRate;
            const juce::String delayNote = "Delay through the plug-in: " + juce::String (ms, 1) + " ms";
            auto noteArea = area.reduced (7).removeFromBottom (13);
            // On a dark tab, so the -24 line does not run through the words.
            const int noteWidth = juce::jmin (noteArea.getWidth(),
                juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), delayNote) + 10);
            g.setColour (bg0.withAlpha (0.9f));
            g.fillRoundedRectangle (noteArea.removeFromRight (noteWidth).expanded (0, 1).toFloat(), 3.0f);
            g.setColour (faint);
            g.drawText (delayNote, noteArea.withWidth (noteArea.getWidth() + noteWidth).withTrimmedRight (5),
                        juce::Justification::centredRight);
        }

        // The waveform going in (grey) and the whole of what comes out
        // (green: the dry sound plus the harmony voices, after Output), over
        // the same few milliseconds. The processor keeps the two lined up, so
        // with every voice off and Dry at 0 dB the green sits on the grey.
        void paintScope (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto keyRow = area.removeFromTop (16);
            area.removeFromTop (3);
            auto scale = area.removeFromLeft (24);
            auto r = area.toFloat();
            if (r.getWidth() < 20.0f || r.getHeight() < 20.0f) return;
            displayPanel (g, r, 5.0f);

            // Full scale each way, and silence in the middle.
            const float unit = r.getHeight() * 0.38f;
            g.setFont (juce::FontOptions (10.0f));
            for (int level : { 1, 0, -1 })
            {
                const float y = r.getCentreY() - (float) level * unit;
                g.setColour (line.withAlpha (level == 0 ? 0.6f : 0.35f));
                g.drawHorizontalLine ((int) y, r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.drawText (level > 0 ? "+1" : (level < 0 ? "-1" : "0"), scale.getX(), (int) y - 6,
                            scale.getWidth() - 4, 12, juce::Justification::centredRight);
            }

            const int write = proc.scopeWrite.load (std::memory_order_acquire);
            auto trace = [&] (const auto& data)
            {
                juce::Path path;
                for (int i = 0; i < HarmonizerProcessor::scopeN; ++i)
                {
                    const float x = r.getX() + (float) i / (HarmonizerProcessor::scopeN - 1) * r.getWidth();
                    const float sample = data[(size_t) ((write + i) % HarmonizerProcessor::scopeN)]
                        .load (std::memory_order_relaxed);
                    const float y = r.getCentreY() - juce::jlimit (-1.2f, 1.2f, sample) * unit;
                    if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
                }
                return path;
            };
            g.saveState();
            g.reduceClipRegion (area.reduced (1));
            g.setColour (before.withAlpha (0.85f));
            g.strokePath (trace (proc.scopeIn), juce::PathStrokeType (1.2f));
            g.setColour (after);
            g.strokePath (trace (proc.scopeOut), juce::PathStrokeType (1.5f));
            g.restoreState();

            // The key, and how much time and level the picture covers.
            keyRow.removeFromLeft (24);
            legendKey (g, keyRow, before, "Input");
            legendKey (g, keyRow, after, "Output");
            double sampleRate = getAudioProcessor()->getSampleRate();
            if (sampleRate <= 0.0) sampleRate = 48000.0;
            const juce::String window (1000.0 * (double) HarmonizerProcessor::scopeN / sampleRate, 1);
            const juce::String fullScale = juce::String::fromUTF8 ("\xC2\xB1" "1 = full scale");
            const juce::Font captionFont (juce::FontOptions (10.0f));
            for (const auto& caption : { window + " ms across, " + fullScale, window + " ms, " + fullScale,
                                         window + " ms" })
                if (juce::GlyphArrangement::getStringWidthInt (captionFont, caption) <= keyRow.getWidth())
                {
                    g.setColour (faint); g.setFont (captionFont);
                    g.drawText (caption, keyRow, juce::Justification::centredRight);
                    break;
                }
        }

        HarmonizerProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::array<pui::ArcKnobLNF, HarmonizerProcessor::numVoices> voiceLnfs;
        std::array<VoiceUi, HarmonizerProcessor::numVoices> voiceUi;
        std::vector<std::unique_ptr<Knob>> ownedKnobs;
        std::vector<Knob*> globalKnobs;
        std::array<juce::Rectangle<int>, HarmonizerProcessor::numVoices> voiceRows;
        juce::Rectangle<int> voicesCard, visualCard, globalCard, panAxis, pitchArea, scopeArea;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HarmonizerEditor)
    };
}
