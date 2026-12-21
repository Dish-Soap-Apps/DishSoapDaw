#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_utils/juce_audio_utils.h>   // AudioThumbnail for clip waveforms
#include <map>
#include <set>
#include <memory>
#include <optional>
#include "../model/ProjectModel.h"
#include "TimelineHeaderLayout.h"
#include "ShellButton.h"
#include "../model/FollowPlayhead.h"
#include "../model/TimeRangeSelection.h"
#include "../model/ArrangementSnap.h"
#include "../model/ChordTrack.h"
#include "../io/SampleCache.h"
#include "ShellDensity.h"

namespace dishsoap
{
    // The arrangement editor.
    //
    // Clip gestures (all undoable, one transaction per gesture):
    //   • drag a clip body  = move (snaps to the grid; Alt disables snap;
    //     drag vertically to another compatible audio/MIDI track to change lanes;
    //     drop onto the clip tray panel to stash it — the clip springs back)
    //   • Shift-drag a clip body = slip its content without moving its bounds
    //   • Shift-drag a shared clip edge = roll the edit point between both clips
    //   • drag an audio clip's horizontal gain line = adjust clip trim
    //   • drag near a clip edge = trim (left edge also slides contentOffset,
    //     so the audio stays anchored in time)
    //     extending an unlooped right edge makes its original span the loop unit;
    //     drag back inside that edge during the gesture to cancel
    //   • drag a top corner = fade-in / fade-out handle
    //   • double-click a clip = rename inline; right-click = clip menu
    //     (rename / duplicate copy / duplicate linked / stash / delete)
    //   • moving/trimming auto-applies crossfades on overlap
    //
    // Navigation: scroll wheel pans, ⌘/Ctrl+wheel zooms around the cursor.
    // Ruler: drag defines the purple transport loop; Shift-drag defines the
    // independent cyan edit range (Alt bypasses snap for either gesture).
    // Clips sharing a Source (clones) wear a link badge.
    //
    // Automation lanes: "A" toggles, clicking the lane name chooses parameters,
    // double-click adds/deletes breakpoints, drag moves them.
    //
        // Drag-and-drop target: browser audio files ("file:...") and launcher
    // cells ("lslot:<id>", Alt at drop = independent copy).
    class TimelineView : public juce::Component,
                         public juce::DragAndDropTarget,
                         public juce::FileDragAndDropTarget,
                         private juce::ValueTree::Listener,
                         private juce::ChangeListener,  // AudioThumbnail load updates
                         private juce::ScrollBar::Listener   // horizontal nav scrollbar
    {
    public:
        explicit TimelineView (ProjectModel& model);
        ~TimelineView() override;

        void paint (juce::Graphics&) override;
        void resized() override;   // positions the snap control
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

        // ── DragAndDropTarget (browser files, tray clips) ─────────────────────
        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDropped (const SourceDetails&) override;
        void itemDragMove (const SourceDetails&) override;   // drop line + lane highlight
        void itemDragExit (const SourceDetails&) override;

        // Native Finder/Explorer drops share the same snapped placement path.
        bool isInterestedInFileDrag (const juce::StringArray&) override;
        void fileDragEnter (const juce::StringArray&, int x, int y) override;
        void fileDragMove (const juce::StringArray&, int x, int y) override;
        void fileDragExit (const juce::StringArray&) override;
        void filesDropped (const juce::StringArray&, int x, int y) override;

        void setPlayheadSeconds (double);
        // A project load/new replaces every model child while keeping the root
        // ValueTree alive. Drop all document-owned handles before another input
        // gesture can act on detached clips, notes, automation or takes.
        void resetDocumentState();
        using FollowMode = follow_playhead::Mode;
        void setFollowMode (FollowMode mode, bool notify = false);
        FollowMode getFollowMode() const noexcept { return followMode; }

        // Live record feedback. Nothing on the arrangement used to say a punch
        // was in progress - the only sign was the Rec button lighting up, which
        // is the wrong end of the window from where the audio is landing.
        void setRecordSpan (bool active, double startSeconds)
        {
            if (recordActive == active && juce::approximatelyEqual (recordStart, startSeconds))
                return;
            recordActive = active;
            recordStart  = startSeconds;
            repaint();
        }
        int  getSelectedTrackIndex() const   { return selectedTrack; }
        void selectTrack (juce::ValueTree track, bool reveal = false);
        void showAutomationLane (juce::ValueTree track, const juce::String& param);
        // The live host supplies parameter names before any lane has been drawn.
        std::function<juce::AudioProcessor* (juce::String /*nodeId*/)> getPluginProcessor;
        juce::StringArray availableParamRefs (int trackIndex) const;
        juce::String paramDisplayName (const juce::String& ref) const;
        void deleteSelectedClip();
        void rippleDeleteSelectedClip();      // Shift+Delete
        void splitClipAtPlayhead();           // Cmd+E — splits the clip under the playhead

        // Confirm-then-delete a track. Public because the mixer routes its own
        // delete here, so both surfaces share one prompt and one undo name.
        void confirmDeleteTrack (juce::ValueTree track);

        // A paint()-based view is INVISIBLE to a screen reader unless it says
        // what it is - JUCE only auto-handles standard widgets. This does not
        // make the timeline navigable by keyboard (that is a bigger job), but
        // it does stop the arrangement being an unnamed hole in the window.
        std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
        {
            setTitle ("Arrangement timeline");
            setDescription ("Tracks, clips, and a project chord lane over time. "
                            "Double-click the chord lane to add harmony. Drag the ruler for the loop, "
                            "or Shift-drag it for an independent time selection. "
                            "Detected audio transients are magnetic snap targets. "
                            "Right-click for menus; see keyboard shortcuts for editing keys.");
            return std::make_unique<juce::AccessibilityHandler> (
                *this, juce::AccessibilityRole::group);
        }
        void stripSilence (juce::ValueTree clip);   // cut the quiet parts out of an audio clip

        // The dedicated time range when present, otherwise the span covered by
        // selected clips. Used by export, consolidate and zoom-to-selection.
        bool getSelectionSpan (double& fromSeconds, double& toSeconds) const;
        bool hasTimeRange() const noexcept { return timeRange.isValid(); }
        void clearTimeRange()
        {
            timeRange.clear();
            repaint();
        }
        juce::Array<juce::ValueTree> getSelectedClips() const;
        void selectOnlyClip (juce::ValueTree clip);
        void clearClipSelection()                              { selectOnlyClip ({}); }
        // The clip that commands act on when several are selected.
        juce::ValueTree primarySelectedClip() const            { return selectedClip; }

        // Clip commands. There is one definition of the clip menu and one place
        // that carries a command out, shared by the right-click menu, the
        // selection bar and the command palette. A command id is its menu
        // item's id; the ones other code names are listed here.
        enum ClipCommand { clipRename = 1, clipDuplicate = 2, clipClone = 3, clipAddToDumpster = 4,
                           clipDelete = 5, clipSplitAtPlayhead = 6, clipRippleDelete = 7,
                           clipMute = 30, clipLoopContents = 31 };
        juce::PopupMenu buildClipMenu (juce::ValueTree clip);
        void performClipCommand (int commandId, juce::ValueTree clip);
        // Shows the menu at the pointer, or beside `target` when one is given.
        void showClipMenu (juce::ValueTree clip, juce::Component* target = nullptr);
        // Whether the playhead is inside the clip, which is what Split needs.
        bool canSplitClipAtPlayhead (const juce::ValueTree& clip) const;
        // What a double-click on the clip does: the piano roll for MIDI, the
        // audio editor for audio.
        void openClipEditor (juce::ValueTree clip);
        // The strip along the bottom holding the overview and the zoom slider.
        static constexpr int navigationStripHeight = 30;

        // Where a press lands for one part of a track's header (its M, S, R
        // or A button, its name, ...), in this component's coordinates. Empty
        // when the track is not showing or has no such part. Tests click the
        // centre of this instead of a remembered pixel.
        juce::Rectangle<float> hitRectFor (int trackIndex, TimelineHeaderLayout::Part) const;

        // Where the timeline's regions are, for anything that needs to aim at
        // them without knowing the header width or ruler height: the timing
        // ruler right of the headers, a track's lane, and one of a track's open
        // automation lanes (empty when it is not showing).
        juce::Rectangle<int> rulerBounds() const;
        juce::Rectangle<int> trackLaneBounds (int trackIndex) const;
        juce::Rectangle<int> automationLaneBounds (int trackIndex, int laneIndex = 0) const;

        // Ruler units. Bars+beats is the musical view and the default; minutes
        // and seconds is what you need when matching picture, reading a brief
        // in real time, or checking a track's actual length.
        void setRulerMinSec (bool on)   { rulerMinSec = on; repaint(); }
        bool isRulerMinSec() const      { return rulerMinSec; }

        // ── Tool modes ────────────────────────────────────────────────────────
        // Select is the default and behaves exactly as the timeline always has:
        // every gesture stays modifier/context-driven, so nothing a pro already
        // knows changes. The other tools make those same edits reachable by a
        // single click, which is what makes the timeline learnable without
        // knowing which modifier does what.
        enum class Tool { select, split, draw, erase, mute };
        void setTool (Tool t)
        {
            const bool changed = t != tool;
            tool = t;
            updateToolCursor();
            repaint();
            if (changed && onToolChanged)
                onToolChanged (t);
        }
        // The timeline owns the tool. Anything that shows it (the toolbar's
        // tool buttons) listens here instead of being told separately.
        std::function<void (Tool)> onToolChanged;

        // What a drag does where a modifier key used to decide it. Each is a
        // mode chosen from the timeline toolbar's More menu; the modifier keys
        // still work as momentary shortcuts whatever the mode.
        enum class RulerDrag { loop, timeRange, scrub };            // plain / Shift / Cmd-Ctrl
        enum class ClipDrag  { moveAndTrim, slip, roll, stretch };  // plain / Shift body / Shift edge / Cmd-Ctrl edge
        void setRulerDrag (RulerDrag mode)   { rulerDrag = mode; if (onDragModesChanged) onDragModesChanged(); }
        void setClipDrag (ClipDrag mode)     { clipDrag = mode;  if (onDragModesChanged) onDragModesChanged(); }
        RulerDrag getRulerDrag() const noexcept   { return rulerDrag; }
        ClipDrag  getClipDrag() const noexcept    { return clipDrag; }
        std::function<void()> onDragModesChanged;
        // A word for the toolbar when a mode other than the usual one is on,
        // so a drag that behaves differently says why. Empty when both are usual.
        juce::String dragModeSummary() const;
        // The More menu itself: drag modes, follow mode, and the ruler's and the
        // chord lane's own menus, opened for the playhead's position.
        void showOptionsMenu (juce::Component* target);

        // The snap and follow controls. Their state and menus live here, but
        // they sit on the toolbar above the timeline, so whoever hosts the
        // timeline gives them a parent and bounds.
        juce::Component& snapControl() noexcept     { return snapBox; }
        juce::Component& followControl() noexcept   { return followButton; }
        Tool getTool() const                 { return tool; }
        void duplicateSelectedClip();         // Cmd+D

        // Clip clipboard (Cmd+C / X / V). Paste lands at the playhead on the
        // selected track. Each returns false when there was nothing to do, so
        // the key handler can fall through to another use of the shortcut.
        bool copySelectedClips();
        bool cutSelectedClips();
        bool pasteClipsAtPlayhead();
        void nudgeSelectedClip (int dir);     // Left/Right arrow: +/-1 grid step

        // Keyboard navigation (Alt+arrows). A paint()-based view is not
        // reachable by Tab, so without these the arrangement can only be
        // selected in with a mouse - which is exactly the barrier the
        // accessibility pass is about. Alt+Left/Right walks the clips on the
        // selected track, Alt+Up/Down walks the tracks; both scroll what they
        // land on into view and SAY what they landed on, so the information is
        // there whether you can see the screen or not.
        void selectAdjacentClip (int dir);
        void selectAdjacentTrack (int dir);
        void zoomIn();                        // Cmd+=
        void zoomOut();                       // Cmd+-
        void zoomToFit();                     // Cmd+0 — frame the whole arrangement
        void zoomToSelection();               // Cmd+Shift+F — frame the selection/loop

        // Vertical zoom scales every lane at once. It is view state, not model
        // state: it multiplies whatever height each track was given by hand, so
        // relative sizes survive, and zooming never dirties the project.
        void zoomVertIn()    { setVerticalZoom (vZoom * 1.25); }
        void zoomVertOut()   { setVerticalZoom (vZoom / 1.25); }
        void zoomVertReset() { setVerticalZoom (1.0); }
        void addMarkerAtPlayhead();           // M — drop a marker while listening

        // Loop/cycle toggled from the transport. Enabling with no region yet
        // defaults to the first four bars.
        void setLoopEnabled (bool on);
        // Set the region (seconds) and whether it loops, as a ruler drag would.
        void setLoopRegion (bool on, double startSeconds, double endSeconds);
        bool isLooping() const   { return loopOn; }

        std::function<void (double)> onSeek;
        std::function<void (bool /*on*/, double /*start*/, double /*end*/)> onLoopChanged;
        std::function<void (juce::ValueTree)> onOpenMidiClip;    // double-clicked a MIDI clip
        std::function<void (juce::ValueTree)> onOpenAudioClip;   // double-clicked an audio clip
        std::function<void (juce::File, int /*trackIdx*/, double /*time*/)> onFileDropped;
        // trackIdx -1 means the pointer was below the current lanes: create one
        // audio track per file, aligned at the snapped drop time.
        std::function<void (juce::StringArray, int /*trackIdx*/, double /*time*/)> onExternalFilesDropped;
        std::function<bool (juce::Point<int> /*screen*/)> isOverTray;   // for drop-to-stash
        std::function<void (juce::String /*kind*/)> onAddTrack;   // right-click empty space
        // Add a track and immediately load a saved channel strip onto it - a
        // track template, without inventing a second file format for one.
        std::function<void (juce::String /*kind*/)> onAddTrackFromStrip;
        std::function<void (juce::ValueTree /*track*/)> onFlattenTrack;   // bounce a track to audio
        std::function<void (juce::ValueTree /*track*/)> onAutoSampleTrack; // capture its instrument into Sampler
        std::function<void (juce::ValueTree)> onChopAudioClip;   // "Chop into samples..." on an audio clip
        std::function<void()> onConsolidate;   // bake the selected range of audio clips into one
        std::function<void()> onBounceSelection; // print selected clips + channel FX to a new track
        std::function<void (juce::ValueTree /*track*/)> onOpenModulation; // open the track modulation matrix
        std::function<void (juce::ValueTree /*clip*/)>  onStashClip;      // add to the launcher (host places it)
        std::function<void (juce::ValueTree /*clip*/)>  onOpenExternal;   // send to Dish Soap Audio
        std::function<void (juce::ValueTree /*clip*/)>  onDetectTempo;    // analyse audio rhythm
        std::function<int (const juce::ValueTree& /*clip*/)> warpStatusFor;  // 0 none / 1 live / 2 baked

        // Decoded audio for a clip's Source, so a trim can land on a
        // zero-crossing. The host owns the sample cache; nullptr = not audio,
        // not loaded, or missing, and the trim just snaps to the grid.
        std::function<std::shared_ptr<const LoadedSample> (const juce::ValueTree& /*clip*/)> sampleForClip;

        // Status-bar line, for actions whose result is otherwise invisible.
        std::function<void (juce::String)> onStatus;
        std::function<void (int)> onFollowModeChanged;

        // Zero-cross snapping on audio trims: nudges the trimmed edge to the
        // nearest zero-crossing so a cut does not click. Grid snap decides
        // WHERE roughly; this decides the exact sample.
        void setZeroCrossSnap (bool on) { zeroCrossSnap = on; }
        bool isZeroCrossSnap() const    { return zeroCrossSnap; }
        void setTransientSnap (bool on) { transientSnap = on; repaint(); }
        bool isTransientSnap() const    { return transientSnap; }
        std::function<bool (int /*trackIndex*/)> sessionOwnsTrack;  // Dumpster clip playing -> arrangement muted
        // A launcher cell dropped onto the timeline: slot id, destination
        // track/time, Alt = independent copy (else linked clone).
        std::function<void (juce::String, int, double, bool)> onLauncherDropped;

    private:
        // ── Vertical layout ───────────────────────────────────────────────────
        struct Row
        {
            int trackIndex = 0;
            int yTrack     = 0;
            int yAuto      = -1;    // y of the FIRST automation lane; -1 = none open
            int autoCount  = 0;     // how many automation lanes this track shows
            bool isGroup   = false; // folder/bus/return: collapse triangle for visual children
            bool isFolder  = false; // organisation only; never a routing destination
            int depth      = 0;     // visual hierarchy indentation
            int h          = trackHeight;   // this track's own height (drag the header edge)
        };
        std::vector<Row> computeRows() const;

        // Announce + show. announce() speaks to the screen reader AND writes
        // the status line, because "what did I just land on" is a question a
        // sighted keyboard user has too.
        void announce (const juce::String& what);
        void scrollTimeIntoView (double seconds);
        void scrollTrackIntoView (int trackIndex);
        const Row* rowAt (float y, const std::vector<Row>&) const;
        const Row* rowForTrack (int trackIndex, const std::vector<Row>&) const;

        // One visible automation lane. Tracks can show several at once (gain and
        // pan together, say), so the geometry helpers address a LANE rather than
        // a track - the same shape computeTakeLanes already uses.
        struct AutoLane { int trackIndex; juce::String param; int y; };
        std::vector<AutoLane> computeAutoLanes (const std::vector<Row>&) const;
        // Own the result: callers may pass a temporary computed lane list.
        std::optional<AutoLane> autoLaneAt (float y, const std::vector<AutoLane>&) const;
        std::optional<AutoLane> autoLaneFor (int trackIndex, const juce::String& param,
                                           const std::vector<AutoLane>&) const;


        // Collapse a folder or routing group lane to hide its visual children.
        std::set<juce::String> collapsedGroups;
        bool isGroupCollapsed (const juce::String& id) const { return collapsedGroups.count (id) > 0; }
        juce::Rectangle<float> groupTriangle (const Row&) const;

        // Mute/Solo/Arm hit-boxes drawn in a track header (Arm only for audio/MIDI).
        struct HeaderButtons { juce::Rectangle<float> mute, solo, arm; bool hasArm = false; };
        HeaderButtons headerButtons (const Row&) const;
        // One row's header geometry: what TimelineHeaderLayout needs to know
        // about the track, and a rectangle for any part of it.
        TimelineHeaderLayout::Input headerLayoutInput (const Row&) const;
        juce::Rectangle<float> headerPart (const Row&, TimelineHeaderLayout::Part) const;

        // ── Clip hit-testing ──────────────────────────────────────────────────
        enum class Zone { none, body, gainLine, edgeL, edgeR, fadeIn, fadeOut };
        struct ClipHit
        {
            juce::ValueTree clip;
            Zone zone = Zone::none;
            int  trackIndex = -1;
        };
        ClipHit hitTestClip (juce::Point<float>, const std::vector<Row>&) const;
        juce::Rectangle<float> clipBounds (const juce::ValueTree& clip, const Row&) const;
        float clipGainLineY (const juce::ValueTree& clip,
                             const juce::Rectangle<float>& bounds) const;
        float clipEnvelopeYForValue (const juce::String& param,
                                     const juce::Rectangle<float>& bounds,
                                     float value) const;
        float clipEnvelopeValueForY (const juce::String& param,
                                     const juce::Rectangle<float>& bounds,
                                     float y) const;
        juce::ValueTree clipEnvelopePointNear (juce::ValueTree clip,
                                               const juce::String& param,
                                               const juce::Rectangle<float>& bounds,
                                               juce::Point<float> position) const;
        void activateClipEnvelope (juce::ValueTree clip, const juce::String& param);
        void showClipEnvelopePointMenu (juce::ValueTree point);

        // ── Automation helpers ────────────────────────────────────────────────
        juce::String shownParam (int trackIndex) const;
        juce::ValueTree pointNear (juce::ValueTree lane, const AutoLane&, juce::Point<float>) const;
        // Screen position of a segment's bend handle (the curve's midpoint), where
        // `aPoint` is the point the segment leaves. Invalid if it has no next point
        // or the segment is too flat/narrow to grab.
        juce::Point<float> curveHandlePos (const juce::ValueTree& aPoint, const AutoLane&) const;
        juce::ValueTree curveHandleNear (juce::ValueTree lane, const AutoLane&, juce::Point<float>) const;
        float  yForValue (float value, const AutoLane&) const;
        float  valueForY (float y, const AutoLane&) const;

        // ── Time mapping / snap ───────────────────────────────────────────────
        void   zoomBy (float factor);   // multiply pxPerSecond, keeping the view centred
        float  xForTime (double seconds) const;
        double timeForX (float x) const;
        double snapTime (double t, bool disable) const;
        // Like snapTime, but also magnets to nearby clip edges and visible
        // audio transient markers. `exclude` is the clip being dragged.
        double snapTimeMagnetic (double t, bool disable, const juce::ValueTree& exclude,
                                 bool includeExcludedTransients = false) const;
        arrangement_snap::Result snapTimeMagneticResult (
            double t, bool disable, const juce::ValueTree& exclude,
            bool includeExcludedTransients = false) const;
        std::vector<double> transientTimesForClip (const juce::ValueTree& clip) const;
        double gridStepSeconds() const;   // displayed grid line spacing (snap-driven, readable)
        double snapStepSeconds() const;   // the snap resolution chosen in snapBox
        bool   snapEnabled() const;       // false when snap is "Off"

        void showAddTrackMenu();                            // right-click empty space below the tracks
        void showAutoLaneMenu (int trackIndex, const juce::String& clickedParam);
        void showAutoModeMenu (int trackIndex);   // Off / Read / Touch / Latch / Write / Trim
        juce::Rectangle<int> addTrackButtonBounds() const;   // in the ruler's corner, above the headers
        void showTrackColourMenu (juce::ValueTree track);   // right-click a track header
        void startRename (juce::ValueTree clip);
        void startTrackRename (juce::ValueTree track, const Row& row);   // double-click header

        // Arrangement markers drawn on the ruler.
        juce::ValueTree markerAt (float x) const;          // marker near a ruler x, or invalid
        juce::ValueTree tempoPointAt (float x) const;
        juce::ValueTree timeSignaturePointAt (float x) const;
        void showRulerMenu (juce::Point<float> pos);       // add/rename/delete markers
        void promptRenameMarker (juce::ValueTree marker);
        void promptTempoPoint (double quarter, juce::ValueTree existing = {},
                               bool rampFromPrevious = false);
        void promptTimeSignaturePoint (double quarter, juce::ValueTree existing = {});
        // Root + mode at the bar nearest `quarter` (bar 1 sets the song's key).
        void promptKeySignaturePoint (double quarter);

        // Dedicated harmony lane directly below the timing ruler.
        enum class ChordZone { none, body, edgeL, edgeR };
        struct ChordHit { juce::ValueTree chord; ChordZone zone = ChordZone::none; };
        ChordHit chordHitAt (juce::Point<float>) const;
        juce::Rectangle<float> chordBounds (const juce::ValueTree&) const;
        void showChordMenu (juce::Point<float>);
        void promptChord (juce::ValueTree existing, double startSeconds,
                          double lengthSeconds);

        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier& prop) override
        {
            if (prop == ids::bpm || prop == ids::time || prop == ids::curve)
                rescaleLoopForTempo();
            repaint();
        }

