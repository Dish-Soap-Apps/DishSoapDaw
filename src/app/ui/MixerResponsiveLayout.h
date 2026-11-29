#pragma once

#include "theme/Metrics.h"

namespace dishsoap::mixer_layout
{
    // Everything a person presses in the mixer is a full-size control, so a
    // strip cannot show every section at every height. The mixer in the
    // Arrange dock can be much shorter than the Mix view; as it gets shorter,
    // sections leave in a fixed order and the fader and meter keep the room
    // that is left. The strip and the tests both ask here which sections show.
    inline constexpr int control      = theme::metrics::control;   // 36: every button and knob row
    inline constexpr int gap          = 4;                         // between rows
    inline constexpr int row          = control + gap;
    inline constexpr int padding      = 6;                         // inside the strip's card
    inline constexpr int readoutRow   = 24;                        // the dB number under the fader
    inline constexpr int minimumFader = 56;                        // the fader never gets shorter than this

    // What one channel strip is asked to show.
    struct ChannelRequest
    {
        int  height = 0;               // the strip's whole height
        int  sendCount = 0;            // sends this track has
        bool hasFx = true;             // every kind but a VCA
        bool hasInstrument = false;    // MIDI tracks have an instrument slot
        bool hasInput = false;         // audio tracks choose an input
        bool wantSends = true;         // the mixer's Sends switch
        bool wantInputOutput = true;   // the mixer's I/O switch
    };

    // What fits. Mute and solo are always there; the rest arrive in this order
    // as the strip gets taller.
    struct ChannelPlan
    {
        bool fx = false;           // the effects doorway
        bool secondRow = false;    // record arm and automation mode, under M and S
        bool instrument = false;   // the MIDI instrument slot
        bool readout = false;      // the level in dB
        bool pan = false;
        bool sends = false;        // one row per send, and a row to add one
        bool routing = false;      // input (audio tracks) and output
        bool inputStage = false;   // high-pass and polarity, then trim
        int  faderHeight = 0;      // what is left for the fader and meter
    };

    inline constexpr int sendsHeight (int sendCount) noexcept      { return (sendCount + 1) * row; }
    inline constexpr int routingHeight (bool hasInput) noexcept    { return (hasInput ? 2 : 1) * row; }
    inline constexpr int inputStageHeight() noexcept               { return 2 * row; }

    inline constexpr ChannelPlan planChannel (const ChannelRequest& in) noexcept
    {
        ChannelPlan plan;
        // The name row and the M / S row are always shown.
        int left = in.height - 2 * padding - row - row;

        // A section is added only if the fader keeps `keep` pixels afterwards.
        // The basics need little; the sections of a full console strip only
        // arrive once the fader has real travel.
        const auto fits = [&left] (int height, int keep) noexcept
        {
            if (left - height < keep)
                return false;
            left -= height;
            return true;
        };

        // The basics are a ladder: each one waits for the one before it, so a
        // strip never shows, say, its level readout without its second row
        // of buttons.
        bool ladder = true;
        const auto step = [&ladder, &fits] (bool wanted, int height, int keep) noexcept
        {
            if (! wanted)
                return false;
            ladder = ladder && fits (height, keep);
            return ladder;
        };
        plan.fx         = step (in.hasFx, row, minimumFader);
        plan.secondRow  = step (true, row, 96);
        plan.instrument = step (in.hasInstrument, row, 96);
        plan.readout    = step (true, readoutRow, 110);
        plan.pan        = step (true, row, 120);

        // The console sections are each taken if there is room for them: a
        // track with many sends can lose its routing rows to them, and the
        // Sends switch gives them back.
        plan.sends      = ladder && in.wantSends && fits (sendsHeight (in.sendCount), 120);
        plan.routing    = ladder && in.wantInputOutput && fits (routingHeight (in.hasInput), 120);
        plan.inputStage = ladder && in.wantInputOutput && fits (inputStageHeight(), 120);
        plan.faderHeight = left > 0 ? left : 0;
        return plan;
    }

    // The shortest strip that still has its name, a usable fader and M / S.
    inline constexpr int minimumChannelHeight = 2 * padding + row + minimumFader + row;

    // The Sends and I/O switches only appear once a strip is tall enough for
    // the sections they control.
    inline constexpr int sectionSwitchesFromHeight = 380;

    // The master strip: fader and meter on the left, a column of meters and
    // controls on the right. Its device rows (EQ, compressor, limiter, FX)
    // are kept as long as they fit; the analysis section needs the Mix view.
    inline constexpr int masterWidth = 248;

    struct MasterPlan
    {
        int  deviceRows = 0;       // how many of FX, limiter, compressor, EQ fit (in that order)
        bool monitor = false;      // loudness, VU and the monitor switches
        bool panLaw = false;
        bool scope = false;        // goniometer and phase bar
    };

    inline constexpr int masterMonitorHeight = 29 + 36 + gap + 3 * row;   // VU, loudness, three rows
    inline constexpr int masterScopeHeight   = 96 + 2 + 8 + gap;

    inline constexpr MasterPlan planMaster (int height) noexcept
    {
        MasterPlan plan;
        int left = height - 2 * padding - row;   // under the name row
        plan.deviceRows = left / row < 4 ? (left > 0 ? left / row : 0) : 4;
        left -= plan.deviceRows * row;
        if (plan.deviceRows < 4)
            return plan;

        if (left >= masterMonitorHeight) { plan.monitor = true; left -= masterMonitorHeight; }
        if (plan.monitor && left >= row) { plan.panLaw = true;  left -= row; }
        if (plan.panLaw && left >= masterScopeHeight) plan.scope = true;
        return plan;
    }

    // The dock's own bar, the mixer's margins, room for a sideways scroll bar,
    // and the shortest strip.
    inline constexpr int minimumMixerDockHeight
        = theme::metrics::dockBar + 16 + 14 + minimumChannelHeight;

    // The other dock panels are editors: under their two-row toolbar they
    // need enough height to show something to edit.
    inline constexpr int minimumEditorDockHeight = 240;

    inline constexpr int minimumDockHeight (bool containsMixer) noexcept
    {
        return containsMixer ? minimumMixerDockHeight : minimumEditorDockHeight;
    }

    inline constexpr bool showMeterTick (int decibels, int meterHeight) noexcept
    {
        return meterHeight >= 80 || decibels == 0 || decibels == -48;
    }
}
