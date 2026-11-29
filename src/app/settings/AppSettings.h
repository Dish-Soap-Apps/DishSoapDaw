#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "../ui/theme/Tokens.h"

namespace dishsoap
{
    // App-level settings (NOT part of any project): browser favourites, last
    // browsed folder, … Backed by a juce::PropertiesFile in the platform's
    // standard location (~/Library/Application Support/Dish Soap on macOS,
    // %APPDATA% on Windows, ~/.config on Linux).
    class AppSettings
    {
    public:
        // An explicit directory lets integration hosts use disposable settings
        // without changing process-wide home paths or reading user preferences.
        explicit AppSettings (const juce::File& storageDirectory = {})
        {
            juce::PropertiesFile::Options o;
            o.applicationName     = "Dish Soap";
            o.filenameSuffix      = "settings";
            o.osxLibrarySubFolder = "Application Support";
            o.folderName          = storageDirectory != juce::File()
                ? storageDirectory.getFullPathName() : juce::String ("Dish Soap");
            props.setStorageParameters (o);
        }

        // ── Startup / editing preferences ────────────────────────────────────
        // The template a brand-new project starts from. Empty = ask (the
        // welcome chooser), which stays the default because a beginner should
        // meet the templates rather than have one silently picked for them.
        juce::String getDefaultTemplate()          { return userProps()->getValue ("defaultTemplate"); }
        void setDefaultTemplate (const juce::String& id)
        {
            userProps()->setValue ("defaultTemplate", id);
            props.saveIfNeeded();
        }

        // How many undo steps to keep. 0 = unlimited, which is JUCE's default
        // and what a music tool wants until memory says otherwise.
        int getUndoDepth()
        {
            return juce::jlimit (0, 1000, userProps()->getIntValue ("undoDepth", 0));
        }
        void setUndoDepth (int steps)
        {
            userProps()->setValue ("undoDepth", juce::jlimit (0, 1000, steps));
            props.saveIfNeeded();
        }

        // ── Agent access ─────────────────────────────────────────────────────
        // Whether local AI agents may connect through the dishsoap-mcp helper:
        // 0 off (the default), 1 read only, 2 read and edit. Off means the app
        // does not even create its local socket. See docs/AGENT_ACCESS.md.
        int getAgentAccessLevel()
        {
            return juce::jlimit (0, 2, userProps()->getIntValue ("agentAccess", 0));
        }
        void setAgentAccessLevel (int level)
        {
            userProps()->setValue ("agentAccess", juce::jlimit (0, 2, level));
            props.saveIfNeeded();
        }

        // ── UI scale ─────────────────────────────────────────────────────────
        // A whole-interface zoom (0.8 .. 1.5). Not a "text size": scaling only
        // the type would leave every hit target and lane height where it was,
        // which is worse than not scaling at all on a dense mixer.
        double getUiScale()
        {
            return juce::jlimit (0.8, 1.5, userProps()->getDoubleValue ("uiScale", 1.0));
        }

        void setUiScale (double scale)
        {
            userProps()->setValue ("uiScale", juce::jlimit (0.8, 1.5, scale));
            props.saveIfNeeded();
        }


        // Arrangement catch mode: 0 off, 1 page, 2 continuous. This is a view
        // preference, so opening another project should not unexpectedly alter it.
        int getTimelineFollowMode()
        {
            return juce::jlimit (0, 2, userProps()->getIntValue ("timelineFollowMode", 0));
        }
        void setTimelineFollowMode (int mode)
        {
            userProps()->setValue ("timelineFollowMode", juce::jlimit (0, 2, mode));
            props.saveIfNeeded();
        }

        // ── Reset ────────────────────────────────────────────────────────────
        // Wipe every app preference back to first-run. Deliberately does NOT
        // touch projects, presets or recordings - those are the user's work,
        // not settings, and "reset settings" must never be able to eat them.
        void resetAllToDefaults()
        {
            userProps()->clear();
            props.saveIfNeeded();
        }

        // ── Recording format ─────────────────────────────────────────────────
        // Bits per sample for new takes: 16 (small), 24 (the default, and what
        // every interface actually delivers), or 32-bit float (cannot clip on
        // the way to disk). Sample rate follows the device and is not a choice.
        int getRecordBitDepth()
        {
            const int b = userProps()->getIntValue ("recordBitDepth", 24);
            return (b == 16 || b == 24 || b == 32) ? b : 24;
        }

