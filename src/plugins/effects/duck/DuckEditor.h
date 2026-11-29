#pragma once

#include "Duck.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    class DuckEditor final : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        explicit DuckEditor (DuckProcessor& p) : AudioProcessorEditor (p), proc (p)
        {
            setLookAndFeel (&look);
            setTitle ("Dish Soap Duck");
            setDescription ("External sidechain compression, tempo-synced auto ducking, and a sixteen-step ducking pattern.");
            cyan.arc = pui::accent2;
            addKnob ("depth", "Max duck", "Maximum gain reduction. Also sets the full-strength rhythmic duck.");
            addKnob ("attack", "Attack", "Time to duck; short values catch transients, longer values soften the dip.");
            addKnob ("hold", "Hold", "Hold at maximum reduction before recovering.");
            addKnob ("release", "Release", "Recovery time. Rhythmic modes fit long shapes into the selected interval.");
            addKnob ("threshold", "Threshold", "External mode: key level at which compression begins.");
            addKnob ("ratio", "Ratio", "External mode: compression above the threshold.");
            addKnob ("knee", "Knee", "External mode: soften the transition into compression.");
            addKnob ("highpass", "Key high-pass", "External mode: filter only the detector, not the audible signal. 20 Hz is off.");
            addKnob ("mix", "Mix", "Parallel blend. Zero percent is dry, before the output trim.");
            addKnob ("output", "Output", "Output trim; use zero dB for level-matched comparisons.");
            addKnob ("tempo", "Manual BPM", "Auto and Pattern modes: tempo for Manual clock, or fallback if the host provides no tempo.");
            // addKnob gives every read-out its parameter's unit; these three read better another way.
            pui::showUnit (knobs.at ("ratio").slider, ":1");               // "4.0:1", no gap
            pui::showAsFrequency (knobs.at ("highpass").slider, 20.0);      // 20 Hz leaves the key unfiltered
            pui::showAsPercent (knobs.at ("mix").slider, 100.0);
            configure (mode, "mode", "MODE", { "EXTERNAL", "AUTO", "PATTERN" });
            configure (input, "detector", "DETECTOR INPUT", { "External sidechain", "Main input" });
            configure (clock, "clock", "CLOCK", { "Host transport", "Manual tempo" });
            configure (rate, "division", "INTERVAL / STEP GRID", DuckProcessor::divisions());
            juce::StringArray lengths;
            for (int i = 1; i <= DuckProcessor::maxSteps; ++i) lengths.add (juce::String (i) + " steps");
            configure (length, "steps", "PATTERN LENGTH", lengths);
            // Int parameters are written in their actual 1..16 range.
            length.onChange = [this] { setParameter ("steps", (float) length.getSelectedId()); };
            // When each drop-down applies: refresh() fades the ones the mode ignores.
            input.setTooltip ("Which signal triggers the duck. Applies in External mode.");
            clock.setTooltip ("Where the tempo and song position come from. Applies in Auto and Pattern modes.");
            rate.setTooltip ("How often the duck repeats, and the length of one pattern step. Applies in Auto and Pattern modes.");
            length.setTooltip ("How many steps the pattern has. Applies in Pattern mode.");

            for (int i = 0; i < proc.getNumPrograms(); ++i) presets.addItem (proc.getProgramName (i), i + 1);
            presets.setTitle ("Factory preset");
            presets.setTooltip ("Factory programs replace all settings, including the complete pattern.");
            presets.setSelectedId (proc.getCurrentProgram() + 1, juce::dontSendNotification);
            presets.onChange = [this] { proc.setCurrentProgram (presets.getSelectedId() - 1); refresh(); };
            addAndMakeVisible (presets);
            bypass.setButtonText ("Bypass");
            bypass.setTitle ("Bypass Duck");
            bypass.setTooltip ("Smoothly compare against the unprocessed input; timing continues while bypassed.");
            addAndMakeVisible (bypass);
            bypassAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                proc.apvts, "bypass", bypass);

            for (int i = 0; i < DuckProcessor::maxSteps; ++i)
            {
                const auto id = "step" + juce::String (i + 1);
                auto& slider = stepSliders[(size_t) i];
                slider.setSliderStyle (juce::Slider::LinearVertical);
                slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 56, 16);
                slider.setColour (juce::Slider::thumbColourId, pui::accent2);
                slider.setColour (juce::Slider::trackColourId, pui::accent.withAlpha (0.65f));
                slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
                slider.setTitle ("Step " + juce::String (i + 1) + " duck amount");
                slider.setTooltip ("Zero skips this step; 100% uses the full Max duck setting. Applies in Pattern mode, to steps inside the pattern length.");
                addAndMakeVisible (slider);
                stepAttachments[(size_t) i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
                    proc.apvts, id, slider);
                pui::showAsPercent (slider, 100.0);
                auto& button = stepButtons[(size_t) i];
                button.setButtonText (juce::String (i + 1));
                button.setTitle ("Toggle step " + juce::String (i + 1));
                button.setColour (juce::TextButton::buttonOnColourId, pui::accent.withAlpha (0.45f));
                button.setColour (juce::TextButton::buttonColourId, pui::bg1);
                button.setTooltip ("Toggle this step between off and full strength. Use the slider for partial depth. Applies in Pattern mode, to steps inside the pattern length.");
                button.onClick = [this, id] { setParameter (id, raw (id) > 0.0f ? 0.0f : 100.0f); refresh(); };
                addAndMakeVisible (button);
            }
            setResizable (true, true);
            setResizeLimits (960, 650, 1440, 900);
            setSize (1080, 700);
            refresh();
            startTimerHz (30);
        }

        ~DuckEditor() override
        {
            stopTimer();
            for (auto& item : knobs) item.second.slider.setLookAndFeel (nullptr);
            setLookAndFeel (nullptr);
        }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (pui::accent2); g.fillEllipse (16.0f, 17.0f, 13.0f, 13.0f);
            g.setColour (pui::bg0); g.fillEllipse (20.0f, 21.0f, 5.0f, 5.0f);
            g.setColour (pui::text); g.setFont (juce::FontOptions (20.0f).withStyle ("Bold"));
            g.drawText ("Duck", 38, 0, 100, headerHeight, juce::Justification::centredLeft);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("DISH SOAP  /  RHYTHMIC DYNAMICS", 110, 0, 340, headerHeight, juce::Justification::centredLeft);
            for (const auto area : { routingCard, shapeCard, keyCard, meterCard, patternCard, outputCard })
                pui::card (g, area.toFloat());
            heading (g, shapeCard, "DUCK SHAPE"); heading (g, keyCard, "EXTERNAL DETECTOR");
            heading (g, meterCard, "GAIN REDUCTION"); heading (g, patternCard, "PATTERN  /  UP TO 16 STEPS");
            heading (g, outputCard, "OUTPUT & CLOCK");
            g.setColour (pui::dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Preset", presetLabel, juce::Justification::centredRight);
            g.setFont (juce::FontOptions (10.0f));
            g.setColour (pui::dim);
            for (const auto& item : knobs)
                g.drawText (item.second.name, item.second.label, juce::Justification::centred);
            for (size_t i = 0; i < comboLabels.size(); ++i)
                g.drawText (comboNames[i], comboLabels[i], juce::Justification::centredLeft);
            paintMeter (g);
            const int count = juce::jlimit (1, 16, (int) raw ("steps"));
            const int playing = proc.uiStep.load (std::memory_order_relaxed);
            const bool isPattern = (int) raw ("mode") == 2;
            for (int i = 0; i < DuckProcessor::maxSteps; ++i)
            {
                const auto cell = stepCells[(size_t) i].toFloat().reduced (2.0f);
                g.setColour (i < count && isPattern ? pui::bg0 : pui::panel.withAlpha (0.4f));
                g.fillRoundedRectangle (cell, 4.0f);
                g.setColour (i == playing && isPattern ? pui::accent2 : pui::line.withAlpha (0.6f));
                g.drawRoundedRectangle (cell.reduced (0.5f), 4.0f, i == playing ? 1.5f : 1.0f);
            }
            g.setColour (pui::dim); g.setFont (juce::FontOptions (11.0f));
            g.drawFittedText ("External: choose the key track using your host's sidechain selector.\n\n"
                              "Auto: duck every interval.\nPattern: each lit step triggers a dip.\n\n"
                              "Long shapes are fitted into one rhythmic step. No lookahead or added latency.",
                              helpArea, juce::Justification::topLeft, 8);
        }

        // The preset drop-down and Bypass sit in the header at full height.
        static constexpr int headerHeight = 12 + pui::knobgrid::control;

        void resized() override
        {
            auto header = getLocalBounds().removeFromTop (headerHeight).reduced (12, 6);
            bypass.setBounds (header.removeFromRight (86)); header.removeFromRight (10);
            presets.setBounds (header.removeFromRight (240)); header.removeFromRight (8);
            presetLabel = header.removeFromRight (48);
            auto body = getLocalBounds().withTrimmedTop (headerHeight).reduced (12, 8);
            routingCard = body.removeFromTop (16 + 16 + pui::knobgrid::control); body.removeFromTop (12);
            auto routing = routingCard.reduced (12, 8);
            std::array<juce::ComboBox*, 5> boxes { &mode, &input, &clock, &rate, &length };
            const int width = routing.getWidth() / 5;
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                auto cell = routing.removeFromLeft (width).reduced (4, 0);
                comboLabels[i] = cell.removeFromTop (16);
                boxes[i]->setBounds (cell);
            }
            auto middle = body.removeFromTop (228); body.removeFromTop (12);
            shapeCard = middle.removeFromLeft (getWidth() < 1040 ? 270 : 302); middle.removeFromLeft (10);
            keyCard = middle.removeFromRight (getWidth() < 1040 ? 270 : 302); middle.removeFromRight (10);
            meterCard = middle;
            grid (shapeCard.reduced (10).withTrimmedTop (18), { "depth", "attack", "hold", "release" }, 2);
            grid (keyCard.reduced (10).withTrimmedTop (18), { "threshold", "ratio", "knee", "highpass" }, 2);
            outputCard = body.removeFromRight (230); body.removeFromRight (10);
            patternCard = body;
            auto out = outputCard.reduced (10).withTrimmedTop (20);
            grid (out.removeFromTop (105), { "mix", "output", "tempo" }, 3);
            out.removeFromTop (12); helpArea = out;
            auto matrix = patternCard.reduced (10).withTrimmedTop (22);
            const int cellWidth = matrix.getWidth() / 8, cellHeight = matrix.getHeight() / 2;
            for (int i = 0; i < DuckProcessor::maxSteps; ++i)
            {
                auto cell = juce::Rectangle<int> (matrix.getX() + (i % 8) * cellWidth,
                    matrix.getY() + (i / 8) * cellHeight, cellWidth, cellHeight);
                stepCells[(size_t) i] = cell;
                cell.reduce (7, 6);
                stepButtons[(size_t) i].setBounds (cell.removeFromTop (pui::knobgrid::control));
                cell.removeFromTop (3); stepSliders[(size_t) i].setBounds (cell);
            }
        }

    private:
        struct Knob
        {
            juce::Slider slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
            juce::String name;
            juce::Rectangle<int> label;
        };
        float raw (const juce::String& id) const { return proc.apvts.getRawParameterValue (id)->load(); }
        void setParameter (const juce::String& id, float value)
        {
            if (auto* parameter = proc.apvts.getParameter (id))
            {
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
                parameter->endChangeGesture();
            }
        }
        void addKnob (const char* id, const char* name, const char* tooltip)
        {
            auto& k = knobs[id]; k.name = name;
            k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 65, 16);
            k.slider.setTitle (name); k.slider.setTooltip (tooltip);
            k.slider.setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            k.slider.setLookAndFeel (&cyan);
            addAndMakeVisible (k.slider);
            k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, k.slider);
            k.slider.setTextValueSuffix (" " + proc.apvts.getParameter (id)->getLabel());
        }
        void configure (juce::ComboBox& box, const char* id, const char* name, const juce::StringArray& choices)
        {
            box.addItemList (choices, 1); box.setTitle (name); box.setTooltip (name);
            box.setColour (juce::ComboBox::backgroundColourId, pui::bg1);
            box.setColour (juce::ComboBox::textColourId, pui::text);
            addAndMakeVisible (box);
            if (juce::String (id) != "steps")
                comboAttachments[id] = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, id, box);
        }
        void grid (juce::Rectangle<int> area, std::initializer_list<const char*> ids, int columns)
        {
            const int rows = ((int) ids.size() + columns - 1) / columns;
            const int w = area.getWidth() / columns, h = area.getHeight() / rows;
            int i = 0;
            for (const auto* id : ids)
            {
                auto cell = juce::Rectangle<int> (area.getX() + (i % columns) * w, area.getY() + (i / columns) * h, w, h);
                auto& k = knobs.at (id); k.label = cell.removeFromTop (pui::knobgrid::label);
                // The dial sits right under its name: a square room as large as
                // the cell allows (never under pui::knobgrid::dial), its value
                // under that, and a gap before the next row's name.
                const int room = juce::jmax (pui::knobgrid::dial,
                                             juce::jmin (cell.getWidth() - 6, cell.getHeight() - pui::knobgrid::value - 8));
                k.slider.setBounds (cell.getX() + 3, cell.getY(), cell.getWidth() - 6, room + pui::knobgrid::value); ++i;
            }
        }
        static void heading (juce::Graphics& g, juce::Rectangle<int> area, const char* text)
        {
            g.setColour (pui::dim); g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (text, area.reduced (10, 6).removeFromTop (16), juce::Justification::centredLeft);
        }
        void paintMeter (juce::Graphics& g)
        {
            auto area = meterCard.reduced (12).withTrimmedTop (20);
            g.setColour (pui::accent2); g.setFont (juce::FontOptions (28.0f).withStyle ("Bold"));
            const float reduction = proc.uiReductionDb.load();
            g.drawText ((reduction >= 0.05f ? "-" : "") + juce::String (reduction, 1) + " dB",
                        area.removeFromTop (38), juce::Justification::centredLeft);
            auto statusArea = area.removeFromBottom (38);
            pui::displayPanel (g, area.toFloat());
            const float range = juce::jmax (12.0f, raw ("depth"));
            g.setFont (juce::FontOptions (10.0f));
            for (int i = 0; i <= 2; ++i)
            {
                const float y = (float) area.getY() + 4.0f + (float) i * 0.5f * (float) (area.getHeight() - 8);
                g.setColour (pui::line.withAlpha (0.4f));
                g.drawHorizontalLine ((int) y, (float) area.getX(), (float) area.getRight());
                g.setColour (pui::faint);
                g.drawText (i == 0 ? juce::String ("0") : juce::String (-range * (float) i * 0.5f, 0), area.getX() + 4,
                            (int) y + (i == 2 ? -12 : 1), 35, 12, juce::Justification::centredLeft);
            }
            juce::Path trace;
            const int first = proc.scopeWrite.load (std::memory_order_relaxed);
            for (int i = 0; i < DuckProcessor::scopeSize; ++i)
            {
                const float v = proc.scope[(size_t) ((first + i) % DuckProcessor::scopeSize)].load (std::memory_order_relaxed);
                const float x = (float) area.getX() + (float) i / (float) (DuckProcessor::scopeSize - 1) * (float) area.getWidth();
                const float y = (float) area.getY() + 4.0f + juce::jlimit (0.0f, 1.0f, v / range) * (float) (area.getHeight() - 8);
                if (i == 0) trace.startNewSubPath (x, y); else trace.lineTo (x, y);
            }
            g.setColour (pui::accent2); g.strokePath (trace, juce::PathStrokeType (1.8f));
            juce::String status;
            if ((int) raw ("mode") == 0)
                status = proc.uiKeyConnected.load() ? "KEY " + juce::String (proc.uiKeyDb.load(), 1) + " dBFS"
                                                   : juce::String::fromUTF8 ("NO KEY — select a sidechain in the host");
            else if (! proc.uiRunning.load()) status = juce::String::fromUTF8 ("HOST STOPPED — rhythmic ducking paused");
            else status = (proc.uiHostClock.load() ? "HOST " : "MANUAL / FALLBACK ") + juce::String (proc.uiTempo.load(), 1) + " BPM";
            g.setColour ((int) raw ("mode") == 0 && ! proc.uiKeyConnected.load() ? pui::warn : pui::dim);
            g.setFont (juce::FontOptions (10.5f));
            g.drawFittedText (status, statusArea, juce::Justification::centredLeft, 2);
        }
        void refresh()
        {
            const int m = (int) raw ("mode"), count = juce::jlimit (1, 16, (int) raw ("steps"));
            // Disable and fade whatever the processor does not read in this mode.
            const bool external = m == 0, pattern = m == 2;
            pui::setActive (input, external); pui::setActive (clock, ! external);
            pui::setActive (rate, ! external); pui::setActive (length, pattern);
            length.setSelectedId (count, juce::dontSendNotification);
            for (const auto* id : { "threshold", "ratio", "knee", "highpass" }) pui::setActive (knobs.at (id).slider, external);
            // Manual BPM is read only by the rhythmic modes, and not while the
            // host clock is supplying the tempo.
            const bool hostSuppliesTempo = raw ("clock") < 0.5f && proc.uiHostClock.load (std::memory_order_relaxed);
            pui::setActive (knobs.at ("tempo").slider, ! external && ! hostSuppliesTempo);
            for (int i = 0; i < DuckProcessor::maxSteps; ++i)
            {
                const bool active = pattern && i < count;
                pui::setActive (stepSliders[(size_t) i], active); pui::setActive (stepButtons[(size_t) i], active);
                stepButtons[(size_t) i].setToggleState (raw ("step" + juce::String (i + 1)) > 0.0f, juce::dontSendNotification);
            }
            presets.setSelectedId (proc.getCurrentProgram() + 1, juce::dontSendNotification);
        }
        void timerCallback() override { refresh(); repaint(); }

        DuckProcessor& proc; juce::TooltipWindow tooltipWindow { this, 600 };
        pui::ArcKnobLNF look, cyan;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox mode, input, clock, rate, length, presets;
        juce::ToggleButton bypass;
        std::map<juce::String, std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>> comboAttachments;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment;
        std::array<juce::Slider, DuckProcessor::maxSteps> stepSliders;
        std::array<juce::TextButton, DuckProcessor::maxSteps> stepButtons;
        std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, DuckProcessor::maxSteps> stepAttachments;
        std::array<juce::Rectangle<int>, DuckProcessor::maxSteps> stepCells;
        std::array<juce::Rectangle<int>, 5> comboLabels;
        const std::array<juce::String, 5> comboNames { "MODE", "DETECTOR INPUT", "CLOCK", "INTERVAL / STEP GRID", "PATTERN LENGTH" };
        juce::Rectangle<int> routingCard, shapeCard, keyCard, meterCard, patternCard, outputCard, helpArea, presetLabel;
    };
}
