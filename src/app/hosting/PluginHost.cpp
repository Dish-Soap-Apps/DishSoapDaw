#include "PluginHost.h"
#include "ClapPluginFormat.h"
#include "PluginScanIsolation.h"
#include <map>
#include <array>

namespace dishsoap
{
    using namespace juce;

    static FileSearchPath additionalPluginFolders (AppSettings& settings)
    {
        FileSearchPath extra;
        for (const auto& folder : settings.getScanFolders())
            extra.addIfNotAlreadyThere (File (folder));

        // Release archives keep their bundled suite in VST3 beside the app
        // (beside the executable on Windows/Linux, beside the .app on macOS).
        // Include that relocatable location automatically so a fresh package
        // does not require users to copy our plugins into a system directory.
        const auto application = File::getSpecialLocation (File::currentApplicationFile);
        const auto bundled = PluginHost::bundledPluginFolderForApplication (application);
        if (bundled.isDirectory())
            extra.addIfNotAlreadyThere (bundled);
        return extra;
    }

    // Bucket a plugin into an "Add effect" category. Our bundled plugins are
    // recognised by name; third-party ones fall back to their description's
    // category string, then "Other".
    static String pluginCategory (const PluginDescription& d)
    {
        const auto n = d.name;
        if (d.manufacturerName.containsIgnoreCase ("Dish") || n.startsWithIgnoreCase ("Dish Soap"))
        {
            if (n.containsIgnoreCase ("EQ"))                                             return "EQ";
            if (n.containsIgnoreCase ("Compressor") || n.containsIgnoreCase ("Limiter") || n.containsIgnoreCase ("Duck")
                || n.containsIgnoreCase ("Gate") || n.containsIgnoreCase ("Transient")
                || n.containsIgnoreCase ("De-esser"))                                    return "Dynamics";
            if (n.containsIgnoreCase ("Distortion") || n.containsIgnoreCase ("BitCrush")
                || n.containsIgnoreCase ("Amp"))                                         return "Distortion";
            if (n.containsIgnoreCase ("Chorus") || n.containsIgnoreCase ("Flanger")
                || n.containsIgnoreCase ("Phaser") || n.containsIgnoreCase ("Tremolo")
                || n.containsIgnoreCase ("Auto-pan") || n.containsIgnoreCase ("Ring"))  return "Modulation";
            if (n.containsIgnoreCase ("Delay") || n.containsIgnoreCase ("Reverb")
                || n.containsIgnoreCase ("Ping"))                                        return "Reverb & Delay";
            if (n.containsIgnoreCase ("Glitch") || n.containsIgnoreCase ("Radio")
                || n.containsIgnoreCase ("Vocoder")
                || n.containsIgnoreCase ("Harmonizer"))                                return "Creative";
            if (n.containsIgnoreCase ("Spectro") || n.containsIgnoreCase ("Analy"))      return "Analyser";
            if (n.containsIgnoreCase ("Imager") || n.containsIgnoreCase ("Utility"))     return "Utility";
        }

        const auto c = d.category;
        if (c.containsIgnoreCase ("eq"))                                                 return "EQ";
        if (c.containsIgnoreCase ("dynamic") || c.containsIgnoreCase ("comp"))           return "Dynamics";
        if (c.containsIgnoreCase ("dist") || c.containsIgnoreCase ("satur"))             return "Distortion";
        if (c.containsIgnoreCase ("delay") || c.containsIgnoreCase ("reverb"))           return "Reverb & Delay";
        if (c.containsIgnoreCase ("modul") || c.containsIgnoreCase ("chorus")
            || c.containsIgnoreCase ("flang") || c.containsIgnoreCase ("phas"))          return "Modulation";
        if (c.containsIgnoreCase ("analy") || c.containsIgnoreCase ("spect"))            return "Analyser";
        if (c.containsIgnoreCase ("util") || c.containsIgnoreCase ("tool")
            || c.containsIgnoreCase ("meter"))                                           return "Utility";
        return "Other";
    }

