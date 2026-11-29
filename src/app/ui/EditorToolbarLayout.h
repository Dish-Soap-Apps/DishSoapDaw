#pragma once

#include <algorithm>
#include <vector>

namespace dishsoap::editor_toolbar
{
    // The MIDI editor header used to lay every control out in one 30px row of
    // fixed widths — about 1300px of them. juce::Rectangle::removeFromLeft on an
    // exhausted strip returns a zero-width rectangle, so once the panel was
    // narrower than that the remaining controls did not clip, they silently
    // VANISHED. That is what made most MIDI tools look like they needed the full
    // Edit view: the docked panel simply was not wide enough to reach them.
    //
    // This plans the header instead: controls wrap onto a second row, and only
    // then spill into a labelled overflow menu.

    struct Item
    {
        int id = 0;
        int width = 0;
        // What leaves first when space runs out. Rank 0 never overflows and is
        // reserved for controls that cannot be represented by a single menu
        // action (segmented controls and combo boxes). Higher-ranked buttons
        // leave before lower-ranked ones.
        int rank = 0;
    };

    struct Plan
    {
        // Ids per row, in declaration order. A name-only first row is allowed
        // at very narrow widths. Fixed controls may force an extra row rather
        // than being assigned an unusable zero-width rectangle.
        std::vector<std::vector<int>> rows;
        // Ids that did not fit any row, in declaration order.
        std::vector<int> overflow;
        // Space the painted clip name may use on the first row.
        int nameWidth = 0;
        int rowCount() const { return (int) rows.size(); }
    };

    inline constexpr int minimumOverflowRank = 1;

    // `available` is the usable header width, already less any pinned control
    // (the Close button) and padding. Items are supplied in the order they
    // should appear. Widths are taken as given; nothing is scaled.
    inline Plan planToolbar (const std::vector<Item>& items,
                             int available,
                             int overflowWidth,
                             int minimumNameWidth,
                             int preferredNameWidth,
                             int maximumRows = 2)
    {
        available = std::max (0, available);
        maximumRows = std::max (1, maximumRows);
        minimumNameWidth = std::max (0, minimumNameWidth);
        preferredNameWidth = std::max (minimumNameWidth, preferredNameWidth);

        Plan plan;
        plan.nameWidth = minimumNameWidth;

        // Decide what has to leave entirely. Drop the highest rank first and,
        // within a rank, the item declared last - so the rightmost, least
        // important control is always the first to go. Fit is evaluated using
        // the actual row flow, not just total area: a first-row name/menu
        // reserve can otherwise make a later row overflow even when the summed
        // widths appear to fit.
        std::vector<bool> dropped (items.size(), false);
        auto flow = [&] (bool withOverflow)
        {
            std::vector<std::vector<int>> rows (1);
            int used = minimumNameWidth + (withOverflow ? overflowWidth : 0);
            for (std::size_t i = 0; i < items.size(); ++i)
            {
                if (dropped[i])
                    continue;

                const int width = items[i].width;
                if (used + width > available && (used > 0 || ! rows.back().empty()))
                {
                    rows.emplace_back();
                    used = 0;
                }
                rows.back().push_back (items[i].id);
                used += width;
            }
            return rows;
        };

        auto fits = [&] (bool withOverflow)
        {
            if (minimumNameWidth + (withOverflow ? overflowWidth : 0) > available)
                return false;
            for (std::size_t i = 0; i < items.size(); ++i)
                if (! dropped[i] && items[i].width > available)
                    return false;
            return (int) flow (withOverflow).size() <= maximumRows;
        };

        if (! fits (false))
        {
            std::vector<std::size_t> order;
            for (std::size_t i = 0; i < items.size(); ++i)
                if (items[i].rank >= minimumOverflowRank)
                    order.push_back (i);
            std::stable_sort (order.begin(), order.end(),
                [&] (std::size_t a, std::size_t b)
                {
                    if (items[a].rank != items[b].rank)
                        return items[a].rank > items[b].rank;
                    return a > b;
                });

            for (std::size_t index : order)
            {
                if (fits (true))
                    break;
                dropped[index] = true;
                plan.overflow.push_back (items[index].id);
            }
            std::sort (plan.overflow.begin(), plan.overflow.end(),
                [&] (int a, int b)
                {
                    auto pos = [&] (int id)
                    {
                        for (std::size_t i = 0; i < items.size(); ++i)
                            if (items[i].id == id) return i;
                        return items.size();
                    };
                    return pos (a) < pos (b);
                });
        }

        const bool hasOverflow = ! plan.overflow.empty();

        // Flow what is left into rows. The first row also carries the name and,
        // when something overflowed, the menu button. If fixed controls alone
        // exceed the preferred row count, preserve reachability by adding rows
        // rather than assigning zero-width rectangles.
        plan.rows = flow (hasOverflow);

        // Whatever the first row did not need goes to the name.
        int firstRowUsed = 0;
        for (int id : plan.rows.front())
            for (const auto& item : items)
                if (item.id == id) { firstRowUsed += item.width; break; }
        plan.nameWidth = std::max (minimumNameWidth,
            available - firstRowUsed - (hasOverflow ? overflowWidth : 0));
        plan.nameWidth = std::min (plan.nameWidth, preferredNameWidth);
        return plan;
    }
}
