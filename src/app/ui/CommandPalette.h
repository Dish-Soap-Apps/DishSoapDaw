#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>
#include <algorithm>
#include "theme/Tokens.h"
#include "EmptyState.h"
#include "../model/FuzzyMatch.h"

namespace dishsoap
{
    // Type-to-run for every menu command in the app.
    //
    // The entries are not written out here: the host walks the SAME PopupMenus
    // the toolbar Menu button and the native menu bar are built from, so a
    // command added to a menu is in the palette the moment it exists, and one
    // removed cannot linger here as a dead entry.
    class CommandPalette : public juce::Component,
                           private juce::ListBoxModel
    {
    public:
        struct Entry { juce::String menu, name; int itemId = 0; };

        std::function<void (int)> onRun;     // fires with the chosen item id
        std::function<void()>     onClose;

        explicit CommandPalette (std::vector<Entry> all)
            : entries (std::move (all))
        {
            namespace c = theme::colour;

            addAndMakeVisible (search);
            search.setFont (theme::type::ui (15.0f));
            search.setIndents (10, 0);
            search.setJustification (juce::Justification::centredLeft);
            search.setTextToShowWhenEmpty ("Type a command...", c::dim);
            search.setColour (juce::TextEditor::backgroundColourId, c::surface3);
            search.setColour (juce::TextEditor::textColourId, c::text);
            search.setColour (juce::TextEditor::outlineColourId, c::line);
            search.onTextChange = [this] { refilter(); };
            // Return runs the highlighted row, so the whole interaction is
            // type-then-Enter without ever leaving the keyboard.
            search.onReturnKey = [this] { runSelected(); };

            addAndMakeVisible (list);
            list.setRowHeight (theme::metrics::row);
            list.getViewport()->setScrollBarThickness (14);
            list.setColour (juce::ListBox::backgroundColourId, c::bg);

            refilter();
            setSize (520, 452);
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (filtered.empty())
                paintEmptyState (g, list.getBounds().reduced (8), EmptyStateIcon::inspector,
                                 "No matching command",
                                 "Try fewer characters or search for the menu where it lives.");
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (theme::space::md);
            search.setBounds (r.removeFromTop (theme::metrics::controlLarge));
            r.removeFromTop (theme::space::sm);
            list.setBounds (r);
        }

        void visibilityChanged() override
        {
            if (isShowing())
                search.grabKeyboardFocus();
        }

        // Up/Down move the highlight while the caret stays in the search box -
        // a palette that makes you click the list is a menu with extra steps.
        bool keyPressed (const juce::KeyPress& key) override
        {
            const int rows = (int) filtered.size();
            if (rows == 0)
                return false;

            if (key == juce::KeyPress::downKey || key == juce::KeyPress::upKey)
            {
                const int delta = key == juce::KeyPress::downKey ? 1 : -1;
                const int next = juce::jlimit (0, rows - 1, juce::jmax (0, list.getSelectedRow()) + delta);
                list.selectRow (next);
                return true;
            }
            if (key == juce::KeyPress::escapeKey)
            {
                if (onClose) onClose();
                return true;
            }
            return false;
        }

    private:
        void refilter()
        {
            const auto q = search.getText().trim();
            filtered.clear();

            // Fuzzy-matched and RANKED: with every menu command in one list,
            // filtering alone still leaves you scanning. The best match should
            // be the one Enter already has selected.
            std::vector<std::pair<int, Entry>> scored;
            for (const auto& e : entries)
            {
                const int byName = search::fuzzyScore (q, e.name);
                const int byMenu = search::fuzzyScore (q, e.menu + " " + e.name);
                const int best = juce::jmax (byName, byMenu);
                if (best >= 0)
                    scored.push_back ({ best, e });
            }
            std::stable_sort (scored.begin(), scored.end(),
                              [] (const auto& a, const auto& b) { return a.first > b.first; });
            for (auto& p : scored)
                filtered.push_back (p.second);

            list.updateContent();
            list.selectRow (filtered.empty() ? -1 : 0);   // Enter always has a target
            repaint();
        }

        void runSelected()
        {
            const int row = list.getSelectedRow();
            if (row < 0 || row >= (int) filtered.size())
                return;
            const int id = filtered[(size_t) row].itemId;
            // onClose destroys this palette (its window owns it), so take the
            // run callback onto the stack first; reading the member after the
            // close was a use-after-free.
            const auto run = onRun;
            // Close FIRST: several commands open a dialog of their own, and
            // two overlays fighting over focus is the worst of both.
            if (onClose) onClose();
            if (run) run (id);
        }

        int getNumRows() override { return (int) filtered.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (row < 0 || row >= (int) filtered.size())
                return;
            namespace c = theme::colour;
            const auto& e = filtered[(size_t) row];

            if (selected)
            {
                g.setGradientFill ({ c::accent2.withAlpha (0.18f), 0.0f, 0.0f,
                                     c::accent.withAlpha (0.08f), (float) w, 0.0f, false });
                g.fillRect (0, 0, w, h);
                g.setColour (c::accent2);
                g.fillRect (0, 4, 2, juce::jmax (0, h - 8));
            }

            g.setColour (c::lineSoft);
            g.fillRect (8, h - 1, juce::jmax (0, w - 16), 1);

            // The menu it lives in, dim on the right: it disambiguates
            // same-named items and teaches where to find the command again.
            const auto menuFont = theme::type::ui (11.0f);
            const int menuW = (int) juce::GlyphArrangement::getStringWidth (menuFont, e.menu) + 12;
            g.setColour (c::dim);
            g.setFont (menuFont);
            g.drawText (e.menu, w - menuW - 8, 0, menuW, h, juce::Justification::centredRight);

            g.setColour (c::text);
            g.setFont (theme::type::ui (13.0f));
            g.drawText (e.name, 10, 0, w - menuW - 24, h, juce::Justification::centredLeft);
        }

        void listBoxItemClicked (int row, const juce::MouseEvent&) override
        {
            list.selectRow (row);
            runSelected();
        }

        std::vector<Entry> entries, filtered;
        juce::TextEditor search;
        juce::ListBox    list { "commands", this };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CommandPalette)
    };
}
