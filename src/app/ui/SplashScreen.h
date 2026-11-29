#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include <cmath>
#include <BinaryData.h>
#include "theme/Tokens.h"
#include "theme/BrandArt.h"

namespace dishsoap
{
    // The animated boot screen: the compact mark and full wordmark, floating
    // soap bubbles, and a progress bar driven by the real boot steps. On
    // 100% it reveals an "Enter studio" button and auto-proceeds; `onFinished`
    // lets the host fade + remove it.
    //
    class SplashScreen : public juce::Component,
                         private juce::Timer
    {
    public:
        std::function<void()> onFinished;

        // Driven by the host's real boot milestones (device ready, plugins
        // scanned, …). The bar eases toward the latest stage; finishBoot() lets
        // it complete and auto-enter. setStage never moves the bar backward and
        // is capped below 100% so only finishBoot() reaches full.
        void setStage (float target)
        {
            progressTarget = juce::jlimit (0.0f, 0.95f, juce::jmax (progressTarget, target));
        }
        void finishBoot() { bootDone = true; progressTarget = 1.0f; }

        // A live status line (e.g. the plugin being scanned). Empty → fall back
        // to the derived stage text.
        void setStatus (juce::String s) { statusOverride = std::move (s); }

        SplashScreen()
        {
            logo = brand::mark();
            wordmark = brand::lockup();
            setInterceptsMouseClicks (true, true);   // swallow clicks to the app beneath

            enterButton.setButtonText (juce::String::fromUTF8 ("Enter studio  \xE2\x86\x92"));
            enterButton.onClick = [this] { finish(); };
            addChildComponent (enterButton);

            // Deterministic bubble field (seeded; no Math::random global state).
            juce::Random rng (20260619);
            for (int i = 0; i < 7; ++i)
                bubbles.push_back ({ rng.nextFloat(), rng.nextFloat(),
                                     16.0f + rng.nextFloat() * 42.0f,
                                     0.015f + rng.nextFloat() * 0.05f });

            startTimerHz (60);
        }

        ~SplashScreen() override { stopTimer(); }

        void paint (juce::Graphics& g) override
        {
            auto b = getLocalBounds().toFloat();
            theme::chrome::studioBed (g, b);

            const float cx = b.getCentreX(), midY = b.getCentreY();

            // A restrained field of rising bubbles gives the boot screen life
            // without competing with the logo or making startup feel playful.
            for (size_t i = 0; i < bubbles.size(); ++i)
            {
                const auto& bubble = bubbles[i];
                const float travel = std::fmod (bubble.y + phase * bubble.speed, 1.0f);
                const float x = bubble.x * b.getWidth()
                              + std::sin (phase * 0.55f + (float) i) * 8.0f;
                const float y = b.getBottom() - travel * b.getHeight();
                juce::Rectangle<float> ring (x - bubble.r * 0.5f, y - bubble.r * 0.5f,
                                             bubble.r, bubble.r);
                g.setColour (theme::colour::accent2.withAlpha (0.055f));
                g.fillEllipse (ring);
                g.setColour (juce::Colours::white.withAlpha (0.075f));
                g.drawEllipse (ring.reduced (0.5f), 1.0f);
            }

            juce::ColourGradient aura (theme::colour::accent.withAlpha (0.13f), cx, midY - 58.0f,
                                       juce::Colours::transparentBlack, cx + 330.0f,
                                       midY - 58.0f, true);
            g.setGradientFill (aura);
            g.fillEllipse (cx - 330.0f, midY - 388.0f, 660.0f, 660.0f);

            // Preserve both supplied aspect ratios; the wordmark must never be
            // squeezed into the square icon slot. Scale the group on small windows.
            const auto scale = artworkScale();
            const float bob = std::sin (phase * juce::MathConstants<float>::twoPi * 0.29f) * 4.0f * scale;
            const float logoSz = 140.0f * scale;
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            if (logo != nullptr)
                logo->drawWithin (g, { cx - logoSz * 0.5f, midY - 210.0f * scale + bob,
                                       logoSz, logoSz }, juce::RectanglePlacement::centred, 1.0f);
            if (wordmark != nullptr)
                wordmark->drawWithin (g, { cx - 220.0f * scale, midY - 55.0f * scale + bob,
                                           440.0f * scale, 150.0f * scale },
                                     juce::RectanglePlacement::centred, 1.0f);

            // Thin illuminated progress rail.
            const float barW = 300.0f * scale, barH = 4.0f;
            juce::Rectangle<float> bar (cx - barW * 0.5f, midY + 112.0f * scale, barW, barH);
            g.setColour (juce::Colours::black.withAlpha (0.36f));
            g.fillRoundedRectangle (bar.expanded (1.0f), barH * 0.5f + 1.0f);
            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.fillRoundedRectangle (bar, barH * 0.5f);
            if (progress > 0.001f)
            {
                auto filled = bar.withWidth (juce::jmax (barH, bar.getWidth() * progress));
                g.setGradientFill ({ theme::colour::accent2, filled.getX(), filled.getY(),
                                     theme::colour::accent, filled.getRight(), filled.getY(), false });
                g.fillRoundedRectangle (filled, barH * 0.5f);
            }

            // Status + percentage.
            g.setFont (theme::type::mono (11.0f));
            g.setColour (theme::colour::dim);
            g.drawText (statusText(),
                        juce::Rectangle<float> (bar.getX(), bar.getBottom() + 8.0f, barW - 44.0f, 16.0f),
                        juce::Justification::centredLeft, false);
            g.setColour (theme::colour::accent);
            g.drawText (juce::String (juce::roundToInt (progress * 100.0f)) + "%",
                        juce::Rectangle<float> (bar.getRight() - 44.0f, bar.getBottom() + 8.0f, 44.0f, 16.0f),
                        juce::Justification::centredRight, false);

            // Footer.
            g.setColour (theme::colour::faint);
            g.setFont (theme::type::caption());
            g.drawText (juce::String::fromUTF8 ("open-source \xC2\xB7 AGPLv3"),
                        b.reduced (18.0f, 14.0f), juce::Justification::bottomLeft, false);
        }

        void resized() override
        {
            enterButton.setBounds (getWidth() / 2 - 80,
                                   getHeight() / 2 + juce::roundToInt (158.0f * artworkScale()), 160, 36);
        }

    private:
        struct Bubble { float x, y, r, speed; };

        float artworkScale() const
        {
            return juce::jmax (0.1f, juce::jmin (1.0f, (float) getWidth() / 520.0f,
                                                (float) getHeight() / 480.0f));
        }

        juce::String statusText() const
        {
            static const char* steps[] = {
                "starting audio engine\xE2\x80\xA6",
                "opening core audio device",
                "scanning plugins\xE2\x80\xA6",
                "loading sample library",
                "warming the suds\xE2\x80\xA6",
                "ready \xE2\x96\xB8 entering studio"
            };
            if (statusOverride.isNotEmpty())
                return statusOverride;
            const int i = juce::jlimit (0, 5, (int) (progress * 5.999f));
            return juce::String::fromUTF8 (steps[i]);
        }

        void timerCallback() override
        {
            phase += 1.0f / 60.0f;

            // Ease the bar toward the latest real milestone (snap when close).
            progress += (progressTarget - progress) * 0.10f;
            if (std::abs (progressTarget - progress) < 0.005f) progress = progressTarget;

            // Safety net: if the host never reports completion (unexpected), don't
            // hang the splash forever — finish after a generous timeout.
            if (! bootDone && phase > 12.0f) finishBoot();

            if (bootDone && progress > 0.985f)
            {
                if (++doneFrames == 1)      enterButton.setVisible (true);  // reveal at 100%
                else if (doneFrames > 45)   finish();                        // ~0.75s hold, then enter
            }

            repaint();
        }

        void finish()
        {
            if (finished) return;
            finished = true;
            stopTimer();
            if (onFinished) onFinished();
        }

        std::unique_ptr<juce::Drawable> logo, wordmark;
        std::vector<Bubble> bubbles;
        juce::TextButton enterButton;
        juce::String statusOverride;
        float phase = 0.0f, progress = 0.0f, progressTarget = 0.12f;
        int   doneFrames = 0;
        bool  finished = false, bootDone = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SplashScreen)
    };
}
