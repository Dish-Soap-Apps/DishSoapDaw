#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "GuidedTourLayout.h"
#include "theme/Tokens.h"

#include <functional>
#include <utility>
#include <vector>

namespace dishsoap
{
    // Modal-in-spirit coach marks that point at the real interface rather than
    // showing screenshots.  Targets are SafePointers because panels can change
    // visibility while the tour is open.
    class GuidedTourOverlay final : public juce::Component,
                                    private juce::Timer
    {
    public:
        struct Step
        {
            juce::Component::SafePointer<juce::Component> target;
            juce::String title;
            juce::String body;
        };

        explicit GuidedTourOverlay (std::vector<Step> tourSteps)
            : steps (std::move (tourSteps))
        {
            setTitle ("Dish Soap guided tour");
            setDescription ("An interactive introduction to the main workspace");
            setWantsKeyboardFocus (true);
            setFocusContainerType (FocusContainerType::keyboardFocusContainer);

            titleLabel.setFont (theme::type::ui (21.0f, true));
            titleLabel.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (titleLabel);

            bodyLabel.setFont (theme::type::body());
            bodyLabel.setJustificationType (juce::Justification::topLeft);
            bodyLabel.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (bodyLabel);

            progressLabel.setFont (theme::type::mono (11.0f));
            progressLabel.setJustificationType (juce::Justification::centredLeft);
            progressLabel.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (progressLabel);

            backButton.setTooltip ("Previous tour step (Left Arrow)");
            backButton.onClick = [this] { showStep (index - 1); };
            addAndMakeVisible (backButton);

            nextButton.setTooltip ("Next tour step (Right Arrow)");
            nextButton.onClick = [this] { advance(); };
            addAndMakeVisible (nextButton);

            skipButton.setTooltip ("Close the guided tour (Escape)");
            skipButton.onClick = [this] { finish (false); };
            addAndMakeVisible (skipButton);

            applyColours();
            startTimerHz (12);
            showStep (0);
        }

        std::function<void (bool completed)> onFinished;

        void lookAndFeelChanged() override
        {
            applyColours();
        }

        void paint (juce::Graphics& g) override
        {
            const auto full = getLocalBounds();
            const auto hole = highlightBounds();
            const auto shade = juce::Colours::black.withAlpha (0.72f);

            g.setColour (shade);
            if (hole.isEmpty())
                g.fillRect (full);
            else
            {
                g.fillRect (full.withBottom (hole.getY()));
                g.fillRect (full.withTop (hole.getBottom()));
                g.fillRect (juce::Rectangle<int> (full.getX(), hole.getY(),
                                                  hole.getX() - full.getX(), hole.getHeight()));
                g.fillRect (juce::Rectangle<int> (hole.getRight(), hole.getY(),
                                                  full.getRight() - hole.getRight(), hole.getHeight()));

                g.setColour (theme::colour::accent.withAlpha (0.24f));
                g.drawRoundedRectangle (hole.expanded (4).toFloat(), theme::radius::lg + 4.0f, 7.0f);
                g.setColour (theme::colour::accent);
                g.drawRoundedRectangle (hole.toFloat(), theme::radius::lg, 2.0f);

                // A short illuminated lead makes the relationship between the
                // explanation and its real control unambiguous on busy screens.
                const auto target = connectorOrigin (hole.toFloat(), cardBounds.getCentre().toFloat());
                const auto origin = connectorOrigin (cardBounds.toFloat(), target);
                g.setColour (theme::colour::shadow);
                g.drawLine ({ origin.translated (0.0f, 2.0f), target.translated (0.0f, 2.0f) }, 4.0f);
                g.setColour (theme::colour::accent.withAlpha (0.72f));
                g.drawLine ({ origin, target }, 1.5f);
                g.fillEllipse (target.x - 3.5f, target.y - 3.5f, 7.0f, 7.0f);
            }

            auto card = cardBounds.toFloat();
            g.setColour (theme::colour::shadowLg);
            g.fillRoundedRectangle (card.translated (0.0f, 7.0f), theme::radius::lg);
            g.setGradientFill ({ theme::colour::surface3.brighter (0.035f), card.getX(), card.getY(),
                                 theme::colour::surface, card.getX(), card.getBottom(), false });
            g.fillRoundedRectangle (card, theme::radius::lg);
            g.setColour (theme::colour::line);
            g.drawRoundedRectangle (card, theme::radius::lg, 1.0f);
            g.setColour (theme::colour::accent);
            g.fillRoundedRectangle (card.withHeight (4.0f), 2.0f);

            g.setColour (theme::colour::accent2.withAlpha (0.86f));
            g.setFont (theme::type::mono (9.5f).boldened());
            g.drawText (juce::String::fromUTF8 ("DISH SOAP  \xE2\x80\xA2  QUICK TOUR"),
                        eyebrowBounds, juce::Justification::centredLeft);

            paintProgress (g);
        }

        void resized() override
        {
            updateLayout();
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey) { finish (false); return true; }
            if (key == juce::KeyPress::leftKey)   { showStep (index - 1); return true; }
            if (key == juce::KeyPress::rightKey || key == juce::KeyPress::returnKey)
            {
                advance();
                return true;
            }
            return false;
        }

    private:
        juce::Rectangle<int> highlightBounds() const
        {
            if (steps.empty() || index < 0 || index >= (int) steps.size())
                return {};
            auto* target = steps[(size_t) index].target.getComponent();
            if (target == nullptr || ! target->isShowing())
                return {};
            return getLocalArea (target, target->getLocalBounds()).expanded (8)
                .getIntersection (getLocalBounds().reduced (5));
        }

