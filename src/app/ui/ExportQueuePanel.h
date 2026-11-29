#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>
#include "../io/MixExporter.h"
#include "theme/Tokens.h"
#include "EmptyState.h"
#include "StatusBanner.h"
#include "ActionButton.h"

namespace dishsoap
{
    class ExportQueuePanel : public juce::Component,
                             private juce::ListBoxModel
    {
    public:
        std::function<void()> onRun;
        std::function<void()> onClose;

        explicit ExportQueuePanel (std::vector<ExportQueueTask>& sharedQueue)
            : queue (sharedQueue)
        {
            addAndMakeVisible (title);
            title.setText ("Export queue", juce::dontSendNotification);
            title.setFont (theme::type::heading());
            title.setColour (juce::Label::textColourId, theme::colour::text);

            addAndMakeVisible (summary);
            summary.setFont (theme::type::caption());
            summary.setColour (juce::Label::textColourId, theme::colour::dim);

            addAndMakeVisible (queueStatus);

            addAndMakeVisible (list);
            list.setModel (this);
            list.setRowHeight (54);
            list.setColour (juce::ListBox::backgroundColourId, theme::colour::surface);
            list.setColour (juce::ListBox::outlineColourId, theme::colour::line);
            list.setOutlineThickness (1);

            addAndMakeVisible (upButton);
            addAndMakeVisible (downButton);
            addAndMakeVisible (removeButton);
            addAndMakeVisible (clearButton);
            addAndMakeVisible (runButton);
            addAndMakeVisible (closeButton);

            upButton.setTooltip ("Move the selected pending job earlier");
            downButton.setTooltip ("Move the selected pending job later");
            removeButton.setTooltip ("Remove the selected job");
            clearButton.setTooltip ("Remove completed and failed jobs");

            upButton.onClick = [this] { moveSelected (-1); };
            downButton.onClick = [this] { moveSelected (1); };
            removeButton.onClick = [this]
            {
                const int row = list.getSelectedRow();
                if (juce::isPositiveAndBelow (row, (int) queue.size())
                    && queue[(size_t) row].status != ExportQueueStatus::running)
                {
                    queue.erase (queue.begin() + row);
                    refresh (juce::jmin (row, (int) queue.size() - 1));
                }
            };
            clearButton.onClick = [this]
            {
                queue.erase (std::remove_if (queue.begin(), queue.end(), [] (const auto& task)
                {
                    return task.status == ExportQueueStatus::complete
                        || task.status == ExportQueueStatus::failed;
                }), queue.end());
                refresh();
            };
            runButton.onClick = [this] { if (onRun) onRun(); };
            closeButton.onClick = [this] { if (onClose) onClose(); };

            setSize (610, 430);
            refresh();
        }

        void showRunning()
        {
            queueStatus.setStatus (
                juce::String::fromUTF8 ("Rendering queued jobs… Cancel safely returns unfinished jobs to Pending."),
                StatusBanner::Tone::busy);
            runButton.setEnabled (false);
            upButton.setEnabled (false);
            downButton.setEnabled (false);
            removeButton.setEnabled (false);
            clearButton.setEnabled (false);
            repaint();
        }

        void showRunResult (const ExportQueueRunSummary& result)
        {
            const auto tone = ! result.started ? (result.failed > 0 ? StatusBanner::Tone::error
                                                                    : StatusBanner::Tone::warning)
                            : result.cancelled ? StatusBanner::Tone::warning
                            : result.failed > 0 ? StatusBanner::Tone::error
                                                : StatusBanner::Tone::success;
            queueStatus.setStatus (result.message, tone);
        }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (queue.empty())
                paintEmptyState (g, list.getBounds().reduced (8), EmptyStateIcon::clips,
                                 "Export queue is empty",
                                 "Add a mix or stem export, then run the queue when you are ready.");
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (theme::space::lg);
            title.setBounds (r.removeFromTop (28));
            summary.setBounds (r.removeFromTop (24));
            queueStatus.setBounds (r.removeFromTop (28));
            r.removeFromTop (theme::space::sm);
            auto buttons = r.removeFromBottom (30);
            r.removeFromBottom (theme::space::md);
            list.setBounds (r);

            closeButton.setBounds (buttons.removeFromRight (72));
            buttons.removeFromRight (theme::space::sm);
            runButton.setBounds (buttons.removeFromRight (104));
            clearButton.setBounds (buttons.removeFromLeft (86));
            buttons.removeFromLeft (theme::space::sm);
            removeButton.setBounds (buttons.removeFromLeft (78));
            buttons.removeFromLeft (theme::space::sm);
            upButton.setBounds (buttons.removeFromLeft (54));
            buttons.removeFromLeft (theme::space::xs);
            downButton.setBounds (buttons.removeFromLeft (54));
        }

