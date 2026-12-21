#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../hosting/PluginHost.h"
#include "../settings/AppSettings.h"
#include "theme/Tokens.h"
#include "EmptyState.h"
#include "StatusBanner.h"
#include "ActionButton.h"

namespace dishsoap
{
    // The plugin manager: configure extra scan folders,
    // rescan, and see every discovered plugin with an enable/disable toggle.
    // Disabled plugins stay known but are hidden from the "Add" menus;
    // blacklisted modules are quarantined and not probed by the scanner.
    class PluginManagerPanel : public juce::Component
    {
    public:
        std::function<void()> onRescanComplete;
        std::function<void()> onSandboxPreferenceChanged;

        PluginManagerPanel (PluginHost& h, AppSettings& s) : host (h), settings (s)
        {
            auto header = [this] (juce::Label& l, const juce::String& t)
            {
                addAndMakeVisible (l);
                l.setText (t, juce::dontSendNotification);
                l.setFont (theme::type::heading());
                l.setColour (juce::Label::textColourId, theme::colour::dim);
            };
            header (folderHeader, "Scan folders (in addition to the OS defaults)");
            header (pluginHeader, "Plugins");

            addAndMakeVisible (folderViewport);
            folderViewport.setViewedComponent (&folderList, false);
            folderViewport.setScrollBarsShown (true, false);

            addAndMakeVisible (addFolderBtn);
            addFolderBtn.onClick = [this] { addFolder(); };
            addAndMakeVisible (rescanBtn);
            rescanBtn.onClick = [this] { startScan(); };
            addAndMakeVisible (clearBlacklistBtn);
            clearBlacklistBtn.onClick = [this]
            {
                host.clearBlacklist();
                refresh();
            };

            addAndMakeVisible (scanStatus);
            addAndMakeVisible (scanProgress);
            scanProgress.setVisible (false);
            scanProgress.setColour (juce::ProgressBar::foregroundColourId, theme::colour::accent);
            scanProgress.setColour (juce::ProgressBar::backgroundColourId, theme::colour::surface2);
            scanProgress.setTitle ("Plugin scan progress");

            addAndMakeVisible (sandboxToggle);
            sandboxToggle.setButtonText ("Experimental: isolate eligible plugins while playing");
            sandboxToggle.setToggleState (settings.getRuntimePluginSandboxEnabled(),
                                          juce::dontSendNotification);
            sandboxToggle.setTooltip (
                "Runs eligible audio effects, instruments and MIDI effects in separate worker processes "
                "during playback and offline rendering. "
                "Isolated plugins use safe Dish Soap parameter controls instead of loading their "
                "custom editor code in the DAW; eligible custom UIs can be opened in the worker "
                "from the NATIVE UI button.");
            sandboxToggle.onClick = [this]
            {
                settings.setRuntimePluginSandboxEnabled (sandboxToggle.getToggleState());
                if (onSandboxPreferenceChanged) onSandboxPreferenceChanged();
            };

            addAndMakeVisible (viewport);
            viewport.setViewedComponent (&pluginList, false);
            viewport.setScrollBarsShown (true, false);
            pluginList.addAndMakeVisible (blacklistHeader);
            blacklistHeader.setFont (theme::type::heading());
            blacklistHeader.setColour (juce::Label::textColourId, theme::colour::dim);

            refresh();
            setSize (620, 540);
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
            g.setGradientFill ({ theme::colour::accent2.withAlpha (0.46f), 0.0f, 0.0f,
                                 theme::colour::accent.withAlpha (0.46f),
                                 (float) getWidth(), 0.0f, false });
            g.fillRect (0.0f, 0.0f, (float) getWidth(), 1.0f);
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto r = getLocalBounds().reduced (sp::md);

            // Every row that holds a control is a full-size press target tall.
            constexpr int control = theme::metrics::control;
            constexpr int folderRowH = control + 4;
            folderHeader.setBounds (r.removeFromTop (20));
            const int folderAreaH = juce::jmin (3 * folderRowH, folderRows.size() * folderRowH);
            folderViewport.setVisible (folderAreaH > 0);
            folderViewport.setBounds (r.removeFromTop (folderAreaH));
            folderList.setSize (juce::jmax (10, folderViewport.getMaximumVisibleWidth()),
                                juce::jmax (1, folderRows.size() * folderRowH));
            int folderY = 0;
            for (auto* fr : folderRows)
            {
                fr->setBounds (0, folderY, folderList.getWidth(), folderRowH);
                folderY += folderRowH;
            }

            auto btns = r.removeFromTop (control + 4).withTrimmedTop (4);
            addFolderBtn.setBounds (btns.removeFromLeft (120));
            btns.removeFromLeft (sp::sm);
            rescanBtn.setBounds (btns.removeFromLeft (90));
            btns.removeFromLeft (sp::sm);
            clearBlacklistBtn.setBounds (btns.removeFromLeft (120));

            r.removeFromTop (sp::xs);
            scanStatus.setBounds (r.removeFromTop (26));
            if (scanProgress.isVisible())
            {
                r.removeFromTop (3);
                scanProgress.setBounds (r.removeFromTop (5));
            }
            r.removeFromTop (sp::sm);
            sandboxToggle.setBounds (r.removeFromTop (control));
            r.removeFromTop (sp::md);
            pluginHeader.setBounds (r.removeFromTop (20));
            viewport.setBounds (r);
            layoutPluginList();
        }