        void setRecordBitDepth (int bits)
        {
            userProps()->setValue ("recordBitDepth", (b16or24or32 (bits)));
            props.saveIfNeeded();
        }

        static int b16or24or32 (int b) { return (b == 16 || b == 32) ? b : 24; }

        // Named mix/stem export configurations. The XML schema and validation
        // live with ExportParams; settings only persists the opaque document.
        juce::String getExportPresetsXml()
        {
            return userProps()->getValue ("exportPresets");
        }
        void setExportPresetsXml (const juce::String& xml)
        {
            userProps()->setValue ("exportPresets", xml);
            props.saveIfNeeded();
        }

        // ── Recent projects ──────────────────────────────────────────────────
        // Newest first, de-duplicated, capped. Stored as a newline-joined path
        // list like the other lists here, so there is one storage idiom.
        static constexpr int maxRecentProjects = 10;

        juce::StringArray getRecentProjects()
        {
            juce::StringArray out;
            out.addTokens (userProps()->getValue ("recentProjects"), "\n", {});
            out.removeEmptyStrings();
            return out;
        }

        void addRecentProject (const juce::File& file)
        {
            auto list = getRecentProjects();
            const auto path = file.getFullPathName();
            list.removeString (path);          // re-opening promotes rather than duplicates
            list.insert (0, path);
            while (list.size() > maxRecentProjects)
                list.remove (list.size() - 1);
            userProps()->setValue ("recentProjects", list.joinIntoString ("\n"));
            props.saveIfNeeded();
        }

        void clearRecentProjects()
        {
            userProps()->setValue ("recentProjects", juce::String());
            props.saveIfNeeded();
        }

        // ── Sound-browser favourites (pinned folders) ─────────────────────────
        juce::StringArray getFavoriteFolders()
        {
            juce::StringArray out;
            out.addTokens (userProps()->getValue ("favoriteFolders"), "\n", {});
            out.removeEmptyStrings();
            return out;
        }

        void addFavoriteFolder (const juce::File& folder)
        {
            auto favs = getFavoriteFolders();
            favs.addIfNotAlreadyThere (folder.getFullPathName());
            userProps()->setValue ("favoriteFolders", favs.joinIntoString ("\n"));
            props.saveIfNeeded();
        }

        void removeFavoriteFolder (const juce::File& folder)
        {
            auto favs = getFavoriteFolders();
            favs.removeString (folder.getFullPathName());
            userProps()->setValue ("favoriteFolders", favs.joinIntoString ("\n"));
            props.saveIfNeeded();
        }

        // Named manual collections and live browser-query snapshots. The
        // versioned XML schema/validation lives in model/BrowserSavedItems.h;
        // settings persists the opaque document like export presets do.
        juce::String getBrowserSavedItemsXml()
        {
            return userProps()->getValue ("browserSavedItems");
        }
        void setBrowserSavedItemsXml (const juce::String& xml)
        {
            userProps()->setValue ("browserSavedItems", xml);
            props.saveIfNeeded();
        }

        // ── Count-in / pre-roll bars before recording ─────────────────────────
        int  getCountInBars()        { return userProps()->getIntValue ("countInBars", 0); }
        void setCountInBars (int n)
        {
            userProps()->setValue ("countInBars", juce::jlimit (0, 8, n));
            props.saveIfNeeded();
        }

        // Metronome sound/routing are operator preferences rather than project
        // content, so they follow the user across sessions.
        int getMetronomeSubdivision()
        {
            return juce::jlimit (1, 4, userProps()->getIntValue ("metronomeSubdivision", 1));
        }
        void setMetronomeSubdivision (int subdivision)
        {
            userProps()->setValue ("metronomeSubdivision", juce::jlimit (1, 4, subdivision));
            props.saveIfNeeded();
        }
        float getMetronomeLevelDb()
        {
            return juce::jlimit (-36.0f, 6.0f,
                (float) userProps()->getDoubleValue ("metronomeLevelDb", 0.0));
        }
        void setMetronomeLevelDb (float levelDb)
        {
            userProps()->setValue ("metronomeLevelDb",
                                   (double) juce::jlimit (-36.0f, 6.0f, levelDb));
            props.saveIfNeeded();
        }
        bool getMetronomeToCue()
        {
            return userProps()->getBoolValue ("metronomeToCue", false);
        }
        void setMetronomeToCue (bool toCue)
        {
            userProps()->setValue ("metronomeToCue", toCue);
            props.saveIfNeeded();
        }

