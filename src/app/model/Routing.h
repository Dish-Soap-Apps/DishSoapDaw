#pragma once

#include <algorithm>
#include <vector>
#include <utility>

namespace dishsoap::routing
{
    struct TrackDelayPlan
    {
        std::vector<int> delaySamples;
        int globalAdvanceCompensation = 0;
        bool clipped = false;
    };

    // A delay line cannot run backwards. Preserve signed relative track offsets
    // by adding one shared amount when any requested advance would otherwise
    // make its delay negative. `baseDelaySamples` is ordinary PDC, while
    // `manualOffsetSamples` may be negative. Inactive nodes (buses/returns/VCAs)
    // stay at zero; their source tracks already carry the path compensation.
    inline TrackDelayPlan planTrackDelays (const std::vector<int>& baseDelaySamples,
                                           const std::vector<int>& manualOffsetSamples,
                                           const std::vector<bool>& active,
                                           int maximumDelaySamples)
    {
        const size_t n = std::min ({ baseDelaySamples.size(), manualOffsetSamples.size(),
                                    active.size() });
        TrackDelayPlan result;
        result.delaySamples.assign (n, 0);

        int minimum = 0;
        bool found = false;
        for (size_t i = 0; i < n; ++i)
            if (active[i])
            {
                const int raw = baseDelaySamples[i] + manualOffsetSamples[i];
                minimum = found ? std::min (minimum, raw) : raw;
                found = true;
            }
        result.globalAdvanceCompensation = found ? std::max (0, -minimum) : 0;

        const int ceiling = std::max (0, maximumDelaySamples);
        for (size_t i = 0; i < n; ++i)
            if (active[i])
            {
                const int requested = baseDelaySamples[i] + manualOffsetSamples[i]
                                    + result.globalAdvanceCompensation;
                result.delaySamples[i] = std::clamp (requested, 0, ceiling);
                result.clipped = result.clipped || result.delaySamples[i] != requested;
            }
        return result;
    }

    // Computes the order in which tracks must be rendered so that anything
    // feeding a bus/return is rendered BEFORE the bus itself (a topological
    // sort of the routing graph). Pure function — no JUCE, fully testable.
    //
    // `outputOf[i]` is the index of the track that track i feeds, or -1 for
    // the master bus. Send destinations are edges too — pass them in
    // `extraEdges` as {from, to} pairs.
    //
    // Cycles (track A → bus B → … → track A) can't render meaningfully; when
    // one is found, the lowest-index node still waiting is emitted anyway (its
    // feed arrives one block late rather than never) and `brokeCycle` is set
    // so the caller can warn.
    struct RenderOrder
    {
        std::vector<int> order;     // track indices, upstream first
        std::vector<std::vector<int>> levels; // independent nodes, upstream first
        bool brokeCycle = false;
    };

    inline RenderOrder computeRenderOrder (const std::vector<int>& outputOf,
                                           const std::vector<std::pair<int,int>>& extraEdges = {})
    {
        const int n = (int) outputOf.size();
        RenderOrder result;
        result.order.reserve ((size_t) n);

        // feeders[j] = every track that feeds j. Node j may be emitted once
        // all of its feeders are emitted (Kahn's algorithm, feeder-first).
        std::vector<std::vector<int>> feeders ((size_t) n);

        auto link = [&] (int from, int to)
        {
            if (from >= 0 && from < n && to >= 0 && to < n && from != to)
                feeders[(size_t) to].push_back (from);
        };

        for (int i = 0; i < n; ++i)
            link (i, outputOf[(size_t) i]);
        for (auto [from, to] : extraEdges)
            link (from, to);

        std::vector<bool> emitted ((size_t) n, false);
        while ((int) result.order.size() < n)
        {
            bool progress = false;
            for (int j = 0; j < n; ++j)
            {
                if (emitted[(size_t) j])
                    continue;

                bool ready = true;
                for (int f : feeders[(size_t) j])
                    if (! emitted[(size_t) f]) { ready = false; break; }

                if (ready)
                {
                    emitted[(size_t) j] = true;
                    result.order.push_back (j);
                    progress = true;
                }
            }

            if (! progress)
            {
                for (int j = 0; j < n; ++j)
                    if (! emitted[(size_t) j])
                    {
                        emitted[(size_t) j] = true;
                        result.order.push_back (j);
                        result.brokeCycle = true;
                        break;
                    }
            }
        }

        // Preserve the established deterministic order while grouping nodes
        // that have no dependency between them. A cyclic graph deliberately
        // falls back to singleton levels: the caller already reports the cycle,
        // and parallelising an invalid dependency set would make its one-block-
        // late fallback nondeterministic.
        if (result.brokeCycle)
        {
            for (int node : result.order)
                result.levels.push_back ({ node });
            return result;
        }

        std::vector<int> levelOf ((size_t) n, 0);
        auto raiseDestination = [&] (int from, int to)
        {
            if (from >= 0 && from < n && to >= 0 && to < n && from != to)
                levelOf[(size_t) to] = std::max (levelOf[(size_t) to],
                                                 levelOf[(size_t) from] + 1);
        };
        for (int node : result.order)
        {
            raiseDestination (node, outputOf[(size_t) node]);
            for (auto [from, to] : extraEdges)
                if (from == node)
                    raiseDestination (from, to);
        }

        int maxLevel = 0;
        for (int level : levelOf)
            maxLevel = std::max (maxLevel, level);
        result.levels.resize ((size_t) maxLevel + 1);
        for (int node : result.order)
            result.levels[(size_t) levelOf[(size_t) node]].push_back (node);

        return result;
    }
}