    private:
        struct FolderRow : public juce::Component
        {
            juce::Label      path;
            ActionButton remove { "Remove", ActionRole::quietDanger };
            std::function<void()> onRemove;

            explicit FolderRow (const juce::String& p)
            {
                addAndMakeVisible (path);
                path.setText (p, juce::dontSendNotification);
                path.setTooltip (p);
                path.setMinimumHorizontalScale (0.68f);
                path.setColour (juce::Label::textColourId, theme::colour::text);
                path.setFont (theme::type::mono (11.0f));
                addAndMakeVisible (remove);
                remove.onClick = [this] { if (onRemove) onRemove(); };
            }
            void paint (juce::Graphics& g) override
            {
                g.setColour (theme::colour::surface2.withAlpha (0.72f));
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), theme::radius::sm);
                g.setColour (theme::colour::lineSoft);
                g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), theme::radius::sm, 1.0f);
            }
            void resized() override
            {
                auto r = getLocalBounds();
                remove.setBounds (r.removeFromRight (78).reduced (0, 2));
                path.setBounds (r);
            }
        };

        struct PluginRow : public juce::Component
        {
            juce::ToggleButton on;
            juce::Label        label;
            ActionButton quarantine { "Blacklist", ActionRole::quietDanger };

            PluginRow (const juce::String& text, bool enabled,
                       std::function<void (bool)> toggle,
                       std::function<void()> blacklist)
            {
                addAndMakeVisible (on);
                on.setToggleState (enabled, juce::dontSendNotification);
                on.onClick = [this, toggle] { if (toggle) toggle (on.getToggleState()); };
                addAndMakeVisible (label);
                label.setText (text, juce::dontSendNotification);
                label.setTooltip (text);
                label.setMinimumHorizontalScale (0.72f);
                label.setColour (juce::Label::textColourId, theme::colour::text);
                label.setFont (theme::type::ui (12.0f));
                addAndMakeVisible (quarantine);
                quarantine.setTooltip ("Quarantine this module so future scans do not load it");
                quarantine.onClick = [blacklist] { if (blacklist) blacklist(); };
            }
            void paint (juce::Graphics& g) override
            {
                g.setColour (theme::colour::lineSoft);
                g.fillRect (8.0f, (float) getHeight() - 1.0f,
                            (float) getWidth() - 16.0f, 1.0f);
            }
            void resized() override
            {
                auto r = getLocalBounds();
                on.setBounds (r.removeFromLeft (theme::metrics::control));
                quarantine.setBounds (r.removeFromRight (88).reduced (2));
                label.setBounds (r);
            }
        };

        struct BlacklistRow : public juce::Component
        {
            juce::Label label;
            juce::TextButton allow { "Allow" };

            BlacklistRow (const juce::String& entry, std::function<void()> onAllow)
            {
                addAndMakeVisible (label);
                const auto display = juce::File::isAbsolutePath (entry)
                    ? juce::File (entry).getFileName() : entry;
                label.setText (display, juce::dontSendNotification);
                label.setTooltip (entry);
                label.setMinimumHorizontalScale (0.72f);
                label.setColour (juce::Label::textColourId, theme::colour::text);
                label.setFont (theme::type::mono (11.0f));
                addAndMakeVisible (allow);
                allow.setTooltip ("Remove from quarantine; Rescan will probe it again");
                allow.onClick = [onAllow] { if (onAllow) onAllow(); };
            }
            void paint (juce::Graphics& g) override
            {
                g.setColour (theme::colour::rec.withAlpha (0.055f));
                g.fillRect (getLocalBounds());
                g.setColour (theme::colour::lineSoft);
                g.fillRect (8.0f, (float) getHeight() - 1.0f,
                            (float) getWidth() - 16.0f, 1.0f);
            }
            void resized() override
            {
                auto r = getLocalBounds();
                allow.setBounds (r.removeFromRight (88).reduced (2));
                label.setBounds (r.reduced (4, 0));
            }
        };

        struct PluginList : public juce::Component
        {
            bool empty = false;
            void paint (juce::Graphics& g) override
            {
                if (empty)
                    paintEmptyState (g, getLocalBounds().reduced (8), EmptyStateIcon::inspector,
                                     "No plugins scanned",
                                     "Add an optional folder if needed, then choose Rescan.");
            }
        };

        void startScan()
        {
            if (scanning || host.isScanning())
            {
                scanStatus.setStatus ("A plugin scan is already running.", StatusBanner::Tone::busy);
                return;
            }

            scanning = true;
            scanProgressValue = 0.0;
            scanProgress.setVisible (true);
            scanStatus.setStatus (juce::String::fromUTF8 ("Preparing isolated plugin scan…"), StatusBanner::Tone::busy);
            rescanBtn.setEnabled (false);
            addFolderBtn.setEnabled (false);
            clearBlacklistBtn.setEnabled (false);
            resized();

            auto safe = juce::Component::SafePointer<PluginManagerPanel> (this);
            host.startBackgroundScan (
                [safe] (float progress, juce::String detail)
                {
                    if (safe == nullptr) return;
                    safe->scanProgressValue = juce::jlimit (0.0, 1.0, (double) progress);
                    safe->scanStatus.setStatus (
                        detail.isNotEmpty() ? "Scanning " + detail : juce::String::fromUTF8 ("Scanning plugin locations…"),
                        StatusBanner::Tone::busy);
                },
                [safe]
                {
                    if (safe == nullptr) return;
                    safe->scanning = false;
                    safe->scanProgressValue = 1.0;
                    safe->scanProgress.setVisible (false);
                    safe->refresh();
                    if (safe->onRescanComplete) safe->onRescanComplete();
                });
        }

        void refresh()
        {
            folderRows.clear();
            for (const auto& f : settings.getScanFolders())
            {
                auto* row = new FolderRow (f);
                row->onRemove = [this, f] { settings.removeScanFolder (juce::File (f)); refresh(); };
                folderList.addAndMakeVisible (row);
                folderRows.add (row);
            }

            pluginRows.clear();
            auto types = host.getKnownPlugins().getTypes();
            std::sort (types.begin(), types.end(),
                       [] (const juce::PluginDescription& a, const juce::PluginDescription& b)
                       { return a.name.compareIgnoreCase (b.name) < 0; });
            for (const auto& d : types)
            {
                auto* row = new PluginRow (d.name + "   (" + d.pluginFormatName + ")",
                                           host.isPluginEnabled (d),
                                           [this, d] (bool on) { host.setPluginEnabled (d, on); },
                                           [this, d]
                                           {
                                               host.blacklistPlugin (d);
                                               refresh();
                                           });
                pluginList.addAndMakeVisible (row);
                pluginRows.add (row);
            }

            blacklistRows.clear();
            auto blacklist = host.getBlacklistedPlugins();
            blacklist.sort (true);
            blacklistHeader.setText (
                blacklist.isEmpty()
                    ? juce::String::fromUTF8 ("Scan blacklist — empty")
                    : juce::String::fromUTF8 ("Scan blacklist — quarantined after a crash or by user (Allow, then Rescan)"),
                juce::dontSendNotification);
            clearBlacklistBtn.setEnabled (! blacklist.isEmpty());
            for (const auto& entry : blacklist)
            {
                auto* row = new BlacklistRow (entry, [this, entry]
                {
                    host.removeFromBlacklist (entry);
                    refresh();
                });
                pluginList.addAndMakeVisible (row);
                blacklistRows.add (row);
            }

            pluginList.empty = pluginRows.isEmpty() && blacklistRows.isEmpty();
            blacklistHeader.setVisible (! pluginList.empty);

            if (! scanning)
            {
                const int available = host.getKnownPlugins().getNumTypes();
                const int quarantined = blacklistRows.size();
                const bool isolated = host.isIsolatedScanningAvailable();
                scanStatus.setStatus (
                    juce::String (available) + (available == 1 ? " plugin available" : " plugins available")
                        + (quarantined > 0 ? juce::String::fromUTF8 ("  •  ") + juce::String (quarantined) + " quarantined" : "")
                        + (isolated ? juce::String::fromUTF8 ("  •  isolated scanner ready") : juce::String::fromUTF8 ("  •  scanner helper missing")),
                    ! isolated ? StatusBanner::Tone::warning
                               : available > 0 ? StatusBanner::Tone::success : StatusBanner::Tone::info);
                rescanBtn.setEnabled (true);
                addFolderBtn.setEnabled (true);
                clearBlacklistBtn.setEnabled (quarantined > 0);
            }

            resized();
            pluginList.repaint();
        }

        void layoutPluginList()
        {
            const int rowH = theme::metrics::control + 4;   // the buttons sit 2 px inside the row
            const int blackHeaderH = 30;
            const int totalH = pluginList.empty
                ? juce::jmax (200, viewport.getHeight())
                : pluginRows.size() * rowH + blackHeaderH + blacklistRows.size() * rowH;
            pluginList.setBounds (0, 0, juce::jmax (10, viewport.getWidth() - 10),
                                  juce::jmax (1, totalH));
            int y = 0;
            for (auto* row : pluginRows)
            {
                row->setBounds (0, y, pluginList.getWidth(), rowH);
                y += rowH;
            }
            if (! pluginList.empty)
            {
                blacklistHeader.setBounds (4, y, pluginList.getWidth() - 8, blackHeaderH);
                y += blackHeaderH;
            }
            for (auto* row : blacklistRows)
            {
                row->setBounds (0, y, pluginList.getWidth(), rowH);
                y += rowH;
            }
        }

        void addFolder()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Add a plugin scan folder",
                juce::File::getSpecialLocation (juce::File::userHomeDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectDirectories,
                [safe = juce::Component::SafePointer<PluginManagerPanel> (this)] (const juce::FileChooser& fc)
                {
                    if (safe == nullptr) return;
                    auto f = fc.getResult();
                    if (f.isDirectory())
                    {
                        safe->settings.addScanFolder (f);
                        safe->refresh();
                    }
                });
        }

        PluginHost&  host;
        AppSettings& settings;

        juce::Label      folderHeader, pluginHeader;
        ActionButton addFolderBtn { "Add folder..." };
        ActionButton rescanBtn { "Rescan", ActionRole::primary };
        ActionButton clearBlacklistBtn { "Clear blacklist", ActionRole::quiet };
        juce::Viewport folderViewport;
        juce::Component folderList;
        juce::OwnedArray<FolderRow> folderRows;

        double scanProgressValue = 0.0;
        juce::ProgressBar scanProgress { scanProgressValue };
        StatusBanner scanStatus;
        juce::ToggleButton sandboxToggle;
        bool scanning = false;

        juce::Viewport             viewport;
        PluginList                 pluginList;
        juce::OwnedArray<PluginRow> pluginRows;
        juce::Label                 blacklistHeader;
        juce::OwnedArray<BlacklistRow> blacklistRows;

        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginManagerPanel)
    };
}
