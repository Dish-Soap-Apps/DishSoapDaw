#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include <memory>
#include "AudioSettingsPanel.h"
#include "DisplayScale.h"
#include "../engine/PlaybackEngine.h"
#include "../settings/AppSettings.h"
#include "theme/Tokens.h"
#include "ActionButton.h"

namespace dishsoap
{
    // The Settings window: a left sidebar of sections (Audio / Appearance /
    // Folders) with a titled content area on the right, plus a way into the
    // About window. The sidebar-nav layout reads more like a pro app's
    // preferences than a row of tabs.
    class SettingsPanel : public juce::Component
    {
    public:
        std::function<void (int)> onThemeChange;   // theme id (see theme::ThemeId)
        std::function<void()>     onOpenAbout;
        std::function<void (double)> onUiScaleChange;   // whole-interface zoom
        std::function<void()>        onResetSettings;   // back to first-run
        std::function<void()>        onAudioSettingsChanged;
        std::function<void()>        onSamplesFolderChange;
        std::function<void()>        onAgentAccessChanged;   // Settings > General > Agent access
        std::function<void (int)>    onUndoDepthChanged;     // Settings > General > Undo history

        // Whether the smallest window (theme::metrics::windowMin...) fits a
        // display of this size, in unscaled pixels, at an interface scale.
        static bool interfaceScaleFits (double scale, float displayWidth, float displayHeight)
        {
            return displayWidth  >= (float) (theme::metrics::windowMinWidth  * scale)
                && displayHeight >= (float) (theme::metrics::windowMinHeight * scale);
        }

        SettingsPanel (juce::AudioDeviceManager& dm, PlaybackEngine& eng, AppSettings& s, int currentTheme)
            : audioPanel (dm, eng, s), appearance (currentTheme, s), general (s), folders (s)
        {
            appearance.onThemeChange = [this] (int id) { if (onThemeChange) onThemeChange (id); };
            // The overlay changes the same live tokens a theme change does, so
            // it needs the same refresh path - reuse it rather than inventing a
            // second one that can drift.
            appearance.onColourSafeChange = [this]
            {
                if (onThemeChange) onThemeChange ((int) theme::activeTheme);
            };
            appearance.onUiScaleChange = [this] (double v) { if (onUiScaleChange) onUiScaleChange (v); };
            appearance.onResetSettings = [this] { if (onResetSettings) onResetSettings(); };
            audioPanel.onRecordingSettingsChanged = [this]
            {
                if (onAudioSettingsChanged) onAudioSettingsChanged();
            };
            audioPanel.onCueSettingsChanged = [this]
            {
                if (onAudioSettingsChanged) onAudioSettingsChanged();
            };
            audioPanel.onMonitorSettingsChanged = [this]
            {
                if (onAudioSettingsChanged) onAudioSettingsChanged();
            };
            folders.onSamplesFolderChanged = [this]
            {
                if (onSamplesFolderChange) onSamplesFolderChange();
            };
            general.onAgentAccessChanged = [this]
            {
                if (onAgentAccessChanged) onAgentAccessChanged();
            };
            general.onUndoDepthChanged = [this] (int depth)
            {
                if (onUndoDepthChanged) onUndoDepthChanged (depth);
            };

            panels = { &audioPanel, &appearance, &general, &folders };
            const char* names[] = { "Audio", "Appearance", "General", "Folders" };
            for (int i = 0; i < (int) panels.size(); ++i)
            {
                auto* nav = navRows.add (new NavRow());
                nav->setButtonText (names[i]);
                nav->setTitle (juce::String (names[i]) + " settings");
                nav->onClick = [this, i] { setActive (i); };
                addAndMakeVisible (*nav);
            }

            // A scroll viewport hosts the active section, so a tall panel (the
            // audio device selector, which grows with MIDI inputs) scrolls
            // instead of overlapping the controls below it.
            addAndMakeVisible (contentView);
            contentView.setScrollBarsShown (true, true);

            addAndMakeVisible (aboutButton);
            aboutButton.onClick = [this] { if (onOpenAbout) onOpenAbout(); };

            setActive (0);
            setSize (660, 520);
        }

