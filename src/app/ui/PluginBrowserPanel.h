#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../hosting/PluginHost.h"
#include "../settings/AppSettings.h"
#include "PluginBrowserSearch.h"
#include "theme/Tokens.h"
#include "EmptyState.h"
#include "ShellButton.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <vector>

namespace dishsoap
{
    // Shared chooser for focused add windows and the full track-chain browser.
    // Single-click selects, double-click/Enter/the Add button activates, and
    // every selection states its exact destination before the project changes.
    class PluginBrowserPanel : public juce::Component,
                               private juce::ListBoxModel,
                               private juce::KeyListener
    {
        class SearchBox final : public juce::TextEditor
        {
        public:
            std::function<bool (const juce::KeyPress&)> onNavigationKey;

            bool keyPressed (const juce::KeyPress& key) override
            {
                if (onNavigationKey && onNavigationKey (key)) return true;
                return juce::TextEditor::keyPressed (key);
            }
        };

    public:
        enum class Filter { all, instruments, effects, midi };

        std::function<void (const juce::PluginDescription&)> onPick;
        std::function<void()> onBack;

        // What the host learned when the plug-in last loaded, else the name
        // guess (see hosting/PluginRoles.h).
        bool isMidiEffect (const juce::PluginDescription& description) const
        {
            return host.isMidiEffect (description);
        }

        juce::String slotForDescription (const juce::PluginDescription& description) const
        {
            return host.slotFor (description);
        }

        PluginBrowserPanel (PluginHost& hostToUse, AppSettings& settingsToUse,
                            Filter initial = Filter::all)
            : host (hostToUse), settings (settingsToUse), filter (initial)
        {
            namespace c = theme::colour;

            // The way back to the device chain sits in the destination card,
            // beside the words that say where a plug-in would land.
            backButton.setIcon (juce::Drawable::parseSVGPath ("M15 6l-6 6 6 6"));
            backButton.setTitle ("Return to Devices chain");
            backButton.setTooltip ("Return to the selected track's device chain (Escape)");
            backButton.onClick = [this] { if (onBack) onBack(); };
            addAndMakeVisible (backButton);

            destinationCaption.setText ("DESTINATION", juce::dontSendNotification);
            destinationCaption.setFont (theme::type::caption());
            destinationCaption.setColour (juce::Label::textColourId, c::accent2);
            destinationCaption.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (destinationCaption);

            destinationLabel.setFont (theme::type::heading());
            destinationLabel.setColour (juce::Label::textColourId, c::text);
            destinationLabel.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (destinationLabel);

            addAndMakeVisible (search);
            search.setTextToShowWhenEmpty ("Search name, vendor, or category", c::faint);
            search.setFont (theme::type::ui (13.0f));
            search.setIndents (10, 0);
            search.setJustification (juce::Justification::centredLeft);
            search.setColour (juce::TextEditor::backgroundColourId, c::surface2);
            search.setColour (juce::TextEditor::outlineColourId, c::line);
            search.setColour (juce::TextEditor::focusedOutlineColourId, c::accent2);
            search.setColour (juce::TextEditor::textColourId, c::text);
            search.setTitle ("Search plugins");
            search.onTextChange = [this] { rebuild(); };
            search.onReturnKey = [this] { activateSelected(); };
            search.onNavigationKey = [this] (const juce::KeyPress& key)
            {
                if (key == juce::KeyPress::escapeKey && onBack)
                {
                    onBack();
                    return true;
                }
                if (key.getKeyCode() == juce::KeyPress::downKey)
                {
                    moveSelection (1);
                    list.grabKeyboardFocus();
                    return true;
                }
                if (key.getKeyCode() == juce::KeyPress::upKey)
                {
                    moveSelection (-1);
                    list.grabKeyboardFocus();
                    return true;
                }
                return false;
            };

            const std::pair<Filter, const char*> categories[] = {
                { Filter::all, "All plugins" }, { Filter::instruments, "Instruments" },
                { Filter::effects, "Audio effects" }, { Filter::midi, "MIDI effects" } };
            for (const auto& category : categories)
            {
                const auto filterValue = category.first;
                auto button = std::make_unique<juce::TextButton> (category.second);
                button->setClickingTogglesState (true);
                button->setRadioGroupId (42);
                button->setColour (juce::TextButton::buttonOnColourId, c::accent);
                button->setColour (juce::TextButton::textColourOnId, c::accentInk);
                button->setColour (juce::TextButton::buttonColourId, c::surface);
                button->setColour (juce::TextButton::textColourOffId, c::dim);
                button->setToggleState (filterValue == initial, juce::dontSendNotification);
                button->onClick = [this, filterValue] { setFilter (filterValue); };
                button->addKeyListener (this);
                addAndMakeVisible (*button);
                categoryButtons.push_back (std::move (button));
            }

            configureFilterBox (vendorBox, "All vendors");
            configureFilterBox (formatBox, "All formats");
            vendorBox.addKeyListener (this);
            formatBox.addKeyListener (this);
            populateFilterChoices();
            vendorBox.onChange = [this]
            {
                settings.setPluginBrowserVendor (selectedVendor());
                rebuild();
            };
            formatBox.onChange = [this]
            {
                settings.setPluginBrowserFormat (selectedFormat());
                rebuild();
            };

            list.setModel (this);
            list.setRowHeight (theme::metrics::rowLarge);
            list.getViewport()->setScrollBarThickness (14);
            list.setMultipleSelectionEnabled (false);
            list.setColour (juce::ListBox::backgroundColourId, c::bg);
            list.setWantsKeyboardFocus (true);
            list.setTitle ("Available plugins");
            list.addKeyListener (this);
            addAndMakeVisible (list);

            selectedLabel.setFont (theme::type::body());
            selectedLabel.setColour (juce::Label::textColourId, c::dim);
            selectedLabel.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (selectedLabel);

            addButton.setButtonText ("Add plugin");
            addButton.setColour (juce::TextButton::buttonColourId, c::accent);
            addButton.setColour (juce::TextButton::textColourOffId, c::accentInk);
            addButton.setTooltip ("Add the selected plugin (Enter)");
            addButton.onClick = [this] { activateSelected(); };
            addButton.addKeyListener (this);
            addAndMakeVisible (addButton);

            rebuild();
            setSize (700, 520);
        }

        void setFilter (Filter newFilter)
        {
            filter = newFilter;
            for (int index = 0; index < (int) categoryButtons.size(); ++index)
                categoryButtons[(size_t) index]->setToggleState (
                    index == (int) newFilter, juce::dontSendNotification);
            rebuild();
        }

        void setDestinationContext (juce::String newTrackName, juce::String lockedSlot = {},
                                    juce::String currentInstrument = {},
                                    int currentMidiEffects = 0, int currentAudioEffects = 0)
        {
            trackName = std::move (newTrackName);
            fixedSlot = std::move (lockedSlot);
            existingInstrument = std::move (currentInstrument);
            midiEffectCount = currentMidiEffects;
            audioEffectCount = currentAudioEffects;

            if (fixedSlot.isNotEmpty())
            {
                const auto required = fixedSlot == "instrument" ? Filter::instruments
                                    : fixedSlot == "midifx"     ? Filter::midi
                                                                 : Filter::effects;
                setFilter (required);
                for (int index = 0; index < (int) categoryButtons.size(); ++index)
                    categoryButtons[(size_t) index]->setEnabled (index == (int) required);
            }
            else
            {
                for (auto& button : categoryButtons)
                    button->setEnabled (true);
            }
            updateSelectionDetails();
        }

        void focusSearch() { search.grabKeyboardFocus(); }

        void refresh()
        {
            populateFilterChoices();
            rebuild();
        }

        void paint (juce::Graphics& graphics) override
        {
            namespace c = theme::colour;
            theme::chrome::studioBed (graphics, getLocalBounds().toFloat());

            graphics.setColour (c::surface2);
            graphics.fillRoundedRectangle (destinationBounds.toFloat(), theme::radius::md);
            graphics.setColour (c::accent2.withAlpha (0.72f));
            graphics.fillRoundedRectangle ((float) destinationBounds.getX(),
                                            (float) destinationBounds.getY(), 3.0f,
                                            (float) destinationBounds.getHeight(), 1.5f);
            graphics.setColour (c::line);
            graphics.drawRoundedRectangle (destinationBounds.toFloat().reduced (0.5f),
                                            theme::radius::md, 1.0f);

            graphics.setColour (c::surface2);
            graphics.fillRoundedRectangle (footerBounds.toFloat(), theme::radius::md);
            graphics.setColour (c::line);
            graphics.drawRoundedRectangle (footerBounds.toFloat().reduced (0.5f),
                                            theme::radius::md, 1.0f);
        }

        void paintOverChildren (juce::Graphics& graphics) override
        {
            if (! rows.empty()) return;
            const bool noneScanned = host.getKnownPlugins().getNumTypes() == 0;
            paintEmptyState (graphics, list.getBounds().reduced (8), EmptyStateIcon::inspector,
                             noneScanned ? "No plugins scanned" : "No matching plugins",
                             noneScanned ? "Open Plugins... to choose folders and scan your system."
                                         : "Try a broader type, vendor, format, or search.");
        }

        void resized() override
        {
            namespace s = theme::space;
            auto area = getLocalBounds().reduced (s::sm);

            destinationBounds = area.removeFromTop (48);
            {
                constexpr int back = theme::metrics::control;
                backButton.setBounds (destinationBounds.getX() + 8,
                                      destinationBounds.getCentreY() - back / 2, back, back);
                const int textX = backButton.getRight() + 8;
                const int textW = destinationBounds.getRight() - 12 - textX;
                destinationCaption.setBounds (textX, destinationBounds.getY() + 5, textW, 13);
                destinationLabel.setBounds (textX, destinationBounds.getY() + 19, textW, 23);
            }
            area.removeFromTop (s::sm);

            constexpr int control = theme::metrics::control;
            footerBounds = area.removeFromBottom (control + 14);
            auto footer = footerBounds;
            // In a narrow pane the selection summary cannot fit beside the
            // button; the highlighted row and the destination already say the
            // same thing, so give the whole footer to the button instead.
            const bool narrowFooter = footer.getWidth() < 320;
            selectedLabel.setVisible (! narrowFooter);
            if (narrowFooter)
                addButton.setBounds (footer.reduced (7, 7));
            else
            {
                addButton.setBounds (footer.removeFromRight (160).reduced (7, 7));
                selectedLabel.setBounds (footer.reduced (12, 5));
            }
            updateAddButtonText();
            area.removeFromBottom (s::sm);

            if (getWidth() < 520)
            {
                // Two rows of two category buttons, each a full-size target.
                constexpr int cellH = control + 4;
                auto categories = area.removeFromTop (2 * cellH);
                const int cellW = categories.getWidth() / 2;
                for (int index = 0; index < (int) categoryButtons.size(); ++index)
                {
                    auto cell = juce::Rectangle<int> (
                        categories.getX() + (index % 2) * cellW,
                        categories.getY() + (index / 2) * cellH,
                        index % 2 == 1 ? categories.getWidth() - cellW : cellW,
                        cellH);
                    categoryButtons[(size_t) index]->setBounds (cell.reduced (2));
                }
                area.removeFromTop (s::xs);

                search.setBounds (area.removeFromTop (control));
                area.removeFromTop (s::xs);
                auto filters = area.removeFromTop (control);
                vendorBox.setBounds (filters.removeFromLeft ((filters.getWidth() - s::xs) / 2));
                filters.removeFromLeft (s::xs);
                formatBox.setBounds (filters);
                area.removeFromTop (s::sm);
                list.setBounds (area);
                return;
            }

            auto rail = area.removeFromLeft (146);
            rail.removeFromRight (s::sm);
            for (auto& button : categoryButtons)
            {
                button->setBounds (rail.removeFromTop (control));
                rail.removeFromTop (5);
            }

            auto toolbar = area.removeFromTop (control);
            formatBox.setBounds (toolbar.removeFromRight (108));
            toolbar.removeFromRight (s::xs);
            vendorBox.setBounds (toolbar.removeFromRight (150));
            toolbar.removeFromRight (s::xs);
            search.setBounds (toolbar);
            area.removeFromTop (s::sm);
            list.setBounds (area);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::escapeKey && onBack)
            {
                onBack();
                return true;
            }
            return juce::Component::keyPressed (key);
        }

