#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>
#include "theme/Tokens.h"
#include "EmptyState.h"
#include "ActionButton.h"
#include "../model/FuzzyMatch.h"

namespace dishsoap
{
    // A searchable preset list, shown as a callout from the preset name button.
    //
    // The PresetBar's menu is a PopupMenu, which structurally cannot do
    // type-to-filter - so with banks 11-16 deep plus user presets, finding one
    // by name means scrolling and reading. This is the same list in a component
    // that CAN take a search box: type to narrow, arrows to move, Enter to load.
    //
    // Deliberately not a replacement for the menu: the menu still has Save,
    // Export, A/B and the favourites toggle, and picking from a short bank is
    // faster there. This is for the case the menu is bad at.
    class PresetPicker : public juce::Component,
                         private juce::ListBoxModel
    {
    public:
        struct Row { juce::String label; bool isFactory; bool isFavourite; int index; juce::File file;
                     // Category + tags, for searching and for the right-hand
                     // column. Empty for factory presets and for user presets
                     // saved without any.
                     juce::String meta; };

        std::function<void (int /*entry index*/)> onChoose;
        // Managing USER presets from here is what makes this a browser rather
        // than a long menu. Factory presets are read-only, so the actions are
        // simply not offered for them.
        std::function<void (juce::File, juce::String /*newName*/)> onRename;
        std::function<void (juce::File)> onDelete;
        std::function<void()> onRefresh;   // metadata changed; rebuild the list

        PresetPicker (std::vector<Row> all, int currentIndex)
            : rows (std::move (all))
        {
            namespace c = theme::colour;

            addAndMakeVisible (search);
            search.setFont (theme::type::ui (14.0f));
            search.setIndents (10, 0);
            search.setJustification (juce::Justification::centredLeft);
            search.setTextToShowWhenEmpty ("Search presets...", c::dim);
            search.setColour (juce::TextEditor::backgroundColourId, c::surface3);
            search.setColour (juce::TextEditor::textColourId, c::text);
            search.setColour (juce::TextEditor::outlineColourId, c::line);
            search.onTextChange = [this] { refilter(); };
            search.onReturnKey  = [this] { chooseSelected(); };

            addAndMakeVisible (list);
            list.setRowHeight (theme::metrics::row);   // a full-size press target
            list.getViewport()->setScrollBarThickness (14);
            list.setColour (juce::ListBox::backgroundColourId, c::bg);

            refilter();

            // Start on the loaded preset, so opening the picker and pressing
            // Enter is a no-op rather than a surprise.
            for (int i = 0; i < (int) filtered.size(); ++i)
                if (filtered[(size_t) i].index == currentIndex)
                    { list.selectRow (i); break; }

            setSize (320, 428);
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (filtered.empty())
                paintEmptyState (g, list.getBounds().reduced (6), EmptyStateIcon::library,
                                 rows.empty() ? "No presets available" : "No matching presets",
                                 rows.empty() ? "Save a preset to begin building this collection."
                                              : "Try a shorter name, category, or tag.");
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (theme::space::sm);
            search.setBounds (r.removeFromTop (theme::metrics::control));
            r.removeFromTop (theme::space::xs);
            list.setBounds (r);
        }

        void visibilityChanged() override
        {
            if (isShowing())
                search.grabKeyboardFocus();
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            const int n = (int) filtered.size();
            if (n == 0)
                return false;

            if (key == juce::KeyPress::downKey || key == juce::KeyPress::upKey)
            {
                const int delta = key == juce::KeyPress::downKey ? 1 : -1;
                list.selectRow (juce::jlimit (0, n - 1, juce::jmax (0, list.getSelectedRow()) + delta));
                return true;
            }
            return false;
        }

    private:
        void refilter()
        {
            const auto q = search.getText().trim();
            filtered.clear();

            // Ranked, not just filtered: the closest name should be the one
            // Enter already has selected.
            std::vector<std::pair<int, Row>> scored;
            for (const auto& r : rows)
            {
                // Name first, then category/tags at a discount: a preset CALLED
                // "Bass" should still outrank one merely tagged bass.
                int s = search::fuzzyScore (q, r.label);
                if (s < 0 && r.meta.isNotEmpty())
                    if (const int ms = search::fuzzyScore (q, r.meta); ms >= 0)
                        s = ms / 2;
                if (s >= 0)
                    scored.push_back ({ s, r });
            }
            std::stable_sort (scored.begin(), scored.end(),
                              [] (const auto& a, const auto& b) { return a.first > b.first; });
            for (auto& p : scored)
                filtered.push_back (p.second);

            list.updateContent();
            if (! filtered.empty() && list.getSelectedRow() < 0)
                list.selectRow (0);
            repaint();
        }

        void chooseSelected()
        {
            const int row = list.getSelectedRow();
            if (row < 0 || row >= (int) filtered.size())
                return;
            if (onChoose) onChoose (filtered[(size_t) row].index);
        }

        int getNumRows() override { return (int) filtered.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (row < 0 || row >= (int) filtered.size())
                return;
            namespace c = theme::colour;
            const auto& r = filtered[(size_t) row];

            if (selected)
            {
                g.setGradientFill ({ c::accent2.withAlpha (0.18f), 0.0f, 0.0f,
                                     c::accent.withAlpha (0.07f), (float) w, 0.0f, false });
                g.fillRect (0, 0, w, h);
                g.setColour (c::accent2);
                g.fillRect (0, 4, 2, juce::jmax (0, h - 8));
            }

            g.setColour (c::lineSoft);
            g.fillRect (8, h - 1, juce::jmax (0, w - 16), 1);

            // A star for a favourite, and the bank it came from on the right -
            // the same information the menu's section headers carried, kept
            // now that the list is flat and re-ordered by relevance.
            if (r.isFavourite)
            {
                g.setColour (c::accent2);
                g.setFont (theme::type::ui (12.0f, true));
                g.drawText ("*", 6, 0, 12, h, juce::Justification::centred);
            }

            // Your own presets carry an options button (rename, tags, delete):
            // what a right-click on the row opens. Factory presets are read-only.
            const int trailing = r.isFactory ? 0 : optionsWidth;
            if (! r.isFactory)
            {
                g.setColour (c::dim);
                const float cx = (float) w - (float) optionsWidth * 0.5f, cy = (float) h * 0.5f;
                for (int dot = -1; dot <= 1; ++dot)
                    g.fillEllipse (cx + (float) dot * 5.0f - 1.5f, cy - 1.5f, 3.0f, 3.0f);
            }

            g.setColour (c::dim);
            g.setFont (theme::type::ui (11.0f));
            g.drawText (r.isFactory ? "factory" : "yours", w - 56 - trailing, 0, 50, h,
                        juce::Justification::centredRight);

            g.setColour (c::text);
            g.setFont (theme::type::ui (13.0f));
            const int textRoom = w - 80 - trailing;
            const int nameW = r.meta.isNotEmpty() ? textRoom / 2 : textRoom;
            g.drawText (r.label, 20, 0, nameW, h, juce::Justification::centredLeft);

            // Category/tags in the middle, dimmed - present when it helps, and
            // silent for every preset that has none.
            if (r.meta.isNotEmpty())
            {
                g.setColour (c::faint);
                g.setFont (theme::type::ui (11.0f));
                g.drawText (r.meta, 20 + nameW + 6, 0, textRoom - nameW - 6, h,
                            juce::Justification::centredLeft);
            }
        }

        static constexpr int optionsWidth = 44;   // the options button at the end of a user preset's row

        void listBoxItemClicked (int row, const juce::MouseEvent& e) override
        {
            list.selectRow (row);

            // The options button at the end of one of your own presets, or a
            // right-click anywhere on it.
            const bool inRows = row >= 0 && row < (int) filtered.size();
            const bool onOptions = inRows && ! filtered[(size_t) row].isFactory
                && e.x >= (e.eventComponent != nullptr ? e.eventComponent->getWidth() : list.getWidth())
                              - optionsWidth;
            if (e.mods.isPopupMenu() || onOptions)
            {
                if (row < 0 || row >= (int) filtered.size())
                    return;
                const auto& r = filtered[(size_t) row];
                if (r.isFactory)
                    return;   // factory presets ship read-only; nothing to offer

                juce::PopupMenu m;
                m.addSectionHeader (r.label);
                m.addItem (1, "Rename...");
                m.addItem (3, "Edit category and tags...");
                m.addItem (2, "Delete...");
                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                    [this, r] (int result)
                    {
                        if (result == 1) promptRename (r);
                        else if (result == 2) promptDelete (r);
                        else if (result == 3) promptMeta (r);
                    });
                return;
            }

            chooseSelected();
        }