        void paint (juce::Graphics& g) override
        {
            namespace c = theme::colour;
            theme::chrome::studioBed (g, getLocalBounds().toFloat());

            // Sidebar background + divider.
            theme::chrome::bar (g, juce::Rectangle<float> (0.0f, 0.0f,
                                                           (float) sidebarW, (float) getHeight()),
                                c::surface2);
            g.setColour (c::line);
            g.fillRect (sidebarW - 1, 0, 1, getHeight());

            // Content header bay keeps the current section anchored while its
            // scrollable controls move beneath it.
            theme::chrome::bar (g, juce::Rectangle<float> ((float) sidebarW, 0.0f,
                                                           (float) getWidth() - sidebarW,
                                                           (float) (headerH + theme::space::md)),
                                c::surface2);

            // Section title over the content area + hairline under it.
            g.setColour (c::text);
            g.setFont (theme::type::display());
            g.drawText (navRows[activeIndex]->getButtonText(),
                        sidebarW + theme::space::lg, theme::space::md,
                        getWidth() - sidebarW - 2 * theme::space::lg, 24,
                        juce::Justification::centredLeft);
            g.setColour (c::line);
            g.fillRect (sidebarW + theme::space::lg, theme::space::md + 30,
                        getWidth() - sidebarW - 2 * theme::space::lg, 1);
            g.setGradientFill ({ c::accent2.withAlpha (0.52f), (float) sidebarW, 0.0f,
                                 c::accent.withAlpha (0.52f), (float) getWidth(), 0.0f, false });
            g.fillRect ((float) sidebarW, (float) (headerH + theme::space::md - 1),
                        (float) getWidth() - sidebarW, 1.0f);
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto r = getLocalBounds();

            auto side = r.removeFromLeft (sidebarW).reduced (sp::sm);
            side.removeFromTop (sp::sm);
            for (auto* nav : navRows)
            {
                nav->setBounds (side.removeFromTop (theme::metrics::row));
                side.removeFromTop (2);
            }
            aboutButton.setBounds (side.removeFromBottom (rowH));

            auto content = r.reduced (sp::lg);
            content.removeFromTop (headerH);   // section title (painted)
            contentView.setBounds (content);
            layoutContent();
        }

    private:
        static constexpr int sidebarW = 168;
        static constexpr int headerH  = 44;
        // Every row that holds a control is a full-size press target tall.
        static constexpr int rowH     = theme::metrics::control;

        // Keep fixed-row controls reachable when zooming or shrinking the host.
        int naturalHeight (int i) const
        {
            const int fit = juce::jmax (0, contentView.getMaximumVisibleHeight());
            static constexpr int minimumHeights[] { 840, 460, 380, 340 };
            const int needed = i == 0 ? juce::jmax (minimumHeights[0], audioPanel.getIdealHeight())
                                      : minimumHeights[i];
            return juce::jmax (fit, needed);
        }

        void layoutContent()
        {
            if (auto* p = contentView.getViewedComponent())
                p->setSize (juce::jmax (320, contentView.getMaximumVisibleWidth()),
                            naturalHeight (activeIndex));
        }

        void setActive (int i)
        {
            activeIndex = i;
            contentView.setViewedComponent (panels[(size_t) i], false);
            for (int j = 0; j < navRows.size(); ++j)
                navRows[j]->setSelected (j == i);
            layoutContent();
            repaint();
        }

        // ── A sidebar navigation row (accent bar + label when active) ─────────
        struct NavRow : public juce::Button
        {
            NavRow() : juce::Button ({}) {}

            void setSelected (bool s) { setToggleState (s, juce::dontSendNotification); }

            void paintButton (juce::Graphics& g, bool hover, bool) override
            {
                namespace c = theme::colour;
                const bool selected = getToggleState();
                auto r = getLocalBounds().toFloat();
                if (selected)
                {
                    g.setGradientFill ({ c::surface3.brighter (0.07f), r.getX(), r.getY(),
                                         c::surface2, r.getRight(), r.getY(), false });
                    g.fillRoundedRectangle (r, theme::radius::sm);
                    g.setGradientFill ({ c::accent2, r.getX(), r.getY(),
                                         c::accent, r.getX(), r.getBottom(), false });
                    g.fillRoundedRectangle (r.getX(), r.getY() + 4.0f, 3.0f, r.getHeight() - 8.0f, 1.5f);
                    g.setColour (c::line);
                    g.drawRoundedRectangle (r, theme::radius::sm, 1.0f);
                }
                else if (hover || hasKeyboardFocus (true))
                {
                    g.setColour (c::surface3.withAlpha (0.5f));
                    g.fillRoundedRectangle (r, theme::radius::sm);
                }
                g.setColour (selected ? c::text : c::dim);
                g.setFont (theme::type::ui (13.0f, selected));
                g.drawText (getButtonText(), getLocalBounds().reduced (14, 0), juce::Justification::centredLeft);
            }
        };