        // External MIDI Clock is an operator/device preference rather than
        // project content. Keep the stable device identifier (not its display
        // name, which may collide or change) and a separate enable flag so a
        // temporarily unplugged interface does not erase the user's choice.
        bool getMidiClockOutputEnabled()
        {
            return userProps()->getBoolValue ("midiClockOutputEnabled", false);
        }
        void setMidiClockOutputEnabled (bool enabled)
        {
            userProps()->setValue ("midiClockOutputEnabled", enabled);
            props.saveIfNeeded();
        }
        juce::String getMidiClockOutputIdentifier()
        {
            return userProps()->getValue ("midiClockOutputIdentifier");
        }
        void setMidiClockOutputIdentifier (const juce::String& identifier)
        {
            userProps()->setValue ("midiClockOutputIdentifier", identifier);
            props.saveIfNeeded();
        }
        bool getMidiClockInputEnabled()
        {
            return userProps()->getBoolValue ("midiClockInputEnabled", false);
        }
        void setMidiClockInputEnabled (bool enabled)
        {
            userProps()->setValue ("midiClockInputEnabled", enabled);
            props.saveIfNeeded();
        }
        juce::String getMidiClockInputIdentifier()
        {
            return userProps()->getValue ("midiClockInputIdentifier");
        }
        void setMidiClockInputIdentifier (const juce::String& identifier)
        {
            userProps()->setValue ("midiClockInputIdentifier", identifier);
            props.saveIfNeeded();
        }
        int getMidiMachineControlFrameRate()
        {
            return juce::jlimit (0, 3, userProps()->getIntValue ("midiMachineControlRate", 3));
        }
        void setMidiMachineControlFrameRate (int rate)
        {
            userProps()->setValue ("midiMachineControlRate", juce::jlimit (0, 3, rate));
            props.saveIfNeeded();
        }

        // One dedicated control-surface port. Protocol messages are consumed
        // before musical MIDI routing so faders never become notes/CC in the
        // active instrument. Stable identifiers survive renames and hot-plug;
        // an unavailable saved device reconnects automatically when it returns.
        int getControlSurfaceProtocol()
        {
            return juce::jlimit (0, 2, userProps()->getIntValue ("controlSurfaceProtocol", 0));
        }
        void setControlSurfaceProtocol (int protocol)
        {
            userProps()->setValue ("controlSurfaceProtocol", juce::jlimit (0, 2, protocol));
            props.saveIfNeeded();
        }
        juce::String getControlSurfaceInputIdentifier()
        {
            return userProps()->getValue ("controlSurfaceInputIdentifier");
        }
        void setControlSurfaceInputIdentifier (const juce::String& identifier)
        {
            userProps()->setValue ("controlSurfaceInputIdentifier", identifier);
            props.saveIfNeeded();
        }
        juce::String getControlSurfaceOutputIdentifier()
        {
            return userProps()->getValue ("controlSurfaceOutputIdentifier");
        }
        void setControlSurfaceOutputIdentifier (const juce::String& identifier)
        {
            userProps()->setValue ("controlSurfaceOutputIdentifier", identifier);
            props.saveIfNeeded();
        }

        // Ableton Link is independent of the selected MIDI output role: it can
        // provide the master tempo/phase while Dish Soap forwards MIDI Clock.
        // It is mutually exclusive with MIDI Clock Follow because both would
        // otherwise claim authority over project tempo and phase.
        int getAbletonLinkMode()
        {
            return juce::jlimit (0, 2, userProps()->getIntValue ("abletonLinkMode", 0));
        }
        void setAbletonLinkMode (int mode)
        {
            userProps()->setValue ("abletonLinkMode", juce::jlimit (0, 2, mode));
            props.saveIfNeeded();
        }

        // ── Plugin-browser favourites (by plugin identifier string) ───────────
        juce::StringArray getFavoritePlugins()
        {
            juce::StringArray out;
            out.addTokens (userProps()->getValue ("favoritePlugins"), "\n", {});
            out.removeEmptyStrings();
            return out;
        }

