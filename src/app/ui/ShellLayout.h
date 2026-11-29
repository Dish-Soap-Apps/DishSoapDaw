#pragma once

#include <algorithm>

#include "SidebarLayout.h"
#include "theme/Metrics.h"

namespace dishsoap
{
    // A plain rectangle so this header needs no JUCE. MainComponent converts
    // with juce::Rectangle<int> (r.x, r.y, r.w, r.h).
    struct ShellRect
    {
        int x = 0, y = 0, w = 0, h = 0;

        constexpr int right() const noexcept   { return x + w; }
        constexpr int bottom() const noexcept  { return y + h; }
        constexpr bool isEmpty() const noexcept { return w <= 0 || h <= 0; }

        constexpr bool contains (const ShellRect& o) const noexcept
        {
            return o.x >= x && o.y >= y && o.right() <= right() && o.bottom() <= bottom();
        }

        constexpr bool intersects (const ShellRect& o) const noexcept
        {
            return ! isEmpty() && ! o.isEmpty()
                && o.x < right() && x < o.right() && o.y < bottom() && y < o.bottom();
        }

        constexpr bool operator== (const ShellRect& o) const noexcept
        {
            return x == o.x && y == o.y && w == o.w && h == o.h;
        }
    };

    // Pure geometry for the main window: the left rail, the single top bar, the
    // Sounds / Devices side panel, and the workspace with its toolbar, timeline
    // and bottom dock. Keeping the arithmetic here, outside MainComponent, means
    // the shell can be checked at every window size without constructing an
    // audio device or a desktop window.
    struct ShellLayout
    {
        struct Input
        {
            int width = 0, height = 0;
            int view = 0;                       // 0 Arrange, 1 Mix, 2 Edit
            bool sidePanelOpen = false;         // Sounds or Devices is showing
            int sidePanelWidth = theme::metrics::sidePanel;
            bool distractionFree = false;
            bool dockCollapsed = false;         // only the dock bar shows
            bool everyDockPanelDetached = false;
            int dockHeight = 250;               // preferred, bar included
            int minimumDockHeight = 190;        // from mixer_layout::minimumDockHeight
            bool timelineToolbar = true;        // the toolbar above the timeline
        };

        struct Result
        {
            ShellRect rail, topBar;
            ShellRect body;            // below the top bar, right of the rail; floating panels stay inside this
            ShellRect sidePanel;       // empty when closed or not part of this view
            ShellRect sideResizer;     // empty when the panel overlays or is closed
            ShellRect workspace;       // what the view fills: beside a pinned side panel, under an overlaid one
            ShellRect toolbar;         // Arrange only
            ShellRect timeline;        // Arrange only
            ShellRect dockResizer;     // Arrange only, when the dock can be resized
            ShellRect dockBar;         // Arrange only
            ShellRect dockBody;        // Arrange only; empty when collapsed
            bool sidePanelOverlays = false;
        };

        // The timeline never gets less than this, however tall the dock wants to be.
        static constexpr int minimumTimelineHeight = 180;
        // The workspace never gets less than this beside a pinned side panel.
        static constexpr int minimumWorkspaceWidth = 480;

        static constexpr bool sidePanelOverlaysAt (int windowWidth) noexcept
        {
            return windowWidth < theme::metrics::sidePanelPinnedFrom;
        }

        static int sidePanelWidthFor (int bodyWidth, int preferred, bool overlays) noexcept
        {
            namespace m = theme::metrics;
            // A pinned panel leaves the workspace its minimum; an overlay only
            // has to leave a strip of the workspace visible behind it.
            const int room = overlays ? bodyWidth - m::rail
                                      : bodyWidth - m::resizer - minimumWorkspaceWidth;
            const int maximum = std::max (m::sidePanelMin, std::min (m::sidePanelMax, room));
            return std::clamp (preferred, m::sidePanelMin, maximum);
        }

        static Result compute (const Input& in) noexcept
        {
            namespace m = theme::metrics;
            Result r;

            const int width  = std::max (in.width, 0);
            const int height = std::max (in.height, 0);
            const int railW  = std::min (m::rail, width);
            const int barH   = std::min (m::topBar, height);

            r.rail   = { 0, 0, railW, height };
            r.topBar = { railW, 0, width - railW, barH };
            r.body   = { railW, barH, width - railW, height - barH };
            r.workspace = r.body;

            // ── Side panel (Arrange and Mix only) ─────────────────────────────
            const bool panelShown = in.sidePanelOpen && ! in.distractionFree
                                    && SidebarLayout::belongsToView (in.view)
                                    && ! r.body.isEmpty();
            if (panelShown)
            {
                r.sidePanelOverlays = sidePanelOverlaysAt (width);
                const int panelW = std::min (sidePanelWidthFor (r.body.w, in.sidePanelWidth,
                                                                r.sidePanelOverlays),
                                             r.body.w);
                r.sidePanel = { r.body.x, r.body.y, panelW, r.body.h };

                if (! r.sidePanelOverlays)
                {
                    r.sideResizer = { r.sidePanel.right(), r.body.y, m::resizer, r.body.h };
                    const int left = r.sideResizer.right();
                    r.workspace = { left, r.body.y, r.body.right() - left, r.body.h };
                }
            }

            if (in.view != 0 || r.workspace.isEmpty())
                return r;   // Mix and Edit fill the workspace with one panel

            // ── Arrange: toolbar, timeline, dock ──────────────────────────────
            const ShellRect ws = r.workspace;
            const int toolbarH = in.timelineToolbar ? std::min (m::toolbar, ws.h) : 0;
            r.toolbar = { ws.x, ws.y, ws.w, toolbarH };

            const int belowToolbar = ws.h - toolbarH;
            if (in.distractionFree)
            {
                r.timeline = { ws.x, ws.y + toolbarH, ws.w, belowToolbar };
                return r;
            }

            const bool barOnly = in.dockCollapsed || in.everyDockPanelDetached;
            int dockH = m::dockBar;
            if (! barOnly)
            {
                const int minimum = std::max (in.minimumDockHeight, m::dockBar);
                const int maximum = std::max (minimum, belowToolbar - m::resizer - minimumTimelineHeight);
                dockH = std::clamp (in.dockHeight, minimum, maximum);
            }
            dockH = std::min (dockH, belowToolbar);

            const int resizerH = barOnly ? 0 : std::min (m::resizer, belowToolbar - dockH);
            const int dockTop  = ws.bottom() - dockH;

            r.timeline    = { ws.x, ws.y + toolbarH, ws.w, dockTop - resizerH - (ws.y + toolbarH) };
            r.dockResizer = { ws.x, dockTop - resizerH, ws.w, resizerH };
            r.dockBar     = { ws.x, dockTop, ws.w, std::min (m::dockBar, dockH) };
            r.dockBody    = { ws.x, r.dockBar.bottom(), ws.w, dockH - r.dockBar.h };
            return r;
        }
    };
}