        // ── Appearance: theme picker + a couple of behaviour toggles ──────────
        struct AppearanceTab : public juce::Component,
                               private juce::Timer
        {
            std::function<void (int)> onThemeChange;
            juce::Label    themeLabel, themeDesc;
            juce::ComboBox themeBox;
            juce::ToggleButton importFollows { "Imported audio follows the project tempo" };
            juce::ToggleButton colourSafe { "Colour-blind safe track and status colours" };
            juce::Label        colourSafeDesc;
            std::function<void()> onColourSafeChange;
            juce::Label    scaleLabel, scaleDesc;
            juce::ComboBox scaleBox;
            juce::Label    displayLabel, displayValue, displayDesc;
            ActionButton resetButton { "Reset all settings...", ActionRole::quietDanger };
            std::function<void (double)> onUiScaleChange;
            std::function<void()>        onResetSettings;

            AppearanceTab (int currentTheme, AppSettings& s)
            {
                addAndMakeVisible (themeLabel);
                themeLabel.setText ("Theme", juce::dontSendNotification);
                themeLabel.setColour (juce::Label::textColourId, theme::colour::text);
                themeLabel.setFont (theme::type::ui (13.0f, true));

                addAndMakeVisible (themeBox);
                // Item id = ThemeId+1.
                themeBox.addItem ("Graphite (dark)", (int) theme::ThemeId::graphite + 1);
                themeBox.addItem ("Paper (light)",   (int) theme::ThemeId::paper + 1);
                themeBox.addItem ("High contrast",   (int) theme::ThemeId::contrast + 1);
                themeBox.setSelectedId (currentTheme + 1, juce::dontSendNotification);
                themeBox.onChange = [this] { if (onThemeChange) onThemeChange (themeBox.getSelectedId() - 1); };

                addAndMakeVisible (themeDesc);
                themeDesc.setText ("The app's colour scheme. High contrast uses pure black, "
                                   "visible dividers and a yellow accent for low-vision use.",
                                   juce::dontSendNotification);
                themeDesc.setColour (juce::Label::textColourId, theme::colour::dim);
                themeDesc.setFont (theme::type::body());
                themeDesc.setJustificationType (juce::Justification::topLeft);

                addAndMakeVisible (colourSafe);
                colourSafe.setColour (juce::ToggleButton::textColourId, theme::colour::text);
                colourSafe.setToggleState (s.getColourSafe(), juce::dontSendNotification);
                colourSafe.onClick = [this, &s]
                {
                    s.setColourSafe (colourSafe.getToggleState());
                    theme::setColourSafe (colourSafe.getToggleState());
                    if (onColourSafeChange) onColourSafeChange();
                };

                addAndMakeVisible (colourSafeDesc);
                colourSafeDesc.setText ("Track kind and armed/healthy are shown by hue alone. "
                                        "This swaps those hues for a set that stays "
                                        "distinguishable with any common colour-vision deficiency.",
                                        juce::dontSendNotification);
                colourSafeDesc.setColour (juce::Label::textColourId, theme::colour::dim);
                colourSafeDesc.setFont (theme::type::body());
                colourSafeDesc.setJustificationType (juce::Justification::topLeft);

                addAndMakeVisible (importFollows);
                importFollows.setColour (juce::ToggleButton::textColourId, theme::colour::text);
                importFollows.setToggleState (s.getImportFollowsTempo(), juce::dontSendNotification);
                importFollows.onClick = [this, &s] { s.setImportFollowsTempo (importFollows.getToggleState()); };

                // Interface scale: the whole UI, not just the type. Scaling only
                // text would leave every hit target and lane height where it
                // was, which on a dense mixer is worse than not scaling at all.
                addAndMakeVisible (scaleLabel);
                scaleLabel.setText ("Interface", juce::dontSendNotification);
                scaleLabel.setColour (juce::Label::textColourId, theme::colour::text);
                scaleLabel.setFont (theme::type::ui (13.0f, true));

                addAndMakeVisible (scaleBox);
                scaleBox.setTitle ("Interface scale");
                scaleBox.setDescription ("Zoom the whole interface, including controls, from 80 to 150 percent.");
                struct ScaleOption { const char* label; double value; };
                static const ScaleOption kScales[] = {
                    { "80%",  0.8 },  { "90%",  0.9 },  { "100%", 1.0 },
                    { "110%", 1.1 },  { "125%", 1.25 }, { "150%", 1.5 } };
                for (int i = 0; i < 6; ++i)
                    scaleBox.addItem (kScales[i].label, i + 1);
                // A scale at which the smallest window would not fit this
                // display is greyed out rather than leaving a window that
                // cannot be reached or resized. The display's size is reported
                // in the current scale's units, so it is converted back first.
                if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
                {
                    const float current = juce::Desktop::getInstance().getGlobalScaleFactor();
                    const auto usable = display->userArea.toFloat() * current;
                    for (int i = 0; i < 6; ++i)
                        scaleBox.setItemEnabled (i + 1,
                            interfaceScaleFits (kScales[i].value, usable.getWidth(), usable.getHeight())
                                || std::abs (kScales[i].value - s.getUiScale()) < 0.001);
                }
                {
                    const double cur = s.getUiScale();
                    int sel = 3;
                    for (int i = 0; i < 6; ++i)
                        if (std::abs (kScales[i].value - cur) < 0.001) sel = i + 1;
                    scaleBox.setSelectedId (sel, juce::dontSendNotification);
                }
                scaleBox.onChange = [this, &s]
                {
                    const int i = juce::jlimit (1, 6, scaleBox.getSelectedId()) - 1;
                    s.setUiScale (kScales[i].value);
                    if (onUiScaleChange) onUiScaleChange (kScales[i].value);
                };

                addAndMakeVisible (scaleDesc);
                scaleDesc.setText ("Zooms the whole interface, controls and all. "
                                   "This is independent from the monitor's pixel density below.",
                                   juce::dontSendNotification);
                scaleDesc.setColour (juce::Label::textColourId, theme::colour::dim);
                scaleDesc.setFont (theme::type::body());
                scaleDesc.setJustificationType (juce::Justification::topLeft);

                addAndMakeVisible (displayLabel);
                displayLabel.setText ("Display", juce::dontSendNotification);
                displayLabel.setColour (juce::Label::textColourId, theme::colour::text);
                displayLabel.setFont (theme::type::ui (13.0f, true));

                addAndMakeVisible (displayValue);
                displayValue.setColour (juce::Label::textColourId, theme::colour::text);
                displayValue.setFont (theme::type::mono (10.0f));
                displayValue.setTitle ("Current display resolution scale");

                addAndMakeVisible (displayDesc);
                displayDesc.setText ("Backing resolution follows the current monitor automatically. "
                                     "Interface zoom above changes control size without disabling Retina/HiDPI rendering.",
                                     juce::dontSendNotification);
                displayDesc.setColour (juce::Label::textColourId, theme::colour::dim);
                displayDesc.setFont (theme::type::body());
                displayDesc.setJustificationType (juce::Justification::topLeft);
                refreshDisplayStatus();
                startTimerHz (2);   // catches a Settings window crossing monitors

                // Reset asks first and says exactly what it will NOT touch -
                // "reset" next to a project you have been working on all day is
                // a frightening button unless it tells you its blast radius.
                addAndMakeVisible (resetButton);
                resetButton.onClick = [this]
                {
                    auto* w = new juce::AlertWindow (
                        "Reset all settings",
                        "Put every preference back to first-run defaults?\n\n"
                        "Your projects, presets and recordings are not touched.",
                        juce::MessageBoxIconType::QuestionIcon);
                    w->addButton ("Reset", 1);
                    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    applyAlertActionRole (*w, "Reset", ActionRole::danger);
                    applyAlertActionRole (*w, "Cancel", ActionRole::quiet);
                    juce::Component::SafePointer<AppearanceTab> safe (this);
                    w->enterModalState (true, juce::ModalCallbackFunction::create (
                        [safe] (int r)
                        {
                            if (safe != nullptr && r == 1 && safe->onResetSettings)
                                safe->onResetSettings();
                        }), true);
                };
            }
            void resized() override
            {
                auto r = getLocalBounds();
                auto row = r.removeFromTop (rowH);
                themeLabel.setBounds (row.removeFromLeft (70));
                themeBox.setBounds (row.removeFromLeft (200));
                r.removeFromTop (theme::space::xs);
                themeDesc.setBounds (r.removeFromTop (34));
                r.removeFromTop (theme::space::md);

                auto scaleRow = r.removeFromTop (rowH);
                scaleLabel.setBounds (scaleRow.removeFromLeft (70));
                scaleBox.setBounds (scaleRow.removeFromLeft (200));
                r.removeFromTop (theme::space::xs);
                scaleDesc.setBounds (r.removeFromTop (34));
                r.removeFromTop (theme::space::md);

                auto displayRow = r.removeFromTop (rowH);
                displayLabel.setBounds (displayRow.removeFromLeft (70));
                displayValue.setBounds (displayRow);
                r.removeFromTop (theme::space::xs);
                displayDesc.setBounds (r.removeFromTop (34));
                r.removeFromTop (theme::space::md);

                colourSafe.setBounds (r.removeFromTop (rowH));
                r.removeFromTop (theme::space::xs);
                colourSafeDesc.setBounds (r.removeFromTop (34));
                r.removeFromTop (theme::space::md);

                importFollows.setBounds (r.removeFromTop (rowH));
                r.removeFromTop (theme::space::lg);
                resetButton.setBounds (r.removeFromTop (rowH).removeFromLeft (180));
            }

            void lookAndFeelChanged() override
            {
                themeLabel.setColour (juce::Label::textColourId, theme::colour::text);
                scaleLabel.setColour (juce::Label::textColourId, theme::colour::text);
                displayLabel.setColour (juce::Label::textColourId, theme::colour::text);
                displayValue.setColour (juce::Label::textColourId, theme::colour::text);
                colourSafe.setColour (juce::ToggleButton::textColourId, theme::colour::text);
                importFollows.setColour (juce::ToggleButton::textColourId, theme::colour::text);
                for (auto* label : { &themeDesc, &scaleDesc, &displayDesc, &colourSafeDesc })
                    label->setColour (juce::Label::textColourId, theme::colour::dim);
                repaint();
            }

        private:
            void timerCallback() override { refreshDisplayStatus(); }

            void refreshDisplayStatus()
            {
                const auto& desktop = juce::Desktop::getInstance();
                const auto& displays = desktop.getDisplays();
                const auto* display = displays.getDisplayForRect (getScreenBounds());
                if (display == nullptr)
                    display = displays.getPrimaryDisplay();
                if (display == nullptr)
                {
                    displayValue.setText ("Display information unavailable",
                                          juce::dontSendNotification);
                    return;
                }

                const auto backing = nativeBackingScale (
                    display->scale, desktop.getGlobalScaleFactor());
                const auto text = displayScaleSummary (backing,
                    display->physicalBounds.getWidth(), display->physicalBounds.getHeight());
                if (displayValue.getText() != text)
                    displayValue.setText (text, juce::dontSendNotification);
            }
        };