        void promptRename (const Row& r)
        {
            auto win = std::make_shared<juce::AlertWindow> (
                "Rename preset", juce::String(), juce::MessageBoxIconType::NoIcon);
            win->addTextEditor ("n", r.label);
            win->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            applyAlertActionRole (*win, "Rename", ActionRole::primary);
            applyAlertActionRole (*win, "Cancel", ActionRole::quiet);
            win->enterModalState (true, juce::ModalCallbackFunction::create (
                [safe = juce::Component::SafePointer<PresetPicker> (this), win, r] (int res)
                {
                    if (safe == nullptr) return;
                    const auto name = win->getTextEditorContents ("n").trim();
                    if (res == 1 && name.isNotEmpty() && safe->onRename)
                        safe->onRename (r.file, name);
                }), false);
        }

        void promptMeta (const Row& r)
        {
            const auto m = PresetManager::readMeta (r.file);
            auto win = std::make_shared<juce::AlertWindow> (
                "Category and tags", r.label, juce::MessageBoxIconType::NoIcon);
            win->addTextEditor ("c", m.category, "Category");
            win->addTextEditor ("t", m.tags, "Tags");
            win->addTextEditor ("a", m.author, "Author");
            win->addButton ("Save",   1, juce::KeyPress (juce::KeyPress::returnKey));
            win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            applyAlertActionRole (*win, "Save", ActionRole::primary);
            applyAlertActionRole (*win, "Cancel", ActionRole::quiet);
            win->enterModalState (true, juce::ModalCallbackFunction::create (
                [safe = juce::Component::SafePointer<PresetPicker> (this), win, r] (int res)
                {
                    if (res != 1) return;
                    PresetManager::PresetMeta meta;
                    meta.category = win->getTextEditorContents ("c").trim();
                    meta.tags     = win->getTextEditorContents ("t").trim();
                    meta.author   = win->getTextEditorContents ("a").trim();
                    // Rewrites the attributes only, never the state blob:
                    // retagging a preset must not risk its sound.
                    PresetManager::writeMeta (r.file, meta);
                    if (safe != nullptr && safe->onRefresh) safe->onRefresh();
                }), false);
        }

        void promptDelete (const Row& r)
        {
            // Deleting a file the user made deserves a confirmation that names
            // it - "are you sure" beside a list is not enough to act on.
            auto* w = new juce::AlertWindow ("Delete preset",
                                             "Delete \"" + r.label + "\"? This cannot be undone.",
                                             juce::MessageBoxIconType::QuestionIcon);
            w->addButton ("Delete", 1);
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            applyAlertActionRole (*w, "Delete", ActionRole::danger);
            applyAlertActionRole (*w, "Cancel", ActionRole::quiet);
            w->enterModalState (true, juce::ModalCallbackFunction::create (
                [safe = juce::Component::SafePointer<PresetPicker> (this), r] (int res)
                {
                    if (res == 1 && safe != nullptr && safe->onDelete) safe->onDelete (r.file);
                }), true);
        }

        std::vector<Row> rows, filtered;
        juce::TextEditor search;
        juce::ListBox    list { "presets", this };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetPicker)
    };
}
