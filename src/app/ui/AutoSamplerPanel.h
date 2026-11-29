#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include "../io/AutoSampler.h"
#include "theme/Tokens.h"
#include "ActionButton.h"

namespace dishsoap
{
    class AutoSamplerMapPreview final : public juce::Component
    {
    public:
        void setSettings (const autosampler::Settings& next)
        {
            settings = next;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            using namespace theme;
            auto area = getLocalBounds().toFloat().reduced (1.0f);
            g.setColour (colour::surface2);
            g.fillRoundedRectangle (area, radius::md);
            g.setColour (colour::line);
            g.drawRoundedRectangle (area, radius::md, 1.0f);

            const auto plan = autosampler::makePlan (settings);
            if (plan.empty())
                return;

            auto map = area.reduced (10.0f, 9.0f);
            const int notes = settings.highNote - settings.lowNote + 1;
            const float keyWidth = map.getWidth() / (float) juce::jmax (1, notes);
            const float layerHeight = map.getHeight() / (float) settings.velocityLayers;
            for (const auto& zone : plan)
            {
                const float x = map.getX() + (float) (zone.lowNote - settings.lowNote) * keyWidth;
                const float right = map.getX()
                    + (float) (zone.highNote - settings.lowNote + 1) * keyWidth;
                const int layer = juce::jlimit (0, settings.velocityLayers - 1,
                    (zone.lowVelocity - 1) * settings.velocityLayers / 127);
                const float y = map.getBottom() - (float) (layer + 1) * layerHeight;
                auto cell = juce::Rectangle<float> (x + 0.5f, y + 0.5f,
                                                     right - x - 1.0f,
                                                     layerHeight - 1.0f);
                const float hue = (zone.rootNote % 12) / 12.0f;
                g.setColour (colour::accent.withRotatedHue (hue * 0.14f - 0.07f)
                                             .withAlpha (0.30f + (float) layer * 0.08f));
                g.fillRoundedRectangle (cell, 2.0f);
                g.setColour (colour::accent.withAlpha (0.58f));
                g.drawRoundedRectangle (cell, 2.0f, 1.0f);

                const float rootX = map.getX()
                    + ((float) (zone.rootNote - settings.lowNote) + 0.5f) * keyWidth;
                g.drawVerticalLine (juce::roundToInt (rootX), cell.getY() + 2.0f,
                                    cell.getBottom() - 2.0f);
            }

            // Piano-key hints make the note range readable without turning the
            // preview into a second editor.
            g.setColour (colour::text.withAlpha (0.23f));
            for (int note = settings.lowNote; note <= settings.highNote; ++note)
                if (juce::MidiMessage::isMidiNoteBlack (note))
                {
                    const float x = map.getX() + (float) (note - settings.lowNote) * keyWidth;
                    g.fillRect (juce::Rectangle<float> (x, map.getY(),
                                                        juce::jmax (1.0f, keyWidth), 4.0f));
                }
        }

    private:
        autosampler::Settings settings;
    };

    class AutoSamplerPanel final : public juce::Component
    {
    public:
        std::function<void (const autosampler::Settings&)> onConfirm;
        std::function<void()> onCancel;