        // ── Folders: where the app reads/writes, with reveal buttons ──────────
        // Startup + editing preferences: the things that decide what happens
        // before you have touched anything.
        struct GeneralTab : public juce::Component
        {
            juce::Label    templateLabel, templateDesc, undoLabel, undoDesc, agentLabel, agentDesc;
            juce::ComboBox templateBox, undoBox, agentBox;
            std::function<void()> onAgentAccessChanged;
            std::function<void (int)> onUndoDepthChanged;

            explicit GeneralTab (AppSettings& s)
            {
                auto head = [this] (juce::Label& l, const char* text)
                {
                    addAndMakeVisible (l);
                    l.setText (text, juce::dontSendNotification);
                    l.setColour (juce::Label::textColourId, theme::colour::text);
                    l.setFont (theme::type::ui (13.0f, true));
                };
                auto desc = [this] (juce::Label& l, const char* text)
                {
                    addAndMakeVisible (l);
                    l.setText (text, juce::dontSendNotification);
                    l.setColour (juce::Label::textColourId, theme::colour::dim);
                    l.setFont (theme::type::body());
                    l.setJustificationType (juce::Justification::topLeft);
                };

                head (templateLabel, "New project");
                addAndMakeVisible (templateBox);
                // "Ask" stays the default: a beginner should meet the templates
                // rather than have one silently chosen for them.
                templateBox.addItem ("Ask me (show the chooser)", 1);
                templateBox.addItem ("Blank", 2);
                templateBox.addItem ("Electronic", 3);
                templateBox.addItem ("Band", 4);
                templateBox.addItem ("Podcast", 5);
                {
                    const auto id = s.getDefaultTemplate();
                    templateBox.setSelectedId (id == "blank" ? 2 : id == "electronic" ? 3
                                             : id == "band"  ? 4 : id == "podcast"    ? 5 : 1,
                                               juce::dontSendNotification);
                }
                templateBox.onChange = [this, &s]
                {
                    static const char* ids[] = { "", "blank", "electronic", "band", "podcast" };
                    const int i = juce::jlimit (1, 5, templateBox.getSelectedId()) - 1;
                    s.setDefaultTemplate (ids[i]);
                };
                desc (templateDesc, "What a brand-new project starts from.");

                head (undoLabel, "Undo history");
                addAndMakeVisible (undoBox);
                undoBox.addItem ("Unlimited", 1);
                undoBox.addItem ("100 steps", 2);
                undoBox.addItem ("500 steps", 3);
                {
                    const int d = s.getUndoDepth();
                    undoBox.setSelectedId (d == 100 ? 2 : d == 500 ? 3 : 1, juce::dontSendNotification);
                }
                undoBox.onChange = [this, &s]
                {
                    const int id = undoBox.getSelectedId();
                    const int depth = id == 2 ? 100 : id == 3 ? 500 : 0;
                    s.setUndoDepth (depth);
                    if (onUndoDepthChanged)
                        onUndoDepthChanged (depth);
                };
                desc (undoDesc, "Unlimited is the default. Lower it only if a very long "
                                "session starts eating memory; the limit applies to new edits.");

                // Off by default: nothing listens until the user opts in.
                head (agentLabel, "Agent access");
                addAndMakeVisible (agentBox);
                agentBox.addItem ("Off", 1);
                agentBox.addItem ("Read only (inspect and analyse)", 2);
                agentBox.addItem ("Read and edit (undoable changes)", 3);
                agentBox.setSelectedId (s.getAgentAccessLevel() + 1, juce::dontSendNotification);
                agentBox.setTitle ("Agent access");
                agentBox.onChange = [this, &s]
                {
                    s.setAgentAccessLevel (juce::jlimit (1, 3, agentBox.getSelectedId()) - 1);
                    if (onAgentAccessChanged) onAgentAccessChanged();
                };
                desc (agentDesc, "Lets AI agents and other tools on this computer work with the open "
                                 "project through the dishsoap-mcp helper. Local only: no network port "
                                 "is opened, only your user account can connect, and every edit is one "
                                 "undo step named \"Agent: ...\". Saving, exporting and importing audio "
                                 "wait for you to confirm them.");
            }

