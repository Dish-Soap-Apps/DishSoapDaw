#pragma once

#include "SampleCache.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

namespace dishsoap::audio_import
{
    // One file to prepare. An import leaves `sourceId` empty because the Source
    // does not exist until the results are adopted; a project preload already
    // knows the id and passes it through so the caller can adopt straight into
    // the cache.
    struct Request
    {
        juce::File file;
        juce::String sourceId;
    };

    // One file's worth of prepared audio. `sample` is null when the file could
    // not be read; `error` then says why in words a user can act on.
    struct Item
    {
        juce::File file;
        juce::String sourceId;
        std::shared_ptr<const LoadedSample> sample;
        juce::String error;
        bool ok() const noexcept { return sample != nullptr; }
    };

    struct Summary
    {
        int imported = 0;
        int failed = 0;
        bool cancelled = false;
        bool createdTracks = false;
    };

    // Remaining-time wording. An estimate from almost no data is a lie dressed
    // as a number, so this stays vague until enough of the work has actually
    // happened for the extrapolation to mean something.
    inline juce::String describeRemaining (double elapsedSeconds, double fraction)
    {
        if (! (fraction > 0.0) || ! (elapsedSeconds > 0.0))
            return juce::String::fromUTF8 ("estimating\xE2\x80\xA6");
        if (fraction >= 1.0)
            return "almost done";
        if (elapsedSeconds < 0.75 || fraction < 0.05)
            return juce::String::fromUTF8 ("estimating\xE2\x80\xA6");

        const double remaining = elapsedSeconds * (1.0 - fraction) / fraction;
        if (remaining < 1.0)
            return "almost done";
        if (remaining < 60.0)
            return "about " + juce::String ((int) std::lround (remaining)) + "s remaining";

        const int minutes = (int) (remaining / 60.0);
        const int seconds = (int) std::lround (remaining - minutes * 60.0);
        return "about " + juce::String (minutes) + "m "
             + juce::String (seconds) + "s remaining";
    }

    // What the status bar says once the job is done. Cancelling adds nothing at
    // all, so it never reports a partial import it did not perform.
    inline juce::String describeOutcome (const Summary& summary)
    {
        if (summary.cancelled)
            return "Import cancelled - nothing was added.";

        const auto files = [] (int n) { return juce::String (n) + (n == 1 ? " file" : " files"); };

        if (summary.imported == 0)
            return summary.failed == 0
                ? juce::String ("No audio files were imported.")
                : "Couldn't read " + files (summary.failed) + ".";

        const juce::String where = summary.createdTracks ? " on new tracks." : " in sequence.";
        if (summary.failed == 0)
            return "Imported " + files (summary.imported) + where;

        return "Imported " + files (summary.imported) + where.trimCharactersAtEnd (".")
             + " " + files (summary.failed) + " couldn't be read.";
    }

    // Decodes every file off the message thread, with real progress through
    // long files and prompt cancellation. It touches NO project state: the
    // caller adopts the results on the message thread, inside its own undo
    // transaction, so a cancelled or partly failed import can never leave the
    // model half-written.
    class Job final : public juce::ThreadWithProgressWindow
    {
    public:
        Job (std::vector<Request> requestsToRead, SampleCache::Config cacheConfig,
             const juce::String& title = "Importing audio")
            : juce::ThreadWithProgressWindow (title, true, true),
              requests (std::move (requestsToRead)), config (cacheConfig)
        {
            formats.registerBasicFormats();
            setStatusMessage (juce::String::fromUTF8 ("Preparing\xE2\x80\xA6"));
        }

        void run() override
        {
            const auto started = juce::Time::getMillisecondCounterHiRes();
            const int total = (int) requests.size();
            items.reserve ((size_t) total);

            for (int index = 0; index < total; ++index)
            {
                if (threadShouldExit())
                {
                    cancelled = true;
                    return;
                }

                const auto& request = requests[(size_t) index];
                const auto& file = request.file;
                const double done = (double) index / (double) juce::jmax (1, total);
                const double share = 1.0 / (double) juce::jmax (1, total);

                auto report = [&, done, share] (float fileFraction)
                {
                    const double overall = done + share * (double) fileFraction;
                    setProgress (overall);
                    const auto elapsed =
                        (juce::Time::getMillisecondCounterHiRes() - started) * 0.001;
                    setStatusMessage (
                        "Reading " + file.getFileName()
                        + "  (" + juce::String (index + 1) + " of " + juce::String (total) + ")\n"
                        + describeRemaining (elapsed, overall));
                };
                report (0.0f);

                auto sample = SampleCache::decode (
                    formats, file, config,
                    [this] { return threadShouldExit(); }, report);

                if (threadShouldExit())
                {
                    cancelled = true;
                    return;
                }

                Item item { file, request.sourceId, sample, {} };
                if (sample == nullptr)
                    item.error = file.getFileName() + " isn't a readable audio file.";
                else if (sample->lengthSeconds <= 1.0e-4)
                {
                    // An empty file is not a read failure, but there is nothing
                    // to place either; drop it rather than making a zero clip.
                    item.sample = nullptr;
                    item.error = file.getFileName() + " contains no audio.";
                }
                items.push_back (std::move (item));
            }
            setProgress (1.0);
        }

        std::vector<Item> takeItems() { return std::move (items); }
        bool wasCancelled() const noexcept { return cancelled; }

    private:
        std::vector<Request> requests;
        SampleCache::Config config;
        juce::AudioFormatManager formats;   // owned by this thread, never shared
        std::vector<Item> items;
        bool cancelled = false;

        JUCE_DECLARE_NON_COPYABLE (Job)
    };
}