    PluginHost::PluginHost (AppSettings& s) : settings (s)
    {
        // JUCE 8.0.13 split the hosting module; the headless variant deletes
        // addDefaultFormats(), and the full one provides this free function.
        addDefaultFormatsToManager (formats);   // VST3 (+ AU on macOS)
        addClapFormatToManager (formats);

        // Restore the plugin list scanned on a previous run.
        if (auto xml = XmlDocument::parse (settings.getKnownPluginsXml()))
            knownList.recreateFromXml (*xml);

        // AppImage's FUSE root changes on every process launch. Repair the
        // cached bundled paths before startup decides that the one-time scan is
        // already complete, otherwise every saved entry points at an unmounted
        // /tmp/.mount_* directory and becomes a red/missing device.
        if (reconcileBundledPluginList (knownList))
            saveKnownList();

        reloadDisabledSet();
    }

    // Out-of-line (Scanner is a complete type here): destroying `scanner` joins
    // any running background scan. Mark `alive` false first so any deferred
    // callAsync posted by the scanner's completion callback becomes a no-op.
    PluginHost::~PluginHost()
    {
        *alive = false;
    }

    bool PluginHost::isIsolatedScanningAvailable() const
    {
        return plugin_scan::helperBesideCurrentExecutable().existsAsFile();
    }

    void PluginHost::saveKnownList()
    {
        if (auto xml = knownList.createXml())
            settings.setKnownPluginsXml (xml->toString());
    }

    bool PluginHost::reconcileBundledPluginList (KnownPluginList& list)
    {
        const auto original = list.getTypes();
        const auto application = File::getSpecialLocation (File::currentApplicationFile);
        const auto reconciled = reconcileBundledPluginDescriptions (
            original, bundledPluginFolderForApplication (application));

        bool typesChanged = original.size() != reconciled.size();
        if (! typesChanged)
            for (int index = 0; index < original.size(); ++index)
                if (original.getReference (index).createIdentifierString()
                    != reconciled.getReference (index).createIdentifierString())
                {
                    typesChanged = true;
                    break;
                }

        bool blacklistChanged = false;
        const auto blacklist = list.getBlacklistedFiles();
        for (const auto& savedPath : blacklist)
        {
            const auto relocated = relocateBundledPluginPath (
                savedPath, bundledPluginFolderForApplication (application));
            if (relocated == savedPath)
                continue;
            list.removeFromBlacklist (savedPath);
            list.addToBlacklist (relocated);
            blacklistChanged = true;
        }

        if (! typesChanged && ! blacklistChanged)
            return false;

        if (typesChanged)
        {
            // Preserve favourites, recent ordering, and disabled state. All
            // three use JUCE's path-bearing identifier rather than the stable
            // VST3 UID.
            for (const auto& before : original)
                for (const auto& after : reconciled)
                    if (sameRecoveryIdentity (before, after))
                    {
                        settings.migratePluginIdentifier (before.createIdentifierString(),
                                                          after.createIdentifierString());
                        break;
                    }

            // KnownPluginList::clear() removes types only; the scan blacklist
            // is deliberately retained. addType inserts at the front, hence
            // reverse iteration to preserve the browser's existing order.
            list.clear();
            for (int index = reconciled.size(); --index >= 0;)
                list.addType (reconciled.getReference (index));
        }
        return true;
    }

    bool PluginHost::hasUnlistedBundledPlugins() const
    {
        return hasUnlistedBundledPlugins (
            knownList, bundledPluginFolderForApplication (
                           File::getSpecialLocation (File::currentApplicationFile)));
    }

    void PluginHost::reloadDisabledSet()
    {
        disabled.clear();
        for (const auto& id : settings.getDisabledPlugins())
            disabled.insert (id);
    }

    const plugin_roles::LearnedRoles& PluginHost::roles() const
    {
        if (! learnedRoles.has_value())
            learnedRoles = plugin_roles::parseLearnedRoles (settings.getLearnedPluginRoles());
        return *learnedRoles;
    }