        void showStep (int requested)
        {
            if (steps.empty()) { finish (true); return; }
            index = juce::jlimit (0, (int) steps.size() - 1, requested);
            const auto& step = steps[(size_t) index];
            titleLabel.setText (step.title, juce::dontSendNotification);
            bodyLabel.setText (step.body, juce::dontSendNotification);
            progressLabel.setText ("STEP " + juce::String (index + 1) + " / " + juce::String (steps.size()),
                                   juce::dontSendNotification);
            backButton.setEnabled (index > 0);
            nextButton.setButtonText (index + 1 == (int) steps.size() ? "Done" : "Next");
            updateLayout();
            repaint();
            if (nextButton.isShowing())
                nextButton.grabKeyboardFocus();
        }

        void advance()
        {
            if (index + 1 >= (int) steps.size()) finish (true);
            else                                  showStep (index + 1);
        }

        void finish (bool completed)
        {
            if (finishing) return;
            finishing = true;
            if (onFinished) onFinished (completed);
        }

        void updateLayout()
        {
            cardBounds = guidedTourCardBounds (getLocalBounds(), highlightBounds());
            auto content = cardBounds.reduced (theme::space::xl, theme::space::lg);
            eyebrowBounds = content.removeFromTop (16);
            titleLabel.setBounds (content.removeFromTop (29));
            content.removeFromTop (2);
            bodyLabel.setBounds (content.removeFromTop (68));
            content.removeFromTop (4);
            progressTrackBounds = content.removeFromTop (16).reduced (1, 3);
            auto controls = content.removeFromBottom (34);
            progressLabel.setBounds (controls.removeFromLeft (92));
            skipButton.setBounds (controls.removeFromLeft (86).reduced (3, 1));
            nextButton.setBounds (controls.removeFromRight (86));
            controls.removeFromRight (theme::space::sm);
            backButton.setBounds (controls.removeFromRight (78));
        }

        void timerCallback() override
        {
            const auto now = highlightBounds();
            if (now != lastHighlight)
            {
                lastHighlight = now;
                updateLayout();
                repaint();
            }
        }

        static juce::Point<float> connectorOrigin (juce::Rectangle<float> card,
                                                    juce::Point<float> target)
        {
            const auto centre = card.getCentre();
            const float dx = target.x - centre.x;
            const float dy = target.y - centre.y;
            if (std::abs (dx) * card.getHeight() > std::abs (dy) * card.getWidth())
                return { dx < 0.0f ? card.getX() : card.getRight(),
                         juce::jlimit (card.getY() + 18.0f, card.getBottom() - 18.0f, target.y) };
            return { juce::jlimit (card.getX() + 18.0f, card.getRight() - 18.0f, target.x),
                     dy < 0.0f ? card.getY() : card.getBottom() };
        }

        void paintProgress (juce::Graphics& g) const
        {
            if (steps.empty() || progressTrackBounds.isEmpty())
                return;

            const auto track = progressTrackBounds.toFloat();
            const int count = (int) steps.size();
            const float left = track.getX() + 4.0f;
            const float right = track.getRight() - 4.0f;
            const float y = track.getCentreY();
            const float progress = count > 1 ? (float) index / (float) (count - 1) : 1.0f;

            g.setColour (theme::colour::line);
            g.drawLine (left, y, right, y, 2.0f);
            g.setColour (theme::colour::accent.withAlpha (0.78f));
            g.drawLine (left, y, left + (right - left) * progress, y, 2.0f);

            for (int i = 0; i < count; ++i)
            {
                const float x = count > 1 ? juce::jmap ((float) i, 0.0f, (float) (count - 1), left, right)
                                          : track.getCentreX();
                const bool current = i == index;
                g.setColour (i <= index ? theme::colour::accent : theme::colour::surface3);
                const float radius = current ? 4.5f : 3.0f;
                g.fillEllipse (x - radius, y - radius, radius * 2.0f, radius * 2.0f);
                if (current)
                {
                    g.setColour (theme::colour::accent2.withAlpha (0.75f));
                    g.drawEllipse (x - radius - 2.0f, y - radius - 2.0f,
                                   radius * 2.0f + 4.0f, radius * 2.0f + 4.0f, 1.0f);
                }
            }
        }

        void applyColours()
        {
            titleLabel.setColour (juce::Label::textColourId, theme::colour::text);
            bodyLabel.setColour (juce::Label::textColourId, theme::colour::dim);
            progressLabel.setColour (juce::Label::textColourId, theme::colour::faint);
            nextButton.setColour (juce::TextButton::buttonColourId, theme::colour::accent);
            nextButton.setColour (juce::TextButton::textColourOffId, theme::colour::accentInk);
            skipButton.setColour (juce::TextButton::textColourOffId, theme::colour::dim);
            repaint();
        }

        std::vector<Step> steps;
        int index = 0;
        bool finishing = false;
        juce::Rectangle<int> cardBounds;
        juce::Rectangle<int> lastHighlight;
        juce::Rectangle<int> eyebrowBounds, progressTrackBounds;
        juce::Label titleLabel, bodyLabel, progressLabel;
        juce::TextButton backButton { "Back" }, nextButton { "Next" }, skipButton { "Skip tour" };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuidedTourOverlay)
    };
}