            void resized() override
            {
                auto r = getLocalBounds();
                auto row = [&r] (int h)
                {
                    auto line = r.removeFromTop (h);
                    r.removeFromTop (theme::space::xs);
                    return line;
                };

                auto t = row (rowH);
                templateLabel.setBounds (t.removeFromLeft (90));
                templateBox.setBounds (t.removeFromLeft (220));
                templateDesc.setBounds (row (20));
                r.removeFromTop (theme::space::md);

                auto u = row (rowH);
                undoLabel.setBounds (u.removeFromLeft (90));
                undoBox.setBounds (u.removeFromLeft (220));
                undoDesc.setBounds (row (36));
                r.removeFromTop (theme::space::md);

                auto a = row (rowH);
                agentLabel.setBounds (a.removeFromLeft (90));
                agentBox.setBounds (a.removeFromLeft (260));
                agentDesc.setBounds (row (72));
            }

            void lookAndFeelChanged() override
            {
                templateLabel.setColour (juce::Label::textColourId, theme::colour::text);
                undoLabel.setColour (juce::Label::textColourId, theme::colour::text);
                agentLabel.setColour (juce::Label::textColourId, theme::colour::text);
                templateDesc.setColour (juce::Label::textColourId, theme::colour::dim);
                undoDesc.setColour (juce::Label::textColourId, theme::colour::dim);
                agentDesc.setColour (juce::Label::textColourId, theme::colour::dim);
                repaint();
            }
        };

