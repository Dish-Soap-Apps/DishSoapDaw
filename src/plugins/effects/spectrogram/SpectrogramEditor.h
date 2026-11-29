#pragma once

#include "Spectrogram.h"
#include "core/PluginUI.h"
#include <cmath>

namespace dishsoap
{
    // The scrolling spectrogram: each new FFT frame shifts the image one pixel
    // left and paints a fresh right-hand column — log frequency on Y (high at
    // top), magnitude mapped to colour.
    class SpectrogramEditor : public juce::AudioProcessorEditor,
                              private juce::Timer
    {
    public:
        explicit SpectrogramEditor (SpectrogramProcessor& p)
            : juce::AudioProcessorEditor (p), proc (p),
              image (juce::Image::RGB, 512, 256, true)
        {
            setTitle ("Spectrogram");
            setDescription ("A scrolling frequency history from 20 hertz to 20 kilohertz");
            image.clear (image.getBounds(), columnColour (0.0f));   // history not yet heard reads as quiet
            setSize (720, 420);
            startTimerHz (30);
        }

        ~SpectrogramEditor() override { stopTimer(); }

        void paint (juce::Graphics& g) override
        {
            pui::background (g, getLocalBounds().toFloat());
            g.setColour (pui::accent); g.fillEllipse (16.0f, 12.0f, 13.0f, 13.0f);
            g.setColour (pui::bg0);    g.fillEllipse (19.5f, 15.5f, 5.0f, 5.0f);
            g.setColour (pui::text); g.setFont (juce::FontOptions (16.0f).withStyle ("Bold"));
            g.drawText ("Spectrogram", 38, 0, 300, 36, juce::Justification::centredLeft);
            g.setColour (pui::faint); g.setFont (juce::FontOptions (10.0f));
            g.drawText (juce::String::fromUTF8 ("DISH SOAP \xE2\x80\xA2 ANALYSER"),
                        0, 0, getWidth() - 16, 36, juce::Justification::centredRight);

            pui::card (g, cardArea.toFloat());
            g.setColour (pui::accent.withAlpha (0.9f));
            g.setFont (juce::FontOptions (10.0f).withStyle ("Bold"));
            g.drawText ("FREQUENCY HISTORY", cardArea.getX() + 12, cardArea.getY() + 7,
                        cardArea.getWidth() - 24, 12, juce::Justification::centredLeft);
            pui::displayPanel (g, displayArea.toFloat(), 5.0f);
            // An image is drawn at the opacity of the last colour set, and the
            // panel ends on a 2.5% white: without this the whole history was
            // drawn almost invisibly.
            g.setOpacity (1.0f);
            g.drawImage (image, displayArea.toFloat().reduced (2.0f));

            const double span = std::log (20000.0 / 20.0);
            for (double frequency : { 20000.0, 10000.0, 5000.0, 1000.0, 200.0, 20.0 })
            {
                const float t = (float) (std::log (20000.0 / frequency) / span);
                const float y = (float) displayArea.getY() + t * (float) displayArea.getHeight();
                g.setColour (pui::line.withAlpha (0.42f));
                g.drawHorizontalLine ((int) y, (float) displayArea.getX(), (float) displayArea.getRight());
                g.setColour (pui::faint);
                g.setFont (juce::FontOptions (10.0f));
                const auto label = frequency >= 1000.0
                    ? juce::String (juce::roundToInt (frequency / 1000.0)) + " kHz"
                    : juce::String (juce::roundToInt (frequency)) + " Hz";
                const int labelY = juce::jlimit (displayArea.getY() + 2,
                                                displayArea.getBottom() - 14, (int) y + 2);
                g.drawText (label, displayArea.getX() + 5, labelY, 48, 12,
                            juce::Justification::centredLeft, false);
            }

            // The key, in the heading row: what the colours mean and which way
            // time runs.
            {
                auto key = juce::Rectangle<int> (cardArea.getRight() - 12 - 250, cardArea.getY() + 6, 250, 14);
                g.setFont (juce::FontOptions (10.0f));
                g.setColour (pui::faint);
                g.drawText (juce::String::fromUTF8 ("Newest on the right \xE2\x86\x92"), key.removeFromRight (112),
                            juce::Justification::centredRight, false);
                key.removeFromRight (14);
                g.drawText ("Loud", key.removeFromRight (26), juce::Justification::centredRight, false);
                auto ramp = key.removeFromRight (60).reduced (4, 3).toFloat();
                juce::ColourGradient gradient (columnColour (0.0f), ramp.getX(), 0.0f,
                                               columnColour (1.0f), ramp.getRight(), 0.0f, false);
                gradient.addColour (0.5, columnColour (0.5f));
                g.setGradientFill (gradient);
                g.fillRoundedRectangle (ramp, 2.0f);
                g.setColour (pui::line);
                g.drawRoundedRectangle (ramp, 2.0f, 1.0f);
                g.setColour (pui::faint);
                g.drawText ("Quiet", key.removeFromRight (34), juce::Justification::centredRight, false);
            }

            if (! hasData)
            {
                g.setColour (pui::dim);
                g.setFont (juce::FontOptions (14.0f).withStyle ("Bold"));
                g.drawText ("Waiting for audio", displayArea, juce::Justification::centred, false);
                g.setColour (pui::faint);
                g.setFont (juce::FontOptions (10.0f));
                g.drawText ("Play something to see its frequencies over time.",
                            displayArea.withTrimmedTop (displayArea.getHeight() / 2 + 18),
                            juce::Justification::centredTop, false);
            }
        }

        void resized() override
        {
            auto body = getLocalBounds();
            body.removeFromTop (36);
            cardArea = body.reduced (12, 10);
            displayArea = cardArea.reduced (10).withTrimmedTop (18);
        }

    private:
        void timerCallback() override
        {
            if (! proc.spectrum().update())
                return;
            hasData = drawNextColumn() > 0.002f || hasData;
            repaint();
        }

        float drawNextColumn()
        {
            const int w = image.getWidth();
            const int h = image.getHeight();
            image.moveImageSection (0, 0, 1, 0, w - 1, h);   // scroll left by one

            const double sr = proc.currentSampleRate();
            float peak = 0.0f;
            for (int y = 0; y < h; ++y)
            {
                const double t    = (double) y / (double) (h - 1);          // 0 top … 1 bottom
                const double freq = 20000.0 * std::pow (20.0 / 20000.0, t);  // high at top
                const float  lvl  = juce::jlimit (0.0f, 1.0f,
                                        proc.spectrum().magnitudeForFreq (freq, sr) * 1.15f);
                peak = juce::jmax (peak, lvl);
                image.setPixelAt (w - 1, y, columnColour (lvl));
            }
            return peak;
        }

        // The colour for a level from 0 (silent) to 1 (loudest).
        static juce::Colour columnColour (float level) noexcept
        {
            return pui::bg0.interpolatedWith (pui::accent, level * 0.72f)
                           .interpolatedWith (pui::accent2, level * level * 0.55f);
        }

        SpectrogramProcessor& proc;
        juce::Image image;
        juce::Rectangle<int> cardArea, displayArea;
        bool hasData = false;

        // Tooltips need a window of their own: the host's does not see this editor.
        juce::TooltipWindow tooltipWindow { this, 600 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrogramEditor)
    };
}