    bool PluginHost::isMidiEffect (const PluginDescription& d) const
    {
       #ifdef DISHSOAP_BUNDLED_MIDI_EFFECTS
        static const String bundledMidiEffects (DISHSOAP_BUNDLED_MIDI_EFFECTS);
       #else
        static const String bundledMidiEffects;   // targets built without the plug-in list
       #endif
        std::optional<bool> learned;
        const auto& known = roles();
        if (const auto found = known.find (d.createIdentifierString()); found != known.end())
            learned = found->second;
        return plugin_roles::isMidiEffect (
            d.isInstrument, d.name, d.category, learned,
            plugin_roles::isBundledMidiEffect (d.manufacturerName, d.name, bundledMidiEffects));
    }

    String PluginHost::slotFor (const PluginDescription& d) const
    {
        if (d.isInstrument) return plugin_roles::instrumentSlot;
        return isMidiEffect (d) ? plugin_roles::midiEffectSlot : plugin_roles::audioEffectSlot;
    }

    void PluginHost::rememberMidiTraits (const PluginDescription& d,
                                         const plugin_roles::MidiTraits& traits)
    {
        if (d.isInstrument) return;
        const auto identifier = d.createIdentifierString();
        const bool midi = plugin_roles::isMidiProcessor (traits);
        roles();
        if (auto found = learnedRoles->find (identifier);
            found != learnedRoles->end() && found->second == midi)
            return;
        (*learnedRoles)[identifier] = midi;
        settings.setLearnedPluginRoles (plugin_roles::serialiseLearnedRoles (*learnedRoles));
    }

    plugin_roles::MidiTraits PluginHost::traitsOf (const AudioProcessor& processor)
    {
        plugin_roles::MidiTraits traits;
        traits.reportsMidiEffect = processor.isMidiEffect();
        traits.acceptsMidi = processor.acceptsMidi();
        traits.producesMidi = processor.producesMidi();
        return traits;
    }

    bool PluginHost::isPluginEnabled (const PluginDescription& d) const
    {
        return disabled.find (d.createIdentifierString()) == disabled.end();
    }

    void PluginHost::setPluginEnabled (const PluginDescription& d, bool enabled)
    {
        settings.setPluginDisabled (d.createIdentifierString(), ! enabled);
        reloadDisabledSet();
    }

    StringArray PluginHost::getBlacklistedPlugins() const
    {
        return knownList.getBlacklistedFiles();
    }

    void PluginHost::blacklistPlugin (const PluginDescription& description)
    {
        const auto file = description.fileOrIdentifier;
        if (file.isEmpty()) return;

        // A single module may publish several plugin types. Quarantining the
        // module removes every one so none remains loadable by an old menu row.
        for (const auto& type : knownList.getTypes())
            if (type.fileOrIdentifier == file)
                knownList.removeType (type);
        knownList.addToBlacklist (file);
        saveKnownList();
    }

    void PluginHost::removeFromDeadMansPedal (const String& fileOrIdentifier)
    {
        const auto file = settings.getPluginScanDeadMansPedalFile();
        if (! file.existsAsFile()) return;
        StringArray entries;
        entries.addLines (file.loadFileAsString());
        entries.removeString (fileOrIdentifier);
        file.replaceWithText (entries.joinIntoString ("\n"), true, true);
    }

    void PluginHost::removeFromBlacklist (const String& fileOrIdentifier)
    {
        knownList.removeFromBlacklist (fileOrIdentifier);
        removeFromDeadMansPedal (fileOrIdentifier);
        saveKnownList();
    }

    void PluginHost::clearBlacklist()
    {
        knownList.clearBlacklistedFiles();
        const auto file = settings.getPluginScanDeadMansPedalFile();
        if (file.existsAsFile()) file.replaceWithText ({}, true, true);
        saveKnownList();
    }

    // Runs the format scanners on a background thread behind a progress bar.
    struct ScanJob : public ThreadWithProgressWindow
    {
        ScanJob (AudioPluginFormatManager& fm, KnownPluginList& list, FileSearchPath extraFolders,
                 File deadManFile)
            : ThreadWithProgressWindow (juce::String::fromUTF8 ("Scanning for plugins…"), true, true),
              formats (fm), knownList (list), extra (std::move (extraFolders)),
              deadMan (std::move (deadManFile)) {}