        bool isFavoritePlugin (const juce::String& id)
        {
            return getFavoritePlugins().contains (id);
        }

        void setFavoritePlugin (const juce::String& id, bool fav)
        {
            auto favs = getFavoritePlugins();
            if (fav) favs.addIfNotAlreadyThere (id);
            else     favs.removeString (id);
            userProps()->setValue ("favoritePlugins", favs.joinIntoString ("\n"));
            props.saveIfNeeded();
        }

        juce::StringArray getRecentPlugins()
        {
            juce::StringArray out;
            out.addTokens (userProps()->getValue ("recentPlugins"), "\n", {});
            out.removeEmptyStrings();
            while (out.size() > 10) out.remove (out.size() - 1);
            return out;
        }

        void noteRecentPlugin (const juce::String& id)
        {
            auto recent = getRecentPlugins();
            recent.removeString (id);
            recent.insert (0, id);
            while (recent.size() > 10) recent.remove (recent.size() - 1);
            userProps()->setValue ("recentPlugins", recent.joinIntoString ("\n"));
            props.saveIfNeeded();
        }

        juce::String getPluginBrowserVendor()
        {
            return userProps()->getValue ("pluginBrowserVendor");
        }
        void setPluginBrowserVendor (const juce::String& vendor)
        {
            userProps()->setValue ("pluginBrowserVendor", vendor);
            props.saveIfNeeded();
        }

        juce::String getPluginBrowserFormat()
        {
            return userProps()->getValue ("pluginBrowserFormat");
        }
        void setPluginBrowserFormat (const juce::String& format)
        {
            userProps()->setValue ("pluginBrowserFormat", format);
            props.saveIfNeeded();
        }

        // ── Sound-library root + last browsed folder ─────────────────────────
        // The root is a stable "home" for the sample browser. The last path is
        // deliberately separate: users can wander through another folder and
        // return home without losing either location.
        juce::File getSamplesFolder()
        {
            const juce::File configured (userProps()->getValue ("samplesFolder"));
            return configured.isDirectory()
                ? configured
                : juce::File::getSpecialLocation (juce::File::userMusicDirectory);
        }

        void setSamplesFolder (const juce::File& folder)
        {
            if (! folder.isDirectory())
                return;
            userProps()->setValue ("samplesFolder", folder.getFullPathName());
            props.saveIfNeeded();
        }

        juce::File getLastBrowseFolder()
        {
            const auto path = userProps()->getValue ("lastBrowseFolder");
            juce::File f (path);
            return f.isDirectory() ? f : getSamplesFolder();
        }

        void setLastBrowseFolder (const juce::File& folder)
        {
            userProps()->setValue ("lastBrowseFolder", folder.getFullPathName());
            props.saveIfNeeded();
        }

        // The app-data folder the settings file lives in (autosaves for
        // untitled projects go here too).
        juce::File dataFolder() { return userProps()->getFile().getParentDirectory(); }

        // ── Audio device (interface / sample rate / buffer), restored on launch ─
        std::unique_ptr<juce::XmlElement> getAudioDeviceState()
        {
            return juce::XmlDocument::parse (userProps()->getValue ("audioDeviceState"));
        }
        void setAudioDeviceState (std::unique_ptr<juce::XmlElement> xml)
        {
            if (xml != nullptr)
            {
                userProps()->setValue ("audioDeviceState", xml->toString());
                props.saveIfNeeded();
            }
        }

        // Physical first channel of the stereo PFL/cue pair (zero-based).
        // -1 keeps the one-pair fallback: PFL replaces the main output.
        int getCueOutputChannel()
        {
            return juce::jmax (-1, userProps()->getIntValue ("cueOutputChannel", -1));
        }
        void setCueOutputChannel (int firstChannel)
        {
            userProps()->setValue ("cueOutputChannel", juce::jmax (-1, firstChannel));
            props.saveIfNeeded();
        }

        float getCueGainDb()
        {
            return juce::jlimit (-60.0f, 12.0f,
                (float) userProps()->getDoubleValue ("cueGainDb", 0.0));
        }
        void setCueGainDb (float dB)
        {
            userProps()->setValue ("cueGainDb", (double) juce::jlimit (-60.0f, 12.0f, dB));
            props.saveIfNeeded();
        }