        struct FoldersTab : public juce::Component
        {
            struct Row { juce::Label label; juce::TextButton reveal { "Reveal" }; juce::File dir; };

            explicit FoldersTab (AppSettings& s) : settings (s)
            {
                addAndMakeVisible (samplesLabel);
                samplesLabel.setColour (juce::Label::textColourId, theme::colour::text);
                samplesLabel.setFont (theme::type::mono (11.0f));
                updateSamplesLabel();

                addAndMakeVisible (chooseSamples);
                chooseSamples.setTooltip ("Choose the folder opened by the sample browser's Home button");
                chooseSamples.onClick = [this]
                {
                    chooser = std::make_unique<juce::FileChooser> (
                        "Choose the default samples folder", settings.getSamplesFolder());
                    juce::Component::SafePointer<FoldersTab> safe (this);
                    chooser->launchAsync (juce::FileBrowserComponent::openMode
                                        | juce::FileBrowserComponent::canSelectDirectories,
                        [safe] (const juce::FileChooser& fc)
                        {
                            if (safe == nullptr) return;
                            const auto selected = fc.getResult();
                            if (selected.isDirectory())
                            {
                                safe->settings.setSamplesFolder (selected);
                                safe->updateSamplesLabel();
                                if (safe->onSamplesFolderChanged) safe->onSamplesFolderChanged();
                            }
                            safe->chooser.reset();
                        });
                };

                addAndMakeVisible (revealSamples);
                revealSamples.onClick = [this] { settings.getSamplesFolder().revealToUser(); };

                auto music = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
                auto docs  = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
                add ("Recordings", music.getChildFile ("Dish Soap Recordings"));
                add ("Edits",      music.getChildFile ("Dish Soap Edits"));
                add ("Presets",    docs.getChildFile ("Dish Soap").getChildFile ("Presets"));

                addAndMakeVisible (note);
                note.setText ("Plugin scan folders are managed in the Plugin Manager "
                              "(a track's FX -> Plugins...).", juce::dontSendNotification);
                note.setColour (juce::Label::textColourId, theme::colour::dim);
                note.setFont (theme::type::body());
                note.setJustificationType (juce::Justification::topLeft);
            }
            void updateSamplesLabel()
            {
                samplesLabel.setText ("Samples:   " + settings.getSamplesFolder().getFullPathName(),
                                      juce::dontSendNotification);
            }
            void add (const juce::String& name, const juce::File& dir)
            {
                auto row = std::make_unique<Row>();
                row->dir = dir;
                row->label.setText (name + ":   " + dir.getFullPathName(), juce::dontSendNotification);
                row->label.setColour (juce::Label::textColourId, theme::colour::text);
                row->label.setFont (theme::type::mono (11.0f));
                row->reveal.onClick = [d = dir] { d.createDirectory(); d.revealToUser(); };
                addAndMakeVisible (row->label);
                addAndMakeVisible (row->reveal);
                rows.push_back (std::move (row));
            }
            void resized() override
            {
                auto r = getLocalBounds();
                {
                    auto line = r.removeFromTop (rowH);
                    revealSamples.setBounds (line.removeFromRight (74));
                    line.removeFromRight (theme::space::xs);
                    chooseSamples.setBounds (line.removeFromRight (84));
                    samplesLabel.setBounds (line);
                    r.removeFromTop (theme::space::xs);
                }
                for (auto& row : rows)
                {
                    auto line = r.removeFromTop (rowH);
                    row->reveal.setBounds (line.removeFromRight (74));
                    row->label.setBounds (line);
                    r.removeFromTop (theme::space::xs);
                }
                r.removeFromTop (theme::space::md);
                note.setBounds (r.removeFromTop (40));
            }
            void lookAndFeelChanged() override
            {
                samplesLabel.setColour (juce::Label::textColourId, theme::colour::text);
                for (auto& row : rows)
                    row->label.setColour (juce::Label::textColourId, theme::colour::text);
                note.setColour (juce::Label::textColourId, theme::colour::dim);
                repaint();
            }
            AppSettings& settings;
            std::function<void()> onSamplesFolderChanged;
            juce::Label samplesLabel;
            juce::TextButton chooseSamples { "Choose..." }, revealSamples { "Reveal" };
            std::unique_ptr<juce::FileChooser> chooser;
            std::vector<std::unique_ptr<Row>> rows;
            juce::Label note;
        };

        AudioSettingsPanel      audioPanel;
        AppearanceTab           appearance;
        GeneralTab              general;
        FoldersTab              folders;
        juce::OwnedArray<NavRow> navRows;
        std::vector<juce::Component*> panels;
        juce::Viewport          contentView;
        int activeIndex = 0;
        juce::TextButton        aboutButton { "About Dish Soap..." };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsPanel)
    };
}
