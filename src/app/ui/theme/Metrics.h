#pragma once

// ─────────────────────────────────────────────────────────────────────────────
//  Dish Soap size tokens — control and shell dimensions, in pixels at 100%
//  interface scale.
//
//  The rule these encode: nothing a person presses or drags is smaller than
//  `control` (36 px). A tablet runs the same layout at the whole-interface
//  scale of 125%, which makes that 45 px, so there is one layout to learn and
//  to maintain rather than a desktop one and a touch one.
//
//  This header has no JUCE dependency on purpose: the pure layout helpers
//  (ShellLayout.h and friends) include it and stay testable without a window.
//  Tokens.h includes it too, so components reach these as theme::metrics::*.
// ─────────────────────────────────────────────────────────────────────────────
namespace dishsoap::theme::metrics
{
    // ── Controls ──────────────────────────────────────────────────────────────
    inline constexpr int control      = 36;   // smallest pressable or draggable target
    inline constexpr int controlLarge = 44;   // primary actions, popover steppers, nav rows
    inline constexpr int row          = 44;   // list rows, menu rows
    inline constexpr int rowLarge     = 52;   // two-line rows (plug-in browser, device cards)
    inline constexpr int icon         = 18;   // glyph inside a `control`
    inline constexpr int sliderThumb  = 20;   // visible thumb; its hit area is `control`

    // ── Shell ─────────────────────────────────────────────────────────────────
    inline constexpr int rail          = 64;  // left workspace / panel rail
    inline constexpr int railItem      = 52;  // one icon-plus-label rail button
    inline constexpr int topBar        = 56;  // project, transport, readouts
    inline constexpr int toolbar       = 44;  // timeline and editor toolbars
    inline constexpr int dockBar       = 44;  // dock tabs, grab handle, collapse
    inline constexpr int resizer       = 8;   // painted divider between panes
    inline constexpr int sidePanel     = 288; // Sounds / Devices default width
    inline constexpr int sidePanelMin  = 240;
    inline constexpr int sidePanelMax  = 480;

    // ── Timeline ──────────────────────────────────────────────────────────────
    inline constexpr int trackHeader    = 304; // chip + name + M / S / R / A
    inline constexpr int trackRow       = 64;  // default track height
    inline constexpr int trackRowMin    = 44;  // a `control` plus breathing room
    inline constexpr int ruler          = 40;
    inline constexpr int chordLane      = 36;
    inline constexpr int automationLane = 56;

    // ── Window ────────────────────────────────────────────────────────────────
    // The smallest window the shell is laid out for. A tablet at 125% is
    // 944 x 656 logical pixels, which is why the minimum cannot be larger.
    inline constexpr int windowMinWidth  = 900;
    inline constexpr int windowMinHeight = 560;
    // Below this width the side panel slides over the workspace instead of
    // pushing it, so the timeline keeps its width.
    inline constexpr int sidePanelPinnedFrom = 1180;
}