        // ── Monitor output profiles ──────────────────────────────────────────
        // Physical stereo pairs and the calibrated reference attenuation belong
        // to the interface, not the project. A laptop output and a studio
        // interface can therefore remember different speaker/headphone wiring.
        // The fallback is supplied by the caller because only the live device
        // knows which physical pairs actually exist.
        int getMonitorSpeakerChannel (const juce::String& deviceName, int fallback)
        {
            return juce::jmax (0, userProps()->getIntValue (
                monitorKey ("speakerChannel", deviceName), juce::jmax (0, fallback)));
        }
        void setMonitorSpeakerChannel (const juce::String& deviceName, int firstChannel)
        {
            userProps()->setValue (monitorKey ("speakerChannel", deviceName),
                                   juce::jmax (0, firstChannel));
            props.saveIfNeeded();
        }

        int getMonitorHeadphoneChannel (const juce::String& deviceName, int fallback = -1)
        {
            return juce::jmax (-1, userProps()->getIntValue (
                monitorKey ("headphoneChannel", deviceName), juce::jmax (-1, fallback)));
        }
        void setMonitorHeadphoneChannel (const juce::String& deviceName, int firstChannel)
        {
            userProps()->setValue (monitorKey ("headphoneChannel", deviceName),
                                   juce::jmax (-1, firstChannel));
            props.saveIfNeeded();
        }

        float getMonitorReferenceDb (const juce::String& deviceName)
        {
            return juce::jlimit (-60.0f, 0.0f, (float) userProps()->getDoubleValue (
                monitorKey ("referenceDb", deviceName), -20.0));
        }
        void setMonitorReferenceDb (const juce::String& deviceName, float dB)
        {
            userProps()->setValue (monitorKey ("referenceDb", deviceName),
                                   (double) juce::jlimit (-60.0f, 0.0f, dB));
            props.saveIfNeeded();
        }

        bool getMonitorUseHeadphones()
        {
            return userProps()->getBoolValue ("monitorUseHeadphones", false);
        }
        void setMonitorUseHeadphones (bool on)
        {
            userProps()->setValue ("monitorUseHeadphones", on);
            props.saveIfNeeded();
        }

        bool getMonitorReferenceEnabled()
        {
            return userProps()->getBoolValue ("monitorReferenceEnabled", false);
        }
        void setMonitorReferenceEnabled (bool on)
        {
            userProps()->setValue ("monitorReferenceEnabled", on);
            props.saveIfNeeded();
        }

        // ── Recording ─────────────────────────────────────────────────────────
        bool getMonitorEnabled()            { return userProps()->getBoolValue ("monitorInput", true); }
        void setMonitorEnabled (bool on)    { userProps()->setValue ("monitorInput", on); props.saveIfNeeded(); }
        bool getLowLatencyMonitoring()      { return userProps()->getBoolValue ("lowLatencyMonitoring", true); }
        void setLowLatencyMonitoring (bool on)
        {
            userProps()->setValue ("lowLatencyMonitoring", on);
            props.saveIfNeeded();
        }

        // Auto-input: while the transport is ROLLING and not recording, an
        // armed track monitors what is already on tape rather than the live
        // input. It is what lets you rehearse a punch against the take you are
        // about to replace. Off by default, because the simpler rule ("armed =
        // I hear myself") is the one a beginner expects.
        bool getAutoInput()                 { return userProps()->getBoolValue ("autoInput", false); }
        void setAutoInput (bool on)         { userProps()->setValue ("autoInput", on); props.saveIfNeeded(); }

        // Manual trim added on top of whatever latency value is in use (ms,
        // positive = place takes even earlier).
        double getRecordOffsetMs()          { return userProps()->getDoubleValue ("recordOffsetMs", 0.0); }
        void setRecordOffsetMs (double ms)  { userProps()->setValue ("recordOffsetMs", ms); props.saveIfNeeded(); }

        // Loopback-measured round-trip latency, stored per device (the number
        // beats the driver-reported one whenever present). -1 = not measured.
        double getMeasuredLatencyMs (const juce::String& deviceName)
        {
            return userProps()->getDoubleValue ("measuredLatencyMs_" + deviceName, -1.0);
        }
        void setMeasuredLatencyMs (const juce::String& deviceName, double ms)
        {
            userProps()->setValue ("measuredLatencyMs_" + deviceName, ms);
            props.saveIfNeeded();
        }