        explicit AutoSamplerPanel (juce::String sourceTrackName)
            : sourceName (std::move (sourceTrackName))
        {
            addAndMakeVisible (intro);
            intro.setText ("Capture the instrument channel on \"" + sourceName
                + "\" into a portable, velocity-mapped Dish Soap Sampler.",
                juce::dontSendNotification);
            intro.setColour (juce::Label::textColourId, theme::colour::text);
            intro.setFont (theme::type::body());

            setupCombo (lowLabel, "Lowest key", lowBox);
            setupCombo (highLabel, "Highest key", highBox);
            for (int note = 0; note < 128; ++note)
            {
                const auto name = juce::MidiMessage::getMidiNoteName (note, true, true, 3)
                                  + "  (" + juce::String (note) + ")";
                lowBox.addItem (name, note + 1);
                highBox.addItem (name, note + 1);
            }
            lowBox.setSelectedId (settings.lowNote + 1, juce::dontSendNotification);
            highBox.setSelectedId (settings.highNote + 1, juce::dontSendNotification);

            setupCombo (stepLabel, "Sample every", stepBox);
            stepValues = { 1, 2, 3, 4, 5, 7, 12 };
            stepBox.addItemList ({ "Semitone", "Whole tone", "Minor third", "Major third",
                                   "Fourth", "Fifth", "Octave" }, 1);
            stepBox.setSelectedId (3, juce::dontSendNotification);

            setupCombo (layersLabel, "Velocity layers", layersBox);
            layerValues = { 1, 2, 3, 4, 6, 8 };
            layersBox.addItemList ({ "1 layer", "2 layers", "3 layers", "4 layers",
                                     "6 layers", "8 layers" }, 1);
            layersBox.setSelectedId (2, juce::dontSendNotification);

            setupCombo (holdLabel, "Hold each note", holdBox);
            holdValues = { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0 };
            holdBox.addItemList ({ "0.25 seconds", "0.5 seconds", "1 second", "2 seconds",
                                   "4 seconds", "8 seconds" }, 1);
            holdBox.setSelectedId (4, juce::dontSendNotification);

            setupCombo (releaseLabel, "Capture release", releaseBox);
            releaseValues = { 0.0, 0.25, 0.5, 1.0, 2.0, 4.0 };
            releaseBox.addItemList ({ "None", "0.25 seconds", "0.5 seconds", "1 second",
                                      "2 seconds", "4 seconds" }, 1);
            releaseBox.setSelectedId (4, juce::dontSendNotification);

            addAndMakeVisible (normalize);
            normalize.setButtonText ("Normalize each zone to -1 dBTP");
            normalize.setTooltip ("Balances captured zones individually; leave off to preserve the instrument's natural velocity dynamics.");

            addAndMakeVisible (preview);
            addAndMakeVisible (estimate);
            estimate.setColour (juce::Label::textColourId, theme::colour::dim);
            estimate.setFont (theme::type::caption());
            estimate.setJustificationType (juce::Justification::centredLeft);

            addAndMakeVisible (validation);
            validation.setColour (juce::Label::textColourId, theme::colour::warning);
            validation.setFont (theme::type::caption());

            addAndMakeVisible (captureButton);
            captureButton.onClick = [this]
            {
                refresh();
                if (autosampler::validate (settings).wasOk() && onConfirm)
                    onConfirm (settings);
            };
            addAndMakeVisible (cancelButton);
            cancelButton.onClick = [this] { if (onCancel) onCancel(); };

            auto changed = [this] { refresh(); };
            lowBox.onChange = changed;
            highBox.onChange = changed;
            stepBox.onChange = changed;
            layersBox.onChange = changed;
            holdBox.onChange = changed;
            releaseBox.onChange = changed;
            normalize.onClick = changed;

            setTitle ("Auto-sampler setup");
            setDescription ("Configure automatic key and velocity capture for the selected instrument channel");
            setSize (620, 486);
            refresh();
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (theme::space::lg);
            intro.setBounds (area.removeFromTop (42));
            area.removeFromTop (theme::space::sm);

            auto controls = area.removeFromTop (146);
            auto left = controls.removeFromLeft ((controls.getWidth() - theme::space::lg) / 2);
            controls.removeFromLeft (theme::space::lg);
            auto row = [] (juce::Rectangle<int>& column, juce::Label& label, juce::ComboBox& box)
            {
                auto line = column.removeFromTop (38);
                label.setBounds (line.removeFromLeft (108));
                box.setBounds (line.reduced (0, 4));
                column.removeFromTop (5);
            };
            row (left, lowLabel, lowBox);
            row (left, highLabel, highBox);
            row (left, stepLabel, stepBox);
            row (controls, layersLabel, layersBox);
            row (controls, holdLabel, holdBox);
            row (controls, releaseLabel, releaseBox);

            area.removeFromTop (theme::space::sm);
            preview.setBounds (area.removeFromTop (112));
            area.removeFromTop (theme::space::sm);
            normalize.setBounds (area.removeFromTop (25));
            estimate.setBounds (area.removeFromTop (24));
            validation.setBounds (area.removeFromTop (22));

            auto buttons = getLocalBounds().reduced (theme::space::lg).removeFromBottom (32);
            captureButton.setBounds (buttons.removeFromRight (152));
            buttons.removeFromRight (theme::space::sm);
            cancelButton.setBounds (buttons.removeFromRight (90));
        }

    private:
        void setupCombo (juce::Label& label, const char* text, juce::ComboBox& box)
        {
            addAndMakeVisible (label);
            label.setText (text, juce::dontSendNotification);
            label.setColour (juce::Label::textColourId, theme::colour::dim);
            label.setFont (theme::type::body());
            addAndMakeVisible (box);
        }

        void refresh()
        {
            settings.lowNote = juce::jmax (0, lowBox.getSelectedId() - 1);
            settings.highNote = juce::jmax (0, highBox.getSelectedId() - 1);
            settings.noteStep = stepValues[(size_t) juce::jlimit (0, (int) stepValues.size() - 1,
                                                                  stepBox.getSelectedId() - 1)];
            settings.velocityLayers = layerValues[(size_t) juce::jlimit (
                0, (int) layerValues.size() - 1, layersBox.getSelectedId() - 1)];
            settings.holdSeconds = holdValues[(size_t) juce::jlimit (
                0, (int) holdValues.size() - 1, holdBox.getSelectedId() - 1)];
            settings.releaseSeconds = releaseValues[(size_t) juce::jlimit (
                0, (int) releaseValues.size() - 1, releaseBox.getSelectedId() - 1)];
            settings.normalizeZones = normalize.getToggleState();

            const int zones = autosampler::captureCount (settings);
            const double seconds = zones * (settings.holdSeconds + settings.releaseSeconds);
            const double mib = zones * (settings.holdSeconds + settings.releaseSeconds)
                               * 48000.0 * 2.0 * sizeof (float) / (1024.0 * 1024.0);
            estimate.setText (juce::String (zones) + (zones == 1 ? " zone" : " zones")
                + "  |  about " + juce::String (seconds < 60.0 ? seconds : seconds / 60.0, 1)
                + (seconds < 60.0 ? " seconds" : " minutes")
                + "  |  ~" + juce::String (mib, 0) + " MiB at 48 kHz",
                juce::dontSendNotification);

            const auto result = autosampler::validate (settings);
            validation.setText (result.failed() ? result.getErrorMessage() : juce::String(),
                                juce::dontSendNotification);
            captureButton.setEnabled (result.wasOk());
            preview.setSettings (settings);
        }

        juce::String sourceName;
        autosampler::Settings settings;
        std::vector<int> stepValues, layerValues;
        std::vector<double> holdValues, releaseValues;
        juce::Label intro, estimate, validation;
        juce::Label lowLabel, highLabel, stepLabel, layersLabel, holdLabel, releaseLabel;
        juce::ComboBox lowBox, highBox, stepBox, layersBox, holdBox, releaseBox;
        juce::ToggleButton normalize;
        AutoSamplerMapPreview preview;
        ActionButton captureButton { "Capture instrument", ActionRole::primary };
        ActionButton cancelButton { "Cancel", ActionRole::quiet };
    };
}