        void run() override
        {
            const auto helper = plugin_scan::helperBesideCurrentExecutable();
            auto isolated = std::make_unique<IsolatedPluginScanner> (
                helper, [this] { return threadShouldExit(); });
            const bool isolatedAvailable = isolated->isAvailable();
            if (isolatedAvailable)
                knownList.setCustomScanner (std::move (isolated));
            else
            {
                const auto message = "Plugin scanner helper missing; scan stopped safely: "
                                     + helper.getFullPathName();
                Logger::writeToLog (message);
                setStatusMessage (message);
                return;
            }

            const int formatCount = formats.getNumFormats();
            for (int f = 0; f < formatCount; ++f)
            {
                auto* format = formats.getFormat (f);

                // Default OS locations plus any user-added scan folders.
                auto path = format->getDefaultLocationsToSearch();
                for (int i = 0; i < extra.getNumPaths(); ++i)
                    path.addIfNotAlreadyThere (extra[i]);

                PluginDirectoryScanner scanner (
                    knownList, *format, path,
                    true /*recursive*/, deadMan);

                String name;
                while (! threadShouldExit())
                {
                    setStatusMessage ((isolatedAvailable ? "Isolated " : String())
                                      + format->getName() + ": "
                                      + File (scanner.getNextPluginFileThatWillBeScanned())
                                            .getFileNameWithoutExtension());
                    setProgress (((double) f + (double) scanner.getProgress())
                                 / (double) formatCount);
                    if (! scanner.scanNextFile (true, name))
                        break;
                }
            }
            knownList.setCustomScanner (nullptr);
        }

        AudioPluginFormatManager& formats;
        KnownPluginList& knownList;
        FileSearchPath extra;
        File deadMan;
    };

    void PluginHost::scanWithProgress()
    {
        ScanJob job (formats, knownList, additionalPluginFolders (settings),
                     settings.getPluginScanDeadMansPedalFile());
        job.runThread();
        reconcileBundledPluginList (knownList);
        reloadDisabledSet();
        saveKnownList();
    }

    // Background scanner: a worker Thread does the actual format scan into its
    // OWN list (so the message thread never reads a half-written knownList); a
    // Timer polls it ~15 Hz to push progress to the UI, and on completion hands
    // the results back on the message thread.
    struct PluginHost::Scanner : private juce::Thread,
                                 private juce::Timer
    {
        Scanner (AudioPluginFormatManager& fm, FileSearchPath ex, String previousListXml,
                 File deadManFile,
                 std::function<void (float, String)> progCb,
                 std::function<void (KnownPluginList&, bool)> doneCb)
            : juce::Thread ("plugin-scan"),
              formats (fm), extra (std::move (ex)), deadMan (std::move (deadManFile)),
              onProgress (std::move (progCb)), onDone (std::move (doneCb))
        {
            // Seed the worker-owned list so manual and prior crash blacklist
            // entries survive the atomic replacement at scan completion.
            if (auto xml = XmlDocument::parse (previousListXml))
                list.recreateFromXml (*xml);
            const auto helper = plugin_scan::helperBesideCurrentExecutable();
            auto isolated = std::make_unique<IsolatedPluginScanner> (
                helper, [this] { return threadShouldExit(); });
            isolatedAvailable = isolated->isAvailable();
            if (isolatedAvailable)
                list.setCustomScanner (std::move (isolated));
            else
            {
                fmtName = juce::String::fromUTF8 ("Scanner helper missing — scan stopped safely");
                Logger::writeToLog (fmtName + ": " + helper.getFullPathName());
            }
            startThread();
            startTimerHz (15);
        }

        ~Scanner() override
        {
            stopTimer();
            signalThreadShouldExit();
            stopThread (5000);   // join (a stuck plugin scan gets up to 5s)
        }

        void run() override
        {
            if (! isolatedAvailable)
            {
                prog.store (1.0f);
                finished.store (true);
                return;
            }
            const int fc = jmax (1, formats.getNumFormats());
            for (int f = 0; f < formats.getNumFormats() && ! threadShouldExit(); ++f)
            {
                auto* format = formats.getFormat (f);
                auto path = format->getDefaultLocationsToSearch();
                for (int i = 0; i < extra.getNumPaths(); ++i)
                    path.addIfNotAlreadyThere (extra[i]);

                PluginDirectoryScanner sc (list, *format, path, true, deadMan);
                String name;
                while (! threadShouldExit())
                {
                    // AU scanning yields plugin IDENTIFIERS, not paths — only wrap
                    // a File around an actual absolute path (else File() asserts).
                    const auto next = sc.getNextPluginFileThatWillBeScanned();
                    {
                        const ScopedLock sl (lock);
                        fmtName  = (isolatedAvailable ? "isolated " : String()) + format->getName();
                        fileName = File::isAbsolutePath (next) ? File (next).getFileNameWithoutExtension()
                                                               : next;
                    }
                    prog.store (((float) f + sc.getProgress()) / (float) fc);
                    if (! sc.scanNextFile (true, name))
                        break;
                }
            }
            prog.store (1.0f);
            succeeded.store (! threadShouldExit());
            finished.store (true);
        }

        void timerCallback() override
        {
            if (onProgress)
            {
                String s;
                {
                    const ScopedLock sl (lock);
                    s = fileName.isNotEmpty() ? fmtName + ": " + fileName : fmtName;
                }
                onProgress (prog.load(), s);
            }

            if (finished.load())
            {
                stopTimer();
                if (auto cb = onDone)   // copy; onDone may destroy this object
                {
                    onDone = nullptr;
                    cb (list, succeeded.load()); // message thread — merge + save happen here
                }
            }
        }

        AudioPluginFormatManager& formats;
        FileSearchPath extra;
        File deadMan;
        KnownPluginList list;                       // written only by the worker
        std::function<void (float, String)> onProgress;
        std::function<void (KnownPluginList&, bool)> onDone;
        CriticalSection lock;
        String fmtName, fileName;                   // guarded by lock
        std::atomic<float> prog { 0.0f };
        std::atomic<bool>  finished { false };
        std::atomic<bool>  succeeded { false };
        bool isolatedAvailable = false;
    };