        // One-time auto-scan flag: we scan for plugins automatically on first
        // run so the bundled suite is there without the user hunting for Rescan.
        bool getHasScannedPlugins()                 { return userProps()->getBoolValue ("hasScannedPlugins", false); }
        void setHasScannedPlugins (bool v)          { userProps()->setValue ("hasScannedPlugins", v); props.saveIfNeeded(); }

        // First-run welcome / template chooser — shown once, then remembered.
        bool getHasSeenWelcome()                    { return userProps()->getBoolValue ("hasSeenWelcome", false); }
        void setHasSeenWelcome (bool v)             { userProps()->setValue ("hasSeenWelcome", v); props.saveIfNeeded(); }

        // First-run coach marks are independent from the template chooser so
        // existing users see the new orientation once after upgrading.
        bool getHasSeenGuidedTour()                 { return userProps()->getBoolValue ("hasSeenGuidedTour", false); }
        void setHasSeenGuidedTour (bool v)          { userProps()->setValue ("hasSeenGuidedTour", v); props.saveIfNeeded(); }

        // Whether imported/dropped audio clips follow the project tempo (time-
        // stretch) by default. Off = imported audio is pinned (never stretched);
        // can still be switched per clip (double-click → Follow BPM).
        bool getImportFollowsTempo()                { return userProps()->getBoolValue ("importFollowsTempo", true); }
        void setImportFollowsTempo (bool v)         { userProps()->setValue ("importFollowsTempo", v); props.saveIfNeeded(); }

        // ── Theme (see theme::ThemeId). Default = graphite. Ids saved by older
        //    versions name retired looks; they read back as the nearest theme
        //    that still ships (dark -> graphite, light -> paper). ──
        int  getThemeId()           { return theme::canonicalThemeId (
                                          userProps()->getIntValue ("themeId", (int) theme::ThemeId::graphite)); }
        void setThemeId (int id)    { userProps()->setValue ("themeId", id); props.saveIfNeeded(); }

        // Colour-vision-safe track tints and status colours (theme::setColourSafe).
        bool getColourSafe()        { return userProps()->getBoolValue ("colourSafe", false); }
        void setColourSafe (bool o) { userProps()->setValue ("colourSafe", o); props.saveIfNeeded(); }

        // ── Shell panel sizes (px; 0 = collapsed) ─────────────────────────────
        int  getBrowserWidth()      { return userProps()->getIntValue ("browserW", 288); }
        int  getTrayWidth()         { return userProps()->getIntValue ("trayW",    150); }
        int  getDockHeight()        { return userProps()->getIntValue ("dockH",    296); }

        // The dock as it was left: which panel its tabs show (0 mixer, 1 MIDI
        // editor, 2 Dumpster), whether the mixer and editor sit side by side,
        // and whether it is folded down to its bar.
        int  getDockTab()           { return userProps()->getIntValue ("dockTab", 0); }
        bool getDockSplit()         { return userProps()->getBoolValue ("dockSplit", false); }
        bool getDockCollapsed()     { return userProps()->getBoolValue ("dockCollapsed", false); }
        void setDockState (int tab, bool split, bool collapsed)
        {
            auto* p = userProps();
            p->setValue ("dockTab", tab);
            p->setValue ("dockSplit", split);
            p->setValue ("dockCollapsed", collapsed);
            props.saveIfNeeded();
        }
        // The mixer's Sends and I/O switches: which sections its strips show.
        bool getMixerShowsSends()        { return userProps()->getBoolValue ("mixerSends", true); }
        bool getMixerShowsInputOutput()  { return userProps()->getBoolValue ("mixerInputOutput", true); }
        void setMixerSections (bool sends, bool inputOutput)
        {
            auto* p = userProps();
            p->setValue ("mixerSends", sends);
            p->setValue ("mixerInputOutput", inputOutput);
            props.saveIfNeeded();
        }
        void setPanelSizes (int browserW, int trayW, int dockH)
        {
            auto* p = userProps();
            p->setValue ("browserW", browserW);
            p->setValue ("trayW",    trayW);
            p->setValue ("dockH",    dockH);
            props.saveIfNeeded();
        }

