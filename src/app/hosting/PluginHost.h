#pragma once

#include <algorithm>

#include <juce_audio_processors/juce_audio_processors.h>
#include <set>
#include <optional>
#include "../settings/AppSettings.h"
#include "PluginRoles.h"

namespace dishsoap
{
    // Plugin discovery + instantiation (MESSAGE THREAD).
    //
    // Wraps juce::AudioPluginFormatManager (VST3 + CLAP everywhere, AU on macOS) and
    // a juce::KnownPluginList persisted in app settings, so scanning is a
    // once-per-machine event, not a per-launch one. The same path will host
    // OUR bundled plugins in Phase 8 — they're just VST3s on disk.
    //
    // File discovery remains in the scan thread, but every native plugin probe
    // runs in the packaged scanner helper. A crash, hang, or malformed response
    // quarantines that module without taking down the DAW or the rest of a scan.
    class PluginHost
    {
    public:
        explicit PluginHost (AppSettings& settings);
        ~PluginHost();   // out-of-line: joins a running background scan

        // Blocking scan with a progress window (ThreadWithProgressWindow).
        // Rescans default install locations for every supported format. Used by
        // the explicit "Rescan" controls in the plugin manager / chain panel.
        void scanWithProgress();

        // Non-blocking scan on a background thread, for the first-run startup
        // path so the splash keeps animating. onProgress (0..1 + a status line)
        // fires on the message thread; onComplete fires once, after the results
        // are merged + saved. Safe to let the host outlive a running scan — the
        // worker is joined in this object's destructor.
        void startBackgroundScan (std::function<void (float, juce::String)> onProgress,
                                  std::function<void()> onComplete);
        bool isScanning() const noexcept    { return scanner != nullptr; }
        bool isIsolatedScanningAvailable() const;

        const juce::KnownPluginList& getKnownPlugins() const    { return knownList; }

        // ── Enable / disable (plugin manager) ─────────────────────────────────
        // Disabled plugins stay in the known list but are hidden from the add
        // menus. Identified by PluginDescription::createIdentifierString().
        bool isPluginEnabled (const juce::PluginDescription&) const;
        void setPluginEnabled (const juce::PluginDescription&, bool enabled);

        // ── Slot roles (see PluginRoles.h) ────────────────────────────────────
        // Whether a plug-in is a MIDI effect: what it showed when it last
        // loaded, else the name guess. slotFor() picks the chain slot a new
        // insert starts in.
        bool isMidiEffect (const juce::PluginDescription&) const;
        juce::String slotFor (const juce::PluginDescription&) const;
        // Call whenever an instance has loaded; persisted only when it changes.
        void rememberMidiTraits (const juce::PluginDescription&, const plugin_roles::MidiTraits&);
        static plugin_roles::MidiTraits traitsOf (const juce::AudioProcessor&);

        // Scan blacklist is different from browser disable: blacklisted plugin
        // files are not probed at all. Entries include automatic crash recovery
        // from JUCE's dead-man file and explicit user quarantine.
        juce::StringArray getBlacklistedPlugins() const;
        void blacklistPlugin (const juce::PluginDescription&);
        void removeFromBlacklist (const juce::String& fileOrIdentifier);
        void clearBlacklist();

        // Builds "add plugin" menu entries: instruments and effects, sorted.
        juce::PopupMenu makePluginMenu (int firstItemId,
                                        std::vector<juce::PluginDescription>& outOrder);

        // A flat menu of just one category — for the staged chain's per-slot
        // "+ Add" buttons. (No MIDI-effect flag survives a scan, so MIDI-FX and
        // audio-FX both draw from `effects`; the slot is set by which button.)
        enum class PluginCategory { instruments, effects };
        juce::PopupMenu makeFilteredMenu (int firstItemId,
                                          std::vector<juce::PluginDescription>& outOrder,
                                          PluginCategory cat);

        // descXml ↔ description.
        static juce::String descToXml (const juce::PluginDescription&);
        static std::unique_ptr<juce::PluginDescription> descFromXml (const juce::String&);

        // Recovery accepts the same plugin after a reinstall/path move, but
        // never substitutes a merely similar processor for opaque saved state.
        static bool sameRecoveryIdentity (const juce::PluginDescription& a,
                                          const juce::PluginDescription& b)
        {
            return a.pluginFormatName == b.pluginFormatName
                && a.uniqueId == b.uniqueId
                && a.name.equalsIgnoreCase (b.name)
                && a.manufacturerName.equalsIgnoreCase (b.manufacturerName);
        }

