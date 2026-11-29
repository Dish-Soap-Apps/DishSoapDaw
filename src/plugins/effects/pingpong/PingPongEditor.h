#pragma once

#include "PingPong.h"
#include "core/PluginUI.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual ping-pong delay. Left: Sync + Note length, Time / Feedback / Tone /
    // Low cut / Width / Duck / Mix. Right: the bounce diagram — the dry hit then
    // the echoes alternating between the L (up) and R (down) lanes, spaced by the
    // delay time and decaying by feedback, so you can see the ping-pong.
    class PingPongEditor : public juce::AudioProcessorEditor,
                           private juce::Timer
    {
    public:
        explicit PingPongEditor (PingPongProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            divisionBox.addItemList ({ "1/1", "1/2", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16", "1/16T" }, 1);
            divisionBox.setColour (juce::ComboBox::backgroundColourId, pui::panelHi);
            divisionBox.setColour (juce::ComboBox::textColourId, pui::text);
            divisionBox.setColour (juce::ComboBox::outlineColourId, pui::line);
            addAndMakeVisible (divisionBox);
            divAttach = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, "division", divisionBox);

            syncButton.setButtonText ("SYNC");
            syncButton.setClickingTogglesState (true);
            syncButton.setColour (juce::TextButton::buttonColourId, pui::panelHi);
            syncButton.setColour (juce::TextButton::buttonOnColourId, pui::accent);
            syncButton.setColour (juce::TextButton::textColourOffId, pui::dim);
            syncButton.setColour (juce::TextButton::textColourOnId, pui::bg0);
            addAndMakeVisible (syncButton);
            syncAttach = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, "sync", syncButton);

            const char* ids[7]    = { "time", "feedback", "tone", "cut", "width", "duck", "mix" };
            const char* labels[7] = { "Time", "Feedback", "Tone", "Low cut", "Width", "Duck", "Mix" };
            for (int i = 0; i < 7; ++i) addKnob (ids[i], labels[i]);

            // Read-outs with their units (after the attachments are made).
            pui::showUnit (dial ("time"), " ms");
            pui::showAsPercent (dial ("feedback"));
            pui::showAsFrequency (dial ("tone"));
            pui::showAsFrequency (dial ("cut"));       // still a filter at 20 Hz, so no "Off"
            pui::showAsPercent (dial ("width"));       // 100% = as the echoes fall, 200% = doubled sides
            pui::showAsPercent (dial ("duck"));
            pui::showAsPercent (dial ("mix"));

            dial ("time").setTooltip ("Time between echoes. Used when SYNC is off.");
            divisionBox.setTooltip ("Note length between echoes. Used when SYNC is on.");
            syncButton.setTooltip ("On: the echoes follow the song's tempo at the note length beside it. Off: the Time dial sets the gap.");
            dial ("feedback").setTooltip ("How loud each echo is compared with the one before, so how long the echoes go on.");
            dial ("tone").setTooltip ("Each echo loses treble above this frequency, so later echoes get darker.");
            dial ("cut").setTooltip ("Each echo loses bass below this frequency, so later echoes get thinner.");
            dial ("width").setTooltip ("How far apart left and right the echoes sit: 0% is in the middle, 100% as they bounce, 200% wider.");
            dial ("duck").setTooltip ("Turns the echoes down while the sound is playing, so they come up in the gaps.");
            updateActive();

            // The window is sized from the knob grid (pui::knobgrid), so every dial
            // keeps its room however many controls the editor has.
            setSize (24 + controlsWidth + 12 + 334, 36 + 20 + 20 + 18 + 14 + pui::knobgrid::control + 8 + pui::knobgrid::height (gridRows));
            startTimerHz (20);
        }
        ~PingPongEditor() override { stopTimer(); setLookAndFeel (nullptr); }
        void timerCallback() override { updateActive(); repaint(); }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Ping-Pong", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 ECHO"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, controlsCard.toFloat());
            card (g, diagramCard.toFloat());
            head (g, controlsCard, "ECHOES");
            head (g, diagramCard, "ECHOES OF ONE HIT, LEFT AND RIGHT");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }
            // What the button and the drop-down choose.
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText ("Tempo", syncCaption, juce::Justification::centredLeft);
            g.drawText ("Note length", divisionCaption, juce::Justification::centredLeft);

            paintBounce (g, diagramCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (36); body.reduce (12, 10);
            controlsCard = body.removeFromLeft (controlsWidth); body.removeFromLeft (12);
            diagramCard = body;

            auto cc = controlsCard.reduced (10); cc.removeFromTop (18);
            auto captions = cc.removeFromTop (14);
            syncCaption = captions.removeFromLeft (captions.getWidth() / 2).reduced (4, 0);
            divisionCaption = captions.reduced (4, 0);
            auto row = cc.removeFromTop (pui::knobgrid::control); cc.removeFromTop (8);
            syncButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
            divisionBox.setBounds (row.reduced (2, 0));

            const juce::String order[7] = { "time", "feedback", "tone", "cut", "width", "duck", "mix" };
            const int cw = cc.getWidth() / gridColumns, chh = cc.getHeight() / gridRows;
            for (int i = 0; i < 7; ++i)
            {
                juce::Rectangle<int> cell (cc.getX() + (i % gridColumns) * cw, cc.getY() + (i / gridColumns) * chh, cw, chh);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (pui::knobgrid::label);
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

    private:
        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }
        juce::Slider& dial (const char* id) { return *knobs[id].slider; }

        // The echo time comes from Time or from the Division, never both.
        void updateActive()
        {
            const bool synced = raw ("sync") > 0.5f;
            pui::setActive (dial ("time"), ! synced);
            pui::setActive (divisionBox, synced);
        }

        // One hit and its echoes: the hit itself in the middle (cyan), then
        // each echo on the left (up) or the right (down), spaced by the echo
        // time and as loud as Mix and Feedback make it.
        void paintBounce (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto r = area.toFloat();
            displayPanel (g, r);

            const float cy = r.getCentreY();
            const float laneH = r.getHeight() * 0.40f;
            g.setColour (line.withAlpha (0.4f)); g.drawHorizontalLine ((int) cy, r.getX(), r.getRight());
            g.setColour (faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText ("Left", (int) r.getX() + 6, (int) r.getY() + 3, 40, 12, juce::Justification::left);
            g.drawText ("Right", (int) r.getX() + 6, (int) r.getBottom() - 15, 40, 12, juce::Justification::left);

            const float timeMs = proc.uiTimeMs.load (std::memory_order_relaxed);
            const float fb  = raw ("feedback");
            const float mix = raw ("mix");
            const float windowMs = juce::jmax (timeMs * 9.0f, 1.0f);
            const float x0 = r.getX() + 10.0f;
            auto X = [&] (float ms) { return x0 + ms / windowMs * (r.getWidth() - 20.0f); };

            // Dry hit (centre).
            g.setColour (accent2); g.fillRoundedRectangle (X (0.0f) - 2.0f, cy - laneH, 4.0f, laneH * 2.0f, 1.5f);

            // Alternating echoes (L lane up, R lane down).
            juce::Path envTop, envBot;
            float amp = mix;
            for (int nrep = 1; nrep <= 24; ++nrep)
            {
                const float ms = (float) nrep * timeMs;
                if (ms > windowMs || amp < 0.01f) break;
                const float x = X (ms);
                const bool onL = (nrep % 2 == 1);
                const float h = amp * laneH;
                g.setColour (accent.withAlpha (0.9f));
                if (onL) g.fillRoundedRectangle (x - 2.0f, cy - h, 4.0f, h, 1.5f);
                else     g.fillRoundedRectangle (x - 2.0f, cy, 4.0f, h, 1.5f);
                amp *= fb;
            }

            // What the colours mean, and how far apart the echoes are.
            legendKey (g, legend, accent2, "The hit");
            legendKey (g, legend, accent.withAlpha (0.9f), "Its echoes");
            g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
            g.drawText (juce::String (juce::roundToInt (timeMs)) + " ms apart", legend, juce::Justification::centredRight);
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
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, pui::knobgrid::value);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        PingPongProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        juce::ComboBox divisionBox;
        juce::TextButton syncButton;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> divAttach;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> syncAttach;
        juce::Rectangle<int> controlsCard, diagramCard, syncCaption, divisionCaption;

        // The knob grid, and the width of the card that holds it.
        static constexpr int gridColumns = 4, gridRows = 2;
        static constexpr int controlsWidth = 20 + pui::knobgrid::width (gridColumns);

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PingPongEditor)
    };
}