        // Detached Mixer / MIDI editor / Dumpster windows. The state string is
        // JUCE's cross-platform window geometry (including multi-monitor
        // coordinates); its restore path clamps a window if a monitor vanished.
        bool getDockPanelDetached (int index)
        {
            return userProps()->getBoolValue ("dockDetached" + juce::String (index), false);
        }
        void setDockPanelDetached (int index, bool detached)
        {
            userProps()->setValue ("dockDetached" + juce::String (index), detached);
            props.saveIfNeeded();
        }
        juce::String getDockPanelWindowState (int index)
        {
            return userProps()->getValue ("dockWindowState" + juce::String (index));
        }
        void setDockPanelWindowState (int index, const juce::String& state)
        {
            userProps()->setValue ("dockWindowState" + juce::String (index), state);
            props.saveIfNeeded();
        }

        // ── Track Inspector sidebar (left device panel) ───────────────────────
        bool getInspectorOpen()             { return userProps()->getBoolValue ("inspectorOpen", false); }
        void setInspectorOpen (bool on)     { userProps()->setValue ("inspectorOpen", on); props.saveIfNeeded(); }
        int  getInspectorWidth()            { return userProps()->getIntValue ("inspectorW", 240); }
        void setInspectorWidth (int w)      { userProps()->setValue ("inspectorW", w); props.saveIfNeeded(); }
        int  getInspectorHeight()           { return userProps()->getIntValue ("inspectorH", 300); }
        void setInspectorHeight (int h)     { userProps()->setValue ("inspectorH", h); props.saveIfNeeded(); }

        // ── Plugin scan results (KnownPluginList as XML) ──────────────────────
        juce::String getKnownPluginsXml()           { return userProps()->getValue ("knownPlugins"); }
        void setKnownPluginsXml (const juce::String& xml)
        {
            userProps()->setValue ("knownPlugins", xml);
            props.saveIfNeeded();
        }

        // Experimental isolation is deliberately opt-in until remote native
        // editing and cross-platform validation are complete. Eligible live
        // and offline processors run in packaged workers; unsupported layouts
        // retain the established in-process path.
        bool getRuntimePluginSandboxEnabled()
        {
            return userProps()->getBoolValue ("runtimePluginSandbox", false);
        }
        void setRuntimePluginSandboxEnabled (bool enabled)
        {
            userProps()->setValue ("runtimePluginSandbox", enabled);
            props.saveIfNeeded();
        }

        // JUCE writes the identifier currently being probed before loading it
        // and removes it only after a successful scan. If the process dies,
        // the next launch can quarantine that exact plugin instead of crashing
        // on it forever. Kept beside the settings file, per user/machine.
        juce::File getPluginScanDeadMansPedalFile()
        {
            return userProps()->getFile().getSiblingFile ("plugin-scan-deadman.txt");
        }

        // ── Extra plugin scan folders (beyond the OS defaults) ────────────────
        juce::StringArray getScanFolders()
        {
            juce::StringArray out;
            out.addTokens (userProps()->getValue ("scanFolders"), "\n", {});
            out.removeEmptyStrings();
            return out;
        }
        void addScanFolder (const juce::File& folder)
        {
            auto fs = getScanFolders();
            fs.addIfNotAlreadyThere (folder.getFullPathName());
            userProps()->setValue ("scanFolders", fs.joinIntoString ("\n"));
            props.saveIfNeeded();
        }
        void removeScanFolder (const juce::File& folder)
        {
            auto fs = getScanFolders();
            fs.removeString (folder.getFullPathName());
            userProps()->setValue ("scanFolders", fs.joinIntoString ("\n"));
            props.saveIfNeeded();
        }

        // ── Learned plug-in roles ─────────────────────────────────────────────
        // Whether each plug-in turned out to be a MIDI effect when it last
        // loaded (scans cannot tell). Opaque text owned by hosting/PluginRoles.h.
        juce::String getLearnedPluginRoles()
        {
            return userProps()->getValue ("learnedPluginRoles");
        }
        void setLearnedPluginRoles (const juce::String& text)
        {
            userProps()->setValue ("learnedPluginRoles", text);
            props.saveIfNeeded();
        }

        // ── Disabled plugins (by PluginDescription identifier string) ─────────
        juce::StringArray getDisabledPlugins()
        {
            juce::StringArray out;
            out.addTokens (userProps()->getValue ("disabledPlugins"), "\n", {});
            out.removeEmptyStrings();
            return out;
        }
        void setPluginDisabled (const juce::String& identifier, bool disabled)
        {
            auto ds = getDisabledPlugins();
            if (disabled) ds.addIfNotAlreadyThere (identifier);
            else          ds.removeString (identifier);
            userProps()->setValue ("disabledPlugins", ds.joinIntoString ("\n"));
            props.saveIfNeeded();
        }