        // A newly inserted Dish Soap plug-in starts on the program it reports
        // as current (its first). Their processors otherwise run their raw
        // parameter defaults while naming program 0, which often differs: an
        // "Init" compressor at -12 dB 2:1 ran -18 dB 4:1, a reverb listed as
        // "Room" ran other settings. Only for a fresh instance (nothing saved
        // to restore); third-party plug-ins keep their own start-up.
        static bool startOnReportedProgram (juce::AudioProcessor& instance,
                                            const juce::PluginDescription& description)
        {
            if (! description.manufacturerName.equalsIgnoreCase ("Dish Soap")
                || instance.getNumPrograms() <= 1)
                return false;
            // A hosted plug-in applies a program only when its program number
            // changes, and this one already reports it: step away and back.
            const int program = juce::jmax (0, instance.getCurrentProgram());
            instance.setCurrentProgram (program == 0 ? 1 : 0);
            instance.setCurrentProgram (program);
            return true;
        }

        static juce::File bundledPluginFolderForApplication (const juce::File& application)
        {
            return application.getSiblingFile ("VST3");
        }

        static juce::String relocateBundledPluginPath (const juce::String& savedPath,
                                                       const juce::File& bundledFolder)
        {
            if (! bundledFolder.isDirectory() || ! juce::File::isAbsolutePath (savedPath))
                return savedPath;

            const auto candidate = bundledFolder.getChildFile (juce::File (savedPath).getFileName());
            return candidate.isDirectory() ? candidate.getFullPathName() : savedPath;
        }

        // AppImage mounts live below a different /tmp/.mount_* directory on
        // every launch. Repoint descriptions for our bundled VST3s at the
        // current package, then collapse path-only duplicates. Third-party
        // plugins and Dish Soap plugins absent from this package are retained.
        static juce::Array<juce::PluginDescription> reconcileBundledPluginDescriptions (
            const juce::Array<juce::PluginDescription>& descriptions,
            const juce::File& bundledFolder)
        {
            juce::Array<juce::PluginDescription> reconciled;
            for (auto description : descriptions)
            {
                if (bundledFolder.isDirectory()
                    && description.pluginFormatName == "VST3"
                    && description.manufacturerName.equalsIgnoreCase ("Dish Soap")
                    && juce::File::isAbsolutePath (description.fileOrIdentifier))
                {
                    const auto relocated = relocateBundledPluginPath (
                        description.fileOrIdentifier, bundledFolder);
                    if (relocated != description.fileOrIdentifier)
                    {
                        description.fileOrIdentifier = relocated;
                        description.lastFileModTime
                            = juce::File (relocated).getLastModificationTime();
                    }
                }

                bool duplicate = false;
                for (const auto& existing : reconciled)
                    if (existing.isDuplicateOf (description))
                    {
                        duplicate = true;
                        break;
                    }
                if (! duplicate)
                    reconciled.add (description);
            }
            return reconciled;
        }
        // True when the folder of plug-ins that ships with this app holds a
        // bundle the list has never scanned (and has not quarantined): new
        // plug-ins in an update, or a list made before they existed. Startup
        // scans those in instead of leaving them out of every menu.
        static bool hasUnlistedBundledPlugins (const juce::KnownPluginList& list,
                                               const juce::File& bundledFolder)
        {
            if (! bundledFolder.isDirectory())
                return false;
            const auto listed = list.getTypes();
            const auto quarantined = list.getBlacklistedFiles();
            for (const auto& bundle : bundledFolder.findChildFiles (
                     juce::File::findDirectories, false, "*.vst3"))
            {
                const auto path = bundle.getFullPathName();
                if (quarantined.contains (path))
                    continue;
                if (std::none_of (listed.begin(), listed.end(),
                                  [&] (const juce::PluginDescription& type)
                                  { return type.fileOrIdentifier == path; }))
                    return true;
            }
            return false;
        }
        bool hasUnlistedBundledPlugins() const;

        std::optional<juce::PluginDescription> resolveDescription (
            const juce::PluginDescription&) const;

        // Synchronous instantiation, prepared for the given config.
        // Returns nullptr (with a log line) when the plugin can't load.
        std::unique_ptr<juce::AudioPluginInstance>
            createInstance (const juce::PluginDescription&, double sampleRate, int blockSize);

    private:
        void saveKnownList();
        void reloadDisabledSet();
        void removeFromDeadMansPedal (const juce::String& fileOrIdentifier);
        bool reconcileBundledPluginList (juce::KnownPluginList&);

        AppSettings& settings;
        juce::AudioPluginFormatManager formats;
        juce::KnownPluginList knownList;
        std::set<juce::String> disabled;   // identifier strings, hidden from menus
        mutable std::optional<plugin_roles::LearnedRoles> learnedRoles;   // lazily read from settings
        const plugin_roles::LearnedRoles& roles() const;

        // Background-scan worker (startup path). Declared LAST so it's destroyed
        // FIRST — its destructor joins the thread while formats/knownList are
        // still alive.
        std::shared_ptr<bool> alive = std::make_shared<bool> (true);
        struct Scanner;
        std::unique_ptr<Scanner> scanner;

        JUCE_DECLARE_NON_COPYABLE (PluginHost)
    };
}