        bool keyPressed (const juce::KeyPress& key, juce::Component*) override
        {
            if (key == juce::KeyPress::escapeKey && onBack)
            {
                onBack();
                return true;
            }
            return false;
        }

    private:
        struct Row
        {
            bool header = false;
            juce::String text, sub, badge;
            juce::PluginDescription description;
        };

        Filter classify (const juce::PluginDescription& description) const
        {
            if (description.isInstrument) return Filter::instruments;
            if (isMidiEffect (description)) return Filter::midi;
            return Filter::effects;
        }

        static juce::Path makeStar (float centreX, float centreY, float radius)
        {
            juce::Path path;
            for (int index = 0; index < 10; ++index)
            {
                const float angle = juce::MathConstants<float>::pi
                                  * (-0.5f + (float) index / 5.0f);
                const float r = index % 2 == 0 ? radius : radius * 0.42f;
                const float x = centreX + std::cos (angle) * r;
                const float y = centreY + std::sin (angle) * r;
                if (index == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            path.closeSubPath();
            return path;
        }

        void configureFilterBox (juce::ComboBox& box, const juce::String& title)
        {
            box.setTextWhenNothingSelected (title);
            box.setColour (juce::ComboBox::backgroundColourId, theme::colour::surface2);
            box.setColour (juce::ComboBox::outlineColourId, theme::colour::line);
            addAndMakeVisible (box);
        }

        void populateFilterChoices()
        {
            juce::StringArray vendors, formats;
            for (const auto& description : host.getKnownPlugins().getTypes())
            {
                vendors.addIfNotAlreadyThere (description.manufacturerName.isNotEmpty()
                                                   ? description.manufacturerName : "Other");
                formats.addIfNotAlreadyThere (description.pluginFormatName);
            }
            vendors.sortNatural();
            formats.sortNatural();

            vendorBox.clear (juce::dontSendNotification);
            formatBox.clear (juce::dontSendNotification);
            vendorBox.addItem ("All vendors", 1);
            formatBox.addItem ("All formats", 1);
            for (int index = 0; index < vendors.size(); ++index)
                vendorBox.addItem (vendors[index], index + 2);
            for (int index = 0; index < formats.size(); ++index)
                formatBox.addItem (formats[index], index + 2);

            const auto savedVendor = settings.getPluginBrowserVendor();
            const auto savedFormat = settings.getPluginBrowserFormat();
            const int vendorIndex = vendors.indexOf (savedVendor);
            const int formatIndex = formats.indexOf (savedFormat);
            vendorBox.setSelectedId (vendorIndex >= 0 ? vendorIndex + 2 : 1,
                                     juce::dontSendNotification);
            formatBox.setSelectedId (formatIndex >= 0 ? formatIndex + 2 : 1,
                                     juce::dontSendNotification);
        }

        juce::String selectedVendor() const
        {
            return vendorBox.getSelectedId() > 1 ? vendorBox.getText() : juce::String();
        }

        juce::String selectedFormat() const
        {
            return formatBox.getSelectedId() > 1 ? formatBox.getText() : juce::String();
        }

        int score (const juce::PluginDescription& description) const
        {
            if (filter != Filter::all && classify (description) != filter) return -1;
            const auto vendor = description.manufacturerName.isNotEmpty()
                ? description.manufacturerName : juce::String ("Other");
            if (selectedVendor().isNotEmpty() && vendor != selectedVendor()) return -1;
            if (selectedFormat().isNotEmpty() && description.pluginFormatName != selectedFormat()) return -1;
            return pluginBrowserFuzzyScore (description.name, vendor,
                                            description.category + " " + description.descriptiveName,
                                            search.getText());
        }

        void rebuild()
        {
            juce::String previousId;
            if (const auto* selected = selectedDescription())
                previousId = selected->createIdentifierString();

            rows.clear();
            std::vector<juce::PluginDescription> matching;
            for (const auto& description : host.getKnownPlugins().getTypes())
                if (score (description) >= 0)
                    matching.push_back (description);

            auto ranked = [this] (auto& left, auto& right)
            {
                const int leftScore = score (left), rightScore = score (right);
                if (leftScore != rightScore) return leftScore > rightScore;
                return left.name.compareIgnoreCase (right.name) < 0;
            };
            std::sort (matching.begin(), matching.end(), ranked);

            juce::StringArray emitted;
            auto appendSection = [this, &emitted] (const juce::String& title,
                                                   const std::vector<juce::PluginDescription>& source)
            {
                std::vector<juce::PluginDescription> unique;
                for (const auto& description : source)
                {
                    const auto id = description.createIdentifierString();
                    if (! emitted.contains (id))
                    {
                        emitted.add (id);
                        unique.push_back (description);
                    }
                }
                if (unique.empty()) return;
                rows.push_back ({ true, title + "  (" + juce::String ((int) unique.size()) + ")",
                                  {}, {}, {} });
                for (const auto& description : unique)
                {
                    // The maker is on the second line (and usually the section
                    // header), so drop it from the front of the name where it
                    // would push the distinguishing word off the row.
                    const auto name = shortDeviceName (description);

                    juce::StringArray sub;
                    sub.add (description.manufacturerName);
                    sub.add (description.category);
                    sub.add (description.pluginFormatName);
                    sub.removeEmptyStrings();
                    rows.push_back ({ false, name, sub.joinIntoString (juce::String::fromUTF8 (" \xC2\xB7 ")),
                                      {}, description });
                }
            };

            std::vector<juce::PluginDescription> favourites;
            for (const auto& description : matching)
                if (settings.isFavoritePlugin (description.createIdentifierString()))
                    favourites.push_back (description);
            appendSection ("Favourites", favourites);

            std::vector<juce::PluginDescription> recent;
            for (const auto& id : settings.getRecentPlugins())
                for (const auto& description : matching)
                    if (description.createIdentifierString() == id)
                    {
                        recent.push_back (description);
                        break;
                    }
            appendSection ("Recent", recent);

            std::map<juce::String, std::vector<juce::PluginDescription>> byVendor;
            for (const auto& description : matching)
                if (! emitted.contains (description.createIdentifierString()))
                    byVendor[description.manufacturerName.isNotEmpty()
                                 ? description.manufacturerName : juce::String ("Other")]
                        .push_back (description);
            for (auto& [vendor, descriptions] : byVendor)
            {
                std::sort (descriptions.begin(), descriptions.end(), ranked);
                appendSection (vendor, descriptions);
            }

            list.updateContent();
            int rowToSelect = -1;
            for (int row = 0; row < (int) rows.size(); ++row)
                if (! rows[(size_t) row].header
                    && (previousId.isEmpty()
                        || rows[(size_t) row].description.createIdentifierString() == previousId))
                {
                    rowToSelect = row;
                    if (previousId.isNotEmpty()) break;
                }
            list.selectRow (rowToSelect, false, true);
            updateSelectionDetails();
            repaint();
        }

        int getNumRows() override { return (int) rows.size(); }

        static constexpr int kStarZone = 44;   // favourite star hit/paint area at the row's right

        void paintListBoxItem (int rowNumber, juce::Graphics& graphics,
                               int width, int height, bool selected) override
        {
            namespace c = theme::colour;
            if (rowNumber < 0 || rowNumber >= (int) rows.size()) return;
            const auto& row = rows[(size_t) rowNumber];

            if (row.header)
            {
                graphics.setColour (c::dim);
                graphics.setFont (theme::type::caption());
                graphics.drawText (row.text.toUpperCase(), 10, height - 18, width - 20, 15,
                                   juce::Justification::bottomLeft);
                return;
            }

            if (selected)
            {
                graphics.setColour (c::accent.withAlpha (0.16f));
                graphics.fillRoundedRectangle (2.0f, 1.0f, (float) width - 4.0f,
                                                (float) height - 2.0f, theme::radius::sm);
            }

            // Name and details use the full row; only the favourite star
            // (kStarZone px on the right) is reserved.
            const int textW = width - 13 - kStarZone;
            graphics.setColour (c::text);
            graphics.setFont (theme::type::heading());
            graphics.drawText (row.text, 13, 8, textW, 18,
                               juce::Justification::centredLeft);
            graphics.setColour (c::faint);
            graphics.setFont (theme::type::meta());
            graphics.drawText (row.sub, 13, height - 22, textW, 14,
                               juce::Justification::centredLeft);

            if (row.badge.isNotEmpty())
            {
                auto badge = juce::Rectangle<int> (width - kStarZone - 56, height / 2 - 9, 52, 18);
                graphics.setColour (c::line);
                graphics.drawRoundedRectangle (badge.toFloat(), 4.0f, 1.0f);
                graphics.setColour (c::dim);
                graphics.setFont (theme::type::caption());
                graphics.drawText (row.badge, badge, juce::Justification::centred);
            }

            const bool favourite = settings.isFavoritePlugin (
                row.description.createIdentifierString());
            auto star = makeStar ((float) width - kStarZone * 0.5f, (float) height * 0.5f, 8.0f);
            graphics.setColour (favourite ? c::accent : c::line);
            if (favourite) graphics.fillPath (star);
            else graphics.strokePath (star, juce::PathStrokeType (1.1f));
        }

        void listBoxItemClicked (int rowNumber, const juce::MouseEvent& event) override
        {
            if (! validPluginRow (rowNumber)) return;
            const int width = event.eventComponent != nullptr
                ? event.eventComponent->getWidth() : list.getWidth();
            if (event.x > width - kStarZone)
            {
                const auto id = rows[(size_t) rowNumber].description.createIdentifierString();
                settings.setFavoritePlugin (id, ! settings.isFavoritePlugin (id));
                rebuild();
                return;
            }
            updateSelectionDetails();
        }

        void listBoxItemDoubleClicked (int rowNumber, const juce::MouseEvent&) override
        {
            activateRow (rowNumber);
        }

        void returnKeyPressed (int lastRowSelected) override { activateRow (lastRowSelected); }
        void selectedRowsChanged (int) override { updateSelectionDetails(); }

        juce::var getDragSourceDescription (const juce::SparseSet<int>& selected) override
        {
            if (selected.size() == 1 && validPluginRow (selected[0]))
                return "plugin:" + rows[(size_t) selected[0]].description.createIdentifierString();
            return {};
        }

        bool validPluginRow (int row) const
        {
            return row >= 0 && row < (int) rows.size() && ! rows[(size_t) row].header;
        }

        const juce::PluginDescription* selectedDescription() const
        {
            const int row = list.getSelectedRow();
            return validPluginRow (row) ? &rows[(size_t) row].description : nullptr;
        }

        void activateSelected() { activateRow (list.getSelectedRow()); }

        void moveSelection (int direction)
        {
            if (rows.empty()) return;
            int row = list.getSelectedRow();
            for (int attempts = 0; attempts < (int) rows.size(); ++attempts)
            {
                row += direction;
                if (row < 0) row = (int) rows.size() - 1;
                if (row >= (int) rows.size()) row = 0;
                if (validPluginRow (row))
                {
                    list.selectRow (row, false, true);
                    return;
                }
            }
        }

        void activateRow (int row)
        {
            if (validPluginRow (row) && onPick)
                onPick (rows[(size_t) row].description);
        }

        juce::String destinationFor (const juce::PluginDescription* description) const
        {
            if (trackName.isEmpty()) return "Select a plugin for the current track";
            juce::String slot = fixedSlot;
            if (description != nullptr) slot = slotForDescription (*description);
            if (slot.isEmpty()) return trackName + juce::String::fromUTF8 (" · select a plugin to choose its slot");
            if (slot == "instrument")
                return existingInstrument.isNotEmpty()
                    ? trackName + juce::String::fromUTF8 (" · Instrument · replaces ") + existingInstrument
                    : trackName + juce::String::fromUTF8 (" · Instrument slot");
            if (slot == "midifx")
                return trackName + juce::String::fromUTF8 (" · MIDI effect slot ") + juce::String (midiEffectCount + 1);
            return trackName + juce::String::fromUTF8 (" · Audio effect slot ") + juce::String (audioEffectCount + 1);
        }

        void updateSelectionDetails()
        {
            const auto* description = selectedDescription();
            destinationLabel.setText (destinationFor (description), juce::dontSendNotification);
            if (description == nullptr)
            {
                selectedLabel.setText (juce::String::fromUTF8 ("Single-click to select · double-click or Enter to add"),
                                       juce::dontSendNotification);
                addButton.setEnabled (false);
                return;
            }
            const auto vendor = description->manufacturerName.isNotEmpty()
                ? description->manufacturerName : juce::String ("Unknown vendor");
            selectedLabel.setText (description->name + juce::String::fromUTF8 (" · ") + vendor + juce::String::fromUTF8 (" · ")
                                   + description->pluginFormatName,
                                   juce::dontSendNotification);
            addButton.setEnabled (true);
            updateAddButtonText();
        }

        // Name the action ("Add Compressor") when it fits the button, so the
        // footer still says what will happen without the summary label.
        void updateAddButtonText()
        {
            const auto* description = selectedDescription();
            const bool replaces = description != nullptr
                && slotForDescription (*description) == "instrument" && existingInstrument.isNotEmpty();
            juce::String text = replaces ? "Replace..." : "Add plugin";
            if (description != nullptr && addButton.getWidth() > 0)
            {
                const auto named = (replaces ? juce::String ("Replace with ") : juce::String ("Add "))
                                 + shortDeviceName (*description);
                const auto font = addButton.getLookAndFeel().getTextButtonFont (addButton, addButton.getHeight());
                if (juce::GlyphArrangement::getStringWidth (font, named) < (float) addButton.getWidth() - 24.0f)
                    text = named;
            }
            addButton.setButtonText (text);
        }

        // A device's name without its maker's prefix ("Dish Soap Compressor"
        // -> "Compressor"); the maker is shown alongside wherever this is used.
        static juce::String shortDeviceName (const juce::PluginDescription& description)
        {
            const auto& maker = description.manufacturerName;
            const auto& name = description.name;
            if (maker.isNotEmpty() && name.startsWithIgnoreCase (maker + " ")
                && name.length() > maker.length() + 1)
                return name.substring (maker.length() + 1);
            return name;
        }

        PluginHost& host;
        AppSettings& settings;
        Filter filter = Filter::all;
        juce::String trackName, fixedSlot, existingInstrument;
        int midiEffectCount = 0, audioEffectCount = 0;

        juce::Label destinationCaption, destinationLabel, selectedLabel;
        ShellTextButton backButton;
        SearchBox search;
        juce::ComboBox vendorBox, formatBox;
        std::vector<std::unique_ptr<juce::TextButton>> categoryButtons;
        juce::ListBox list;
        juce::TextButton addButton;
        juce::Rectangle<int> destinationBounds, footerBounds;
        std::vector<Row> rows;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginBrowserPanel)
    };
}