        // A relocatable package can give the same plugin a new absolute path
        // (notably an AppImage's per-launch /tmp/.mount_* directory). JUCE
        // includes that path in its identifier, so carry user-facing browser
        // state across the move rather than silently losing it.
        void migratePluginIdentifier (const juce::String& oldIdentifier,
                                      const juce::String& newIdentifier)
        {
            if (oldIdentifier.isEmpty() || newIdentifier.isEmpty()
                || oldIdentifier == newIdentifier)
                return;

            bool changed = false;
            for (const auto* property : { "favoritePlugins", "recentPlugins", "disabledPlugins" })
            {
                juce::StringArray values;
                values.addTokens (userProps()->getValue (property), "\n", {});
                values.removeEmptyStrings();

                bool propertyChanged = false;
                for (auto& value : values)
                    if (value == oldIdentifier)
                    {
                        value = newIdentifier;
                        propertyChanged = true;
                    }

                if (propertyChanged)
                {
                    values.removeDuplicates (false);
                    userProps()->setValue (property, values.joinIntoString ("\n"));
                    changed = true;
                }
            }

            if (changed)
                props.saveIfNeeded();
        }

        // ── Sound-browser file tags ───────────────────────────────────────────
        // Stored as one property: lines of "<path>\t<tag>,<tag>,...". Small data,
        // so we parse/rewrite the whole thing per call — simple and robust.
        juce::StringArray getFileTags (const juce::String& path)
        {
            for (const auto& line : tagLines())
                if (line.upToFirstOccurrenceOf ("\t", false, false) == path)
                    return juce::StringArray::fromTokens (
                        line.fromFirstOccurrenceOf ("\t", false, false), ",", {});
            return {};
        }
        void setFileTags (const juce::String& path, const juce::StringArray& tags)
        {
            juce::StringArray out;
            bool replaced = false;
            for (const auto& line : tagLines())
            {
                if (line.upToFirstOccurrenceOf ("\t", false, false) == path)
                {
                    replaced = true;
                    if (! tags.isEmpty()) out.add (path + "\t" + tags.joinIntoString (","));
                }
                else out.add (line);
            }
            if (! replaced && ! tags.isEmpty())
                out.add (path + "\t" + tags.joinIntoString (","));

            userProps()->setValue ("fileTags", out.joinIntoString ("\n"));
            props.saveIfNeeded();
        }
        juce::StringArray getAllTags()
        {
            juce::StringArray all;
            for (const auto& line : tagLines())
                all.addArray (juce::StringArray::fromTokens (
                    line.fromFirstOccurrenceOf ("\t", false, false), ",", {}));
            all.trim();
            all.removeEmptyStrings();
            all.removeDuplicates (true);
            all.sort (true);
            return all;
        }
        // Every tagged file (by absolute path) carrying a given tag — the index
        // behind cross-library tag search, no folder scan needed.
        juce::StringArray getFilesWithTag (const juce::String& tag)
        {
            juce::StringArray out;
            for (const auto& line : tagLines())
            {
                const auto tags = juce::StringArray::fromTokens (
                    line.fromFirstOccurrenceOf ("\t", false, false), ",", {});
                if (tags.contains (tag))
                    out.add (line.upToFirstOccurrenceOf ("\t", false, false));
            }
            return out;
        }

    private:
        static juce::String monitorKey (const char* field, const juce::String& deviceName)
        {
            // hashCode64 keeps arbitrary driver-supplied punctuation out of a
            // PropertiesFile key while remaining stable for that device name.
            return "monitor_" + juce::String (field) + "_"
                 + juce::String::toHexString (deviceName.hashCode64());
        }

        juce::PropertiesFile* userProps()   { return props.getUserSettings(); }
        juce::StringArray tagLines()
        {
            juce::StringArray l;
            l.addLines (userProps()->getValue ("fileTags"));
            l.removeEmptyStrings();
            return l;
        }

        juce::ApplicationProperties props;

        JUCE_DECLARE_NON_COPYABLE (AppSettings)
    };
}
