#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "theme/Tokens.h"

namespace dishsoap
{
    // A small row of mutually-exclusive labelled segments — the shell's
    // view switcher (Arrange/Mix/Edit), the Simple↔Advanced toggle, and the
    // bottom-dock tabs are all just instances of this.
    //
    // It's built from real juce::TextButtons in a radio group, so we get
    // keyboard focus, hit-testing and the app LookAndFeel's button painting
    // for free (the accent "on" fill comes from buttonOnColourId). Selection
    // is exclusive because radio groups are scoped to the shared parent — each
    // SegmentedControl owns its own buttons, so their groups don't collide.
    class SegmentedControl : public juce::Component
    {
    public:
        std::function<void (int)> onChange;   // fires with the selected index

        explicit SegmentedControl (juce::StringArray items)
        {
            for (int i = 0; i < items.size(); ++i)
            {
                auto* b = buttons.add (new juce::TextButton (items[i]));
                // We manage exclusivity ourselves (see select()) rather than relying
                // on JUCE radio groups, which proved unreliable when the selection is
                // also driven externally — the old highlight could fail to clear.
                b->setClickingTogglesState (false);
                b->setLookAndFeel (&pillLnf);   // active = accent pill, inactive = text only
                b->onClick = [this, i] { select (i, true); };
                addAndMakeVisible (b);
            }
            applyColours();
            select (0, false);
        }

        ~SegmentedControl() override
        {
            for (auto* b : buttons) b->setLookAndFeel (nullptr);
        }

        // Re-pull palette colours so a runtime theme switch updates us (the
        // per-button setColour caches the value, so we re-apply on change).
        void lookAndFeelChanged() override { applyColours(); }

        // Reflect a selection made elsewhere. notify=false avoids feedback loops
        // when the owner is the one driving the change.
        void setSelected (int index, bool notify = false) { select (index, notify); }

        int selected() const
        {
            for (int i = 0; i < buttons.size(); ++i)
                if (buttons[i]->getToggleState())
                    return i;
            return -1;
        }

        // Tooltips live on the SEGMENTS, not the strip: hovering "Cut" should
        // say what Cut does, not describe the whole control.
        void setSegmentTooltips (const juce::StringArray& tips)
        {
            for (int i = 0; i < buttons.size() && i < tips.size(); ++i)
                buttons[i]->setTooltip (tips[i]);
        }

        // A sensible intrinsic width so the owner can size us in a strip.
        int preferredWidth (int perItem = 80) const
        {
            int visible = 0;
            for (auto* b : buttons)
                if (b->isVisible())
                    ++visible;
            return perItem * visible;
        }

        // Give each segment the width of its own label (spare room shared out
        // evenly) instead of equal widths. Saves room where labels differ a lot.
        void setSegmentsSizedToLabels (bool shouldSize)
        {
            sizedToLabels = shouldSize;
            resized();
        }

        // The width a segment needs to show its label in full at this height.
        int segmentWidthForLabel (int index, int height)
        {
            auto* b = buttons[index];
            return b != nullptr ? pillLnf.getTextButtonWidthToFitText (*b, height) : 0;
        }

        // The narrowest width that shows every visible label in full at this
        // height, with segments no narrower than minimumPerItem.
        int fittedWidth (int height, int minimumPerItem = 0)
        {
            int total = 0, widest = minimumPerItem, visible = 0;
            for (int i = 0; i < buttons.size(); ++i)
                if (buttons[i]->isVisible())
                {
                    const int w = juce::jmax (minimumPerItem, segmentWidthForLabel (i, height));
                    total += w;
                    widest = juce::jmax (widest, w);
                    ++visible;
                }
            return sizedToLabels ? total : widest * visible;
        }

        void setSegmentVisible (int index, bool visible)
        {
            if (juce::isPositiveAndBelow (index, buttons.size()))
            {
                buttons[index]->setVisible (visible);
                resized();
            }
        }

        void resized() override
        {
            auto r = getLocalBounds();
            int n = 0;
            for (auto* b : buttons)
                if (b->isVisible())
                    ++n;
            if (n == 0)
                return;

            // Equal shares, or each label's own width plus an equal share of
            // whatever is left over.
            juce::Array<int> widths;
            if (sizedToLabels)
            {
                int total = 0;
                for (int i = 0; i < buttons.size(); ++i)
                    if (buttons[i]->isVisible())
                    {
                        widths.add (segmentWidthForLabel (i, r.getHeight()));
                        total += widths.getLast();
                    }
                const int spare = r.getWidth() - total;
                for (auto& w : widths)
                    w = spare >= 0 ? w + spare / n
                                   : juce::roundToInt ((double) w * r.getWidth() / juce::jmax (1, total));
            }
            else
            {
                for (int i = 0; i < n; ++i)
                    widths.add (r.getWidth() / n);
            }

            int visibleIndex = 0;
            for (auto* b : buttons)
                if (b->isVisible())
                {
                    b->setBounds (visibleIndex == n - 1 ? r : r.removeFromLeft (widths[visibleIndex]));
                    ++visibleIndex;
                }
        }