        void refresh (int select = -1)
        {
            list.updateContent();
            if (select >= 0)
                list.selectRow (select);

            int finished = 0;
            for (const auto& task : queue)
            {
                if (task.status == ExportQueueStatus::complete
                         || task.status == ExportQueueStatus::failed)
                    ++finished;
            }
            const auto plan = planExportQueue (queue);
            summary.setText (juce::String (plan.pendingJobs)
                             + (plan.pendingJobs == 1 ? " pending job" : " pending jobs")
                             + "  |  " + juce::String (plan.renderPasses) + " render passes  |  "
                             + formatDuration (plan.sourceSeconds)
                             + (finished > 0 ? "  |  " + juce::String (finished) + " finished" : ""),
                             juce::dontSendNotification);
            runButton.setEnabled (plan.pendingJobs > 0);
            clearButton.setEnabled (finished > 0);
            selectedRowsChanged (list.getSelectedRow());
            if (queue.empty())
                queueStatus.setStatus ("Add an export job to begin.", StatusBanner::Tone::info);
            else if (std::any_of (queue.begin(), queue.end(), [] (const auto& task)
                     { return task.status == ExportQueueStatus::running; }))
                queueStatus.setStatus (juce::String::fromUTF8 ("Rendering queued jobs…"), StatusBanner::Tone::busy);
            else if (finished > 0)
                queueStatus.setStatus (juce::String (finished) + " finished; review results below.",
                                       StatusBanner::Tone::info);
            else
                queueStatus.setStatus ("Queue is ready to render.", StatusBanner::Tone::info);
            repaint();
        }

    private:
        int getNumRows() override { return (int) queue.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int width, int height,
                               bool selected) override
        {
            if (! juce::isPositiveAndBelow (row, (int) queue.size()))
                return;
            const auto& task = queue[(size_t) row];
            if (selected)
            {
                g.setGradientFill ({ theme::colour::accent2.withAlpha (0.16f), 0.0f, 0.0f,
                                     theme::colour::accent.withAlpha (0.09f),
                                     (float) width, 0.0f, false });
                g.fillRect (0, 0, width, height);
                g.setColour (theme::colour::accent2);
                g.fillRect (0, 5, 2, height - 10);
            }
            else if (task.status == ExportQueueStatus::failed)
            {
                g.setColour (theme::colour::rec.withAlpha (0.075f));
                g.fillRect (0, 0, width, height);
            }
            else if (task.status == ExportQueueStatus::complete)
            {
                g.setColour (theme::colour::good.withAlpha (0.040f));
                g.fillRect (0, 0, width, height);
            }
            g.setColour (theme::colour::line);
            g.drawHorizontalLine (height - 1, 12.0f, (float) width - 12.0f);

            const auto kind = task.kind == ExportQueueKind::mix ? "MIX" : "STEMS";
            const auto status = task.status == ExportQueueStatus::pending ? "Pending"
                              : task.status == ExportQueueStatus::running ? "Running"
                              : task.status == ExportQueueStatus::complete ? "Complete" : "Failed";
            const auto statusColour = task.status == ExportQueueStatus::failed ? theme::colour::rec
                                    : task.status == ExportQueueStatus::complete ? theme::colour::good
                                                                                : theme::colour::accent;

            auto r = juce::Rectangle<int> (0, 0, width, height).reduced (12, 6);
            auto badge = r.removeFromLeft (58).withSizeKeepingCentre (52, 22);
            g.setColour (theme::colour::surface2);
            g.fillRoundedRectangle (badge.toFloat(), 4.0f);
            g.setColour (theme::colour::dim);
            g.setFont (theme::type::caption());
            g.drawText (kind, badge, juce::Justification::centred);

            auto state = r.removeFromRight (78);
            g.setColour (statusColour);
            g.drawText (status, state, juce::Justification::centredRight);
            g.setColour (theme::colour::text);
            g.setFont (theme::type::body());
            g.drawText (task.name, r.removeFromTop (23), juce::Justification::centredLeft, true);
            g.setColour (theme::colour::dim);
            g.setFont (theme::type::caption());
            const auto detail = task.resultSummary.isNotEmpty()
                              ? task.resultSummary
                              : task.destination.getFullPathName();
            g.drawText (detail, r, juce::Justification::centredLeft, true);
        }

        void selectedRowsChanged (int row) override
        {
            const bool valid = juce::isPositiveAndBelow (row, (int) queue.size());
            const bool pending = valid && queue[(size_t) row].status == ExportQueueStatus::pending;
            upButton.setEnabled (pending && row > 0
                                 && queue[(size_t) row - 1].status == ExportQueueStatus::pending);
            downButton.setEnabled (pending && row + 1 < (int) queue.size()
                                   && queue[(size_t) row + 1].status == ExportQueueStatus::pending);
            removeButton.setEnabled (valid && queue[(size_t) row].status != ExportQueueStatus::running);
        }

        void moveSelected (int direction)
        {
            const int row = list.getSelectedRow();
            const int next = row + direction;
            if (! juce::isPositiveAndBelow (row, (int) queue.size())
                || ! juce::isPositiveAndBelow (next, (int) queue.size())
                || queue[(size_t) row].status != ExportQueueStatus::pending
                || queue[(size_t) next].status != ExportQueueStatus::pending)
                return;
            std::swap (queue[(size_t) row], queue[(size_t) next]);
            refresh (next);
        }

        static juce::String formatDuration (double seconds)
        {
            const int total = juce::jmax (0, (int) std::ceil (seconds));
            return juce::String (total / 60) + ":" + juce::String (total % 60).paddedLeft ('0', 2)
                 + " source time";
        }

        std::vector<ExportQueueTask>& queue;
        juce::Label title, summary;
        StatusBanner queueStatus;
        juce::ListBox list;
        ActionButton upButton { "Up" }, downButton { "Down" };
        ActionButton removeButton { "Remove", ActionRole::quietDanger };
        ActionButton clearButton { "Clear done", ActionRole::quiet };
        ActionButton runButton { "Run Queue", ActionRole::primary };
        ActionButton closeButton { "Close", ActionRole::quiet };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportQueuePanel)
    };
}
