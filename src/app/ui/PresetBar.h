#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "../presets/PresetManager.h"
#include "theme/Tokens.h"
#include "PresetPicker.h"
#include "StatusBanner.h"
#include <array>

namespace dishsoap
{
    // The strip across the top of a plugin window: a unified preset browser.
    // Factory presets (the plugin's built-in programs) and user .dishsoappreset
    // files appear in ONE list with prev/next + pick, plus Save / Export /
    // Import for sharing.
    class PresetBar : public juce::Component,
                      private juce::Timer
    {
    public:
        std::function<void()> onStateChanged;

        explicit PresetBar (juce::AudioPluginInstance& inst) : instance (inst)
        {
            auto style = [this] (juce::TextButton& b)
            {
                addAndMakeVisible (b);
                b.setColour (juce::TextButton::buttonColourId, theme::colour::surface3);
                b.setColour (juce::TextButton::textColourOffId, theme::colour::text);
            };
            style (prevBtn); style (nextBtn); style (nameBtn); style (abBtn);
            prevBtn.setTitle ("Previous preset");
            prevBtn.setTooltip ("Load the previous preset");
            nextBtn.setTitle ("Next preset");
            nextBtn.setTooltip ("Load the next preset");
            prevBtn.onClick = [this] { step (-1); };
            nextBtn.onClick = [this] { step (+1); };
            nameBtn.onClick = [this] { showMenu(); };
            abBtn.onClick   = [this] { toggleAB(); };
            abBtn.setTooltip ("Compare two settings. Click to switch between A and B; "
                              "whatever you tweak is kept in the slot you are on.");

            // Both slots start as what the plugin is doing right now, so the
            // first switch to B is a no-op rather than a jump to silence.
            instance.getStateInformation (slots[0].state);
            slots[1].state = slots[0].state;

            rebuildList();
            for (auto& s : slots) { s.label = nameBtn.getButtonText(); s.entry = current; }
            updateAbButton();
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::bar (g, getLocalBounds().toFloat(), theme::colour::surface);
            g.setGradientFill ({ theme::colour::accent2.withAlpha (0.42f), 0.0f,
                                 (float) getHeight() - 1.0f,
                                 theme::colour::accent.withAlpha (0.12f),
                                 (float) getWidth(), (float) getHeight() - 1.0f, false });
            g.fillRect (0, getHeight() - 1, getWidth(), 1);
        }

        void resized() override
        {
            // A row of full-size controls, whatever height the window gives it.
            auto r = getLocalBounds().reduced (4, 0)
                         .withSizeKeepingCentre (getWidth() - 8,
                                                 juce::jmin (getHeight(), theme::metrics::control));
            prevBtn.setBounds (r.removeFromLeft (theme::metrics::control));
            r.removeFromLeft (3);
            nextBtn.setBounds (r.removeFromLeft (theme::metrics::control));
            r.removeFromLeft (6);
            abBtn.setBounds (r.removeFromRight (56));
            r.removeFromRight (6);
            nameBtn.setBounds (r);
        }

    private:
        struct Entry { juce::String label; bool isFactory; int program; juce::File file; };

        void rebuildList()
        {
            entries.clear();
            for (int i = 0; i < instance.getNumPrograms(); ++i)
                entries.push_back ({ instance.getProgramName (i), true, i, {} });
            for (auto& f : PresetManager::listPresets (instance.getPluginDescription().name))
                entries.push_back ({ f.getFileNameWithoutExtension(), false, -1, f });

            if (current < 0 || current >= (int) entries.size())
                current = entries.empty() ? -1
                    : juce::jlimit (0, (int) entries.size() - 1, instance.getCurrentProgram());
            updateName();
        }

        juce::String currentLabel() const
        {
            return current >= 0 && current < (int) entries.size()
                       ? entries[(size_t) current].label : juce::String();
        }

        void updateName()
        {
            const auto listed = currentLabel();
            const auto label = listed.isNotEmpty() ? listed : unlistedPresetLabel;
            const bool fav = label.isNotEmpty()
                && PresetManager::isFavourite (instance.getPluginDescription().name, label);
            nameBtn.setButtonText (label.isEmpty() ? "Preset" : (fav ? "* " + label : label));
        }

        void apply (int index)
        {
            if (! juce::isPositiveAndBelow (index, (int) entries.size()))
                return;
            const auto& e = entries[(size_t) index];
            unlistedPresetLabel.clear();
            if (e.isFactory)
                instance.setCurrentProgram (e.program);
            else
                PresetManager::loadPreset (instance, e.file);
            if (onStateChanged) onStateChanged();
            current = index;
            updateName();
        }

        // ── A/B compare ───────────────────────────────────────────────────────
        // Two full state snapshots you can flip between to hear one setting
        // against another. It goes through get/setStateInformation rather than
        // our own preset format, so it works for third-party plugins too - and
        // it captures the LIVE state on every switch, so tweaks you make are
        // kept in the slot you were on rather than being thrown away.
        struct Slot { juce::MemoryBlock state; juce::String label { "Preset" }; int entry = -1; };

        void toggleAB()
        {
            captureActiveSlot();
            slotB = ! slotB;

            const auto& s = slots[slotB ? 1 : 0];
            if (s.state.getSize() > 0)
                instance.setStateInformation (s.state.getData(), (int) s.state.getSize());
            if (onStateChanged) onStateChanged();
            current = s.entry;
            nameBtn.setButtonText (s.label);
            updateAbButton();
        }

        void captureActiveSlot()
        {
            auto& s = slots[slotB ? 1 : 0];
            s.state.reset();
            instance.getStateInformation (s.state);
            s.label = nameBtn.getButtonText();
            s.entry = current;
        }

        void copySlot (bool fromAtoB)
        {
            captureActiveSlot();                       // whatever is live belongs to the current slot first
            const int from = fromAtoB ? 0 : 1, to = fromAtoB ? 1 : 0;
            slots[(size_t) to] = slots[(size_t) from];

            // Copying INTO the slot you are standing on has to move the plugin
            // too, or the button would say B while you are still hearing the
            // old B.
            if (to == (slotB ? 1 : 0))
            {
                const auto& s = slots[(size_t) to];
                if (s.state.getSize() > 0)
                    instance.setStateInformation (s.state.getData(), (int) s.state.getSize());
                if (onStateChanged) onStateChanged();
                current = s.entry;
                nameBtn.setButtonText (s.label);
            }
        }

        void updateAbButton()
        {
            abBtn.setButtonText (slotB ? "B" : "A");
            abBtn.setColour (juce::TextButton::buttonColourId,
                             slotB ? theme::colour::accent : theme::colour::surface3);
        }

        void step (int delta)
        {
            if (entries.empty())
                return;
            apply ((current + delta + (int) entries.size()) % (int) entries.size());
        }

        void showMenu()
        {
            juce::PopupMenu menu;
            const auto pluginName = instance.getPluginDescription().name;
            const auto favs = PresetManager::listFavourites (pluginName);

            // Favourites float to the top. With banks 11-16 deep, the three
            // presets you actually reach for should not need a scroll.
            if (! favs.isEmpty())
            {
                bool any = false;
                for (int i = 0; i < (int) entries.size(); ++i)
                    if (favs.contains (entries[(size_t) i].label))
                    {
                        if (! any) { menu.addSectionHeader ("Favourites"); any = true; }
                        menu.addItem (i + 1, entries[(size_t) i].label, true, i == current);
                    }
            }

            // Headers rather than submenus: the banks are 11-16 deep now, so
            // user presets would be buried at the bottom of a flat list, but
            // submenus would cost a second click on the common path.
            bool factoryHeader = false, userHeader = false;
            for (int i = 0; i < (int) entries.size(); ++i)
            {
                const auto& e = entries[(size_t) i];
                if (e.isFactory && ! factoryHeader)       { menu.addSectionHeader ("Factory"); factoryHeader = true; }
                else if (! e.isFactory && ! userHeader)   { menu.addSectionHeader ("Your presets"); userHeader = true; }
                // A star marks a favourite in the full list too, so the two
                // sections read as one library rather than a copy.
                menu.addItem (i + 1, (favs.contains (e.label) ? "* " : "") + e.label,
                              true, i == current);
            }
            menu.addSeparator();
            menu.addItem (10006, favs.contains (currentLabel()) ? "Remove from favourites"
                                                                : "Add to favourites",
                          current >= 0 && current < (int) entries.size());
            menu.addSeparator();
            menu.addItem (10007, "Search presets...");
            menu.addSeparator();
            menu.addItem (10001, "Save preset...");
            menu.addItem (10002, "Export...");
            menu.addItem (10003, "Import...");
            menu.addSeparator();
            menu.addItem (10004, "Copy A to B");
            menu.addItem (10005, "Copy B to A");

            // SafePointer: the plugin window (our owner) can close while the
            // menu is open — the async callback must not touch a dead bar.
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&nameBtn),
                [safe = juce::Component::SafePointer<PresetBar> (this)] (int r)
                {
                    if (safe == nullptr || r == 0)  return;
                    if (r == 10001)                 safe->saveDialog();
                    else if (r == 10002)            safe->exportDialog();
                    else if (r == 10003)            safe->importDialog();
                    else if (r == 10004)            safe->copySlot (true);
                    else if (r == 10005)            safe->copySlot (false);
                    else if (r == 10007)            safe->showPicker();
                    else if (r == 10006)
                    {
                        PresetManager::toggleFavourite (
                            safe->instance.getPluginDescription().name, safe->currentLabel());
                        safe->updateName();   // repaint the star in the button
                    }
                    else                            safe->apply (r - 1);
                });
        }

        // The searchable list, as a callout from the name button. The MENU keeps
        // Save / Export / A/B and the favourite toggle; this exists purely for
        // the one thing a PopupMenu cannot do, which is type-to-filter.
        void showPicker()
        {
            const auto pluginName = instance.getPluginDescription().name;
            const auto favs = PresetManager::listFavourites (pluginName);

            std::vector<PresetPicker::Row> rows;
            rows.reserve (entries.size());
            for (int i = 0; i < (int) entries.size(); ++i)
            {
                const auto& e = entries[(size_t) i];
                // Category and tags join the row's searchable text, so typing
                // "bass" finds the presets someone CALLED bass as well as the
                // ones named that way.
                juce::String meta;
                if (! e.isFactory)
                {
                    const auto m = PresetManager::readMeta (e.file);
                    meta = (m.category + " " + m.tags).trim();
                }
                rows.push_back ({ e.label, e.isFactory, favs.contains (e.label), i, e.file, meta });
            }

            auto picker = std::make_unique<PresetPicker> (std::move (rows), current);
            picker->onChoose = [safe = juce::Component::SafePointer<PresetBar> (this)] (int index)
            {
                if (safe != nullptr)
                    safe->apply (index);
                // Dismiss the callout: choosing IS the reason it was open.
                if (auto* cb = juce::CallOutBox::getCurrentlyModalComponent())
                    cb->exitModalState (0);
            };

            picker->onRename = [safe = juce::Component::SafePointer<PresetBar> (this)]
                               (juce::File file, juce::String newName)
            {
                if (safe == nullptr) return;
                // Rename the FILE: the preset's name is its filename, so there
                // is no second place for the two to disagree.
                auto dest = file.getSiblingFile (juce::File::createLegalFileName (newName)
                                                 + ".dishsoappreset");
                if (dest != file && file.moveFileTo (dest))
                    safe->rebuildList();
            };
            picker->onRefresh = [safe = juce::Component::SafePointer<PresetBar> (this)]
            {
                if (safe != nullptr) safe->rebuildList();
            };
            picker->onDelete = [safe = juce::Component::SafePointer<PresetBar> (this)] (juce::File file)
            {
                if (safe == nullptr) return;
                if (file.deleteFile())
                    safe->rebuildList();
            };

            juce::CallOutBox::launchAsynchronously (std::move (picker),
                                                    nameBtn.getScreenBounds(), nullptr);
        }

        void saveDialog()
        {
            auto win = std::make_shared<juce::AlertWindow> ("Save preset", juce::String(),
                                                            juce::MessageBoxIconType::NoIcon);
            win->addTextEditor ("name", "My Preset", "Name");
            // Optional, and blank by default: three words that turn a folder of
            // names into something you can search. The author field is
            // remembered, since it is the same person every time.
            win->addTextEditor ("category", {}, "Category (e.g. Bass, Vocal)");
            win->addTextEditor ("tags", {}, "Tags (space separated)");
            win->addTextEditor ("author", lastAuthor, "Author");
            win->addButton ("Save",   1, juce::KeyPress (juce::KeyPress::returnKey));
            win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            win->enterModalState (true, juce::ModalCallbackFunction::create (
                [safe = juce::Component::SafePointer<PresetBar> (this), win] (int r)
            {
                if (r == 1 && safe != nullptr)
                {
                    PresetManager::PresetMeta meta;
                    meta.category = win->getTextEditorContents ("category").trim();
                    meta.tags     = win->getTextEditorContents ("tags").trim();
                    meta.author   = win->getTextEditorContents ("author").trim();
                    safe->lastAuthor = meta.author;
                    if (PresetManager::savePreset (safe->instance, win->getTextEditorContents ("name"), meta))
                    {
                        safe->rebuildList();
                        safe->showFeedback ("Preset saved", StatusBanner::Tone::success);
                    }
                    else
                        safe->showFeedback ("Save failed", StatusBanner::Tone::error);
                }
            }), false);
        }

        void exportDialog()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Export preset", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                "*.dishsoappreset");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<PresetBar> (this)] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr) return;
                    auto f = fc.getResult();
                    if (f != juce::File())
                    {
                        const bool ok = PresetManager::exportPreset (
                            safe->instance, f.withFileExtension ("dishsoappreset"));
                        safe->showFeedback (ok ? "Preset exported" : "Export failed",
                                            ok ? StatusBanner::Tone::success : StatusBanner::Tone::error);
                    }
                });
        }

        void importDialog()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Import preset", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                "*.dishsoappreset");
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                [safe = juce::Component::SafePointer<PresetBar> (this)] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr) return;
                    auto f = fc.getResult();
                    if (f == juce::File())
                        return;
                    if (PresetManager::loadPreset (safe->instance, f))
                    {
                        if (safe->onStateChanged) safe->onStateChanged();
                        safe->current = -1;
                        safe->unlistedPresetLabel = f.getFileNameWithoutExtension();
                        safe->showFeedback ("Imported " + f.getFileNameWithoutExtension(),
                                            StatusBanner::Tone::success);
                    }
                    else
                        safe->showFeedback (juce::String::fromUTF8 ("Import failed — wrong plugin or invalid file"),
                                            StatusBanner::Tone::error);
                });
        }

        void showFeedback (const juce::String& text, StatusBanner::Tone tone)
        {
            const auto colour = tone == StatusBanner::Tone::success ? theme::colour::good
                              : tone == StatusBanner::Tone::error   ? theme::colour::rec
                                                                    : theme::colour::accent2;
            nameBtn.setButtonText (text);
            nameBtn.setColour (juce::TextButton::buttonColourId,
                               theme::colour::surface3.interpolatedWith (colour, 0.24f));
            nameBtn.setColour (juce::TextButton::textColourOffId, theme::colour::text);
            nameBtn.setTitle (text);
            nameBtn.setDescription (text);
            startTimer (2400);
        }

        void timerCallback() override
        {
            stopTimer();
            nameBtn.setColour (juce::TextButton::buttonColourId, theme::colour::surface3);
            nameBtn.setColour (juce::TextButton::textColourOffId, theme::colour::text);
            updateName();
        }

        juce::AudioPluginInstance& instance;
        std::vector<Entry> entries;
        int current = -1;
        juce::String lastAuthor;   // the same person every time; remember it
        juce::String unlistedPresetLabel;   // imported from outside the user bank

        juce::TextButton prevBtn { juce::String::fromUTF8 ("\xE2\x80\xB9") };
        juce::TextButton nextBtn { juce::String::fromUTF8 ("\xE2\x80\xBA") };
        juce::TextButton nameBtn { "Preset" }, abBtn { "A" };
        std::array<Slot, 2> slots;
        bool slotB = false;
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBar)
    };
}
