#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <set>
#include <vector>
#include "BatchProcessor.h"
#include "core/SampleIO.h"
#include "ui/ActionButton.h"
#include "ui/StatusBanner.h"
#include "ui/theme/Tokens.h"

namespace dishsoap
{
    class BatchProcessingPanel final : public juce::Component,
                                       private juce::Timer
    {
    public:
        std::function<void()> onClose;

        BatchProcessingPanel (juce::String audioWildcard,
                              std::vector<juce::File> initialFiles = {})
            : wildcard (std::move (audioWildcard)),
              sourceModel (*this), chainModel (*this)
        {
            addAndMakeVisible (title);
            title.setText ("Batch processing", juce::dontSendNotification);
            title.setFont (theme::type::heading());
            title.setColour (juce::Label::textColourId, theme::colour::text);

            addAndMakeVisible (description);
            description.setText (
                "Run one ordered restoration/edit chain across many files. Sources are never overwritten.",
                juce::dontSendNotification);
            description.setFont (theme::type::body());
            description.setColour (juce::Label::textColourId, theme::colour::dim);

            addAndMakeVisible (runStatus);
            runStatus.setStatus ("Add files and processing steps to build the queue.",
                                 StatusBanner::Tone::info);
            addAndMakeVisible (progressBar);
            progressBar.setPercentageDisplay (false);
            progressBar.setColour (juce::ProgressBar::backgroundColourId,
                                   theme::colour::surface);
            progressBar.setColour (juce::ProgressBar::foregroundColourId,
                                   theme::colour::accent);

            setupSectionLabel (filesLabel, "FILES");
            setupSectionLabel (chainLabel, "ORDERED PROCESSING CHAIN");
            setupSectionLabel (outputLabel, "OUTPUT");

            addAndMakeVisible (sourceList);
            sourceList.setModel (&sourceModel);
            sourceList.setRowHeight (52);
            styleList (sourceList);

            addAndMakeVisible (chainList);
            chainList.setModel (&chainModel);
            chainList.setRowHeight (38);
            styleList (chainList);

            addButton (addFilesButton, [this] { chooseFiles(); });
            addButton (removeFileButton, [this] { removeSelectedFile(); });
            addButton (clearFilesButton, [this]
            {
                {
                    const juce::ScopedLock lock (itemsLock);
                    items.clear();
                }
                refreshLists();
            });

            addAndMakeVisible (operationBox);
            for (int i = 0; i < (int) operations().size(); ++i)
                operationBox.addItem (batchOperationName (operations()[(size_t) i]), i + 1);
            operationBox.setSelectedId (1, juce::dontSendNotification);
            operationBox.setTooltip ("Choose the next operation to append to the chain");

            addButton (addStepButton, [this]
            {
                const int index = operationBox.getSelectedId() - 1;
                if (juce::isPositiveAndBelow (index, (int) operations().size()))
                {
                    chain.push_back (operations()[(size_t) index]);
                    chainList.updateContent();
                    chainList.selectRow ((int) chain.size() - 1);
                    updateControls();
                }
            });
            addButton (stepUpButton, [this] { moveSelectedStep (-1); });
            addButton (stepDownButton, [this] { moveSelectedStep (1); });
            addButton (removeStepButton, [this] { removeSelectedStep(); });

            addAndMakeVisible (folderCaption);
            folderCaption.setText ("Folder", juce::dontSendNotification);
            styleCaption (folderCaption);
            addAndMakeVisible (folderValue);
            folderValue.setFont (theme::type::mono (11.0f));
            folderValue.setColour (juce::Label::textColourId, theme::colour::text);
            addButton (chooseFolderButton, [this] { chooseOutputFolder(); });

            addAndMakeVisible (suffixCaption);
            suffixCaption.setText ("Suffix", juce::dontSendNotification);
            styleCaption (suffixCaption);
            addAndMakeVisible (suffixEditor);
            suffixEditor.setText ("_processed", false);
            suffixEditor.setTextToShowWhenEmpty ("_processed", theme::colour::faint);
            suffixEditor.setTooltip ("Appended to every source filename; blank uses _processed");

            addAndMakeVisible (formatCaption);
            formatCaption.setText ("Format", juce::dontSendNotification);
            styleCaption (formatCaption);
            addAndMakeVisible (formatBox);
            formatBox.addItem ("WAV 24-bit", 1);
            formatBox.addItem ("FLAC 24-bit", 2);
            formatBox.setSelectedId (1, juce::dontSendNotification);

            addButton (runButton, [this] { startRun(); });
            addButton (cancelButton, [this] { requestCancel(); });
            addButton (closeButton, [this] { if (onClose) onClose(); });

            addFiles (initialFiles);
            updateControls();
            setSize (840, 590);
        }

        ~BatchProcessingPanel() override
        {
            stopTimer();
            if (worker != nullptr)
            {
                worker->signalThreadShouldExit();
                worker->waitForThreadToExit (-1);
            }
        }

        bool isRunning() const noexcept { return running.load(); }

        void cancelAndWait()
        {
            if (worker != nullptr)
            {
                worker->signalThreadShouldExit();
                worker->waitForThreadToExit (-1);
                running.store (false);
            }
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            const juce::ScopedLock lock (itemsLock);
            if (items.empty())
            {
                g.setColour (theme::colour::faint);
                g.setFont (theme::type::body());
                g.drawText ("Add audio files to the queue", sourceList.getBounds(),
                            juce::Justification::centred);
            }
            if (chain.empty())
            {
                g.setColour (theme::colour::faint);
                g.setFont (theme::type::body());
                g.drawText ("Add processing steps in the order they should run", chainList.getBounds(),
                            juce::Justification::centred);
            }
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto area = getLocalBounds().reduced (sp::lg);
            title.setBounds (area.removeFromTop (28));
            description.setBounds (area.removeFromTop (28));
            runStatus.setBounds (area.removeFromTop (28));
            area.removeFromTop (theme::space::xs);
            progressBar.setBounds (area.removeFromTop (5));
            area.removeFromTop (sp::md);

            auto footer = area.removeFromBottom (32);
            area.removeFromBottom (sp::md);
            auto output = area.removeFromBottom (102);
            area.removeFromBottom (sp::md);

            auto left = area.removeFromLeft (juce::roundToInt ((float) area.getWidth() * 0.54f));
            area.removeFromLeft (sp::md);
            auto right = area;

            filesLabel.setBounds (left.removeFromTop (20));
            auto fileButtons = left.removeFromBottom (30);
            left.removeFromBottom (sp::sm);
            sourceList.setBounds (left);
            addFilesButton.setBounds (fileButtons.removeFromLeft (90));
            fileButtons.removeFromLeft (sp::sm);
            removeFileButton.setBounds (fileButtons.removeFromLeft (78));
            fileButtons.removeFromLeft (sp::sm);
            clearFilesButton.setBounds (fileButtons.removeFromLeft (66));

            chainLabel.setBounds (right.removeFromTop (20));
            auto addRow = right.removeFromTop (30);
            right.removeFromTop (sp::sm);
            operationBox.setBounds (addRow.removeFromLeft (juce::jmax (80, addRow.getWidth() - 64)));
            addRow.removeFromLeft (sp::xs);
            addStepButton.setBounds (addRow);
            auto chainButtons = right.removeFromBottom (30);
            right.removeFromBottom (sp::sm);
            chainList.setBounds (right);
            stepUpButton.setBounds (chainButtons.removeFromLeft (52));
            chainButtons.removeFromLeft (sp::xs);
            stepDownButton.setBounds (chainButtons.removeFromLeft (58));
            chainButtons.removeFromLeft (sp::sm);
            removeStepButton.setBounds (chainButtons.removeFromLeft (76));

            outputLabel.setBounds (output.removeFromTop (20));
            auto folderRow = output.removeFromTop (30);
            folderCaption.setBounds (folderRow.removeFromLeft (58));
            chooseFolderButton.setBounds (folderRow.removeFromRight (86));
            folderRow.removeFromRight (sp::sm);
            folderValue.setBounds (folderRow);
            output.removeFromTop (sp::sm);
            auto optionRow = output.removeFromTop (30);
            suffixCaption.setBounds (optionRow.removeFromLeft (58));
            suffixEditor.setBounds (optionRow.removeFromLeft (180));
            optionRow.removeFromLeft (sp::lg);
            formatCaption.setBounds (optionRow.removeFromLeft (54));
            formatBox.setBounds (optionRow.removeFromLeft (140));

            closeButton.setBounds (footer.removeFromRight (74));
            footer.removeFromRight (sp::sm);
            cancelButton.setBounds (footer.removeFromRight (86));
            footer.removeFromRight (sp::sm);
            runButton.setBounds (footer.removeFromRight (112));
        }

    private:
        enum class ItemStatus { pending, running, complete, failed, cancelled };

        struct Item
        {
            juce::File source, destination;
            ItemStatus status = ItemStatus::pending;
            juce::String detail = "Pending";
        };

        struct RunConfig
        {
            std::vector<BatchOperation> chain;
            BatchOutputFormat format = BatchOutputFormat::wav24;
        };

        class Worker final : public juce::Thread
        {
        public:
            Worker (BatchProcessingPanel& p, RunConfig c)
                : juce::Thread ("Dish Soap batch processor"), owner (p), config (std::move (c)) {}
            void run() override { owner.runWorker (*this, config); }
        private:
            BatchProcessingPanel& owner;
            RunConfig config;
        };

        class SourceListModel final : public juce::ListBoxModel
        {
        public:
            explicit SourceListModel (BatchProcessingPanel& p) : owner (p) {}
            int getNumRows() override
            {
                const juce::ScopedLock lock (owner.itemsLock);
                return (int) owner.items.size();
            }
            void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
                { owner.paintSourceRow (row, g, w, h, selected); }
            void selectedRowsChanged (int) override { owner.updateControls(); }
        private:
            BatchProcessingPanel& owner;
        };

        class ChainListModel final : public juce::ListBoxModel
        {
        public:
            explicit ChainListModel (BatchProcessingPanel& p) : owner (p) {}
            int getNumRows() override { return (int) owner.chain.size(); }
            void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
                { owner.paintChainRow (row, g, w, h, selected); }
            void selectedRowsChanged (int) override { owner.updateControls(); }
        private:
            BatchProcessingPanel& owner;
        };

        static const std::array<BatchOperation, 11>& operations()
        {
            static const std::array<BatchOperation, 11> values {
                BatchOperation::normalize, BatchOperation::gainUp3, BatchOperation::gainDown3,
                BatchOperation::removeDc, BatchOperation::invertPhase, BatchOperation::trimSilence,
                BatchOperation::deClick, BatchOperation::deClip, BatchOperation::noiseGentle,
                BatchOperation::noiseMedium, BatchOperation::noiseStrong
            };
            return values;
        }

        void setupSectionLabel (juce::Label& label, const char* text)
        {
            addAndMakeVisible (label);
            label.setText (text, juce::dontSendNotification);
            label.setFont (theme::type::meta());
            label.setColour (juce::Label::textColourId, theme::colour::dim);
        }

        static void styleCaption (juce::Label& label)
        {
            label.setFont (theme::type::body());
            label.setColour (juce::Label::textColourId, theme::colour::dim);
        }

        static void styleList (juce::ListBox& list)
        {
            list.setColour (juce::ListBox::backgroundColourId, theme::colour::surface);
            list.setColour (juce::ListBox::outlineColourId, theme::colour::line);
            list.setOutlineThickness (1);
        }

        void addButton (juce::Button& button, std::function<void()> action)
        {
            addAndMakeVisible (button);
            button.onClick = std::move (action);
        }

        void chooseFiles()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Add files to the batch queue",
                juce::File::getSpecialLocation (juce::File::userMusicDirectory), wildcard);
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                      | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::canSelectMultipleItems,
                [safe = juce::Component::SafePointer<BatchProcessingPanel> (this)]
                (const juce::FileChooser& fc)
                {
                    if (safe != nullptr)
                        safe->addFiles (fc.getResults());
                });
        }

        void addFiles (const std::vector<juce::File>& files)
        {
            juce::Array<juce::File> converted;
            for (const auto& file : files) converted.add (file);
            addFiles (converted);
        }

        void addFiles (const juce::Array<juce::File>& files)
        {
            {
                const juce::ScopedLock lock (itemsLock);
                for (const auto& file : files)
                {
                    if (! file.existsAsFile()) continue;
                    const bool duplicate = std::any_of (items.begin(), items.end(), [&] (const Item& item)
                        { return item.source == file; });
                    if (! duplicate)
                        items.push_back ({ file, {}, ItemStatus::pending, "Pending" });
                }
                if (outputFolder == juce::File() && ! items.empty())
                    outputFolder = items.front().source.getParentDirectory().getChildFile ("Dish Soap Batch");
            }
            refreshLists();
        }

        void chooseOutputFolder()
        {
            chooser = std::make_unique<juce::FileChooser> (
                "Choose the batch output folder",
                outputFolder != juce::File() ? outputFolder
                                             : juce::File::getSpecialLocation (juce::File::userMusicDirectory));
            chooser->launchAsync (juce::FileBrowserComponent::openMode
                                      | juce::FileBrowserComponent::canSelectDirectories,
                [safe = juce::Component::SafePointer<BatchProcessingPanel> (this)]
                (const juce::FileChooser& fc)
                {
                    if (safe != nullptr && fc.getResult() != juce::File())
                    {
                        safe->outputFolder = fc.getResult();
                        safe->refreshLists();
                    }
                });
        }

        void removeSelectedFile()
        {
            const int row = sourceList.getSelectedRow();
            {
                const juce::ScopedLock lock (itemsLock);
                if (juce::isPositiveAndBelow (row, (int) items.size()))
                    items.erase (items.begin() + row);
            }
            refreshLists();
        }

        void moveSelectedStep (int delta)
        {
            const int row = chainList.getSelectedRow(), target = row + delta;
            if (! juce::isPositiveAndBelow (row, (int) chain.size())
                || ! juce::isPositiveAndBelow (target, (int) chain.size()))
                return;
            std::swap (chain[(size_t) row], chain[(size_t) target]);
            chainList.updateContent();
            chainList.selectRow (target);
        }

        void removeSelectedStep()
        {
            const int row = chainList.getSelectedRow();
            if (juce::isPositiveAndBelow (row, (int) chain.size()))
                chain.erase (chain.begin() + row);
            chainList.updateContent();
            updateControls();
            repaint();
        }

        void startRun()
        {
            if (running.load()) return;
            {
                const juce::ScopedLock lock (itemsLock);
                if (items.empty() || chain.empty() || outputFolder == juce::File())
                    return;
                std::set<juce::String> reserved;
                const auto format = formatBox.getSelectedId() == 2
                    ? BatchOutputFormat::flac24 : BatchOutputFormat::wav24;
                for (auto& item : items)
                {
                    item.destination = makeBatchDestination (
                        item.source, outputFolder, suffixEditor.getText(), format, reserved);
                    item.status = ItemStatus::pending;
                    item.detail = "Queued -> " + item.destination.getFileName();
                }
            }

            RunConfig config;
            config.chain = chain;
            config.format = formatBox.getSelectedId() == 2
                ? BatchOutputFormat::flac24 : BatchOutputFormat::wav24;
            completedCount.store (0);
            failedCount.store (0);
            cancelledCount.store (0);
            progress.store (0.0);
            displayedProgress = 0.0;
            workerFinished.store (false);
            running.store (true);
            worker = std::make_unique<Worker> (*this, std::move (config));
            worker->startThread (juce::Thread::Priority::normal);
            startTimerHz (10);
            runStatus.setStatus ("Processing queue on the background worker...",
                                 StatusBanner::Tone::busy);
            refreshLists();
        }

        void requestCancel()
        {
            if (worker != nullptr)
            {
                worker->signalThreadShouldExit();
                runStatus.setStatus (
                    "Cancel requested - finishing the current operation safely.",
                    StatusBanner::Tone::warning);
                cancelButton.setEnabled (false);
            }
        }

        void runWorker (juce::Thread& thread, const RunConfig& config)
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            int itemCount = 0;
            {
                const juce::ScopedLock lock (itemsLock);
                itemCount = (int) items.size();
            }

            int nextItem = 0;
            for (; nextItem < itemCount && ! thread.threadShouldExit(); ++nextItem)
            {
                setItem (nextItem, ItemStatus::running, "Reading source audio...");
                juce::File source, destination;
                {
                    const juce::ScopedLock lock (itemsLock);
                    source = items[(size_t) nextItem].source;
                    destination = items[(size_t) nextItem].destination;
                }
                auto loaded = loadAudioFile (formats, source);
                if (loaded.buffer == nullptr || loaded.buffer->getNumSamples() <= 0)
                {
                    setItem (nextItem, ItemStatus::failed, "Failed: source could not be decoded");
                    ++failedCount;
                    progress.store ((double) (nextItem + 1) / juce::jmax (1, itemCount));
                    continue;
                }

                auto processed = *loaded.buffer;
                bool cancelled = false;
                for (int step = 0; step < (int) config.chain.size(); ++step)
                {
                    if (thread.threadShouldExit()) { cancelled = true; break; }
                    setItem (nextItem, ItemStatus::running,
                             batchOperationName (config.chain[(size_t) step]));
                    processed = applyBatchOperation (
                        std::move (processed), loaded.sampleRate, config.chain[(size_t) step]);
                    const double within = (double) (step + 1)
                                        / (double) (config.chain.size() + 1);
                    progress.store (((double) nextItem + within) / juce::jmax (1, itemCount));
                }

                if (cancelled || thread.threadShouldExit())
                {
                    setItem (nextItem, ItemStatus::cancelled, "Cancelled before writing output");
                    ++cancelledCount;
                    break;
                }

                setItem (nextItem, ItemStatus::running, "Writing " + destination.getFileName());
                juce::String error;
                if (writeBatchAudioFile (processed, loaded.sampleRate, destination, config.format, error))
                {
                    setItem (nextItem, ItemStatus::complete,
                             "Complete -> " + destination.getFileName());
                    ++completedCount;
                }
                else
                {
                    setItem (nextItem, ItemStatus::failed, "Failed: " + error);
                    ++failedCount;
                }
                progress.store ((double) (nextItem + 1) / juce::jmax (1, itemCount));
            }

            if (thread.threadShouldExit())
            {
                const juce::ScopedLock lock (itemsLock);
                for (auto& item : items)
                    if (item.status == ItemStatus::pending)
                    {
                        item.status = ItemStatus::cancelled;
                        item.detail = "Cancelled before processing";
                        ++cancelledCount;
                    }
            }
            running.store (false);
            workerFinished.store (true);
        }

        void setItem (int index, ItemStatus status, juce::String detail)
        {
            const juce::ScopedLock lock (itemsLock);
            if (juce::isPositiveAndBelow (index, (int) items.size()))
            {
                items[(size_t) index].status = status;
                items[(size_t) index].detail = std::move (detail);
            }
        }

        void timerCallback() override
        {
            displayedProgress = progress.load();
            sourceList.repaint();
            if (! workerFinished.load())
                return;

            stopTimer();
            if (worker != nullptr)
                worker->waitForThreadToExit (-1);
            worker.reset();
            workerFinished.store (false);

            const int done = completedCount.load();
            const int failed = failedCount.load();
            const int cancelled = cancelledCount.load();
            const auto message = juce::String (done) + " complete, "
                               + juce::String (failed) + " failed, "
                               + juce::String (cancelled) + " cancelled.";
            runStatus.setStatus (message,
                failed > 0 ? StatusBanner::Tone::error
                           : cancelled > 0 ? StatusBanner::Tone::warning
                                           : StatusBanner::Tone::success);
            displayedProgress = done + failed > 0 && cancelled == 0 ? 1.0
                                                                    : progress.load();
            refreshLists();
        }

        void refreshLists()
        {
            sourceList.updateContent();
            chainList.updateContent();
            folderValue.setText (outputFolder != juce::File()
                                     ? outputFolder.getFullPathName() : "Choose a folder",
                                 juce::dontSendNotification);
            updateControls();
            repaint();
        }

        void updateControls()
        {
            const bool busy = running.load();
            int sourceCount = 0;
            {
                const juce::ScopedLock lock (itemsLock);
                sourceCount = (int) items.size();
            }
            const int sourceRow = sourceList.getSelectedRow();
            const int chainRow = chainList.getSelectedRow();

            addFilesButton.setEnabled (! busy);
            removeFileButton.setEnabled (! busy && juce::isPositiveAndBelow (sourceRow, sourceCount));
            clearFilesButton.setEnabled (! busy && sourceCount > 0);
            operationBox.setEnabled (! busy);
            addStepButton.setEnabled (! busy);
            stepUpButton.setEnabled (! busy && chainRow > 0);
            stepDownButton.setEnabled (! busy && chainRow >= 0 && chainRow + 1 < (int) chain.size());
            removeStepButton.setEnabled (! busy && juce::isPositiveAndBelow (chainRow, (int) chain.size()));
            chooseFolderButton.setEnabled (! busy);
            suffixEditor.setEnabled (! busy);
            formatBox.setEnabled (! busy);
            runButton.setEnabled (! busy && sourceCount > 0 && ! chain.empty()
                                  && outputFolder != juce::File());
            cancelButton.setEnabled (busy);
            closeButton.setEnabled (! busy);
        }

        void paintSourceRow (int row, juce::Graphics& g, int width, int height, bool selected)
        {
            const juce::ScopedLock lock (itemsLock);
            if (! juce::isPositiveAndBelow (row, (int) items.size())) return;
            const auto& item = items[(size_t) row];
            if (selected)
            {
                g.setColour (theme::colour::accent.withAlpha (0.11f));
                g.fillRect (0, 0, width, height);
            }
            g.setColour (theme::colour::line);
            g.drawHorizontalLine (height - 1, 10.0f, (float) width - 10.0f);

            const auto colour = item.status == ItemStatus::complete ? theme::colour::good
                              : item.status == ItemStatus::failed ? theme::colour::rec
                              : item.status == ItemStatus::cancelled ? theme::colour::warning
                                                                    : theme::colour::accent;
            g.setColour (colour);
            g.fillRoundedRectangle (10.0f, 11.0f, 5.0f, 30.0f, 2.5f);
            g.setColour (theme::colour::text);
            g.setFont (theme::type::body());
            g.drawText (item.source.getFileName(), 24, 5, width - 34, 21,
                        juce::Justification::centredLeft, true);
            g.setColour (theme::colour::dim);
            g.setFont (theme::type::caption());
            g.drawText (item.detail, 24, 26, width - 34, 18,
                        juce::Justification::centredLeft, true);
        }

        void paintChainRow (int row, juce::Graphics& g, int width, int height, bool selected)
        {
            if (! juce::isPositiveAndBelow (row, (int) chain.size())) return;
            if (selected)
            {
                g.setColour (theme::colour::accent.withAlpha (0.11f));
                g.fillRect (0, 0, width, height);
            }
            g.setColour (theme::colour::line);
            g.drawHorizontalLine (height - 1, 10.0f, (float) width - 10.0f);
            g.setColour (theme::colour::accent2);
            g.setFont (theme::type::mono (11.0f));
            g.drawText (juce::String (row + 1).paddedLeft ('0', 2), 10, 0, 30, height,
                        juce::Justification::centredLeft);
            g.setColour (theme::colour::text);
            g.setFont (theme::type::body());
            g.drawText (batchOperationName (chain[(size_t) row]), 40, 0, width - 50, height,
                        juce::Justification::centredLeft, true);
        }

        juce::String wildcard;
        mutable juce::CriticalSection itemsLock;
        std::vector<Item> items;
        std::vector<BatchOperation> chain;
        juce::File outputFolder;

        std::unique_ptr<Worker> worker;
        std::atomic<bool> running { false }, workerFinished { false };
        std::atomic<double> progress { 0.0 };
        std::atomic<int> completedCount { 0 }, failedCount { 0 }, cancelledCount { 0 };

        SourceListModel sourceModel;
        ChainListModel chainModel;
        juce::Label title, description, filesLabel, chainLabel, outputLabel;
        StatusBanner runStatus;
        double displayedProgress = 0.0;
        juce::ProgressBar progressBar { displayedProgress };
        juce::ListBox sourceList, chainList;
        ActionButton addFilesButton { "Add files" }, removeFileButton { "Remove", ActionRole::quietDanger };
        ActionButton clearFilesButton { "Clear", ActionRole::quiet };
        juce::ComboBox operationBox;
        ActionButton addStepButton { "Add", ActionRole::primary };
        ActionButton stepUpButton { "Up" }, stepDownButton { "Down" };
        ActionButton removeStepButton { "Remove", ActionRole::quietDanger };
        juce::Label folderCaption, folderValue, suffixCaption, formatCaption;
        ActionButton chooseFolderButton { "Choose..." };
        juce::TextEditor suffixEditor;
        juce::ComboBox formatBox;
        ActionButton runButton { "Run Queue", ActionRole::primary };
        ActionButton cancelButton { "Cancel", ActionRole::quietDanger };
        ActionButton closeButton { "Close", ActionRole::quiet };
        std::unique_ptr<juce::FileChooser> chooser;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BatchProcessingPanel)
    };
}