    void PluginHost::startBackgroundScan (std::function<void (float, String)> onProgress,
                                          std::function<void()> onComplete)
    {
        if (scanner != nullptr)
            return;   // a scan is already running

        scanner = std::make_unique<Scanner> (
            formats, additionalPluginFolders (settings), settings.getKnownPluginsXml(),
            settings.getPluginScanDeadMansPedalFile(), std::move (onProgress),
            [this, onComplete] (KnownPluginList& result, bool scanSucceeded)
            {
                // Message thread: adopt the worker's results, persist, mark done.
                if (scanSucceeded)
                {
                    reconcileBundledPluginList (result);
                    if (auto xml = result.createXml())
                        knownList.recreateFromXml (*xml);
                    reloadDisabledSet();
                    saveKnownList();
                    settings.setHasScannedPlugins (true);
                }
                if (onComplete) onComplete();

                // Tear the worker down after we return (we're inside its timer).
                auto token = alive;
                juce::MessageManager::callAsync ([this, token]
                {
                    if (*token) scanner.reset();
                });
            });
    }

    PopupMenu PluginHost::makePluginMenu (int firstItemId,
                                          std::vector<PluginDescription>& outOrder)
    {
        outOrder.clear();
        PopupMenu instruments, effects;

        auto types = knownList.getTypes();
        std::sort (types.begin(), types.end(),
                   [] (const PluginDescription& a, const PluginDescription& b)
                   { return a.name.compareIgnoreCase (b.name) < 0; });

        for (const auto& desc : types)
        {
            if (! isPluginEnabled (desc))
                continue;
            const int itemId = firstItemId + (int) outOrder.size();
            (desc.isInstrument ? instruments : effects)
                .addItem (itemId, desc.name + "  (" + desc.pluginFormatName + ")");
            outOrder.push_back (desc);
        }

        PopupMenu menu;
        menu.addSubMenu ("Instruments", instruments, instruments.getNumItems() > 0);
        menu.addSubMenu ("Effects",     effects,     effects.getNumItems() > 0);
        return menu;
    }

