#pragma once

#include "Delay.h"
#include "core/PluginUI.h"
#include <map>
#include <cmath>

namespace dishsoap
{
    // Visual delay: seven knobs and a picture of what one hit turns into over
    // two seconds, worked out from the settings the same way the processor
    // works (Delay.cpp): the dry hit at the level Mix leaves it, each repeat at
    // the level Mix and Feedback give it, and the extra taps between them at
    // the level Tap Mix gives them, on the side Spread leans them to. Turn a
    // knob and the picture changes; nothing in it moves by itself.
    //
    // The knobs sit in two rows of four: the delay itself (Time, Feedback,
    // Tone, Mix) over the extra taps (Taps, Tap Mix, Spread). The window is
    // sized from the knob grid, so adding a control makes it grow instead of
    // squeezing the others until they vanish, which is what happened when the
    // tap controls joined a layout drawn for four.
    class DelayEditor : public juce::AudioProcessorEditor,
                        private juce::Timer
    {
    public:
        explicit DelayEditor (DelayProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p), state (p.getState())
        {
            setLookAndFeel (&lnf);
            addKnob ("time", "Time");
            addKnob ("feedback", "Feedback");
            addKnob ("tone", "Tone");
            addKnob ("mix", "Mix");
            addKnob ("taps", "Taps");
            addKnob ("tapmix", "Tap Mix");
            addKnob ("spread", "Spread");
            // What each number is (after the attachments, which set their own text).
            // Taps is a plain count and stays a bare number.
            pui::showUnit (*knobs.at ("time").slider, " ms");
            pui::showAsPercent (*knobs.at ("feedback").slider);
            pui::showAsFrequency (*knobs.at ("tone").slider);
            pui::showAsPercent (*knobs.at ("mix").slider);
            pui::showAsPercent (*knobs.at ("tapmix").slider);
            pui::showAsPercent (*knobs.at ("spread").slider);
            knobs.at ("tapmix").slider->setTooltip ("Level of the extra taps. Applies when Taps is 2 or more.");
            knobs.at ("spread").slider->setTooltip ("How far the extra taps lean left and right. Applies when Taps is 2 or more.");
            for (auto* id : pictureParameters)
                state.addParameterListener (id, &relay);
            relay.onChange = [this]
            {
                juce::Component::SafePointer<DelayEditor> safe (this);
                juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->repaint(); });
            };
            setSize (2 * margin + knobCardWidth() + margin + echoCardWidth,
                     titleHeight + 2 * margin + knobCardHeight());
            updateActiveControls();
            startTimerHz (10);
        }
        ~DelayEditor() override
        {
            stopTimer();
            for (auto* id : pictureParameters)
                state.removeParameterListener (id, &relay);
            setLookAndFeel (nullptr);
        }

        void paint (juce::Graphics& g) override
        {
            using namespace pui;
            background (g, getLocalBounds().toFloat());
            g.setColour (accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (text);   g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Delay", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (faint);  g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 ECHO"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            card (g, knobCard.toFloat());
            card (g, echoCard.toFloat());
            head (g, knobCard, "CONTROLS"); head (g, echoCard, "ONE HIT AND ITS ECHOES");

            for (auto& [id, k] : knobs)
            {
                g.setColour (dim); g.setFont (juce::FontOptions (10.5f));
                g.drawText (k.label, k.labelArea, juce::Justification::centred);
            }

            paintEchoes (g, echoCard.reduced (12).withTrimmedTop (14));
        }

        void resized() override
        {
            auto body = getLocalBounds(); body.removeFromTop (titleHeight); body.reduce (margin, margin);
            knobCard = body.removeFromLeft (knobCardWidth()); body.removeFromLeft (margin);
            echoCard = body;

            auto kc = knobCard.reduced (cardPadding); kc.removeFromTop (cardHeading);
            const juce::String order[knobCount] = { "time", "feedback", "tone", "mix",
                                                    "taps", "tapmix", "spread" };
            for (int i = 0; i < knobCount; ++i)
            {
                juce::Rectangle<int> cell (kc.getX() + (i % columns) * cellWidth,
                                           kc.getY() + (i / columns) * cellHeight, cellWidth, cellHeight);
                auto& k = knobs[order[i]];
                k.labelArea = cell.removeFromTop (labelHeight);
                // The slider is the dial with its value underneath, right under
                // its name; the row gap is left below the value.
                k.slider->setBounds (pui::knobgrid::knobArea (cell));
            }
        }

        // The size of one dial, for tests: big enough to see and to take hold of.
        static constexpr int dialSize = 44;

    private:
        void timerCallback() override { updateActiveControls(); }

        // With one tap there are no extra taps, so the processor never reads
        // Tap Mix or Spread: show them as doing nothing.
        void updateActiveControls()
        {
            const bool extraTaps = (int) std::lround (raw ("taps")) > 1;
            pui::setActive (*knobs.at ("tapmix").slider, extraTaps);
            pui::setActive (*knobs.at ("spread").slider, extraTaps);
        }

        // One hit, and everything the delay makes of it in the next two
        // seconds. Bar heights are levels against the hit going in (100%).
        // This is the processor's own arithmetic (Delay.cpp): the line holds
        // the hit and its repeats, each Feedback times the one before; the
        // main tap reads it one delay time back, and extra tap k reads it k/N
        // of the delay time back at k/N of Tap Mix, turned down by Spread on
        // the side it does not favour (odd taps favour the left). Tone is not
        // in the picture: it dulls each repeat without moving or resizing it.
        void paintEchoes (juce::Graphics& g, juce::Rectangle<int> area)
        {
            using namespace pui;
            static const juce::Colour extraTap = accent2;

            auto legend = area.removeFromTop (16);
            area.removeFromTop (4);
            auto axis = area.removeFromBottom (14);
            auto gutter = area.removeFromLeft (34);
            legend.removeFromLeft (34);
            axis.removeFromLeft (34);
            auto r = area.toFloat();
            displayPanel (g, r);

            const float timeMs = juce::jmax (1.0f, raw ("time")), fb = raw ("feedback"), mix = raw ("mix");
            const int   taps   = juce::jlimit (1, 4, (int) std::lround (raw ("taps")));
            const float tapMix = raw ("tapmix"), spread = raw ("spread");
            // A mono delay has one side, and Spread does nothing to it.
            const bool  stereo = proc.getTotalNumOutputChannels() >= 2;
            const int   lanes  = stereo ? 2 : 1;
            const float windowMs = 2000.0f;
            auto X = [&] (float ms) { return r.getX() + 5.0f + ms / windowMs * (r.getWidth() - 10.0f); };

            // The time scale: a line every half second.
            g.setFont (juce::FontOptions (10.0f));
            static const char* const seconds[5] = { "0", "0.5", "1", "1.5", "2 s" };
            for (int i = 0; i <= 4; ++i)
            {
                const float x = X ((float) i * 500.0f);
                g.setColour (line.withAlpha (0.35f));
                g.drawVerticalLine ((int) x, r.getY() + 1.0f, r.getBottom() - 1.0f);
                juce::Rectangle<int> box ((int) x - 15, axis.getY(), 30, axis.getHeight());
                auto justification = juce::Justification::centred;
                if (i == 0) { box.setX (axis.getX());          justification = juce::Justification::centredLeft; }
                if (i == 4) { box.setX (axis.getRight() - 30); justification = juce::Justification::centredRight; }
                g.setColour (faint);
                g.drawText (seconds[i], box, justification);
            }

            const float laneHeight = r.getHeight() / (float) lanes;
            for (int ch = 0; ch < lanes; ++ch)
            {
                const float top  = r.getY() + (float) ch * laneHeight + 7.0f;
                const float base = r.getY() + (float) (ch + 1) * laneHeight - 3.0f;
                const float fullH = base - top;

                // The level scale: the hit going in is 100%.
                g.setColour (line.withAlpha (0.6f));
                g.drawHorizontalLine ((int) base, r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (line.withAlpha (0.3f));
                g.drawHorizontalLine ((int) top, r.getX() + 1.0f, r.getRight() - 1.0f);
                g.drawHorizontalLine ((int) (base - fullH * 0.5f), r.getX() + 1.0f, r.getRight() - 1.0f);
                g.setColour (faint);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText ("100%", gutter.getX(), (int) top - 6, gutter.getWidth() - 3, 12,
                            juce::Justification::centredRight);
                g.drawText ("50%", gutter.getX(), (int) (base - fullH * 0.5f) - 6, gutter.getWidth() - 3, 12,
                            juce::Justification::centredRight);
                if (stereo)
                {
                    g.setColour (dim);
                    g.drawText (ch == 0 ? "Left" : "Right", (int) r.getRight() - 46, (int) top + 2, 40, 12,
                                juce::Justification::centredRight);
                }

                g.saveState();
                g.reduceClipRegion (area.reduced (1));
                const auto bar = [&] (float ms, float level, juce::Colour colour, float width)
                {
                    if (ms > windowMs || level < 0.002f)
                        return;
                    const float h = juce::jmax (1.5f, juce::jmin (1.0f, level) * fullH);
                    g.setColour (colour);
                    g.fillRoundedRectangle (X (ms) - width * 0.5f, base - h, width, h, 1.0f);
                };

                // Repeat j comes round the feedback loop j times.
                float level = mix;
                for (int j = 0; j < 400 && level >= 0.004f && (float) j * timeMs <= windowMs; ++j)
                {
                    for (int k = 1; k < taps; ++k)
                    {
                        float tapGain = tapMix * (float) k / (float) taps;
                        if (stereo)
                        {
                            const bool favoursLeft = (k % 2) == 1;
                            const bool thisSide = (ch == 0) == favoursLeft;
                            tapGain *= thisSide ? 1.0f : (1.0f - spread);
                        }
                        bar (((float) j + (float) k / (float) taps) * timeMs, level * tapGain, extraTap, 3.0f);
                    }
                    bar ((float) (j + 1) * timeMs, level, after, 3.0f);
                    level *= fb;
                }
                // The hit itself, at what Mix leaves of it.
                bar (0.0f, 1.0f - mix, before, 4.0f);
                g.restoreState();
            }

            // What the colours mean.
            legendKey (g, legend, before, "Dry");
            legendKey (g, legend, after, "Echo");
            if (taps > 1)
                legendKey (g, legend, extraTap, "Extra tap");
        }

        float raw (const char* id) const { return state.getRawParameterValue (id)->load(); }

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
            k.slider->setTextBoxStyle (juce::Slider::TextBoxBelow, false, cellWidth - 8, valueHeight);
            k.slider->setColour (juce::Slider::textBoxTextColourId, pui::dim);
            k.slider->setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.slider->setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
            addAndMakeVisible (*k.slider);
            k.attach = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *k.slider);
            knobs[id] = std::move (k);
        }

        // Repaint the echo diagram when a knob moves: every knob but Tone is
        // in it, and Tone is listed so a preset change always redraws.
        struct Relay : juce::AudioProcessorValueTreeState::Listener
        { std::function<void()> onChange; void parameterChanged (const juce::String&, float) override { if (onChange) onChange(); } };

        static constexpr const char* pictureParameters[7] = { "time", "feedback", "tone", "mix",
                                                              "taps", "tapmix", "spread" };

        DelayProcessor& proc;
        juce::AudioProcessorValueTreeState& state;
        pui::ArcKnobLNF lnf;
        std::map<juce::String, Knob> knobs;
        Relay relay;
        juce::Rectangle<int> knobCard, echoCard;

        // The knob grid, and the window that follows from it.
        static constexpr int knobCount = 7, columns = 4;
        static constexpr int rows = (knobCount + columns - 1) / columns;
        static constexpr int labelHeight = 14, valueHeight = 16;
        static constexpr int cellWidth = 78, cellHeight = labelHeight + dialSize + valueHeight + pui::knobgrid::rowGap;
        static constexpr int titleHeight = 36, margin = 12, cardPadding = 10, cardHeading = 20;
        static constexpr int echoCardWidth = 300;
        static constexpr int knobCardWidth()    { return 2 * cardPadding + columns * cellWidth; }
        static constexpr int knobCardHeight()   { return 2 * cardPadding + cardHeading + rows * cellHeight; }

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DelayEditor)
    };
}
