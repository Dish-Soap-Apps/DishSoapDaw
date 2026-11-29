#pragma once

#include "Convolution.h"
#include "core/PluginUI.h"
#include <map>

namespace dishsoap
{
    // The convolution's face: the loaded impulse response across the top (the
    // one thing that decides what this plugin sounds like), and the five knobs
    // that place it in the mix underneath.
    class ConvolutionEditor : public juce::AudioProcessorEditor, private juce::Timer
    {
    public:
        explicit ConvolutionEditor (ConvolutionProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);

            addAndMakeVisible (loadButton);
            loadButton.setColour (juce::TextButton::buttonColourId, pui::accent);
            loadButton.setColour (juce::TextButton::textColourOffId, pui::bg0);
            loadButton.setTitle ("Load impulse response");
            loadButton.setTooltip ("Load an impulse response (a WAV, AIFF or FLAC recording of a space)");
            loadButton.onClick = [this] { chooseIr(); };

            addAndMakeVisible (clearButton);
            clearButton.setTitle ("Clear impulse response");
            clearButton.setTooltip ("Unload the current impulse response");
            clearButton.onClick = [this]
            {
                const auto result = proc.loadImpulseResponse ({});
                if (result.failed())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                        "Impulse response", result.getErrorMessage());
                refreshIrState();
                repaint();
            };

            addKnob ("mix",      "Mix");
            addKnob ("predelay", "Pre-delay");
            addKnob ("wethp",    "Low cut");
            addKnob ("wetlp",    "High cut");
            addKnob ("level",    "Level");

            refreshIrState();
            setSize (660, 340);
            startTimerHz (4);
        }

        ~ConvolutionEditor() override { stopTimer(); setLookAndFeel (nullptr); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            auto b = getLocalBounds().toFloat();
            background (g, b);

            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Convolution", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 SPACE"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, irCard.toFloat());
            card (g, controlsCard.toFloat());
            sectionTitle (g, irCard, "IMPULSE RESPONSE");
            sectionTitle (g, controlsCard, "WET SIGNAL");

            // What is loaded, said plainly. A convolution with no IR is not a
            // quiet reverb, it is not a reverb, and the panel should say so.
            g.setFont (juce::FontOptions (12.0f));
            g.setColour (proc.hasImpulseResponse() ? text : dim);
            g.drawText (proc.hasImpulseResponse() ? proc.currentIrName()
                                                  : juce::String ("No impulse response loaded"),
                        irArea.reduced (10, 0), juce::Justification::centredLeft, true);

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
        }

        void resized() override
        {
            auto b = getLocalBounds();
            b.removeFromTop (36);
            b.reduce (12, 10);

            irCard = b.removeFromTop (84);
            auto top = irCard.reduced (12).withTrimmedTop (18);
            loadButton.setBounds (top.removeFromRight (100).reduced (0, 3));
            top.removeFromRight (6);
            clearButton.setBounds (top.removeFromRight (70).reduced (0, 3));
            top.removeFromRight (8);
            irArea = top;

            b.removeFromTop (12);
            controlsCard = b;
            auto controls = controlsCard.reduced (10).withTrimmedTop (18);
            const juce::String order[5] = { "mix", "predelay", "wethp", "wetlp", "level" };
            // Each name sits right on top of its dial and the read-out right
            // under it; the name-dial-value group is centred in the card.
            const int cw = controls.getWidth() / 5;
            using namespace pui::knobgrid;
            const int dialRoom = juce::jmin (96, cw - 12, controls.getHeight() - label - value - 8);
            const int rowTop = controls.getY() + (controls.getHeight() - (label + dialRoom + value)) / 2;
            for (int i = 0; i < 5; ++i)
            {
                juce::Rectangle<int> cell (controls.getX() + i * cw, rowTop, cw, label + dialRoom + value);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (label);
                k.slider->setBounds (cell.reduced (6, 0));
            }
        }

    private:
        void timerCallback() override { refreshIrState(); repaint(); }
        void chooseIr()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Choose an impulse response", juce::File(), "*.wav;*.aiff;*.aif;*.flac");
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                      | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<ConvolutionEditor> (this)] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr) return;
                    if (auto f = fc.getResult(); f.existsAsFile())
                    {
                        const auto result = safe->proc.loadImpulseResponse (f);
                        if (result.failed())
                            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                "Impulse response", result.getErrorMessage());
                        safe->refreshIrState();
                        safe->repaint();
                    }
                });
        }

        void refreshIrState()
        {
            const bool loaded = proc.hasImpulseResponse();
            clearButton.setEnabled (loaded);
            // With no impulse response the processor passes the dry signal
            // only, so none of the wet dials does anything.
            for (auto& [id, k] : knobs)
                pui::setActive (*k.slider, loaded);
        }

        static void sectionTitle (juce::Graphics& g, juce::Rectangle<int> area,
                                  const juce::String& title)
        {
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText (title, area.getX() + 12, area.getY() + 7,
                        area.getWidth() - 24, 12, juce::Justification::centredLeft);
        }

        struct Knob { std::unique_ptr<juce::Slider> slider;
            std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attach;
            juce::String label; juce::Rectangle<int> labelArea; };

        void addKnob (const juce::String& id, const juce::String& label)
        {
            Knob k; k.label = label;
            k.slider = std::make_unique<juce::Slider> (juce::Slider::RotaryHorizontalVerticalDrag,
                                                       juce::Slider::TextBoxBelow);
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            if (id == "mix")
            {
                pui::showAsPercent (*k.slider);
            }
            else if (id == "predelay")
            {
                k.slider->setNumDecimalPlacesToDisplay (1);
                k.slider->textFromValueFunction = [] (double v) { return juce::String (v, 1) + " ms"; };
            }
            else if (id == "wethp")
            {
                // The processor leaves the high-pass out at its bottom stop.
                pui::showAsFrequency (*k.slider, 20.0);
            }
            else if (id == "wetlp")
            {
                // The processor leaves the low-pass out from 19.9 kHz up, so
                // the whole of that last stretch reads "Off".
                k.slider->textFromValueFunction = [] (double v)
                {
                    return v >= 19900.0 ? juce::String ("Off")
                                        : juce::String (v / 1000.0, v < 10000.0 ? 2 : 1) + " kHz";
                };
                k.slider->valueFromTextFunction = [] (const juce::String& text)
                {
                    if (text.trim().equalsIgnoreCase ("off"))
                        return 20000.0;
                    const double number = text.retainCharacters ("0123456789.").getDoubleValue();
                    return text.containsIgnoreCase ("k") ? number * 1000.0 : number;
                };
                k.slider->updateText();
            }
            else if (id == "level")
            {
                k.slider->setNumDecimalPlacesToDisplay (1);
                k.slider->textFromValueFunction = [] (double v) { return juce::String (v, 1) + " dB"; };
            }
            // Every dial here shapes the wet signal, and with nothing loaded
            // there is no wet signal (see refreshIrState).
            const juce::String what = id == "wethp" ? "Low cut: takes the lows out of the reverb only. Off at the far left"
                                    : id == "wetlp" ? "High cut: takes the highs out of the reverb only. Off at the far right"
                                                    : label;
            k.slider->setTooltip (what + ". Works once an impulse response is loaded.");
            knobs[id] = std::move (k);
        }

        ConvolutionProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::TextButton loadButton { "Load file..." }, clearButton { "Clear" };
        juce::Rectangle<int> irArea, irCard, controlsCard;
        std::unique_ptr<juce::FileChooser> chooser;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ConvolutionEditor)
    };
}