        // Keep the loop/cycle region over the SAME musical bars when the tempo
        // changes: the region is held in seconds, so rescale it by the tempo
        // ratio (the whole song re-times the same way).
        void rescaleLoopForTempo();
        void valueTreeChildAdded (juce::ValueTree& parent, juce::ValueTree&) override
        {
            if (parent.hasType (ids::TempoMap)) rescaleLoopForTempo();
            repaint();
        }
        void valueTreeChildRemoved (juce::ValueTree& parent, juce::ValueTree&, int) override
        {
            if (parent.hasType (ids::TempoMap)) rescaleLoopForTempo();
            repaint();
        }
        void valueTreeChildOrderChanged (juce::ValueTree&, int, int) override              { repaint(); }
        void valueTreeParentChanged (juce::ValueTree&) override                            { repaint(); }

        void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }

    public:
        // Drop a cached waveform thumbnail so it re-reads the file (external
        // edit round-trip: Dish Soap Audio rewrote the audio).
        void invalidateThumbnail (const juce::File& file)
        {
            thumbnails.erase (file.getFullPathName());
            thumbCache.clear();
            repaint();
        }

    private:
        // Cached waveform thumbnails, keyed by audio file path. AudioThumbnail
        // loads in the background and notifies us to repaint as it fills in.
        juce::AudioThumbnail* thumbnailFor (const juce::File&);
        juce::AudioFormatManager   thumbFormats;
        juce::AudioThumbnailCache  thumbCache { 64 };
        std::map<juce::String, std::unique_ptr<juce::AudioThumbnail>> thumbnails;

        ProjectModel& model;
        double playheadSeconds = 0.0;
        bool   recordActive = false;   // a take is being captured right now
        double recordStart  = 0.0;     // where it punched in
        int selectedTrack = 0;

        // View transform.
        double viewStart   = 0.0;     // leftmost visible second
        float  pxPerSecond = 100.0f;
        int    viewTop     = 0;       // vertical scroll offset in px (0 = top track at the ruler)
        mutable int contentBottom = 0;   // natural total content height (set by computeRows)
        void   clampViewTop();        // keep viewTop within [0, max scroll]
        void   scrollTracksBy (int dyPx);   // wheel over the headers scrolls tracks vertically
        void   suspendFollowForNavigation();

        // Navigation widgets under the lanes: a horizontal time scrollbar + a zoom
        // slider (bottom-right). They drive viewStart / pxPerSecond and reflect
        // wheel/zoom changes back, kept in sync by updateNavWidgets().
        // The whole arrangement at a glance, in place of a plain scrollbar. A
        // scrollbar says where you are in an abstract length; a minimap says
        // where you are in the SONG - which is the question you were asking.
        // Drag it to move the view, click to jump.
        class Minimap : public juce::Component
        {
        public:
            explicit Minimap (TimelineView& o) : owner (o)
            {
                setTitle ("Arrangement overview");
                setDescription ("Every clip in the project. Click or drag to move the view.");
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }
            void paint (juce::Graphics&) override;
            void mouseDown (const juce::MouseEvent& e) override { moveViewTo (e.position.x); }
            void mouseDrag (const juce::MouseEvent& e) override { moveViewTo (e.position.x); }
            float playheadX() const;   // where the playhead lands, for repaint throttling
        private:
            void moveViewTo (float x);
            double span() const;    // seconds the minimap covers
            TimelineView& owner;
        };
        Minimap minimap { *this };
        int lastMinimapPlayheadPx = -1;
        // Vertical. The wheel already scrolls the lanes, but a wheel is not an
        // AFFORDANCE: with more tracks than fit, nothing on screen said there
        // were more, or how far down you were.
        juce::ScrollBar vScrollBar { true };
        juce::Slider    zoomSlider;
        bool   syncingNav = false;    // guard against scrollbar/slider feedback
        double contentEndSeconds() const;   // furthest clip end (for the scroll range)
        void   updateNavWidgets();
        void   scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
        static constexpr int navStripH = 30;

        // Gesture state.
        enum class Drag { none, clipMove, clipSlip, clipRoll, clipGain, clipAutoPoint,
                          clipTrimL, clipTrimR, clipStretchL, clipStretchR,
                          clipFadeIn, clipFadeOut, autoPoint, autoCurve, loopRegion, loopEdgeL, loopEdgeR,
                          timeRegion, timeEdgeL, timeEdgeR,
                          chordMove, chordResizeL, chordResizeR,
                          trackDrag, trackResize, marquee, scrub, takeComp };

        Tool tool = Tool::select;
        void updateToolCursor();
        // One click's worth of the active tool on the clip under the mouse.
        // Returns true when the tool consumed the click.
        bool applyToolTo (const juce::ValueTree& clip, double atSeconds);

        // Which loop edge (if any) the ruler x is over: 0 none, 1 start, 2 end.
        int loopEdgeHit (float x) const;
        int timeRangeEdgeHit (float x) const;
        bool rulerMinSec = false;   // false = bars/beats (musical, the default)
        bool zeroCrossSnap = true;  // audio trims land on a zero-crossing
        bool transientSnap = true;  // arrangement edits magnet to visible source transients

        // Nudge a CONTENT time (seconds into the Source) onto the nearest
        // zero-crossing. Returns the input unchanged when there is nothing to
        // snap to - not audio, no sample, or the feature is off.
        double snapContentToZeroCross (const juce::ValueTree& clip, double contentSeconds) const;

        Drag dragMode = Drag::none;

        // Dragging a track header: reorder, or drop onto a bus/return to route it.
        int          dragTrackIndex = -1;
        int          dragOrigTrackH = 0;      // lane height when a resize drag began

        double vZoom = 1.0;                   // vertical zoom (view state, never saved)
        void setVerticalZoom (double z)
        {
            const double clamped = juce::jlimit (0.5, 3.0, z);
            if (std::abs (clamped - vZoom) < 1.0e-9) return;
            vZoom = clamped;
            clampViewTop();
            repaint();
        }
        int          trackDropIndex = -1;     // model index to drop before (reorder)
        juce::String trackDropBus;            // bus id under the cursor (route there)
        juce::String trackDropFolder;         // folder id under the cursor (organise there)
        bool         routingWouldCycle (const juce::String& draggedId, const juce::String& busId) const;

        // Loop/cycle region (ruler drag). Reported to the host via onLoopChanged.
        bool   loopOn = false;
        double loopStart = 0.0, loopEnd = 0.0, loopDragStart = 0.0;
        bool   loopOrigOn = false;
        double loopOrigStart = 0.0, loopOrigEnd = 0.0;
        TimeRangeSelection timeRange;
        double timeRangeDragStart = 0.0;
        music::TempoMap lastTempoMap; // prior map, to keep loop boundaries on the same beats
        juce::ValueTree dragClip, draggedPoint, selectedClip;
        // The envelope currently exposed directly on one audio clip. Clip
        // automation remains stored on every clip; this is only editor state.
        juce::ValueTree clipEnvelopeClip;
        juce::String clipEnvelopeParam;
        juce::ValueTree selectedChord;
        double chordDragStart = 0.0, chordDragLength = 0.0;
        double chordPreviousEnd = 0.0, chordNextStart = -1.0;

        // Fade-handle hover (mouseMove) → paint() brightens that handle.
        juce::ValueTree hoverFadeClip;
        int hoverFadeSide = 0;   // 0 none, 1 fade-in, 2 fade-out
        juce::ValueTree hoverGainClip;

        // External drag (browser/tray) hover: where the drop would land.
        double dropTime  = -1.0;   // snapped seconds, <0 = no active drag
        int    dropTrack = -1;
        int    dropY = -1, dropFileCount = 0;
        bool   dropValid = false, dropCreatesTracks = false;

        // Multi-selection (marquee). selectedClips is the full set; selectedClip
        // stays the "primary" used by single-clip ops (rename, trim, menu, …).
        juce::Array<juce::ValueTree> selectedClips;

        // What copy/cut act on: the marquee set if there is one, else the
        // primary clip.
        juce::Array<juce::ValueTree> currentClipSelection() const;

        // Run an edit over the marquee selection when the clicked clip belongs
        // to one, else just over that clip.
        void applyToClipSelection (const juce::ValueTree& clicked,
                                   const std::function<void (juce::ValueTree&)>& fn);
        juce::Point<float> marqueeStart;
        juce::Rectangle<float> marqueeRect;
        std::vector<std::pair<juce::ValueTree, double>> groupMoveOrig;   // start-times at drag begin
        struct GroupEditOrig
        {
            juce::ValueTree clip;
            juce::ValueTree origCopy;
            double origStart   = 0.0;
            double origLength  = 0.0;
            double origOffset  = 0.0;
            double origStretch = 1.0;
            bool   origLooping = false;
        };
        std::vector<GroupEditOrig> groupEditOrig;
        std::vector<std::pair<juce::ValueTree, juce::ValueTree>> groupRollPairs;
        bool clipSelected (const juce::ValueTree& c) const { return c == selectedClip || selectedClips.indexOf (c) >= 0; }
        void updateMarqueeSelection (const juce::Rectangle<float>&);

        double dragOrigStart = 0, dragOrigLength = 0, dragOrigOffset = 0;
        juce::ValueTree dragOrigClipCopy;      // unmutated clip snapshot for left-edge trim mapping
        double dragSnapAnchorOffset = 0.0;     // internal transient grabbed during a move
        bool dragSnapAnchorIsTransient = false;
        arrangement_snap::Kind dragSnapKind = arrangement_snap::Kind::none;
        double dragRollBoundary = 0;
        juce::ValueTree dragRollLeft, dragRollRight;
        double dragOrigFadeIn = 0, dragOrigFadeOut = 0;
        float  dragOrigGainDb = 0.0f;
        double dragOrigStretch = 1.0;   // clip stretchRatio at the start of a stretch drag
        bool   dragOrigLooping = false;
        bool   dragAutoLooped = false;
        int    dragOrigTrack = -1;
        juce::Point<float> dragAnchor;
        bool   dragMoved = false;

        juce::ComboBox   snapBox;       // Off / Bar / 1-2 / 1-4 / 1-8 / 1-16 / 1-32 / triplets
        int              snapIndex = 5; // default 1/16 (index into the snap table)
        ShellTextButton  followButton { "Follow" };
        FollowMode       followMode = FollowMode::off;
        RulerDrag        rulerDrag = RulerDrag::loop;
        ClipDrag         clipDrag = ClipDrag::moveAndTrim;
        bool             chordPressWasSelected = false;   // a press on the selected chord opens its menu
        bool             clipEnvelopePressOnPoint = false; // a press on an envelope point that does not move it opens its menu
        FollowMode       lastEnabledFollowMode = FollowMode::page;
        juce::uint32     followSuspendedUntilMs = 0;

        std::unique_ptr<juce::TextEditor> renameEditor;
        juce::ValueTree renameClip;
        juce::ValueTree renameTrack;   // set while renaming a track header

        // trackId -> the params whose lanes are open, in display order.
        // Keyed by stable track ID so deleting/inserting/reordering tracks
        // never shifts open lanes or expanded takes onto neighbouring tracks.
        std::map<juce::String, juce::StringArray> autoOpen;

        // Comp take lanes: tracks whose stashed takes are shown as lanes below.
        std::set<juce::String> takesExpanded;
        juce::String trackIdForIndex (int trackIndex) const
        {
            const auto track = model.tracks().getChild (trackIndex);
            return track.isValid() ? track[ids::id].toString() : juce::String();
        }
        struct TakeLane { int trackIndex; juce::ValueTree clip; int y; };
        std::vector<TakeLane> computeTakeLanes (const std::vector<Row>&) const;
        juce::Rectangle<float> takesBadge (const Row&) const;   // header toggle (if the track has takes)
        juce::ValueTree compDragTake;
        double compDragAnchor = 0.0;
        double compDragFrom = 0.0;
        double compDragTo = 0.0;

        static constexpr int   timingRulerHeight = theme::metrics::ruler;
        static constexpr int   chordLaneHeight = theme::metrics::chordLane;
        static constexpr int   chordLaneTop = timingRulerHeight;
        static constexpr int   rulerHeight = timingRulerHeight + chordLaneHeight;
        static constexpr int   trackHeight = 64;
        int automationLaneHeight() const noexcept
        { return shellDensity().automationLaneHeight; }
        int compLaneHeight() const noexcept
        { return shellDensity().takeLaneHeight; }
        float densityScale() const noexcept
        { return shellDensity().timelineScale; }
        static constexpr int   headerWidth = theme::metrics::trackHeader;
        static constexpr float pointRadius = 4.0f;
        static constexpr float edgeGrabPx  = 10.0f;
        static constexpr float trackResizeGrabPx = 8.0f;   // header bottom edge = lane resize
        static constexpr float pointGrabPx = 14.0f;        // how near a press must be to an automation point
        static constexpr float loopGrabPx  = 10.0f;        // either side of a loop or time-range edge
        static constexpr int   scrollBarWidth = 14;
        static constexpr float fadeGrabPx  = 16.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineView)
    };
}