    PopupMenu PluginHost::makeFilteredMenu (int firstItemId,
                                            std::vector<PluginDescription>& outOrder,
                                            PluginCategory cat)
    {
        outOrder.clear();

        auto types = knownList.getTypes();
        std::sort (types.begin(), types.end(),
                   [] (const PluginDescription& a, const PluginDescription& b)
                   { return a.name.compareIgnoreCase (b.name) < 0; });

        // Instruments: a flat list (there aren't many).
        if (cat == PluginCategory::instruments)
        {
            PopupMenu menu;
            for (const auto& desc : types)
            {
                if (! desc.isInstrument || ! isPluginEnabled (desc))
                    continue;
                menu.addItem (firstItemId + (int) outOrder.size(),
                              desc.name + "  (" + desc.pluginFormatName + ")");
                outOrder.push_back (desc);
            }
            return menu;
        }

        // Effects: grouped into category submenus in a sensible fixed order.
        static const std::array<const char*, 9> order {
            { "EQ", "Dynamics", "Distortion", "Reverb & Delay", "Modulation", "Creative",
              "Analyser", "Utility", "Other" } };

        std::map<String, std::vector<const PluginDescription*>> byCat;
        for (const auto& desc : types)
            if (! desc.isInstrument && isPluginEnabled (desc))
                byCat[pluginCategory (desc)].push_back (&desc);

        PopupMenu menu;
        for (const auto* catName : order)
        {
            auto it = byCat.find (catName);
            if (it == byCat.end())
                continue;
            PopupMenu sub;
            for (const auto* d : it->second)
            {
                sub.addItem (firstItemId + (int) outOrder.size(),
                             d->name + "  (" + d->pluginFormatName + ")");
                outOrder.push_back (*d);
            }
            menu.addSubMenu (catName, sub);
        }
        return menu;
    }

    String PluginHost::descToXml (const PluginDescription& desc)
    {
        if (auto xml = desc.createXml())
            return xml->toString();
        return {};
    }

    std::unique_ptr<PluginDescription> PluginHost::descFromXml (const String& xmlText)
    {
        if (auto xml = XmlDocument::parse (xmlText))
        {
            auto desc = std::make_unique<PluginDescription>();
            if (desc->loadFromXml (*xml))
                return desc;
        }
        return nullptr;
    }

    std::optional<PluginDescription> PluginHost::resolveDescription (
        const PluginDescription& saved) const
    {
        const auto savedIdentifier = saved.createIdentifierString();
        for (const auto& candidate : knownList.getTypes())
            if (candidate.createIdentifierString() == savedIdentifier)
                return candidate;
        for (const auto& candidate : knownList.getTypes())
            if (sameRecoveryIdentity (saved, candidate))
                return candidate;
        return std::nullopt;
    }

    std::unique_ptr<AudioPluginInstance>
        PluginHost::createInstance (const PluginDescription& desc,
                                    double sampleRate, int blockSize)
    {
        const auto resolved = resolveDescription (desc);
        const auto& target = resolved.has_value() ? *resolved : desc;
        const auto blacklist = knownList.getBlacklistedFiles();
        if (blacklist.contains (desc.fileOrIdentifier)
            || blacklist.contains (target.fileOrIdentifier))
        {
            Logger::writeToLog ("Plugin is quarantined and was not loaded: " + desc.name);
            return nullptr;
        }

        String error;
        auto instance = formats.createPluginInstance (target, sampleRate, blockSize, error);
        if (instance == nullptr
            && target.createIdentifierString() != desc.createIdentifierString())
        {
            String savedError;
            instance = formats.createPluginInstance (desc, sampleRate, blockSize, savedError);
            if (savedError.isNotEmpty())
                error += (error.isNotEmpty() ? "; saved location: " : "") + savedError;
        }
        if (instance == nullptr)
        {
            Logger::writeToLog ("Plugin failed to load: " + desc.name + juce::String::fromUTF8 (" — ") + error);
            return nullptr;
        }

        // Instruments and MIDI-only processors may have no audio input/output
        // bus at all. Never ask JUCE to reconfigure a nonexistent bus.
        instance->setPlayConfigDetails (instance->getBusCount (true) == 0 ? 0 : 2,
                                       instance->getBusCount (false) == 0 ? 0 : 2,
                                       sampleRate, blockSize);
        instance->prepareToPlay (sampleRate, blockSize);
        return instance;
    }
}
