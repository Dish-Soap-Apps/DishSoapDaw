#pragma once

#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

#include "ShellButton.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    // The bar that appears over the timeline while something is selected. It
    // puts the things a right-click offers where they can be seen and pressed:
    // for a clip, Edit, Split, Duplicate, Mute, Delete and More (the full
    // menu); for a time range, a way to clear it. The cross dismisses the
    // selection. The MIDI editors show the same bar for selected notes, with
    // Duplicate, Delete and, where the editor has a note menu, Velocity and
    // More.
    //
    // It holds no state: its owner tells it what is selected and it reports
    // presses back.
    class SelectionActionBar : public juce::Component
    {
    public:
        std::function<void()> onEdit, onSplit, onDuplicate, onMute, onDelete, onMore,
                              onVelocity, onDeselect, onClearRange;

        static constexpr int padding = 4;   // around the buttons
        static constexpr int height = theme::metrics::control + 2 * padding;

        SelectionActionBar()
        {
            setTitle ("Selection actions");
            setFocusContainerType (FocusContainerType::focusContainer);

            auto svg = [] (const char* d) { return juce::Drawable::parseSVGPath (d); };

            edit.setButtonText ("Edit");
            edit.setIcon (svg ("M4 20l1-4.2L16.3 4.5a2.1 2.1 0 0 1 3 3L8.2 19zM14.5 6.5l3 3"));
            edit.setStyle (ShellTextButton::Style::prominent);
            edit.setTooltip ("Open the clip in its editor");
            edit.onClick = [this] { if (onEdit) onEdit(); };

            split.setButtonText ("Split");
            split.setIcon (svg ("M3.5 6a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0M3.5 18a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0-5 0M8 7.6L20 18M8 16.4L20 6"));
            split.onClick = [this] { if (onSplit) onSplit(); };

            duplicate.setButtonText ("Duplicate");
            {
                juce::Path icon;
                icon.addRoundedRectangle (8.0f, 8.0f, 12.0f, 12.0f, 2.0f);
                icon.addPath (svg ("M16 8V6a2 2 0 0 0-2-2H6a2 2 0 0 0-2 2v8a2 2 0 0 0 2 2h2"));
                duplicate.setIcon (icon);
            }
            duplicate.setTooltip ("Duplicate the selected clip after itself");
            duplicate.onClick = [this] { if (onDuplicate) onDuplicate(); };

            velocity.setButtonText ("Velocity");
            {
                // Three stems with heads, the way a velocity lane draws notes.
                juce::Path icon = svg ("M6 20v-7M12 20V8M18 20v-4");
                icon.addEllipse (4.0f, 9.0f, 4.0f, 4.0f);
                icon.addEllipse (10.0f, 4.0f, 4.0f, 4.0f);
                icon.addEllipse (16.0f, 12.0f, 4.0f, 4.0f);
                velocity.setIcon (icon);
            }
            velocity.setTooltip ("Set how hard the selected notes are played: pick a value or type one");
            velocity.onClick = [this] { if (onVelocity) onVelocity(); };

            mute.setIcon (svg ("M4 9.5v5h3.5l4.5 4V5.5l-4.5 4zM16 9.5l5 5M21 9.5l-5 5"));
            mute.setTitle ("Mute clip");
            mute.setTooltip ("Mute or unmute the selected clip");
            mute.onClick = [this] { if (onMute) onMute(); };

            remove.setIcon (svg ("M4 7h16M9 7V4.5h6V7M6.5 7l1 12.5h9l1-12.5M10 11v5M14 11v5"));
            remove.setStyle (ShellTextButton::Style::danger);
            remove.setTitle ("Delete clip");
            remove.setTooltip ("Delete the selected clip");
            remove.onClick = [this] { if (onDelete) onDelete(); };

            more.setIcon (svg ("M5 12h.01M12 12h.01M19 12h.01"));
            more.setTitle ("More clip actions");
            more.setTooltip ("Everything else you can do with this clip");
            more.onClick = [this] { if (onMore) onMore(); };

            clearRange.setButtonText ("Clear");
            clearRange.setTooltip ("Clear the time range");
            clearRange.onClick = [this] { if (onClearRange) onClearRange(); };

            deselect.setIcon (svg ("M6 6l12 12M18 6L6 18"));
            deselect.setTitle ("Deselect");
            deselect.setTooltip ("Deselect");
            deselect.onClick = [this] { if (onDeselect) onDeselect(); };

            for (auto* button : allButtons())
                addChildComponent (button);
        }

        // One or more clips are selected; `name` is the one commands act on.
        void showClip (const juce::String& name, int selectedCount, bool canSplit, bool muted)
        {
            label = name.isNotEmpty() ? name : juce::String ("Clip");
            if (selectedCount > 1)
                label << "  +" << (selectedCount - 1);
            setTitle ("Actions for " + label);
            split.setEnabled (canSplit);
            split.setTooltip (canSplit ? "Split the clip at the playhead"
                                       : "Move the playhead inside the clip to split it there");
            mute.setToggleState (muted, juce::dontSendNotification);
            duplicate.setTooltip ("Duplicate the selected clip after itself");
            remove.setTitle ("Delete clip");
            remove.setTooltip ("Delete the selected clip");
            more.setTitle ("More clip actions");
            more.setTooltip ("Everything else you can do with this clip");
            setMode (Mode::clip);
        }

        // A time range is selected and no clip is.
        void showTimeRange (const juce::String& description)
        {
            label = description;
            setTitle (description);
            setMode (Mode::range);
        }

        // Notes are selected in a MIDI editor. `hasMenu` says whether the
        // editor has more to offer than the buttons here.
        void showNotes (int selectedCount, bool hasMenu)
        {
            label = juce::String (selectedCount) + (selectedCount == 1 ? " note" : " notes");
            setTitle ("Actions for " + label);
            duplicate.setTooltip ("Duplicate the selected notes after themselves");
            remove.setTitle ("Delete notes");
            remove.setTooltip ("Delete the selected notes");
            more.setTitle ("More note actions");
            more.setTooltip ("Everything else you can do with these notes");
            setMode (hasMenu ? Mode::notesWithMenu : Mode::notes);
        }

        // Wide enough to show the label and every button.
        int preferredWidth() const
        {
            return 2 * padding + labelWidth() + dividerWidth + buttonsWidth();
        }

        juce::Component& moreAnchor() noexcept       { return more; }
        juce::Component& velocityAnchor() noexcept   { return velocity; }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            const auto area = getLocalBounds().toFloat().reduced (0.5f);
            g.setColour (c::shadowMd.withMultipliedAlpha (0.55f));
            g.fillRoundedRectangle (area.translated (0.0f, 3.0f), theme::radius::lg);
            g.setColour (c::surface2);
            g.fillRoundedRectangle (area, theme::radius::lg);
            g.setColour (c::line);
            g.drawRoundedRectangle (area, theme::radius::lg, 1.0f);

            g.setColour (c::text);
            g.setFont (labelFont());
            g.drawText (label, labelArea.reduced (labelPad, 0), juce::Justification::centredLeft, true);

            g.setColour (c::line);
            for (const int x : dividers)
                g.fillRect (x, getHeight() / 2 - 11, 1, 22);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (padding);
            dividers.clear();

            // Buttons keep their size and the right-hand side; the label takes
            // what is left and shortens with an ellipsis if it has to.
            const auto shown = shownButtons();
            labelArea = r.removeFromLeft (juce::jmax (0, r.getWidth() - buttonsWidth() - dividerWidth));
            dividers.push_back (r.getX() + dividerWidth / 2);
            r.removeFromLeft (dividerWidth);

            for (auto* button : shown)
            {
                // The cross stands a little apart: it dismisses, the rest act.
                if (button == &deselect && shown.size() > 1)
                {
                    dividers.push_back (r.getX() + dividerWidth / 2 - gap);
                    r.removeFromLeft (dividerWidth - gap);
                }
                button->setBounds (r.removeFromLeft (buttonWidth (*button)));
                r.removeFromLeft (gap);
            }
        }

    private:
        static constexpr int gap = 2, dividerWidth = 9, labelPad = 10, labelMax = 180;

        static juce::Font labelFont()   { return theme::type::ui (13.0f, true); }

        int labelWidth() const
        {
            const auto text = juce::GlyphArrangement::getStringWidth (labelFont(), label);
            return juce::jmin (labelMax, (int) std::ceil (text)) + 2 * labelPad;
        }

        // Every shown button, the gaps between them, and the extra space the
        // divider before the cross takes.
        int buttonsWidth() const
        {
            const auto shown = shownButtons();
            int width = 0;
            for (auto* button : shown)
                width += buttonWidth (*button) + gap;
            width -= gap;
            if (shown.size() > 1)
                width += dividerWidth - gap;
            return width;
        }

        static int buttonWidth (const ShellTextButton& button)
        {
            return button.getButtonText().isEmpty() ? theme::metrics::control : button.preferredWidth();
        }

        std::vector<ShellTextButton*> allButtons()
        {
            return { &edit, &split, &duplicate, &mute, &remove, &velocity, &more, &clearRange, &deselect };
        }

        enum class Mode { clip, range, notes, notesWithMenu };

        // The cross always comes last. A time range has only "Clear", which is
        // its dismissal, so it needs no cross as well.
        std::vector<ShellTextButton*> shownButtons()
        {
            switch (mode)
            {
                case Mode::clip:          return { &edit, &split, &duplicate, &mute, &remove, &more, &deselect };
                case Mode::notes:         return { &duplicate, &remove, &deselect };
                case Mode::notesWithMenu: return { &velocity, &duplicate, &remove, &more, &deselect };
                case Mode::range:         break;
            }
            return { &clearRange };
        }
        std::vector<const ShellTextButton*> shownButtons() const
        {
            std::vector<const ShellTextButton*> shown;
            for (auto* button : const_cast<SelectionActionBar*> (this)->shownButtons())
                shown.push_back (button);
            return shown;
        }

        void setMode (Mode newMode)
        {
            mode = newMode;
            for (auto* button : allButtons())
                button->setVisible (false);
            for (auto* button : shownButtons())
                button->setVisible (true);
            resized();
            repaint();
        }

        ShellTextButton edit, split, duplicate, mute, remove, velocity, more, clearRange, deselect;
        juce::String label;
        juce::Rectangle<int> labelArea;
        std::vector<int> dividers;
        Mode mode = Mode::clip;
    };
}