        void paint (juce::Graphics& g) override
        {
            auto r = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (theme::colour::shadowSm);
            g.fillRoundedRectangle (r.translated (0.0f, 1.0f), theme::radius::md);
            g.setGradientFill ({ theme::colour::surface3.brighter (0.035f), r.getX(), r.getY(),
                                 theme::colour::surface2.darker (0.025f), r.getX(), r.getBottom(), false });
            g.fillRoundedRectangle (r, theme::radius::md);
            g.setColour (theme::colour::line);
            g.drawRoundedRectangle (r, theme::radius::md, 1.0f);
        }

    private:
        // The single source of truth for which segment is lit: turn exactly one
        // button on and every other off, then (optionally) fire onChange.
        void select (int index, bool notify)
        {
            for (int j = 0; j < buttons.size(); ++j)
                buttons[j]->setToggleState (j == index, juce::dontSendNotification);
            if (notify && onChange)
                onChange (index);
        }

        // Paints each segment: the selected one is a raised neutral chip with a
        // hairline (a view choice, not an "on" state, so it stays out of the
        // accent colour); the rest are text-only with a faint hover.
        struct PillLnF : public juce::LookAndFeel_V4
        {
            void drawButtonBackground (juce::Graphics& g, juce::Button& b,
                                       const juce::Colour&, bool isHighlighted, bool isDown) override
            {
                namespace c = theme::colour;
                const bool enabled = b.isEnabled();
                isHighlighted = isHighlighted && enabled;
                isDown = isDown && enabled;
                if (! enabled)
                    g.beginTransparencyLayer (0.42f);

                auto r = b.getLocalBounds().toFloat().reduced (2.5f);
                const float rr = theme::radius::sm;

                if (b.getToggleState())
                {
                    g.setColour (c::surface3);
                    g.fillRoundedRectangle (r, rr);
                    g.setColour (c::line.brighter (0.2f));
                    g.drawRoundedRectangle (r.reduced (0.5f), rr, 1.0f);
                }
                else if (isHighlighted || isDown)
                {
                    g.setColour (c::text.withAlpha (isDown ? 0.09f : 0.05f));
                    g.fillRoundedRectangle (r, rr);
                }

                if (! enabled)
                    g.endTransparencyLayer();

                if (enabled && b.hasKeyboardFocus (true))
                {
                    g.setColour (c::focusRing);
                    g.drawRoundedRectangle (r.reduced (1.5f), rr - 1.0f, 2.0f);
                }
            }

            juce::Font getTextButtonFont (juce::TextButton&, int h) override
            {
                return theme::type::ui (juce::jmin (13.0f, (float) h * 0.42f), true);
            }

            // One side inset for both drawing and measuring, so a segment sized
            // with getTextButtonWidthToFitText shows its label unsqueezed.
            static int sideInset (const juce::Font& font)
            {
                return juce::roundToInt (font.getHeight() * 0.6f);
            }

            int getTextButtonWidthToFitText (juce::TextButton& b, int h) override
            {
                const auto font = getTextButtonFont (b, h);
                return (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, b.getButtonText()))
                     + 2 * sideInset (font) + 1;
            }

            void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
            {
                const auto font = getTextButtonFont (b, b.getHeight());
                g.setFont (font);
                g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId
                                                              : juce::TextButton::textColourOffId)
                               .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));

                const int yIndent = juce::jmin (4, b.proportionOfHeight (0.3f));
                const int inset = sideInset (font);
                const int textWidth = b.getWidth() - 2 * inset;
                if (textWidth > 0)
                    g.drawFittedText (b.getButtonText(), inset, yIndent, textWidth,
                                      b.getHeight() - yIndent * 2, juce::Justification::centred, 1);
            }
            juce::Typeface::Ptr getTypefaceForFont (const juce::Font& f) override
            {
                return theme::type::typeface (f.isBold());
            }
        };

        void applyColours()
        {
            namespace c = theme::colour;
            for (auto* b : buttons)
            {
                b->setColour (juce::TextButton::textColourOffId, c::dim);
                b->setColour (juce::TextButton::textColourOnId,  c::text);
            }
            repaint();
        }

        PillLnF pillLnf;                       // declared before buttons → outlives them
        juce::OwnedArray<juce::TextButton> buttons;
        bool sizedToLabels = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SegmentedControl)
    };
}
