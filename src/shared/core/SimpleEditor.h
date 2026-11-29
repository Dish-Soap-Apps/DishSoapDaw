#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginUI.h"

namespace dishsoap
{
    // A generic-but-styled editor: it reads a processor's parameters and lays
    // them out as labelled arc knobs (choice params become combo boxes) in the
    // shared Dish Soap aqua-glass look (PluginUI). Every bundled plugin gets a
    // presentable, consistent UI for free; a plugin can still override
    // createEditor() for a bespoke one (SubSynth / Compressor / Amp …).
    class SimpleEditor : public juce::AudioProcessorEditor
    {
    public:
        SimpleEditor (juce::AudioProcessor& proc,
                      juce::AudioProcessorValueTreeState& stateToUse,
                      juce::String titleText)
            : AudioProcessorEditor (proc), state (stateToUse), title (std::move (titleText))
        {
            setLookAndFeel (&lnf);

            for (auto* p : proc.getParameters())
            {
                auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*> (p);
                if (withId == nullptr || ! p->isAutomatable())
                    continue;

                auto ctrl = std::make_unique<Control>();
                ctrl->name = p->getName (32);

                if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (p))
                {
                    auto box = std::make_unique<juce::ComboBox>();
                    box->addItemList (choice->choices, 1);
                    box->setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
                    box->setColour (juce::ComboBox::textColourId, pui::text);
                    box->setColour (juce::ComboBox::outlineColourId, pui::line);
                    box->setColour (juce::ComboBox::arrowColourId, pui::accent);
                    ctrl->comboAttach = std::make_unique<
                        juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, withId->paramID, *box);
                    addAndMakeVisible (*box);
                    ctrl->combo = std::move (box);
                }
                else
                {
                    auto slider = std::make_unique<juce::Slider> (
                        juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow);
                    slider->setLookAndFeel (&lnf);
                    slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 15);
                    slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
                    slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                    slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
                    ctrl->sliderAttach = std::make_unique<
                        juce::AudioProcessorValueTreeState::SliderAttachment> (state, withId->paramID, *slider);
                    addAndMakeVisible (*slider);
                    ctrl->slider = std::move (slider);
                }

                controls.push_back (std::move (ctrl));
            }

            const int cols = juce::jlimit (1, 4, (int) controls.size());
            const int rows = juce::jmax (1, (int) std::ceil ((double) controls.size() / (double) cols));
            setSize (juce::jmax (320, cols * cellW + pad * 2),
                     headerH + rows * cellH + pad * 2);
        }

        ~SimpleEditor() override { setLookAndFeel (nullptr); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());

            g.setColour (accent.withAlpha (0.22f)); g.fillEllipse (11.0f, 8.0f, 19.0f, 19.0f);
            g.setGradientFill ({ accent2, 14.0f, 11.0f, accent, 27.0f, 24.0f, false });
            g.fillEllipse (14.0f, 11.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (17.5f, 14.5f, 5.0f, 5.0f);
            g.setColour (juce::Colours::white.withAlpha (0.72f));
            g.fillEllipse (18.0f, 13.0f, 2.0f, 2.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText (title.fromLastOccurrenceOf ("Dish Soap ", false, false).isNotEmpty()
                            ? title.fromLastOccurrenceOf ("Dish Soap ", false, false) : title,
                        36, 0, getWidth() - 120, headerH, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText ("DISH SOAP", 0, 0, getWidth() - 14, headerH, juce::Justification::centredRight);

            g.setGradientFill ({ accent2.withAlpha (0.58f), 0.0f, 0.0f,
                                 accent.withAlpha (0.58f), (float) getWidth(), 0.0f, false });
            g.fillRect (0.0f, (float) headerH - 1.0f, (float) getWidth(), 1.0f);

            if (! controls.empty())
                card (g, gridArea.toFloat());

            g.setFont (juce::FontOptions (10.5f));
            for (auto& ctrl : controls)
            {
                g.setColour (dim);
                g.drawText (ctrl->name, ctrl->labelArea, juce::Justification::centred);
            }
        }

        void resized() override
        {
            gridArea = getLocalBounds().withTrimmedTop (headerH).reduced (pad);

            const int cols = juce::jlimit (1, 4, (int) controls.size());
            auto inner = gridArea.reduced (8);
            int i = 0;
            for (auto& ctrl : controls)
            {
                const int col = i % cols, row = i / cols;
                juce::Rectangle<int> cell (inner.getX() + col * cellW, inner.getY() + row * cellH,
                                           cellW, cellH);
                ctrl->labelArea = cell.removeFromTop (16);
                if (ctrl->combo)
                    ctrl->combo->setBounds (cell.withSizeKeepingCentre (cellW - 18, 26));
                else if (ctrl->slider)
                    ctrl->slider->setBounds (cell.reduced (6));
                ++i;
            }
        }

    private:
        struct Control
        {
            juce::String name;
            juce::Rectangle<int> labelArea;
            std::unique_ptr<juce::Slider>   slider;
            std::unique_ptr<juce::ComboBox> combo;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>   sliderAttach;
            std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> comboAttach;
        };

        pui::ArcKnobLNF lnf;                          // declared before controls → outlives them
        juce::AudioProcessorValueTreeState& state;
        juce::String title;
        std::vector<std::unique_ptr<Control>> controls;
        juce::Rectangle<int> gridArea;

        static constexpr int headerH = 38, cellW = 96, cellH = 104, pad = 12;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SimpleEditor)
    };
}
