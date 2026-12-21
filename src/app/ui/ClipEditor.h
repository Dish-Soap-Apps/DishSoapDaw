#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "../model/ProjectModel.h"
#include "../io/SampleCache.h"
#include "ClipAudioEditTask.h"
#include "../io/ClipRegionRender.h"
#include "core/WaveEditor.h"
#include "core/AudioEditOps.h"
#include "dsp/NoiseReduce.h"
#include "dsp/NoiseReductionOperation.h"
#include "dsp/StretchRender.h"
#include "dsp/FadeCurve.h"
#include "../model/Automation.h"
#include "theme/Tokens.h"
#include "FloatingWindow.h"
#include <vector>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>

namespace dishsoap
{
    // The in-app audio clip editor. Shows the clip's source
    // waveform with draggable start/end (trim, non-destructive) and a row of
    // edit operations. Non-destructive ops (gain/fade/trim) edit the clip's
    // properties; destructive ops (reverse/normalize/silence) bake the clip's
    // region into a NEW wav + Source and repoint the clip — the original audio
    // is never altered.
    class ClipEditor : public juce::Component,
                       private juce::ValueTree::Listener
    {
    public:
        using SourceLoader = std::function<std::shared_ptr<const LoadedSample> (
            const juce::String&, const juce::File&, const juce::String&)>;

        ClipEditor (ProjectModel& m, SampleCache& cache, juce::ValueTree clipToEdit,
                    SourceLoader loader = {})
            : model (m), samples (cache), clip (clipToEdit), sourceLoader (std::move (loader))
        {
            model.state.addListener (this);

            addAndMakeVisible (wave);
            wave.setShowEnvelope (false);
            wave.onStartChanged = [this] (double s) { setWindow (snapFrac (s), end01()); };
            wave.onEndChanged   = [this] (double e) { setWindow (start01(), snapFrac (e)); };

            auto add = [this] (juce::TextButton& b, const juce::String& t, std::function<void()> fn)
            {
                b.setButtonText (t);
                b.onClick = std::move (fn);
                addAndMakeVisible (b);
            };
            // The waveform also zooms with Cmd/Ctrl + wheel; these are for a
            // pointer with no wheel.
            add (zoomInBtn,  "+", [this] { wave.zoomBy (0.5); });
            zoomInBtn.setTitle ("Zoom the waveform in");
            zoomInBtn.setTooltip ("Zoom the waveform in, around the place last pressed");
            add (zoomOutBtn, "-", [this] { wave.zoomBy (2.0); });
            zoomOutBtn.setTitle ("Zoom the waveform out");
            zoomOutBtn.setTooltip ("Zoom the waveform out");
            add (playBtn,      "Play",      [this] { toggleAudition(); });
            add (processBtn,   "Process",   [this] { showProcessMenu(); });
            processBtn.setTooltip ("Offline audio repair and clip-level rendering; selections limit the operation");
            add (gainBtn,      "Gain",      [this] { showGainMenu(); });
            add (fadeBtn,      "Fade",      [this] { showFadeMenu(); });
            add (sliceBtn,     "Slice",     [this] { showSliceMenu(); });
            add (stretchBtn,   "Stretch",   [this] { showStretchMenu(); });
            add (warpBtn,      "Warp",      [this] { showWarpMenu(); });
            add (pitchBtn,     "Pitch",     [this] { showPitchMenu(); });
            add (vocalBtn,     "Vocal",     [this] { if (onOpenVocalPitch) onOpenVocalPitch(); });
            add (externalBtn,  "Ext Edit",  [this] { if (onOpenExternal) onOpenExternal(); });
            playBtn.setTooltip ("Audition the selection (or the whole clip). Space works too.");
            externalBtn.setTooltip ("Open a copy of this clip in Dish Soap Audio for deep editing "
                                    "(saves there update the clip automatically)");
            vocalBtn.setTooltip ("Analyse this clip and open the note-based vocal pitch and timing editor");
            warpBtn.setTooltip ("Elastic transient markers: double-click to add, drag to align, "
                                "right-click to remove");
            wave.onWarpMarkerDragStarted = [this]
            {
                model.undo.beginNewTransaction ("Move warp marker");
            };
            wave.onWarpMarkerMoved = [this] (int index, double fraction)
            {
                auto source = sourceTree();
                auto markers = ProjectModel::getWarpMarkers (source);
                if (index >= 0 && index < (int) markers.size() && srcLenSec > 0.0)
                    model.setWarpMarkerSourceSeconds (markers[(size_t) index].tree,
                                                      fraction * srcLenSec);
            };
            wave.onWarpMarkerAdded = [this] (double fraction)
            {
                addWarpMarkerAt (fraction * srcLenSec);
            };
            wave.onWarpMarkerRemoved = [this] (int index)
            {
                auto markers = ProjectModel::getWarpMarkers (sourceTree());
                if (index < 0 || index >= (int) markers.size()) return;
                model.undo.beginNewTransaction ("Remove warp marker");
                model.removeWarpMarker (markers[(size_t) index].tree);
                refreshWarpOverlay();
            };
            setWantsKeyboardFocus (true);   // spacebar audition

            // Follow tempo: when on, the clip time-stretches to the project BPM;
            // when off it's pinned (fixed, not stretched). Double-click → here is
            // the way to switch a non-following clip back to following.
            zeroCrossBtn.setButtonText ("0-X");
            zeroCrossBtn.setClickingTogglesState (true);
            zeroCrossBtn.setColour (juce::TextButton::buttonOnColourId, theme::colour::accent);
            zeroCrossBtn.setColour (juce::TextButton::textColourOnId,   theme::colour::accentInk);
            zeroCrossBtn.setTooltip ("Snap trim edges to zero-crossings (avoids clicks)");
            addAndMakeVisible (zeroCrossBtn);

            followBtn.setClickingTogglesState (true);
            followBtn.setColour (juce::TextButton::buttonOnColourId, theme::colour::accent);
            followBtn.setColour (juce::TextButton::textColourOnId,   theme::colour::accentInk);
            followBtn.setTooltip ("Follow the project tempo (time-stretch). Off = pinned.");
            followBtn.onClick = [this]
            {
                model.undo.beginNewTransaction ("Follow tempo");
                model.setClipFollowTempo (clip, followBtn.getToggleState());
            };
            addAndMakeVisible (followBtn);

            addAndMakeVisible (info);
            info.setColour (juce::Label::textColourId, theme::colour::dim);
            info.setFont (theme::type::mono (11.0f));
            info.setJustificationType (juce::Justification::centredLeft);

            refresh();
            setSize (960, 330);   // room for the waveform and production vocal entry
        }

        // Host wiring: audition through the engine's preview voice.
        std::function<void (std::shared_ptr<const LoadedSample>)> onAudition;
        std::function<void()> onStopAudition;
        std::function<void()> onOpenExternal;   // send to Dish Soap Audio
        std::function<void()> onOpenVocalPitch;
        std::function<void (std::vector<double>)> onSendToSampler;
        std::function<void (std::vector<double>, double)> onExtractGroove;
        std::function<void()> onChopToSamples;   // open Chop to samples on this clip
        std::function<void (const juce::String&)> onStatus;

        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k == juce::KeyPress::spaceKey) { toggleAudition(); return true; }
            return false;
        }

        ~ClipEditor() override { model.state.removeListener (this); }

        void paint (juce::Graphics& g) override
        {
            theme::chrome::studioBed (g, getLocalBounds().toFloat());
        }

        void resized() override
        {
            namespace sp = theme::space;
            auto r = getLocalBounds().reduced (sp::md);
            info.setBounds (r.removeFromTop (18));
            // One row of full-size buttons. The two state toggles keep the
            // right; the actions share what is left evenly, never narrower
            // than a press target.
            auto buttons = r.removeFromBottom (theme::metrics::control);
            followBtn.setBounds (buttons.removeFromRight (96));   // state toggle on the right
            buttons.removeFromRight (sp::sm);
            zeroCrossBtn.setBounds (buttons.removeFromRight (52));
            buttons.removeFromRight (sp::sm);
            constexpr int actionCount = 10;
            const int actionWidth = juce::jlimit (theme::metrics::control, 84,
                (buttons.getWidth() - (actionCount - 1) * sp::xs) / actionCount);
            for (auto* b : { &playBtn, &processBtn, &gainBtn, &fadeBtn, &sliceBtn,
                             &stretchBtn, &warpBtn, &pitchBtn, &vocalBtn, &externalBtn })
            {
                b->setBounds (buttons.removeFromLeft (actionWidth));
                buttons.removeFromLeft (sp::xs);
            }
            r.removeFromBottom (sp::sm);
            // Zoom in and out, stacked at the waveform's right edge.
            auto zoomColumn = r.removeFromRight (theme::metrics::control);
            r.removeFromRight (sp::sm);
            zoomInBtn.setBounds (zoomColumn.removeFromTop (theme::metrics::control));
            zoomColumn.removeFromTop (sp::xs);
            zoomOutBtn.setBounds (zoomColumn.removeFromTop (theme::metrics::control));
            wave.setBounds (r);
        }

    private:
        // The clip's window expressed as 0..1 fractions of the whole source.
        // Snap a 0..1 source fraction to the nearest zero-crossing when the
        // "0-X" toggle is on (avoids clicks at the trim edge).
        double snapFrac (double frac)
        {
            if (! zeroCrossBtn.getToggleState())
                return frac;
            // This runs during a pointer gesture. Opening a modal progress window
            // here would steal the gesture, so a missing cache entry simply means
            // "no zero-cross snap" until an explicit editor action prepares it.
            auto src = samples.getIfLoaded (clip[ids::contentRef].toString());
            if (src == nullptr)
                return frac;
            const auto n = src->getNumSamples();
            if (n < 2)
                return frac;
            const auto centre = (juce::int64) std::llround (frac * (double) n);
            const int radius = juce::jmax (1, (int) (src->sampleRate * 0.002));
            const auto first = centre - radius;
            const auto around = src->readRange (first, radius * 2 + 1);
            const int snapped = audioedit::nearestZeroCrossing (
                around, 0, radius, radius);
            return juce::jlimit (
                0.0, 1.0, (double) (first + snapped) / (double) n);
        }

        double start01() const { return srcLenSec > 0 ? model.clipOffsetSeconds (clip) / srcLenSec : 0.0; }
        double end01() const
        {
            if (srcLenSec <= 0.0) return 1.0;
            const auto map = model.clipWarpMap (clip, sourceTree());
            return (model.clipOffsetSeconds (clip) + map.sourceSpanSeconds) / srcLenSec;
        }

        void setWindow (double s01, double e01)
        {
            if (e01 <= s01 || srcLenSec <= 0.0)
                return;
            model.undo.beginNewTransaction ("Trim clip");
            const double sourceStart = s01 * srcLenSec;
            const double sourceEnd = e01 * srcLenSec;
            const auto source = sourceTree();
            const double stretch = ProjectModel::getClipStretchRatio (clip);
            if (ProjectModel::getClipFollowTempo (clip))
            {
                const double bpm = clip.getProperty (ids::originalBpm, model.getBpm());
                const double beats = (ProjectModel::sourceBeatAtTime (source, sourceEnd, bpm)
                                    - ProjectModel::sourceBeatAtTime (source, sourceStart, bpm)) * stretch;
                const double startQ = (double) clip.getProperty (ids::start, 0.0);
                model.setClipLengthSeconds (clip,
                    model.tempoMap().secondsBetween (startQ, startQ + beats), &model.undo);
            }
            else
                model.setClipLengthSeconds (clip, (sourceEnd - sourceStart) * stretch, &model.undo);
            model.setClipOffsetSeconds (clip, sourceStart, &model.undo);
        }

        // Offline destructive processes (each bakes a new source, undoable).
        // Fixed-length ops honour the waveform SELECTION when one exists.
        void showProcessMenu()
        {
            double a01, b01;
            const bool sel = selectionInRegion (a01, b01);
            const juce::String suffix = sel ? " (selection)" : "";

            juce::PopupMenu m;
            m.addItem (1, "Reverse" + suffix);
            m.addItem (2, "Normalize (peak -0.3 dB)" + suffix);
            m.addItem (3, "Normalize to...");
            m.addSeparator();
            m.addItem (4, "Remove DC offset");
            m.addItem (5, "Invert phase" + suffix);
            m.addItem (6, "Trim silence...");
            m.addItem (10, "Silence selection", sel);
            m.addSeparator();
            m.addItem (7, "Reduce noise...");
            m.addItem (8, "De-click...");
            m.addItem (9, "De-clip (rebuild peaks)");
            m.addSeparator();
            const bool canRenderSelection = sel && ! ProjectModel::getClipLooping (clip)
                                               && ! ProjectModel::getClipMuted (clip);
            m.addItem (11, "Render selected region in place", canRenderSelection);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&processBtn),
                [this] (int r)
                {
                    if      (r == 1) bake ("rev", selectionAware ([] (auto b, double) { audioedit::reverse (b);     return b; }));
                    else if (r == 2) bake ("norm",selectionAware ([] (auto b, double) { audioedit::normalize (b);   return b; }));
                    else if (r == 3) showNormalizeToMenu();
                    else if (r == 4) bake ("dc",  [] (auto b, double) { audioedit::removeDcOffset (b); return b; });
                    else if (r == 5) bake ("inv", selectionAware ([] (auto b, double) { audioedit::invertPhase (b); return b; }));
                    else if (r == 6) showTrimSilenceMenu();
                    else if (r == 10) bake ("mute", selectionAware ([] (auto b, double)
                                          { audioedit::silence (b, 0, b.getNumSamples()); return b; }));
                    else if (r == 7) showNoiseMenu();
                    else if (r == 8) showDeClickMenu();
                    else if (r == 9) bake ("declip", [] (auto b, double) { audioedit::deClip (b); return b; }, true);
                    else if (r == 11) renderSelectedRegionInPlace();
                });
        }

        void showDeClickMenu()
        {
            juce::PopupMenu m;
            m.addItem (1, "Light"); m.addItem (2, "Medium"); m.addItem (3, "Strong");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&processBtn),
                [this] (int r)
                {
                    const float s = r == 1 ? 8.0f : r == 2 ? 5.0f : r == 3 ? 3.0f : 0.0f;   // lower = more aggressive
                    if (r >= 1 && r <= 3)
                        bake ("declick", [s] (auto b, double) { audioedit::deClick (b, s); return b; }, true);
                });
        }

        // Profile-based noise reduction (spectral subtraction). Three ways in:
        //   auto      — learn the noise print from the clip's quietest stretch
        //   learn-sel — learn it from the SELECTED range (select a noise-only
        //               gap first — the pro workflow) and clean the whole clip
        //   sel-only  — auto-learn, but clean ONLY inside the selection
        void showNoiseMenu()
        {
            // Map the waveform selection (source fractions) into the clip
            // region the bake will extract (0..1 of the region).
            double sA = 0.0, sB = 0.0;
            const bool sel = selectionInRegion (sA, sB);

            juce::PopupMenu m;
            m.addSectionHeader ("Learn automatically (quietest stretch)");
            m.addItem (1, "Gentle");
            m.addItem (2, "Medium");
            m.addItem (3, "Strong");
            m.addSeparator();
            m.addSectionHeader ("Learn noise from selection, clean whole clip");
            m.addItem (4, "Gentle", sel);
            m.addItem (5, "Medium", sel);
            m.addItem (6, "Strong", sel);
            m.addSeparator();
            m.addSectionHeader ("Clean the selection only (auto-learned)");
            m.addItem (7, "Gentle", sel);
            m.addItem (8, "Medium", sel);
            m.addItem (9, "Strong", sel);
            m.addSeparator();
            m.addItem (10, "Preview result (auto, Medium)");
            m.addItem (11, "Preview result (from selection, Medium)", sel);

            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&processBtn),
                [this, sA, sB] (int r)
                {
                    if (r < 1 || r > 11)
                        return;
                    // 10/11 = PREVIEW: same processing, auditioned instead of baked.
                    const bool preview = r >= 10;
                    const int   mode = preview ? (r == 11 ? 1 : 0) : (r - 1) / 3;
                    const int   step = preview ? 1 : (r - 1) % 3;
                    const float amt  = step == 0 ? 0.8f : step == 1 ? 1.3f : 2.0f;

                    audioedit::NoiseReductionOperation fn { mode, amt, sA, sB };
                    const auto loaded = loadCurrentSource ("Preparing noise reduction");
                    if (loaded == nullptr) return;
                    const double count = model.clipLengthSeconds (clip) * loaded->sampleRate;
                    const auto error = ! std::isfinite (count) || count < 0.0
                        || count > std::numeric_limits<int>::max()
                        ? juce::String ("The clip is too large for offline noise reduction.")
                        : fn.error ((int) count, loaded->sampleRate);
                    if (error.isNotEmpty())
                    {
                        if (onStatus) onStatus (error);
                        return;
                    }

                    if (preview) previewProcessed (fn);
                    else         bake ("denoise", fn, true);
                });
        }

        void showTrimSilenceMenu()
        {
            juce::PopupMenu m;
            m.addItem (1, "Threshold -40 dB"); m.addItem (2, "-50 dB");
            m.addItem (3, "-60 dB");           m.addItem (4, "-70 dB");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&processBtn),
                [this] (int r)
                {
                    const float t = r == 1 ? -40.0f : r == 2 ? -50.0f : r == 3 ? -60.0f : r == 4 ? -70.0f : 0.0f;
                    if (r >= 1 && r <= 4)
                        bake ("trim", [t] (auto b, double) { return audioedit::trimSilence (b, t); });
                });
        }

        void showNormalizeToMenu()
        {
            juce::PopupMenu m;
            m.addItem (1, "-0.1 dB"); m.addItem (2, "-0.3 dB"); m.addItem (3, "-1 dB");
            m.addItem (4, "-3 dB");   m.addItem (5, "-6 dB");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&processBtn),
                [this] (int r)
                {
                    const float t = r == 1 ? -0.1f : r == 2 ? -0.3f : r == 3 ? -1.0f
                                  : r == 4 ? -3.0f : r == 5 ? -6.0f : 0.0f;
                    if (r >= 1 && r <= 5)
                        bake ("norm", [t] (auto b, double) { audioedit::normalize (b, t); return b; });
                });
        }

        void showGainMenu()
        {
            juce::PopupMenu m;
            m.addItem (1, "-3 dB"); m.addItem (2, "-1 dB"); m.addItem (3, "+1 dB"); m.addItem (4, "+3 dB");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&gainBtn),
                [this] (int r)
                {
                    if (r == 1) nudgeGain (-3.0f); else if (r == 2) nudgeGain (-1.0f);
                    else if (r == 3) nudgeGain (1.0f); else if (r == 4) nudgeGain (3.0f);
                });
        }

        void showFadeMenu()
        {
            juce::PopupMenu m;
            m.addItem (1, "Fade in"); m.addItem (2, "Fade out"); m.addItem (3, "Clear fades");
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fadeBtn),
                [this] (int r)
                {
                    if (r == 1)      toggleFade (true);
                    else if (r == 2) toggleFade (false);
                    else if (r == 3)
                    {
                        model.undo.beginNewTransaction ("Clear fades");
                        model.setClipFadeInSeconds  (clip, 0.0, &model.undo);
                        model.setClipFadeOutSeconds (clip, 0.0, &model.undo);
                        refresh();
                    }
                });
        }

        void showStretchMenu()
        {
            const double cur = model.getClipStretchRatio (clip);
            const int currentMode = ProjectModel::getClipStretchMode (clip);
            juce::PopupMenu m;
            m.addSectionHeader ("Algorithm");
            const juce::String modeLabels[] = { juce::String::fromUTF8 ("Poly — balanced/full mix"), juce::String::fromUTF8 ("Beats — drums/transients"),
                                         juce::String::fromUTF8 ("Texture — pads/ambience"), juce::String::fromUTF8 ("Tape — varispeed") };
            for (int mode = 0; mode < 4; ++mode)
                m.addItem (20 + mode, modeLabels[mode], true, currentMode == mode);
            m.addSeparator();
            m.addSectionHeader ("Length");
            m.addItem (1, "Half length (0.5x)");
            m.addItem (2, "0.75x");
            m.addItem (3, "1.5x");
            m.addItem (4, "Double length (2x)");
            m.addSeparator();
            // Enabled only when the clip is actually stretched. Shows the current
            // ratio so it's clear what "original" undoes.
            m.addItem (5, "Reset to original"
                             + (std::abs (cur - 1.0) > 1.0e-6
                                    ? " (now " + juce::String (cur, 2).trimCharactersAtEnd ("0")
                                                     .trimCharactersAtEnd (".") + "x)"
                                    : juce::String()),
                       std::abs (cur - 1.0) > 1.0e-6);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&stretchBtn),
                [this] (int r)
                {
                    if (r >= 20 && r <= 23)
                    {
                        model.undo.beginNewTransaction ("Change stretch algorithm");
                        model.setClipStretchMode (clip, r - 20);
                        refresh();
                        return;
                    }
                    if (r == 5)   // undo all accumulated manual stretch -> 1.0x
                    {
                        const double c = model.getClipStretchRatio (clip);
                        if (std::abs (c - 1.0) > 1.0e-6)
                        {
                            model.undo.beginNewTransaction ("Reset stretch");
                            model.setClipLengthSeconds (clip,
                                model.clipLengthSeconds (clip) / c, &model.undo);
                            model.setClipStretchRatio (clip, 1.0);
                        }
                        return;
                    }

                    const double f = r == 1 ? 0.5 : r == 2 ? 0.75 : r == 3 ? 1.5 : r == 4 ? 2.0 : 0.0;
                    if (f <= 0.0)
                        return;
                    // Non-destructive: grow the clip's wall length by f and bump its
                    // stretch ratio by f (same source content, pitch-preserved). The
                    // engine bakes it via Signalsmith on settle.
                    model.undo.beginNewTransaction ("Stretch clip");
                    model.setClipLengthSeconds (clip, model.clipLengthSeconds (clip) * f, &model.undo);
                    model.setClipStretchRatio  (clip, model.getClipStretchRatio (clip) * f);
                });
        }

        juce::ValueTree sourceTree() const
        {
            return model.getSourceById (clip[ids::contentRef].toString());
        }

        void addWarpMarkerAt (double sourceSeconds)
        {
            if (srcLenSec <= 0.0) return;
            auto source = sourceTree();
            const double bpm = ProjectModel::getSourceWarpBpm (
                source, (double) clip.getProperty (ids::originalBpm, model.getBpm()));
            const double naturalBeat = sourceSeconds * bpm / 60.0;
            const double beat = std::round (naturalBeat * 4.0) / 4.0;   // nearest 1/16 note
            if (beat <= 0.0) return;
            model.undo.beginNewTransaction ("Add warp marker");
            model.addWarpMarker (source, sourceSeconds, beat, bpm);
            refreshWarpOverlay();
        }

        void showWarpMenu()
        {
            const auto count = (int) ProjectModel::getWarpMarkers (sourceTree()).size();
            juce::PopupMenu m;
            m.addSectionHeader (juce::String (count) + (count == 1 ? " marker" : " markers"));
            m.addItem (1, "Add at selection start", wave.hasSelection());
            m.addItem (2, "Detect transients and align to 1/16 grid");
            m.addSeparator();
            m.addItem (3, "Clear all markers", count > 0);
            m.addSeparator();
            m.addItem (4, "Double-click waveform to add", false);
            m.addItem (5, juce::String::fromUTF8 ("Drag marker to move · right-click to remove"), false);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&warpBtn),
                [this] (int result)
                {
                    if (result == 1)
                        addWarpMarkerAt (wave.getSelStart01() * srcLenSec);
                    else if (result == 2)
                        detectWarpMarkers();
                    else if (result == 3)
                    {
                        model.undo.beginNewTransaction ("Clear warp markers");
                        model.clearWarpMarkers (sourceTree());
                        refreshWarpOverlay();
                    }
                });
        }

        void detectWarpMarkers()
        {
            auto source = sourceTree();
            auto loaded = loadCurrentSource ("Preparing transient detection");
            if (loaded == nullptr || loaded->sampleRate <= 0.0) return;

            const double rate = loaded->sampleRate;
            const double offset = model.clipOffsetSeconds (clip);
            const double stretch = ProjectModel::getClipStretchRatio (clip);
            const double baseBpm = ProjectModel::getSourceWarpBpm (
                source, (double) clip.getProperty (ids::originalBpm, model.getBpm()));
            const double firstBeat = ProjectModel::sourceBeatAtTime (source, offset, baseBpm);
            const double lastBeat = firstBeat
                + (double) clip.getProperty (ids::length, 0.0) / juce::jmax (0.1, stretch);
            const double end = juce::jmin (srcLenSec,
                ProjectModel::sourceTimeAtBeat (source, lastBeat, baseBpm));
            const int count = juce::jmax (0, (int) std::llround ((end - offset) * rate));
            if (count < 1024) return;
            const auto buffer = loaded->readRange ((juce::int64) std::llround (offset * rate), count);

            constexpr int window = 512;
            std::vector<float> envelope;
            for (int start = 0; start < buffer.getNumSamples(); start += window)
            {
                const int n = juce::jmin (window, buffer.getNumSamples() - start);
                float energy = 0.0f;
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    for (int i = 0; i < n; ++i)
                    {
                        const float v = buffer.getSample (ch, start + i);
                        energy += v * v;
                    }
                envelope.push_back (std::sqrt (energy / (float) juce::jmax (
                    1, n * buffer.getNumChannels())));
            }

            model.undo.beginNewTransaction ("Detect warp markers");
            double lastTime = -1.0;
            int added = 0;
            for (size_t i = 1; i < envelope.size() && added < 256; ++i)
                if (envelope[i] > 0.04f && envelope[i] > envelope[i - 1] * 1.6f)
                {
                    const double sourceTime = offset + (double) (i * window) / rate;
                    if (sourceTime - lastTime < 0.06) continue;
                    const double naturalBeat = sourceTime * baseBpm / 60.0;
                    const double gridBeat = std::round (naturalBeat * 4.0) / 4.0;
                    if (model.addWarpMarker (source, sourceTime, gridBeat, baseBpm).isValid())
                    { lastTime = sourceTime; ++added; }
                }
            refreshWarpOverlay();
        }

        void showPitchMenu()
        {
            juce::PopupMenu m, preserve, natural;
            for (int s : { -12, -7, -5, -2, 2, 5, 7, 12 })
            {
                const auto label = (s > 0 ? "+" : "") + juce::String (s) + " st";
                preserve.addItem (1000 + s + 24, label);
                natural.addItem  (1100 + s + 24, label);
            }
            m.addSubMenu ("Preserve formants (vocal)", preserve);
            m.addSubMenu ("Natural formants (creative)", natural);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&pitchBtn),
                [this] (int r)
                {
                    if ((r >= 1000 && r < 1050) || (r >= 1100 && r < 1150))
                    {
                        const bool preserveFormants = r < 1100;
                        const double semis = r - (preserveFormants ? 1000 : 1100) - 24;
                        bake (preserveFormants ? "pitch_formant" : "pitch",
                              [semis, preserveFormants] (auto b, double rate)
                              { return dsp::renderPitchShift (b, rate, semis, preserveFormants); }, true);
                    }
                });
        }

        void nudgeGain (float dB)
        {
            const float g = juce::Decibels::decibelsToGain (
                juce::jlimit (-24.0f, 24.0f,
                    ProjectModel::getClipGainDb (clip) + dB));
            model.undo.beginNewTransaction ("Clip gain");
            clip.setProperty (ids::gain, g, &model.undo);
            refresh();
        }

        void toggleFade (bool fadeIn)
        {
            const double len = model.clipLengthSeconds (clip);
            const double cur = fadeIn ? model.clipFadeInSeconds (clip)
                                      : model.clipFadeOutSeconds (clip);
            model.undo.beginNewTransaction ("Clip fade");
            const double next = cur > 0.0 ? 0.0 : juce::jmin (0.25, len * 0.25);
            if (fadeIn) model.setClipFadeInSeconds  (clip, next, &model.undo);
            else        model.setClipFadeOutSeconds (clip, next, &model.undo);
            refresh();
        }

        juce::File sourceFile() const
        {
            return juce::File (model.getSourceById (clip[ids::contentRef])[ids::file].toString());
        }

        std::shared_ptr<const LoadedSample> loadCurrentSource (const juce::String& title)
        {
            const auto source = sourceTree();
            if (! source.isValid() || source[ids::type].toString() != "audio")
                return nullptr;
            const auto sourceId = source[ids::id].toString();
            if (auto cached = samples.getIfLoaded (sourceId))
                return cached;
            if (sourceLoader == nullptr)
                return nullptr;
            return sourceLoader (sourceId,
                                 juce::File (source[ids::file].toString()),
                                 title);
        }

        // The waveform selection mapped into the clip REGION as 0..1 fractions;
        // false when there's no usable selection.
        bool selectionInRegion (double& a01, double& b01) const
        {
            if (! wave.hasSelection())
                return false;
            const double offset = model.clipOffsetSeconds (clip);
            const double span = model.clipLengthSeconds (clip);
            if (span <= 0.0 || srcLenSec <= 0.0) return false;
            a01 = juce::jlimit (0.0, 1.0,
                outputTimeForSourceOffset (wave.getSelStart01() * srcLenSec - offset) / span);
            b01 = juce::jlimit (a01, 1.0,
                outputTimeForSourceOffset (wave.getSelEnd01() * srcLenSec - offset) / span);
            return b01 > a01;
        }

        // Wrap a FIXED-LENGTH op so it applies only inside the selection when
        // one exists (processed sub-range spliced back at the zero-cross-snapped
        // edges), else to the whole region.
        std::function<juce::AudioBuffer<float> (juce::AudioBuffer<float>, double)>
            selectionAware (std::function<juce::AudioBuffer<float> (juce::AudioBuffer<float>, double)> fn)
        {
            double a01 = 0.0, b01 = 0.0;
            if (! wave.hasSelection()) return fn;
            selectionInRegion (a01, b01);
            return clip_audio_edit::withinSelection (std::move (fn), a01, b01);
        }

        // ── Audition (engine preview voice) ───────────────────────────────────
        // Plays the selection when one exists, else the whole clip region.
        void toggleAudition()
        {
            if (auditioning)
            {
                if (onStopAudition) onStopAudition();
                auditioning = false;
                playBtn.setButtonText ("Play");
                return;
            }
            auto src = loadCurrentSource ("Preparing clip preview");
            if (src == nullptr || onAudition == nullptr)
                return;

            const double rate = src->sampleRate;
            const auto captured = clip_audio_edit::capture (model, clip);
            const auto safe = juce::Component::SafePointer<ClipEditor> (this);
            double first = 0.0, last = 1.0;
            if (wave.hasSelection() && ! selectionInRegion (first, last)) return;
            ClipAudioEditTask task (captured, src);
            task.runThread();
            if (safe == nullptr) return;
            if (! task.ok || ! clip_audio_edit::canCommit (model, clip, captured))
            {
                if (onStatus) onStatus (task.error.isNotEmpty() ? task.error
                    : "The clip changed during rendering; audition was cancelled.");
                return;
            }
            const int a = (int) (first * task.audio.getNumSamples());
            const int b = (int) (last * task.audio.getNumSamples());
            if (b <= a) return;
            auto ls = std::make_shared<LoadedSample>();
            ls->buffer = audioedit::extract (task.audio, a, b - a);
            ls->sampleRate = rate;
            ls->lengthSeconds = ls->buffer.getNumSamples() / rate;
            onAudition (ls);
            auditioning = true;
            playBtn.setButtonText ("Stop");
        }

        // Process the region with `op` on a background progress thread, then
        // AUDITION the result without baking a file — "preview before apply".
        void previewProcessed (std::function<juce::AudioBuffer<float> (juce::AudioBuffer<float>, double)> op)
        {
            auto src = loadCurrentSource ("Preparing processed preview");
            if (src == nullptr || onAudition == nullptr)
                return;

            const double rate = src->sampleRate;
            const auto captured = clip_audio_edit::capture (model, clip);
            const auto safe = juce::Component::SafePointer<ClipEditor> (this);
            ClipAudioEditTask task (captured, src, std::move (op));
            task.runThread();
            if (safe == nullptr) return;
            if (! task.ok || ! clip_audio_edit::canCommit (model, clip, captured))
            {
                if (onStatus) onStatus (task.error.isNotEmpty() ? task.error
                    : "The clip changed during rendering; preview was cancelled.");
                return;
            }
            auto ls = std::make_shared<LoadedSample>();
            ls->buffer = std::move (task.audio);
            ls->sampleRate = rate;
            ls->lengthSeconds = ls->buffer.getNumSamples() / rate;
            onAudition (ls);
            auditioning = true;
            playBtn.setButtonText ("Stop");
        }

        // Every edit can now need vocal/elastic rendering or streaming reads,
        // even for a cheap operation. Keep all source work off the UI thread.
        void bake (const juce::String& tag, ClipAudioEditTask::Operation op,
                   bool /*heavy*/ = false)
        {
            auto src = loadCurrentSource ("Preparing clip audio");
            if (src == nullptr) return;
            const auto captured = clip_audio_edit::capture (model, clip);
            const double rate = src->sampleRate;
            const auto dir = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                .getChildFile ("Dish Soap Edits");
            const auto out = dir.getNonexistentChildFile (
                juce::File::createLegalFileName (clip[ids::name].toString() + "_" + tag), ".wav");
            const auto safe = juce::Component::SafePointer<ClipEditor> (this);
            ClipAudioEditTask task (captured, src, std::move (op), out);
            task.runThread();
            if (safe == nullptr) { out.deleteFile(); return; }
            if (! task.ok)
            {
                if (onStatus) onStatus (task.error);
                return;
            }
            const auto newId = clip_audio_edit::commit (model, clip, captured, out,
                task.audio.getNumSamples() / rate, "Edit clip audio");
            if (newId.isEmpty())
            {
                out.deleteFile();
                if (onStatus) onStatus ("The clip changed during processing; no edit was applied.");
                return;
            }
            wave.clearSelection();
            refresh();
            if (onStatus) onStatus ("Clip audio processed, including vocal/elastic timing. Undo restores the original edits.");
        }

        // Commit only the selected middle of a clip. The render contains the
        // clip-level sound (elastic timing, trim gain, fades and local gain/pan
        // envelopes) but deliberately excludes track inserts/fader/routing so
        // placing it back on the same track cannot double-process anything.
        void renderSelectedRegionInPlace()
        {
            if (! wave.hasSelection() || srcLenSec <= 0.0
                || ProjectModel::getClipLooping (clip) || ProjectModel::getClipMuted (clip))
                return;

            auto source = sourceTree();
            auto loaded = loadCurrentSource ("Preparing selected-region render");
            if (! source.isValid() || loaded == nullptr || loaded->sampleRate <= 0.0)
                return;

            const auto map = model.clipWarpMap (clip, source);
            if (map.points.size() < 2 || map.sourceSpanSeconds <= 0.0
                || map.outputSpanSeconds <= 0.0)
                return;

            const double sourceOffset = model.clipOffsetSeconds (clip);
            const double selectedSourceA = juce::jlimit (
                0.0, map.sourceSpanSeconds,
                wave.getSelStart01() * srcLenSec - sourceOffset);
            const double selectedSourceB = juce::jlimit (
                selectedSourceA, map.sourceSpanSeconds,
                wave.getSelEnd01() * srcLenSec - sourceOffset);
            const double outputA = outputTimeForSourceOffset (selectedSourceA);
            const double outputB = outputTimeForSourceOffset (selectedSourceB);
            if (outputB - outputA < 1.0e-4)
                return;

            const auto captured = clip_audio_edit::capture (model, clip);
            // Splitting a vocal-edited source also requires remapping the
            // neighbouring edits. Until that is supported, fail before writing.
            if (clip.getChildWithName (ids::VocalPitchEdits).isValid()
                || clip.getChildWithName (ids::VocalNoteStructure).isValid())
            {
                if (onStatus) onStatus ("Use whole-clip processing or Ext Edit to print vocal corrections before rendering a selected region.");
                return;
            }

            std::vector<automation::Point> gainEnvelope, panEnvelope;
            for (auto point : ProjectModel::getClipLane (clip, ids::gainDb.toString()))
                gainEnvelope.push_back ({ model.clipAutomationPointSeconds (clip, point),
                                          (float) point.getProperty (ids::value, 0.0f),
                                          (float) point.getProperty (ids::curve, 0.0f) });
            for (auto point : ProjectModel::getClipLane (clip, ids::pan.toString()))
                panEnvelope.push_back ({ model.clipAutomationPointSeconds (clip, point),
                                         (float) point.getProperty (ids::value, 0.0f),
                                         (float) point.getProperty (ids::curve, 0.0f) });

            const float staticGain = (float) clip.getProperty (ids::gain, 1.0f);
            const double fadeIn = model.clipFadeInSeconds (clip);
            const double fadeOut = model.clipFadeOutSeconds (clip);
            const int fadeCurve = (int) clip.getProperty (ids::fadeCurve, 1);
            const auto outputDir = juce::File::getSpecialLocation (juce::File::userMusicDirectory)
                .getChildFile ("Dish Soap Edits");
            const auto outputFile = outputDir.getNonexistentChildFile (
                juce::File::createLegalFileName (clip[ids::name].toString() + "_region_render"), ".wav");
            const auto safe = juce::Component::SafePointer<ClipEditor> (this);
            ClipAudioEditTask task (captured, loaded,
                [outputA, outputB, staticGain, fadeIn, fadeOut, fadeCurve,
                 fullLength = map.outputSpanSeconds,
                 gainAuto = std::move (gainEnvelope), panAuto = std::move (panEnvelope)]
                (juce::AudioBuffer<float> audio, double sampleRate)
                {
                    return cliprender::applyAndExtract (std::move (audio), sampleRate,
                        outputA, outputB, staticGain, fadeIn, fadeOut, fadeCurve,
                        fullLength, gainAuto, panAuto);
                }, outputFile);
            task.runThread();
            if (safe == nullptr) { outputFile.deleteFile(); return; }
            if (! task.ok || ! clip_audio_edit::canCommit (model, clip, captured))
            {
                outputFile.deleteFile();
                if (onStatus) onStatus (task.error.isNotEmpty() ? task.error
                    : "The clip changed before the selected render could be placed.");
                return;
            }

            model.undo.beginNewTransaction ("Render selected clip region");
            auto renderedClip = model.replaceClipRegionWithRender (
                clip, outputFile, outputA, outputB);
            if (! renderedClip.isValid())
            {
                outputFile.deleteFile();
                if (onStatus) onStatus ("The clip changed before the selected render could be placed.");
                return;
            }

            clip = renderedClip;
            wave.clearSelection();
            refresh();
            juce::AccessibilityHandler::postAnnouncement (
                "Selected clip region rendered in place",
                juce::AccessibilityHandler::AnnouncementPriority::medium);
            if (onStatus)
                onStatus ("Rendered the selected region in place; clip processing is committed (Undo to restore).");
        }

        // ── Beat-chop / slice (non-destructive: N clips over the same source) ──
        void showSliceMenu()
        {
            juce::PopupMenu m;
            m.addItem (41, "Chop into samples...", onChopToSamples != nullptr);
            m.addSeparator();
            juce::PopupMenu timeline, newTracks, sampler, grooveMenu;
            timeline.addItem (1, "By transient");
            timeline.addItem (2, "1/4 notes");
            timeline.addItem (3, "1/8 notes");
            timeline.addItem (4, "1/16 notes");
            newTracks.addItem (21, "By transient");
            newTracks.addItem (22, "1/4 notes");
            newTracks.addItem (23, "1/8 notes");
            newTracks.addItem (24, "1/16 notes");
            sampler.addItem (11, "By transient");
            sampler.addItem (12, "1/4 notes");
            sampler.addItem (13, "1/8 notes");
            sampler.addItem (14, "1/16 notes");
            grooveMenu.addItem (31, juce::String::fromUTF8 ("Transient feel · 1/8 grid"));
            grooveMenu.addItem (32, juce::String::fromUTF8 ("Transient feel · 1/16 grid"));
            m.addSubMenu ("Slice on current track", timeline);
            m.addSubMenu ("Distribute to new tracks", newTracks);
            m.addSubMenu ("Send to sampler", sampler, onSendToSampler != nullptr);
            m.addSubMenu ("Save project groove", grooveMenu, onExtractGroove != nullptr);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&sliceBtn),
                [this] (int r)
                {
                    if (r == 1)      sliceByTransient();
                    else if (r == 2) sliceByDivision (1.0);
                    else if (r == 3) sliceByDivision (0.5);
                    else if (r == 4) sliceByDivision (0.25);
                    else if (r == 11) sendToSampler (transientBounds());
                    else if (r == 12) sendToSampler (divisionBounds (1.0));
                    else if (r == 13) sendToSampler (divisionBounds (0.5));
                    else if (r == 14) sendToSampler (divisionBounds (0.25));
                    else if (r == 21) sliceToNewTracks (transientBounds());
                    else if (r == 22) sliceToNewTracks (divisionBounds (1.0));
                    else if (r == 23) sliceToNewTracks (divisionBounds (0.5));
                    else if (r == 24) sliceToNewTracks (divisionBounds (0.25));
                    else if (r == 31) saveGroove (transientBounds(), 0.5);
                    else if (r == 32) saveGroove (transientBounds(), 0.25);
                    else if (r == 41 && onChopToSamples) onChopToSamples();
                });
        }

        std::vector<double> divisionBounds (double beatsPerSlice) const
        {
            const double sliceLen = beatsPerSlice * 60.0 / juce::jmax (20.0, model.getBpm());
            const double clipLen  = model.clipLengthSeconds (clip);
            std::vector<double> bounds;
            for (double t = sliceLen; t < clipLen - 0.01; t += sliceLen)
                bounds.push_back (t);
            return bounds;
        }

        void sliceByDivision (double beatsPerSlice) { slice (divisionBounds (beatsPerSlice)); }

        std::vector<double> transientBounds()
        {
            auto src = loadCurrentSource ("Preparing transient detection");
            if (src == nullptr) return {};

            const double rate = src->sampleRate;
            const auto startInSource = (juce::int64) std::llround (
                model.clipOffsetSeconds (clip) * rate);
            const auto warpMap = model.clipWarpMap (clip, sourceTree());
            const double loopSec = model.clipLoopLengthSeconds (clip);
            const double clipLen = model.clipLengthSeconds (clip);
            const double sourceSpan = loopSec > 1.0e-9 && loopSec < clipLen
                ? juce::jmax (0.0, model.clipSourceOffsetAtOutput (clip, loopSec - 1.0e-6)
                                       - model.clipOffsetSeconds (clip))
                : (warpMap.sourceSpanSeconds > 0.0 ? warpMap.sourceSpanSeconds : clipLen);
            const int wanted = (int) juce::jlimit<juce::int64> (
                0, std::numeric_limits<int>::max(),
                (juce::int64) std::llround (sourceSpan * rate));
            const auto buf = src->readRange (startInSource, wanted);
            const int start = 0;
            const int end = buf.getNumSamples();

            // Short-window RMS envelope, then mark rising edges as onsets.
            const int win = 512;
            std::vector<float> env;
            for (int i = start; i < end; i += win)
            {
                const int n = juce::jmin (win, end - i);
                float e = 0.0f;
                for (int ch = 0; ch < buf.getNumChannels(); ++ch)
                    for (int j = 0; j < n; ++j) { const float v = buf.getSample (ch, i + j); e += v * v; }
                env.push_back (std::sqrt (e / (float) juce::jmax (1, n * buf.getNumChannels())));
            }

            std::vector<double> bounds;
            double last = -1.0;
            if (! env.empty() && env.front() > 0.04f)
            {
                bounds.push_back (0.0);
                last = 0.0;
            }
            for (size_t k = 1; k < env.size(); ++k)
                if (env[k] > 0.04f && env[k] > env[k - 1] * 1.6f)
                {
                    const double sourceTime = (double) (k * (size_t) win) / rate;
                    const double outputTime = outputTimeForSourceOffset (sourceTime);
                    if (outputTime - last > 0.06)
                    {
                        bounds.push_back (outputTime);
                        last = outputTime;
                    }
                }
            return bounds;
        }

        double outputTimeForSourceOffset (double sourceSecondsIntoClip) const
        {
            const auto map = model.clipWarpMap (clip, sourceTree());
            const double sourceTime = juce::jlimit (
                0.0, map.sourceSpanSeconds, sourceSecondsIntoClip);
            for (size_t i = 0; i + 1 < map.points.size(); ++i)
                if (sourceTime <= map.points[i + 1].sourceSeconds)
                {
                    const double span = map.points[i + 1].sourceSeconds
                                      - map.points[i].sourceSeconds;
                    const double fraction = span > 1.0e-9
                        ? (sourceTime - map.points[i].sourceSeconds) / span : 0.0;
                    return map.points[i].outputSeconds
                         + fraction * (map.points[i + 1].outputSeconds
                                     - map.points[i].outputSeconds);
                }
            return map.outputSpanSeconds;
        }

        void sliceByTransient() { slice (transientBounds()); }

        void sendToSampler (std::vector<double> bounds)
        {
            if (onSendToSampler)
                onSendToSampler (std::move (bounds));
        }

        void saveGroove (std::vector<double> bounds, double stepBeats)
        {
            if (onExtractGroove)
                onExtractGroove (std::move (bounds), stepBeats);
        }

        void sliceToNewTracks (std::vector<double> boundsInClip)
        {
            constexpr int maxTrackSlices = 64;
            const auto plan = sliceplan::make (model.clipLengthSeconds (clip),
                                               std::move (boundsInClip),
                                               -1, maxTrackSlices);
            if (plan.tooMany)
            {
                juce::AlertWindow::showMessageBoxAsync (
                    juce::MessageBoxIconType::WarningIcon, "Too many slice tracks",
                    "Trim the clip or choose a coarser division before distributing it "
                    "(limit " + juce::String (maxTrackSlices) + " tracks).");
                return;
            }
            if (plan.segments.size() < 2)
            {
                juce::AlertWindow::showMessageBoxAsync (
                    juce::MessageBoxIconType::InfoIcon, "No slices found",
                    "No usable cut points were found. Try a beat division instead.");
                return;
            }

            const auto tracks = model.sliceAudioClipToNewTracks (clip, plan.segments);
            if (tracks.size() >= 2)
            {
                juce::AccessibilityHandler::postAnnouncement (
                    juce::String (tracks.size()) + " audio slices distributed to new tracks",
                    juce::AccessibilityHandler::AnnouncementPriority::medium);
                closeSelf();
            }
        }

        void slice (std::vector<double> boundsInClip)
        {
            auto track = clip.getParent().getParent();
            const double clipStart = model.clipStartSeconds (clip);
            const double clipLen   = model.clipLengthSeconds (clip);
            const auto   sourceId  = clip[ids::contentRef].toString();
            const auto   baseName  = clip[ids::name].toString();

            // Guard against an avalanche of clips (e.g. 1/16 on a 4-minute song),
            // which used to hang/crash building thousands of clips + voices.
            constexpr int kMaxSlices = 256;
            const auto plan = sliceplan::make (clipLen, std::move (boundsInClip),
                                               -1, kMaxSlices);
            if (plan.tooMany)
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                    "Too many slices",
                    "Choose a coarser division or trim the clip first (limit "
                    + juce::String (kMaxSlices) + ").");
                return;
            }
            if (plan.segments.size() < 2) return;   // nothing to cut

            // Add the slices first (so the shared Source stays referenced), then
            // remove the original clip.
            model.undo.beginNewTransaction ("Slice clip");
            for (size_t i = 0; i < plan.segments.size(); ++i)
            {
                const auto& part = plan.segments[i];
                auto seg = model.addClip (track, sourceId,
                                          clipStart + part.startSeconds,
                                          part.lengthSeconds,
                                          baseName + " " + juce::String ((int) i + 1));
                model.setClipOffsetSeconds (seg,
                    model.clipSourceOffsetAtOutput (clip, part.startSeconds), &model.undo);
                for (const auto* property : { &ids::originalBpm, &ids::followTempo,
                                              &ids::stretchRatio, &ids::stretchMode })
                    if (clip.hasProperty (*property))
                        seg.setProperty (*property, clip[*property], &model.undo);
            }
            model.removeClip (clip);
            closeSelf();
        }

        void closeSelf()
        {
            if (auto* fw = findParentComponentOfClass<FloatingWindow>())
            {
                juce::Component::SafePointer<FloatingWindow> sp (fw);
                juce::MessageManager::callAsync ([sp]() mutable
                    { if (sp != nullptr && sp->onClose) sp->onClose(); });
            }
        }

        void refresh()
        {
            auto src = loadCurrentSource ("Opening audio clip");
            if (src != nullptr)
            {
                srcLenSec = src->lengthSeconds;
                // A long recording gets a peak-preserving overview capped at
                // ~2 MB/channel. Building it is an explicit editor action; it
                // never makes project opening or playback decode the full file.
                double overviewRate = src->sampleRate;
                auto overview = src->makeOverview (262144, overviewRate);
                auto shared = std::make_shared<juce::AudioBuffer<float>> (
                    std::move (overview));
                wave.setSample (shared);
                wave.setCaptionSampleRate (overviewRate);   // "sel 1.23s" readout
            }
            wave.setMarkers (start01(), end01(), 0.0f, 0.0f, 1.0f);
            refreshWarpOverlay();

            const bool follow = ProjectModel::getClipFollowTempo (clip);
            followBtn.setToggleState (follow, juce::dontSendNotification);
            followBtn.setButtonText (follow ? "Follow BPM" : "Pinned");
            const auto stretchMode = dsp::stretchModeFromIndex (ProjectModel::getClipStretchMode (clip));
            stretchBtn.setTooltip (juce::String (dsp::stretchModeName (stretchMode))
                                   + " stretch algorithm; choose mode or change clip length");

            const float gDb = ProjectModel::getClipGainDb (clip);
            info.setText (clip[ids::name].toString()
                          + "    " + juce::String (model.clipLengthSeconds (clip), 2) + " s"
                          + "    gain " + juce::String (gDb, 1) + " dB"
                          + "    stretch " + dsp::stretchModeName (stretchMode)
                          + "    warp " + juce::String ((int) ProjectModel::getWarpMarkers (
                                sourceTree()).size())
                          + (src != nullptr && src->isStreamed() ? "    streamed" : ""),
                          juce::dontSendNotification);
        }

        void refreshWarpOverlay()
        {
            std::vector<double> fractions;
            if (srcLenSec > 0.0)
                for (const auto& marker : ProjectModel::getWarpMarkers (sourceTree()))
                    fractions.push_back (marker.sourceSeconds / srcLenSec);
            wave.setWarpMarkers (std::move (fractions));
        }

        void valueTreePropertyChanged (juce::ValueTree& t, const juce::Identifier& property) override
        {
            if (t == clip && drag == false)   // reflect external edits
            {
                if (property == ids::contentRef || property == ids::stretchMode
                    || property == ids::stretchRatio || property == ids::followTempo
                    || property == ids::gain || property == ids::name)
                {
                    refresh();
                }
                else
                {
                    wave.setMarkers (start01(), end01(), 0.0f, 0.0f, 1.0f);
                }
            }
            else if (t.hasType (ids::WarpMarker) || property == ids::warpBpm)
                refreshWarpOverlay();
        }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree& child) override
        { if (child.hasType (ids::WarpMarker) || child.hasType (ids::WarpMarkers)) refreshWarpOverlay(); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree& child, int) override
        {
            if (clip.isValid() && (child == clip || ! clip.isAChildOf (model.state)))
            {
                clip = juce::ValueTree();
                closeSelf();
                return;
            }
            if (child.hasType (ids::WarpMarker) || child.hasType (ids::WarpMarkers))
                refreshWarpOverlay();
        }

        ProjectModel& model;
        SampleCache&  samples;
        juce::ValueTree clip;
        SourceLoader sourceLoader;
        double srcLenSec = 0.0;
        bool drag = false;

        WaveEditor wave;
        juce::TextButton zoomInBtn, zoomOutBtn;   // the waveform's zoom, for a pointer with no wheel
        juce::TextButton playBtn;   // audition selection/clip via the preview voice
        bool auditioning = false;
        juce::TextButton processBtn, gainBtn, fadeBtn, sliceBtn, stretchBtn,
            warpBtn, pitchBtn, vocalBtn, externalBtn;
        juce::TextButton followBtn;   // toggle: does this clip follow the project tempo?
        juce::TextButton zeroCrossBtn;   // toggle: snap trim edges to zero-crossings
        juce::Label info;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClipEditor)
    };
}
