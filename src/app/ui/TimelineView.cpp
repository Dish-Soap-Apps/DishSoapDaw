#include "TimelineView.h"
#include "dsp/StretchRender.h"
#include "../../shared/core/AudioEditOps.h"
#include "theme/Tokens.h"
#include "ActionButton.h"
#include "TrackSelectionBinding.h"
#include "../io/AudioFileDrop.h"
#include "../model/Automation.h"   // automation::shapeFraction for curved lanes
#include "../model/ChordTrack.h"
#include <cmath>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace dishsoap
{
    // Far enough out to frame a long song in a small window (2 px/s puts ten
    // minutes in 1200 px); far enough in for sample-level clip edits.
    static constexpr float kMinPxPerSecond = 2.0f;
    static constexpr float kMaxPxPerSecond = 800.0f;

    using namespace juce;
    namespace c = theme::colour;

    static String chordDisplayLabel (const ValueTree& chord);

    // Per-track accent — the colour spine in the header and the clip tint, so
    // tracks read as distinct at a glance (and matches the mixer's scheme). A
    // track can carry an explicit `colour`; otherwise it's auto-assigned by index.
    static Colour trackTint (const ValueTree& track)
    {
        if (track.hasProperty (ids::colour))
            return Colour ((juce::uint32) (int) track[ids::colour]);
        return theme::trackDefaultColour (track.getParent().indexOf (track));
    }

    // Snap resolutions. quarters = step in quarter-notes (0 + bar=true means a
    // whole bar; index 0 "Off" disables snapping). Triplets are ×2/3.
    struct SnapOption { const char* label; double quarters; bool bar; };
    static const SnapOption kSnap[] = {
        { "Off",   0.0,            false },
        { "Bar",   0.0,            true  },
        { "1/2",   2.0,            false },
        { "1/4",   1.0,            false },
        { "1/8",   0.5,            false },
        { "1/16",  0.25,           false },
        { "1/32",  0.125,          false },
        { "1/8T",  0.5  * 2.0/3.0, false },
        { "1/16T", 0.25 * 2.0/3.0, false },
        // Dotted: half again as long as the straight value. The piano roll's
        // grid already offered these; the timeline only had straight + triplet,
        // so a dotted-feel part could be written but not lined up against.
        { "1/4.",  1.0  * 1.5,     false },
        { "1/8.",  0.5  * 1.5,     false },
        { "1/16.", 0.25 * 1.5,     false },
    };

    static void paramRange (const String& param, float& lo, float& hi)
    {
        if (param == "pan")                 { lo = -1.0f;  hi = 1.0f; }
        else if (param == "mute" || param.startsWith ("pl_") || param.startsWith ("native_"))
                                               { lo = 0.0f;   hi = 1.0f; }   // normalized
        else                                { lo = -60.0f; hi = 6.0f; }   // gainDb
    }

    TimelineView::TimelineView (ProjectModel& m) : model (m)
    {
        model.state.addListener (this);
        setWantsKeyboardFocus (true);
        thumbFormats.registerBasicFormats();
        setOpaque (true);
        lastTempoMap = model.tempoMap(); // baseline for loop-region tempo remapping

        // Snap control: shown on the toolbar above the timeline (see snapControl()).
        snapBox.setTooltip ("Grid resolution; clip edges and detected transient markers are magnetic "
                            "(hold Alt while dragging to bypass all snap)");
        for (int i = 0; i < (int) (sizeof (kSnap) / sizeof (kSnap[0])); ++i)
            snapBox.addItem (kSnap[i].label, i + 1);
        snapBox.setSelectedId (snapIndex + 1, dontSendNotification);
        snapBox.onChange = [this]
        {
            snapIndex = snapBox.getSelectedId() - 1;
            repaint();
        };

        // Follow/catch: left-click arms the last mode; right-click picks Page
        // or Continuous explicitly. Shown on the toolbar (see followControl()).
        followButton.setClickingTogglesState (false);
        followButton.setColour (juce::TextButton::buttonOnColourId, c::accent);
        followButton.setColour (juce::TextButton::textColourOnId,   c::accentInk);
        followButton.addMouseListener (this, false);
        followButton.onClick = [this]
        {
            setFollowMode (followMode == FollowMode::off ? lastEnabledFollowMode
                                                         : FollowMode::off, true);
        };
        setFollowMode (FollowMode::off);

        // Navigation strip under the lanes: arrangement minimap + zoom slider.
        addAndMakeVisible (minimap);

        addAndMakeVisible (vScrollBar);
        vScrollBar.setColour (ScrollBar::thumbColourId, c::dim);
        vScrollBar.setColour (ScrollBar::backgroundColourId, c::bg);
        vScrollBar.addListener (this);

        addAndMakeVisible (zoomSlider);
        zoomSlider.setSliderStyle (Slider::LinearHorizontal);
        zoomSlider.setTextBoxStyle (Slider::NoTextBox, true, 0, 0);
        zoomSlider.setRange (20.0, 400.0, 1.0);
        zoomSlider.setSkewFactorFromMidPoint (100.0);
        zoomSlider.setValue (pxPerSecond, juce::dontSendNotification);
        zoomSlider.setTooltip ("Zoom (horizontal)");
        zoomSlider.onValueChange = [this]
        {
            if (syncingNav) return;
            suspendFollowForNavigation();
            pxPerSecond = (float) zoomSlider.getValue();
            updateNavWidgets();
            repaint();
        };
    }

    void TimelineView::resetDocumentState()
    {
        renameEditor.reset();
        renameClip = {};
        renameTrack = {};

        dragMode = Drag::none;
        dragClip = {};
        draggedPoint = {};
        dragRollLeft = {};
        dragRollRight = {};
        compDragTake = {};
        groupMoveOrig.clear();
        groupEditOrig.clear();
        groupRollPairs.clear();
        dragTrackIndex = -1;
        trackDropIndex = -1;
        trackDropBus.clear();
        trackDropFolder.clear();

        selectedClip = {};
        selectedClips.clearQuick();
        selectedChord = {};
        clipEnvelopeClip = {};
        clipEnvelopeParam.clear();
        hoverFadeClip = {};
        hoverFadeSide = 0;
        hoverGainClip = {};

        dropTime = -1.0;
        dropTrack = -1;
        dropY = -1;
        dropFileCount = 0;
        dropValid = false;
        dropCreatesTracks = false;

        selectedTrack = 0;
        playheadSeconds = 0.0;
        recordActive = false;
        recordStart = 0.0;
        viewStart = 0.0;
        viewTop = 0;
        timeRange.clear();
        autoOpen.clear();
        takesExpanded.clear();
        thumbnails.clear();
        thumbCache.clear();

        loopOn = false;
        loopStart = loopEnd = loopDragStart = 0.0;
        lastTempoMap = model.tempoMap();
        if (onLoopChanged)
            onLoopChanged (false, 0.0, 0.0);

        updateNavWidgets();
        repaint();
    }

    TimelineView::~TimelineView()
    {
        vScrollBar.removeListener (this);
        model.state.removeListener (this);
    }

    // Furthest musical event — the natural right edge for scrolling.
    double TimelineView::contentEndSeconds() const
    {
        double end = 0.0;
        for (const auto track : model.tracks())
            for (const auto clip : track.getChildWithName (ids::Clips))
                end = juce::jmax (end, model.clipStartSeconds (clip)
                                      + model.clipLengthSeconds (clip));
        for (const auto chord : model.chords())
            end = juce::jmax (end, model.chordStartSeconds (chord)
                                  + model.chordLengthSeconds (chord));
        return end;
    }

    void TimelineView::updateNavWidgets()
    {
        juce::ScopedValueSetter<bool> guard (syncingNav, true);
        zoomSlider.setValue (pxPerSecond, juce::dontSendNotification);
        minimap.repaint();

        // Vertical, in PIXELS: lane heights vary per track (draggable, and
        // vertical zoom scales them), so there is no natural "one track" unit
        // to count in. contentBottom is refreshed by computeRows().
        const double laneH = juce::jmax (1.0, (double) (getHeight() - rulerHeight - navStripH));
        vScrollBar.setRangeLimits (0.0, juce::jmax ((double) contentBottom, viewTop + laneH),
                                   juce::dontSendNotification);
        vScrollBar.setCurrentRange ((double) viewTop, laneH, juce::dontSendNotification);
        // Hide it when everything fits: a full-length thumb is noise, and its
        // absence is itself the honest signal that there is nothing below.
        vScrollBar.setVisible (contentBottom > (int) laneH);
    }

    void TimelineView::scrollBarMoved (juce::ScrollBar* bar, double newRangeStart)
    {
        if (syncingNav) return;

        if (bar == &vScrollBar)
        {
            computeRows();          // refresh contentBottom before the clamp
            viewTop = (int) newRangeStart;
            clampViewTop();
        }
        else
        {
            viewStart = juce::jmax (0.0, newRangeStart);
        }
        repaint();
    }

    void TimelineView::resized()
    {
        // Vertical scrollbar down the right edge of the lane area (below the
        // ruler, above the nav strip) - the lanes are what it scrolls.
        {
            auto v = getLocalBounds();
            v.removeFromBottom (navStripH);
            v.removeFromTop (rulerHeight);
            vScrollBar.setBounds (v.removeFromRight (scrollBarWidth));
        }

        // Navigation strip along the very bottom: scrollbar (left) + zoom (right).
        auto strip = getLocalBounds().removeFromBottom (navStripH);
        strip.removeFromLeft (headerWidth);
        zoomSlider.setBounds (strip.removeFromRight (150).reduced (6, 4));
        strip.removeFromRight (6);
        minimap.setBounds (strip.reduced (0, 2));

        computeRows();      // refresh contentBottom for the height the view now has
        clampViewTop();
        updateNavWidgets();
    }

    // -- Minimap ----------------------------------------------------------------
    double TimelineView::Minimap::span() const
    {
        // Always show a little past the end, so a clip at the very end is not
        // pinned to the right edge with nowhere to drag into.
        const double visible = juce::jmax (0.1, (double) (owner.getWidth() - headerWidth)
                                                    / owner.pxPerSecond);
        return juce::jmax (owner.contentEndSeconds() * 1.05,
                           owner.viewStart + visible, visible);
    }

    float TimelineView::Minimap::playheadX() const
    {
        const double total = span();
        return total <= 0.0 ? 0.0f
                            : (float) (owner.playheadSeconds / total) * (float) getWidth();
    }

    void TimelineView::Minimap::moveViewTo (float x)
    {
        owner.suspendFollowForNavigation();
        const double visible = juce::jmax (0.1, (double) (owner.getWidth() - headerWidth)
                                                    / owner.pxPerSecond);
        const double t = span() * (double) juce::jlimit (0.0f, 1.0f, x / (float) juce::jmax (1, getWidth()));
        owner.viewStart = juce::jmax (0.0, t - visible * 0.5);   // clicked point ends up centred
        owner.updateNavWidgets();
        owner.repaint();
    }

    void TimelineView::Minimap::paint (juce::Graphics& g)
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (c::surface2);
        g.fillRoundedRectangle (r, 3.0f);

        const double total = span();
        const float  w     = r.getWidth();
        auto xFor = [&] (double sec) { return (float) (sec / total) * w; };

        // One row per track, so the shape of the arrangement is readable - a
        // single flattened strip would just say "there is music somewhere".
        const int n = juce::jmax (1, owner.model.tracks().getNumChildren());
        const float rowH = juce::jmax (1.5f, (r.getHeight() - 4.0f) / (float) n);
        int ti = 0;
        for (const auto track : owner.model.tracks())
        {
            const float y = 2.0f + rowH * (float) ti++;
            g.setColour (trackTint (track).withAlpha (0.75f));
            for (const auto clip : track.getChildWithName (ids::Clips))
            {
                const float x0 = xFor (owner.model.clipStartSeconds (clip));
                const float cw = juce::jmax (1.0f, xFor (owner.model.clipLengthSeconds (clip)));
                g.fillRect (juce::Rectangle<float> (x0, y, cw, juce::jmax (1.0f, rowH - 1.0f)));
            }
        }

        // The view window, drawn as a frame rather than a fill so the clips
        // inside it stay visible - it is a viewfinder, not a highlighter.
        const double visible = juce::jmax (0.1, (double) (owner.getWidth() - headerWidth)
                                                    / owner.pxPerSecond);
        juce::Rectangle<float> win (xFor (owner.viewStart), 0.0f,
                                    juce::jmax (2.0f, xFor (visible)), r.getHeight());
        g.setColour (c::text.withAlpha (0.06f));
        g.fillRoundedRectangle (win, 2.0f);
        g.setColour (c::text.withAlpha (0.35f));
        g.drawRoundedRectangle (win.reduced (0.5f), 2.0f, 1.0f);

        g.setColour (c::rec.withAlpha (0.9f));
        g.fillRect (xFor (owner.playheadSeconds), 0.0f, 1.0f, r.getHeight());
    }

    juce::AudioThumbnail* TimelineView::thumbnailFor (const juce::File& file)
    {
        const auto key = file.getFullPathName();
        if (auto it = thumbnails.find (key); it != thumbnails.end())
            return it->second.get();
        if (! file.existsAsFile())
            return nullptr;

        auto thumb = std::make_unique<juce::AudioThumbnail> (512, thumbFormats, thumbCache);
        thumb->addChangeListener (this);
        thumb->setSource (new juce::FileInputSource (file));
        auto* ptr = thumb.get();
        thumbnails[key] = std::move (thumb);
        return ptr;
    }

    // ── Geometry ────────────────────────────────────────────────────────────────
    std::vector<TimelineView::Row> TimelineView::computeRows() const
    {
        auto tracks = model.tracks();
        const int n = tracks.getNumChildren();

        // Visual hierarchy is independent from routing. Explicit folder
        // membership wins; otherwise the existing bus/return feeder grouping
        // remains as a useful fallback. Nested folders are cycle-guarded by the
        // model and `placed` also makes hand-edited malformed projects safe.
        std::vector<int> order;
        std::set<juce::String> placed;
        std::vector<int> depths ((size_t) n, 0);
        std::vector<bool> hidden ((size_t) n, false);
        auto visualParent = [&] (const ValueTree& t)
        {
            const auto folderId = ProjectModel::getTrackFolder (t);
            const auto folder = model.getTrackById (folderId);
            if (folder.isValid() && folder[ids::kind].toString() == "folder")
                return folderId;
            const auto outputId = ProjectModel::getTrackOutput (t);
            const auto output = model.getTrackById (outputId);
            const auto outputKind = output[ids::kind].toString();
            return output.isValid() && (outputKind == "bus" || outputKind == "return")
                     ? outputId : String();
        };
        std::function<void (int, int, bool)> place = [&] (int i, int depth, bool parentHidden)
        {
            const auto t  = tracks.getChild (i);
            const auto id = t[ids::id].toString();
            if (! placed.insert (id).second)
                return;
            order.push_back (i);
            depths[(size_t) i] = depth;
            hidden[(size_t) i] = parentHidden;
            const auto kind = t[ids::kind].toString();
            const bool group = kind == "folder" || kind == "bus" || kind == "return";
            if (group)
                for (int j = 0; j < n; ++j)
                    if (visualParent (tracks.getChild (j)) == id)
                        place (j, depth + 1, parentHidden || isGroupCollapsed (id));
        };
        for (int i = 0; i < n; ++i)
            if (visualParent (tracks.getChild (i)).isEmpty())
                place (i, 0, false);
        for (int i = 0; i < n; ++i)   // orphans / cyclic routes
            place (i, 0, false);

        std::vector<Row> rows;
        int y = rulerHeight;
        for (int i : order)
        {
            const auto track = tracks.getChild (i);

            if (hidden[(size_t) i])
                continue;

            Row row;
            row.trackIndex = i;
            row.yTrack = y;
            const auto kind = track[ids::kind].toString();
            row.isFolder = kind == "folder";
            row.isGroup = row.isFolder || kind == "bus" || kind == "return";
            row.depth = depths[(size_t) i];
            // Vertical zoom scales every lane by the same factor, so the
            // relative sizes you set by dragging survive zooming.
            row.h = juce::jlimit (ProjectModel::minTrackHeight, ProjectModel::maxTrackHeight,
                                  juce::roundToInt (ProjectModel::getTrackHeight (track, trackHeight)
                                                    * vZoom * densityScale()));
            y += row.h;
            const auto trackId = track[ids::id].toString();
            if (auto it = autoOpen.find (trackId); it != autoOpen.end() && ! it->second.isEmpty())
            {
                row.yAuto     = y;
                row.autoCount = it->second.size();
                y += automationLaneHeight() * row.autoCount;
            }
            if (takesExpanded.count (trackId))
                if (auto takes = ProjectModel::getTakes (track); takes.isValid())
                    y += takes.getNumChildren() * compLaneHeight();   // reserve the take lanes
            rows.push_back (row);
        }

        // y is now the natural bottom of all content (before vertical scroll).
        contentBottom = y;

        // Apply the vertical scroll offset so every consumer (paint + hit-test)
        // sees the scrolled positions through row.yTrack / row.yAuto.
        if (viewTop != 0)
            for (auto& r : rows)
            {
                r.yTrack -= viewTop;
                if (r.yAuto >= 0) r.yAuto -= viewTop;
            }
        return rows;
    }

    std::vector<TimelineView::AutoLane> TimelineView::computeAutoLanes (const std::vector<Row>& rows) const
    {
        std::vector<AutoLane> lanes;
        for (const auto& row : rows)
        {
            if (row.yAuto < 0)
                continue;
            auto it = autoOpen.find (trackIdForIndex (row.trackIndex));
            if (it == autoOpen.end())
                continue;
            int y = row.yAuto;
            for (const auto& param : it->second)
            {
                lanes.push_back ({ row.trackIndex, param, y });
                y += automationLaneHeight();
            }
        }
        return lanes;
    }

    std::optional<TimelineView::AutoLane> TimelineView::autoLaneAt (
        float y, const std::vector<AutoLane>& lanes) const
    {
        for (const auto& l : lanes)
            if (y >= (float) l.y && y < (float) (l.y + automationLaneHeight()))
                return l;
        return std::nullopt;
    }

    std::optional<TimelineView::AutoLane> TimelineView::autoLaneFor (
        int trackIndex, const String& param, const std::vector<AutoLane>& lanes) const
    {
        for (const auto& l : lanes)
            if (l.trackIndex == trackIndex && l.param == param)
                return l;
        return std::nullopt;
    }

    std::vector<TimelineView::TakeLane> TimelineView::computeTakeLanes (const std::vector<Row>& rows) const
    {
        std::vector<TakeLane> lanes;
        for (const auto& row : rows)
        {
            if (! takesExpanded.count (trackIdForIndex (row.trackIndex)))
                continue;
            auto takes = ProjectModel::getTakes (model.tracks().getChild (row.trackIndex));
            if (! takes.isValid())
                continue;
            int y = row.yAuto >= 0 ? row.yAuto + automationLaneHeight() * row.autoCount
                                   : row.yTrack + row.h;
            for (auto take : takes)
            {
                lanes.push_back ({ row.trackIndex, take, y });
                y += compLaneHeight();
            }
        }
        return lanes;
    }

    // A small toggle in the header for audio tracks that have stashed takes.
    juce::Rectangle<float> TimelineView::takesBadge (const Row& row) const
    {
        return headerPart (row, TimelineHeaderLayout::Part::takes);
    }

    juce::Rectangle<float> TimelineView::groupTriangle (const Row& row) const
    {
        return headerPart (row, TimelineHeaderLayout::Part::triangle);
    }

    TimelineHeaderLayout::Input TimelineView::headerLayoutInput (const Row& row) const
    {
        const auto track = model.tracks().getChild (row.trackIndex);
        const auto kind = track[ids::kind].toString();
        const auto takes = ProjectModel::getTakes (track);

        TimelineHeaderLayout::Input in;
        in.headerWidth = headerWidth;
        in.rowY        = row.yTrack;
        in.rowHeight   = row.h;
        in.depth       = row.depth;
        in.hasArm      = (kind == "audio" || kind == "midi");
        in.isFolder    = row.isFolder;
        in.isGroup     = row.isGroup;
        in.hasTakes    = takes.isValid() && takes.getNumChildren() > 0;
        in.frozen      = ProjectModel::isTrackFrozen (track);
        in.hasDelay    = std::abs (ProjectModel::getTrackDelayMs (track)) >= 0.05f;
        in.resizeGrab  = trackResizeGrabPx;
        return in;
    }

    juce::Rectangle<float> TimelineView::headerPart (const Row& row, TimelineHeaderLayout::Part part) const
    {
        return TimelineHeaderLayout::visual (headerLayoutInput (row), part);
    }

    juce::Rectangle<float> TimelineView::hitRectFor (int trackIndex, TimelineHeaderLayout::Part part) const
    {
        for (const auto& row : computeRows())
            if (row.trackIndex == trackIndex)
                return TimelineHeaderLayout::hit (headerLayoutInput (row), part);
        return {};
    }

    juce::Rectangle<int> TimelineView::rulerBounds() const
    {
        return { headerWidth, 0, getWidth() - headerWidth, timingRulerHeight };
    }

    juce::Rectangle<int> TimelineView::trackLaneBounds (int trackIndex) const
    {
        for (const auto& row : computeRows())
            if (row.trackIndex == trackIndex)
                return { headerWidth, row.yTrack, getWidth() - headerWidth, row.h };
        return {};
    }

    juce::Rectangle<int> TimelineView::automationLaneBounds (int trackIndex, int laneIndex) const
    {
        int seen = 0;
        for (const auto& lane : computeAutoLanes (computeRows()))
            if (lane.trackIndex == trackIndex && seen++ == laneIndex)
                return { headerWidth, lane.y, getWidth() - headerWidth, automationLaneHeight() };
        return {};
    }

    juce::Rectangle<int> TimelineView::addTrackButtonBounds() const
    {
        return juce::Rectangle<int> (0, 0, headerWidth, timingRulerHeight)
                   .reduced (theme::space::sm, (timingRulerHeight - theme::metrics::control) / 2);
    }

    void TimelineView::showAutoModeMenu (int trackIndex)
    {
        using AM = ProjectModel::AutoMode;
        auto track = model.tracks().getChild (trackIndex);
        if (! track.isValid())
            return;
        const auto cur = ProjectModel::getTrackAutoMode (track);

        PopupMenu m;
        m.addSectionHeader ("Automation");
        m.addItem (1, "Off - ignore the lanes",             true, cur == AM::off);
        m.addItem (2, "Read - follow the lanes",            true, cur == AM::read);
        m.addItem (3, "Touch - write while you hold",       true, cur == AM::touch);
        m.addItem (4, "Latch - write until the transport stops", true, cur == AM::latch);
        m.addItem (5, "Write - write continuously",         true, cur == AM::write);
        m.addItem (6, "Trim - add an offset without changing the pass", true, cur == AM::trim);
        m.showMenuAsync (PopupMenu::Options(),
            [safe = Component::SafePointer<TimelineView> (this), track] (int r) mutable
            {
                if (safe == nullptr || r <= 0) return;
                safe->model.undo.beginNewTransaction ("Automation mode");
                safe->model.setTrackAutoMode (track, static_cast<AM> (r - 1));
                safe->repaint();
            });
    }

    const TimelineView::Row* TimelineView::rowAt (float y, const std::vector<Row>& rows) const
    {
        for (auto& row : rows)
        {
            const int bottom = row.yAuto >= 0
                ? row.yAuto + automationLaneHeight() * jmax (1, row.autoCount)
                : row.yTrack + row.h;
            if (y >= (float) row.yTrack && y < (float) bottom)
                return &row;
        }
        return nullptr;
    }

    const TimelineView::Row* TimelineView::rowForTrack (int trackIndex,
                                                        const std::vector<Row>& rows) const
    {
        for (auto& row : rows)
            if (row.trackIndex == trackIndex)
                return &row;
        return nullptr;
    }

    float TimelineView::xForTime (double seconds) const
    {
        return (float) headerWidth + (float) ((seconds - viewStart) * pxPerSecond);
    }

    double TimelineView::timeForX (float x) const
    {
        return jmax (0.0, viewStart + (double) (x - headerWidth) / pxPerSecond);
    }

    // The musical grid step in seconds: the finest beat-fraction that still
    // draws/snaps with comfortable spacing at the current zoom. Bars and beats
    // come from the project tempo + time signature.
    void TimelineView::setLoopEnabled (bool on)
    {
        if (on && loopEnd <= loopStart)   // no region drawn yet → first four bars
        {
            loopStart = 0.0;
            const double fourBarsQ = 4.0 * model.timeSignatureMap().quartersPerBarAt (0.0);
            loopEnd = model.beatsToSeconds (fourBarsQ);
        }
        loopOn = on;
        if (onLoopChanged)
            onLoopChanged (loopOn, loopStart, loopEnd);
        repaint();
    }

    void TimelineView::setLoopRegion (bool on, double startSeconds, double endSeconds)
    {
        loopStart = jmax (0.0, startSeconds);
        loopEnd   = jmax (loopStart, endSeconds);
        loopOn    = on && loopEnd > loopStart;
        if (onLoopChanged)
            onLoopChanged (loopOn, loopStart, loopEnd);
        repaint();
    }

    // The loop region is stored in seconds, but conceptually it marks musical
    // beats. Convert through the PREVIOUS map before adopting the new one; a
    // scalar BPM ratio cannot preserve a region that crosses a tempo change.
    void TimelineView::rescaleLoopForTempo()
    {
        const double startQ = lastTempoMap.toQuarters (loopStart);
        const double endQ   = lastTempoMap.toQuarters (loopEnd);
        lastTempoMap = model.tempoMap();
        loopStart = lastTempoMap.toSeconds (startQ);
        loopEnd   = lastTempoMap.toSeconds (endQ);

        if (loopOn && loopEnd > loopStart && onLoopChanged)
            onLoopChanged (loopOn, loopStart, loopEnd);   // keep the engine's cycle in sync
    }

    TimelineView::HeaderButtons TimelineView::headerButtons (const Row& row) const
    {
        // Callers decide for themselves whether a folder row or a track that
        // cannot be armed uses these, so ask for the rectangles unconditionally.
        auto in = headerLayoutInput (row);
        HeaderButtons hb;
        hb.hasArm = in.hasArm;
        in.isFolder = false;
        in.hasArm = true;
        hb.mute = TimelineHeaderLayout::visual (in, TimelineHeaderLayout::Part::mute);
        hb.solo = TimelineHeaderLayout::visual (in, TimelineHeaderLayout::Part::solo);
        hb.arm  = TimelineHeaderLayout::visual (in, TimelineHeaderLayout::Part::arm);
        return hb;
    }

    bool TimelineView::snapEnabled() const   { return snapIndex != 0; }

    // The snap resolution chosen in snapBox, in seconds (tempo/time-sig aware).
    // "Off" reports the beat so the displayed grid still has a sensible base.
    double TimelineView::snapStepSeconds() const
    {
        const int n = (int) (sizeof (kSnap) / sizeof (kSnap[0]));
        const auto& o = kSnap[(size_t) jlimit (0, n - 1, snapIndex)];
        const auto tempo = model.tempoMap();
        const auto meter = model.timeSignatureMap();
        const double q = tempo.toQuarters (viewStart);
        double quarters = o.quarters;
        if (o.bar)
            quarters = meter.quartersPerBarAt (q);
        else if (quarters <= 0.0)   // Off
            quarters = meter.quartersPerBeatAt (q);
        return tempo.secondsBetween (q, q + quarters);
    }

    // Displayed grid spacing: the snap step, coarsened (×2) until lines are at
    // least ~9px apart — so you see what you snap to without clutter.
    double TimelineView::gridStepSeconds() const
    {
        double step = snapStepSeconds();
        while (step * pxPerSecond < 9.0)
            step *= 2.0;
        return step;
    }

    double TimelineView::snapTime (double t, bool disable) const
    {
        if (disable || ! snapEnabled())
            return jmax (0.0, t);

        const auto tempo = model.tempoMap();
        const auto meter = model.timeSignatureMap();
        const double q = tempo.toQuarters (jmax (0.0, t));
        const int n = (int) (sizeof (kSnap) / sizeof (kSnap[0]));
        const auto& o = kSnap[(size_t) jlimit (0, n - 1, snapIndex)];

        double snappedQ = q;
        if (o.bar)
        {
            const double before = meter.barStartAtOrBefore (q);
            const double after = meter.nextBarAtOrAfter (q + 1.0e-8);
            snappedQ = (q - before <= after - q) ? before : after;
        }
        else
        {
            const double stepQ = o.quarters > 0.0 ? o.quarters : meter.quartersPerBeatAt (q);
            snappedQ = std::round (q / stepQ) * stepQ;
        }
        return jmax (0.0, tempo.toSeconds (snappedQ));
    }

    std::vector<double> TimelineView::transientTimesForClip (const ValueTree& clip) const
    {
        std::vector<double> times;
        if (! clip.isValid())
            return times;

        const auto source = model.getSourceById (clip[ids::contentRef]);
        if (! source.isValid() || source[ids::type].toString() != "audio")
            return times;

        const auto markers = ProjectModel::getWarpMarkers (source);
        if (markers.empty())
            return times;

        const double clipStart = model.clipStartSeconds (clip);
        const double clipEnd = clipStart + model.clipLengthSeconds (clip);
        const double sourceOffset = model.clipOffsetSeconds (clip);
        const double stretch = ProjectModel::getClipStretchRatio (clip);
        const bool follows = ProjectModel::getClipFollowTempo (clip);

        if (follows)
        {
            const double startQ = (double) clip.getProperty (ids::start, 0.0);
            const double fallbackBpm = clip.getProperty (
                ids::originalBpm, model.getBpmAtSeconds (clipStart));
            const double sourceBeat0 = ProjectModel::sourceBeatAtTime (
                source, sourceOffset, fallbackBpm);
            const auto tempo = model.tempoMap();
            for (const auto& marker : markers)
            {
                const double q = startQ + (marker.beat - sourceBeat0) * stretch;
                const double at = tempo.toSeconds (q);
                if (at > clipStart + 1.0e-6 && at < clipEnd - 1.0e-6)
                    times.push_back (at);
            }
        }
        else
        {
            for (const auto& marker : markers)
            {
                const double at = clipStart + (marker.sourceSeconds - sourceOffset) * stretch;
                if (at > clipStart + 1.0e-6 && at < clipEnd - 1.0e-6)
                    times.push_back (at);
            }
        }

        std::sort (times.begin(), times.end());
        times.erase (std::unique (times.begin(), times.end(), [] (double a, double b)
            { return std::abs (a - b) < 1.0e-7; }), times.end());
        return times;
    }

    arrangement_snap::Result TimelineView::snapTimeMagneticResult (
        double t, bool disable, const ValueTree& exclude,
        bool includeExcludedTransients) const
    {
        const bool enabled = ! disable && snapEnabled();
        if (! enabled)
            return arrangement_snap::choose (t, t, 0.0, {}, false);

        std::vector<arrangement_snap::Candidate> magnets;
        const double thresholdSec = 8.0 / juce::jmax (1.0f, pxPerSecond);

        for (const auto track : model.tracks())
            for (const auto clip : track.getChildWithName (ids::Clips))
            {
                const double s = model.clipStartSeconds (clip);
                const double e = s + model.clipLengthSeconds (clip);
                if (clip != exclude)
                {
                    magnets.push_back ({ s, arrangement_snap::Kind::clipEdge });
                    magnets.push_back ({ e, arrangement_snap::Kind::clipEdge });
                }
                if (transientSnap && (clip != exclude || includeExcludedTransients))
                    // A target transient must live inside a clip overlapping
                    // the narrow magnetic window. Avoid rebuilding warp maps
                    // for every unrelated clip on every mouse-drag event.
                    if (e >= t - thresholdSec && s <= t + thresholdSec)
                        for (double transient : transientTimesForClip (clip))
                            magnets.push_back ({ transient, arrangement_snap::Kind::transient });
            }

        return arrangement_snap::choose (
            t, snapTime (t, false), thresholdSec, magnets, true);
    }

    double TimelineView::snapTimeMagnetic (double t, bool disable, const ValueTree& exclude,
                                           bool includeExcludedTransients) const
    {
        return snapTimeMagneticResult (t, disable, exclude,
                                       includeExcludedTransients).time;
    }

    Rectangle<float> TimelineView::clipBounds (const ValueTree& clip, const Row& row) const
    {
        const float x = xForTime (model.clipStartSeconds (clip));
        const float w = jmax (8.0f, (float) (model.clipLengthSeconds (clip) * pxPerSecond));
        return { x, (float) row.yTrack + 4.0f, w, (float) row.h - 8.0f };
    }

    float TimelineView::clipGainLineY (const ValueTree& clip,
                                       const Rectangle<float>& bounds) const
    {
        const float header = jmin (15.0f, bounds.getHeight() * 0.32f);
        const float top = bounds.getY() + header + 3.0f;
        const float bottom = jmax (top, bounds.getBottom() - 3.0f);
        return jmap (ProjectModel::getClipGainDb (clip), 12.0f, -24.0f, top, bottom);
    }

    float TimelineView::clipEnvelopeYForValue (const String& param,
                                                const Rectangle<float>& bounds,
                                                float value) const
    {
        const float header = jmin (15.0f, bounds.getHeight() * 0.32f);
        const float top = bounds.getY() + header + 3.0f;
        const float bottom = jmax (top, bounds.getBottom() - 3.0f);
        if (param == ids::pan.toString())
            return jmap (jlimit (-1.0f, 1.0f, value), 1.0f, -1.0f, top, bottom);
        return jmap (jlimit (-24.0f, 12.0f, value), 12.0f, -24.0f, top, bottom);
    }

    float TimelineView::clipEnvelopeValueForY (const String& param,
                                                const Rectangle<float>& bounds,
                                                float y) const
    {
        const float header = jmin (15.0f, bounds.getHeight() * 0.32f);
        const float top = bounds.getY() + header + 3.0f;
        const float bottom = jmax (top + 1.0f, bounds.getBottom() - 3.0f);
        const float fraction = jlimit (0.0f, 1.0f, (y - top) / (bottom - top));
        return param == ids::pan.toString()
            ? jmap (fraction, 1.0f, -1.0f)
            : jmap (fraction, 12.0f, -24.0f);
    }

    ValueTree TimelineView::clipEnvelopePointNear (ValueTree clip, const String& param,
                                                    const Rectangle<float>& bounds,
                                                    Point<float> position) const
    {
        auto lane = ProjectModel::getClipLane (clip, param);
        if (! lane.isValid()) return {};
        const double start = model.clipStartSeconds (clip);
        for (auto point : lane)
        {
            const double local = model.clipAutomationPointSeconds (clip, point);
            if (local < -1.0e-8 || local > model.clipLengthSeconds (clip) + 1.0e-8)
                continue;
            const Point<float> p {
                xForTime (start + local),
                clipEnvelopeYForValue (param, bounds, (float) point[ids::value]) };
            if (p.getDistanceFrom (position) <= 7.0f)
                return point;
        }
        return {};
    }

    void TimelineView::activateClipEnvelope (ValueTree clip, const String& param)
    {
        if (! clip.isValid()) return;
        clipEnvelopeClip = clip;
        clipEnvelopeParam = param;
        auto lane = ProjectModel::getClipLane (clip, param);
        if (! lane.isValid() || lane.getNumChildren() == 0)
        {
            model.undo.beginNewTransaction ("Create clip envelope");
            const float initial = param == ids::pan.toString()
                ? 0.0f : ProjectModel::getClipGainDb (clip);
            model.addClipAutomationPoint (clip, param, 0.0, initial);
            model.addClipAutomationPoint (clip, param, model.clipLengthSeconds (clip), initial);
        }
        selectedClip = clip;
        if (! selectedClips.contains (clip))
        {
            selectedClips.clearQuick();
            selectedClips.add (clip);
        }
        if (onStatus)
            onStatus (param == ids::pan.toString()
                          ? juce::String::fromUTF8 ("Editing clip pan envelope — double-click to add points")
                          : juce::String::fromUTF8 ("Editing clip gain envelope — double-click to add points"));
        repaint();
    }

    void TimelineView::showClipEnvelopePointMenu (ValueTree point)
    {
        if (! point.isValid()) return;
        PopupMenu menu;
        menu.addItem (1, "Delete point");
        menu.addSeparator();
        menu.addItem (2, "Straight segment", true,
                      std::abs ((float) point.getProperty (ids::curve, 0.0f)) < 0.01f);
        menu.addItem (3, "Ease in", true,
                      (float) point.getProperty (ids::curve, 0.0f) > 0.01f);
        menu.addItem (4, "Ease out", true,
                      (float) point.getProperty (ids::curve, 0.0f) < -0.01f);
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (this),
            [this, point] (int result) mutable
            {
                if (result <= 0 || ! point.isValid()) return;
                model.undo.beginNewTransaction (result == 1 ? "Delete clip envelope point"
                                                             : "Shape clip envelope segment");
                if (result == 1) model.removeAutomationPoint (point);
                if (result == 2) model.setAutomationPointCurve (point, 0.0f);
                if (result == 3) model.setAutomationPointCurve (point, 0.6f);
                if (result == 4) model.setAutomationPointCurve (point, -0.6f);
                repaint();
            });
    }

    TimelineView::ClipHit TimelineView::hitTestClip (Point<float> pos,
                                                     const std::vector<Row>& rows) const
    {
        // A clip that starts left of the view runs on under the track headers,
        // which are painted over it. The headers own every click there: without
        // this, scrolling past a clip's start turned M/S/R/A into a clip move.
        if (pos.x < (float) headerWidth)
            return {};

        for (auto& row : rows)
        {
            if (pos.y < (float) row.yTrack || pos.y >= (float) (row.yTrack + row.h))
                continue;

            auto track = model.tracks().getChild (row.trackIndex);
            for (auto clip : track.getChildWithName (ids::Clips))
            {
                const auto r = clipBounds (clip, row);
                if (! r.expanded (edgeGrabPx, 0.0f).contains (pos))
                    continue;

                ClipHit hit;
                hit.clip = clip;
                hit.trackIndex = row.trackIndex;

                // Fade handles live in the top corners.
                if (pos.y < r.getY() + fadeGrabPx)
                {
                    const float fadeInX  = xForTime (model.clipStartSeconds (clip)
                                                     + model.clipFadeInSeconds (clip));
                    const float fadeOutX = xForTime (model.clipStartSeconds (clip)
                                                     + model.clipLengthSeconds (clip)
                                                     - model.clipFadeOutSeconds (clip));
                    if (std::abs (pos.x - fadeInX) < fadeGrabPx
                        && pos.x < r.getCentreX())          { hit.zone = Zone::fadeIn;  return hit; }
                    if (std::abs (pos.x - fadeOutX) < fadeGrabPx
                        && pos.x > r.getCentreX())          { hit.zone = Zone::fadeOut; return hit; }
                }

                if (std::abs (pos.x - r.getX()) < edgeGrabPx)        { hit.zone = Zone::edgeL; return hit; }
                if (std::abs (pos.x - r.getRight()) < edgeGrabPx)    { hit.zone = Zone::edgeR; return hit; }
                const auto source = model.getSourceById (clip[ids::contentRef]);
                if (source[ids::type].toString() == "audio"
                    && ! (clipEnvelopeClip == clip && clipEnvelopeParam.isNotEmpty())
                    && pos.x >= r.getX() + 6.0f && pos.x <= r.getRight() - 6.0f
                    && std::abs (pos.y - clipGainLineY (clip, r)) <= 4.0f)
                {
                    hit.zone = Zone::gainLine;
                    return hit;
                }
                if (r.contains (pos))                                { hit.zone = Zone::body;  return hit; }
            }
        }
        return {};
    }

    // ── Automation helpers ──────────────────────────────────────────────────────
    StringArray TimelineView::availableParamRefs (int trackIndex) const
    {
        StringArray refs { "gainDb", "pan", "mute" };
        auto track = model.tracks().getChild (trackIndex);

        // One lane per send, named by destination - offered whether or not the
        // lane exists yet, so you can draw a throw before you have ridden one.
        for (const auto send : ProjectModel::getSends (track))
            refs.add ("send_" + send[ids::dest].toString());

        for (const auto plugin : ProjectModel::getPlugins (track))
        {
            const auto nodeId = plugin[ids::id].toString();
            if (auto* processor = getPluginProcessor ? getPluginProcessor (nodeId) : nullptr)
            {
                const auto& parameters = processor->getParameters();
                for (int i = 0; i < parameters.size(); ++i)
                    if (parameters[i] != nullptr && parameters[i]->isAutomatable())
                        refs.add (ProjectModel::pluginParameterLaneId (nodeId, i));
            }
        }

        for (const auto lane : track.getChildWithName (ids::Automation))
        {
            const auto ref = lane[ids::paramRef].toString();
            if (ref.startsWith ("pl_"))
                refs.addIfNotAlreadyThere (ref);
        }
        return refs;
    }

    String TimelineView::shownParam (int trackIndex) const
    {
        const auto it = autoOpen.find (trackIdForIndex (trackIndex));
        return it != autoOpen.end() && ! it->second.isEmpty() ? it->second[0] : String ("gainDb");
    }

    String TimelineView::paramDisplayName (const String& ref) const
    {
        if (ref == "gainDb") return "Gain";
        if (ref == "pan")    return "Pan";
        if (ref == "mute")   return "Mute";
        if (ref.startsWith ("send_"))
        {
            auto dest = model.getTrackById (ref.fromFirstOccurrenceOf ("send_", false, false));
            return "send " + (dest.isValid() ? dest[ids::name].toString() : String ("?"));
        }
        ProjectModel::NativeModule nativeModule = ProjectModel::NativeModule::eq;
        String nativeParameter;
        if (ProjectModel::parseNativeParamRef (ref, nativeModule, nativeParameter))
        {
            const auto module = nativeModule == ProjectModel::NativeModule::eq ? "EQ"
                              : nativeModule == ProjectModel::NativeModule::compressor ? "Comp"
                                                                                       : "Limit";
            return String (module) + " " + nativeParameter.replaceCharacter ('_', ' ');
        }
        // Retain a readable fallback for saved lanes whose plugin is unavailable.
        const auto idx    = ref.fromLastOccurrenceOf ("_", false, false);
        const auto nodeId = ref.fromFirstOccurrenceOf ("pl_", false, false)
                                .upToLastOccurrenceOf ("_", false, false);
        auto node = model.getPluginNodeById (nodeId);
        const auto plugin = node.isValid() ? node[ids::name].toString() : String ("fx");
        if (auto* processor = getPluginProcessor ? getPluginProcessor (nodeId) : nullptr)
        {
            const auto& parameters = processor->getParameters();
            const int index = idx.getIntValue();
            if (isPositiveAndBelow (index, parameters.size()) && parameters[index] != nullptr)
            {
                const auto name = parameters[index]->getName (80);
                if (name.isNotEmpty()) return name;
            }
        }
        return plugin + " parameter " + String (idx.getIntValue() + 1);
    }

    // Geometry is per LANE, not per track: two lanes on one track have
    // different y ranges and (usually) different value ranges.
    float TimelineView::yForValue (float value, const AutoLane& lane) const
    {
        float lo, hi; paramRange (lane.param, lo, hi);
        const float frac = jlimit (0.0f, 1.0f, (value - lo) / (hi - lo));
        return (float) lane.y + (1.0f - frac) * (float) automationLaneHeight();
    }

    float TimelineView::valueForY (float y, const AutoLane& lane) const
    {
        float lo, hi; paramRange (lane.param, lo, hi);
        const float frac = jlimit (0.0f, 1.0f,
            1.0f - (y - (float) lane.y) / (float) automationLaneHeight());
        return lo + frac * (hi - lo);
    }

    ValueTree TimelineView::pointNear (ValueTree lane, const AutoLane& al, Point<float> pos) const
    {
        for (auto point : lane)
        {
            const float px = xForTime (model.pointTimeSeconds (point));
            const float py = yForValue (point[ids::value], al);
            if (pos.getDistanceFrom ({ px, py }) <= pointGrabPx)
                return point;
        }
        return {};
    }

    Point<float> TimelineView::curveHandlePos (const ValueTree& aPoint, const AutoLane& al) const
    {
        auto lane = aPoint.getParent();
        const int i = lane.indexOf (aPoint);
        if (i < 0 || i + 1 >= lane.getNumChildren())
            return { -1.0f, -1.0f };

        auto b = lane.getChild (i + 1);
        const float va = aPoint[ids::value], vb = b[ids::value];

        // No grabbable handle on a near-flat segment (a curve wouldn't show).
        const float ya = yForValue (va, al), yb = yForValue (vb, al);
        if (std::abs (yb - ya) < 6.0f)
            return { -1.0f, -1.0f };

        const double ta = model.pointTimeSeconds (aPoint), tb = model.pointTimeSeconds (b);
        const float  curve  = (float) aPoint.getProperty (ids::curve, 0.0f);
        const float  shaped = automation::shapeFraction (0.5f, curve);   // value at the time-midpoint
        const float  midVal = va + shaped * (vb - va);
        return { xForTime ((ta + tb) * 0.5), yForValue (midVal, al) };
    }

    ValueTree TimelineView::curveHandleNear (ValueTree lane, const AutoLane& al, Point<float> pos) const
    {
        for (int i = 0; i + 1 < lane.getNumChildren(); ++i)
        {
            auto a = lane.getChild (i);
            const auto h = curveHandlePos (a, al);
            if (h.x >= 0.0f && pos.getDistanceFrom (h) <= pointGrabPx - 2.0f)
                return a;
        }
        return {};
    }

    void TimelineView::setPlayheadSeconds (double t)
    {
        if (! approximatelyEqual (playheadSeconds, t))
        {
            playheadSeconds = t;

            if (followMode != FollowMode::off)
            {
                const double visible = juce::jmax (
                    0.001, (double) (getWidth() - headerWidth) / pxPerSecond);
                const bool suspended = (juce::int32) (followSuspendedUntilMs
                    - juce::Time::getMillisecondCounter()) > 0;
                const double next = follow_playhead::nextViewStart (
                    followMode, t, viewStart, visible, suspended);
                if (! approximatelyEqual (next, viewStart))
                {
                    viewStart = next;
                    updateNavWidgets();
                }
            }

            // The minimap is a sibling, so it does not repaint with us. Only
            // redraw it when its one-pixel-wide playhead would actually move -
            // otherwise every track's clips get re-rasterised 30 times a second
            // to shift a line by nothing.
            const int mmPx = (int) minimap.playheadX();
            if (mmPx != lastMinimapPlayheadPx)
            {
                lastMinimapPlayheadPx = mmPx;
                minimap.repaint();
            }
            repaint();
        }
    }

    void TimelineView::setFollowMode (FollowMode mode, bool notify)
    {
        followMode = mode;
        if (mode != FollowMode::off)
            lastEnabledFollowMode = mode;
        followSuspendedUntilMs = 0;

        followButton.setToggleState (mode != FollowMode::off, dontSendNotification);
        followButton.setButtonText (mode == FollowMode::page ? "Page"
                                  : mode == FollowMode::continuous ? "Cont"
                                                                   : "Follow");
        followButton.setTooltip (mode == FollowMode::off
            ? "Playhead follow is off. Click to restore the last mode; right-click to choose."
            : follow_playhead::name (mode) + " playhead follow. Click to turn off; right-click to choose.");
        if (notify && onFollowModeChanged)
            onFollowModeChanged ((int) mode);
    }

    void TimelineView::suspendFollowForNavigation()
    {
        if (followMode != FollowMode::off)
            followSuspendedUntilMs = juce::Time::getMillisecondCounter() + 1800;
    }

    // ── Wheel: pan + zoom ───────────────────────────────────────────────────────
    void TimelineView::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& wheel)
    {
        if (e.position.x >= (float) headerWidth)
            suspendFollowForNavigation();
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            // Ctrl/Cmd + wheel → zoom around the cursor so the time under it stays put.
            const double anchorTime = timeForX (e.position.x);
            pxPerSecond = jlimit (kMinPxPerSecond, kMaxPxPerSecond,
                                  pxPerSecond * (1.0f + wheel.deltaY * 1.5f));
            viewStart = jmax (0.0, anchorTime
                                   - (double) (e.position.x - headerWidth) / pxPerSecond);
        }
        else if (e.position.x < (float) headerWidth)
        {
            // Plain wheel over the track headers → scroll the tracks vertically.
            const float delta = wheel.deltaY != 0.0f ? wheel.deltaY : wheel.deltaX;
            scrollTracksBy (-(int) std::round (delta * 220.0f));
            return;   // scrollTracksBy repaints
        }
        else
        {
            // Plain wheel over the timeline → pan horizontally.
            const float delta = wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
            viewStart = jmax (0.0, viewStart - (double) delta * 600.0 / pxPerSecond);
        }
        updateNavWidgets();
        repaint();
    }

    void TimelineView::clampViewTop()
    {
        // contentBottom (natural total height) is refreshed by computeRows. The
        // visible lane area excludes the bottom nav strip.
        const int maxScroll = jmax (0, contentBottom - (getHeight() - navStripH));
        viewTop = jlimit (0, maxScroll, viewTop);
    }

    void TimelineView::scrollTracksBy (int dyPx)
    {
        computeRows();          // refresh contentBottom for the clamp
        viewTop += dyPx;
        clampViewTop();
        updateNavWidgets();     // the thumb has to follow the wheel, not just the drag
        repaint();
    }

    // ── Mouse ───────────────────────────────────────────────────────────────────
    void TimelineView::mouseMove (const MouseEvent& e)
    {
        if (e.position.y >= (float) chordLaneTop && e.position.y < (float) rulerHeight
            && e.position.x >= (float) headerWidth)
        {
            const auto hit = chordHitAt (e.position);
            setMouseCursor (hit.zone == ChordZone::edgeL || hit.zone == ChordZone::edgeR
                                ? MouseCursor::LeftRightResizeCursor
                                : hit.chord.isValid() ? MouseCursor::PointingHandCursor
                                                      : MouseCursor::CrosshairCursor);
            return;
        }
        if (e.position.y < (float) timingRulerHeight && e.mods.isShiftDown())
        {
            setMouseCursor (timeRangeEdgeHit (e.position.x) != 0
                                ? MouseCursor::LeftRightResizeCursor
                                : MouseCursor::CrosshairCursor);
            return;
        }
        // Loop edges on the ruler show a resize cursor.
        if (e.position.y < (float) timingRulerHeight && loopEdgeHit (e.position.x) != 0)
        {
            setMouseCursor (MouseCursor::LeftRightResizeCursor);
            return;
        }

        const auto rows = computeRows();

        // The header's bottom edge resizes the lane — show it before anything
        // else claims the cursor.
        if (e.position.x < (float) headerWidth && e.position.y >= (float) rulerHeight)
        {
            for (const auto& row : rows)
                if (e.position.y >= headerPart (row, TimelineHeaderLayout::Part::resizeGrab).getY()
                    && e.position.y <= (float) (row.yTrack + row.h))
                {
                    setMouseCursor (MouseCursor::UpDownResizeCursor);
                    return;
                }
        }

        for (const auto& lane : computeTakeLanes (rows))
        {
            const float x0 = jmax ((float) headerWidth,
                                   xForTime (model.clipStartSeconds (lane.clip)));
            const float x1 = xForTime (model.clipStartSeconds (lane.clip)
                                       + model.clipLengthSeconds (lane.clip));
            if (Rectangle<float> (x0, (float) lane.y + 3.0f,
                                  jmax (4.0f, x1 - x0), (float) compLaneHeight() - 6.0f)
                    .contains (e.position))
            {
                setMouseCursor (MouseCursor::CrosshairCursor);
                return;
            }
        }

        if (clipEnvelopeClip.isValid() && clipEnvelopeParam.isNotEmpty())
        {
            const auto track = model.trackForClip (clipEnvelopeClip);
            const int trackIndex = model.tracks().indexOf (track);
            if (const auto* row = rowForTrack (trackIndex, rows))
            {
                const auto bounds = clipBounds (clipEnvelopeClip, *row);
                if (e.position.x >= (float) headerWidth && bounds.contains (e.position)
                    && clipEnvelopePointNear (clipEnvelopeClip, clipEnvelopeParam,
                                              bounds, e.position).isValid())
                {
                    setMouseCursor (MouseCursor::PointingHandCursor);
                    return;
                }
            }
        }

        const auto hit  = hitTestClip (e.position, rows);

        // Track fade-handle hover so paint() can brighten the handle.
        {
            auto newHover = (hit.zone == Zone::fadeIn || hit.zone == Zone::fadeOut)
                              ? hit.clip : ValueTree();
            const int newSide = hit.zone == Zone::fadeIn ? 1 : hit.zone == Zone::fadeOut ? 2 : 0;
            if (newHover != hoverFadeClip || newSide != hoverFadeSide)
            {
                hoverFadeClip = newHover;
                hoverFadeSide = newSide;
                repaint();
            }
        }
        {
            auto newHover = hit.zone == Zone::gainLine ? hit.clip : ValueTree();
            if (newHover != hoverGainClip)
            {
                hoverGainClip = newHover;
                repaint();
            }
        }

        switch (hit.zone)
        {
            case Zone::edgeL:
            case Zone::edgeR:   setMouseCursor (MouseCursor::LeftRightResizeCursor); return;
            case Zone::fadeIn:
            case Zone::fadeOut: setMouseCursor (MouseCursor::PointingHandCursor);    return;
            case Zone::gainLine:setMouseCursor (MouseCursor::UpDownResizeCursor);    return;
            case Zone::body:
                setMouseCursor (e.mods.isShiftDown() ? MouseCursor::LeftRightResizeCursor
                                                     : MouseCursor::DraggingHandCursor);
                return;
            case Zone::none:
            default:            break;
        }

        // Automation affordances: points show a hand, curve handles up/down.
        if (const auto al = autoLaneAt (e.position.y, computeAutoLanes (rows));
            al.has_value() && e.position.x >= (float) headerWidth)
        {
            auto track = model.tracks().getChild (al->trackIndex);
            auto lane  = ProjectModel::getLane (track, al->param);
            if (lane.isValid())
            {
                if (pointNear (lane, *al, e.position).isValid())
                {
                    setMouseCursor (MouseCursor::PointingHandCursor);
                    return;
                }
                if (curveHandleNear (lane, *al, e.position).isValid())
                {
                    setMouseCursor (MouseCursor::UpDownResizeCursor);
                    return;
                }
            }
        }

        setMouseCursor (MouseCursor::NormalCursor);
    }

    void TimelineView::mouseDown (const MouseEvent& e)
    {
        if (e.eventComponent == &followButton)
        {
            if (e.mods.isPopupMenu())
            {
                PopupMenu menu;
                menu.addItem (1, "Off", true, followMode == FollowMode::off);
                menu.addItem (2, "Page at screen edge", true, followMode == FollowMode::page);
                menu.addItem (3, "Continuous with look-ahead", true,
                              followMode == FollowMode::continuous);
                auto safe = Component::SafePointer<TimelineView> (this);
                menu.showMenuAsync (PopupMenu::Options().withTargetComponent (&followButton),
                    [safe] (int result)
                    {
                        if (safe != nullptr && result > 0)
                            safe->setFollowMode (static_cast<FollowMode> (result - 1), true);
                    });
            }
            return;
        }

        renameEditor.reset();
        dragMode = Drag::none;
        dragMoved = false;
        draggedPoint = ValueTree();
        dragAnchor = e.position;

        // "Add track", in the ruler's corner above the headers.
        if (addTrackButtonBounds().toFloat().contains (e.position))
        {
            showAddTrackMenu();
            return;
        }

        // The harmony lane owns its own gestures; loop/time selection remains
        // on the timing strip above it.
        if (e.position.y >= (float) chordLaneTop && e.position.y < (float) rulerHeight
            && e.position.x >= (float) headerWidth)
        {
            if (e.mods.isPopupMenu())
            {
                showChordMenu (e.position);
                return;
            }
            const auto hit = chordHitAt (e.position);
            chordPressWasSelected = hit.chord.isValid() && hit.chord == selectedChord;
            selectedChord = hit.chord;
            if (! hit.chord.isValid())
            {
                if (onSeek) onSeek (snapTime (timeForX (e.position.x), e.mods.isAltDown()));
                repaint();
                return;
            }
            if (e.getNumberOfClicks() > 1)
                return; // mouseDoubleClick opens the definition editor

            chordDragStart = model.chordStartSeconds (hit.chord);
            chordDragLength = model.chordLengthSeconds (hit.chord);
            chordPreviousEnd = 0.0;
            chordNextStart = -1.0;
            for (const auto other : model.chords())
            {
                if (other == hit.chord) continue;
                const double start = model.chordStartSeconds (other);
                const double end = start + model.chordLengthSeconds (other);
                if (end <= chordDragStart + 1.0e-8)
                    chordPreviousEnd = jmax (chordPreviousEnd, end);
                if (start >= chordDragStart + chordDragLength - 1.0e-8
                    && (chordNextStart < 0.0 || start < chordNextStart))
                    chordNextStart = start;
            }
            model.undo.beginNewTransaction (
                hit.zone == ChordZone::body ? "Move chord" : "Resize chord");
            dragMode = hit.zone == ChordZone::edgeL ? Drag::chordResizeL
                     : hit.zone == ChordZone::edgeR ? Drag::chordResizeR
                                                    : Drag::chordMove;
            repaint();
            return;
        }

        // Ruler: right-click = marker menu; click a marker flag = jump to it;
        // otherwise drag defines the loop/cycle region.
        if (e.position.y < (float) timingRulerHeight && e.position.x >= (float) headerWidth)
        {
            if (e.mods.isPopupMenu())
            {
                showRulerMenu (e.position);
                return;
            }
            // Shift-drag owns a separate edit range. It never enables, moves or
            // clears the transport loop and never changes selected clip objects.
            const bool wantsScrub = e.mods.isCommandDown() || e.mods.isCtrlDown()
                                 || rulerDrag == RulerDrag::scrub;
            if (e.mods.isShiftDown() || (rulerDrag == RulerDrag::timeRange && ! wantsScrub))
            {
                if (const int edge = timeRangeEdgeHit (e.position.x); edge != 0)
                    dragMode = edge == 1 ? Drag::timeEdgeL : Drag::timeEdgeR;
                else
                {
                    dragMode = Drag::timeRegion;
                    timeRangeDragStart = timeForX (e.position.x);
                }
                return;
            }
            // Grab an existing loop edge to resize it.
            if (const int edge = loopEdgeHit (e.position.x); edge != 0)
            {
                dragMode = (edge == 1) ? Drag::loopEdgeL : Drag::loopEdgeR;
                return;
            }
            if (auto m = markerAt (e.position.x); m.isValid())
            {
                if (onSeek) onSeek (model.markerTimeSeconds (m));
                return;
            }

            // Clicking inside a section's band loops it. That is what makes a
            // section worth having rather than a coloured stripe: "play the
            // chorus over and over" is one click.
            for (const auto sec : model.markers())
            {
                if (! ProjectModel::isSection (sec))
                    continue;
                const double from = model.markerTimeSeconds (sec);
                const double to   = from + model.markerLengthSeconds (sec);
                if (e.position.x < xForTime (from) || e.position.x > xForTime (to))
                    continue;

                loopStart = from;
                loopEnd   = to;
                loopOn    = true;
                if (onLoopChanged) onLoopChanged (true, loopStart, loopEnd);
                if (onSeek) onSeek (from);
                repaint();
                return;
            }
            // Cmd/Ctrl-drag SCRUBS: the playhead follows the mouse. Plain drag
            // keeps drawing a loop region, which is the gesture already in
            // people's hands - a new one earns a modifier rather than
            // displacing the old one.
            if (wantsScrub)
            {
                dragMode = Drag::scrub;
                if (onSeek) onSeek (snapTime (timeForX (e.position.x), e.mods.isAltDown()));
                return;
            }

            // Otherwise a drag draws a new loop; a plain click just seeks (the
            // loop persists). Save the existing loop so a slight mouse wobble
            // during a seek click never wipes the visual loop while the engine
            // keeps looping.
            dragMode = Drag::loopRegion;
            loopDragStart = timeForX (e.position.x);
            loopOrigOn    = loopOn;
            loopOrigStart = loopStart;
            loopOrigEnd   = loopEnd;
            return;
        }

        const auto rows = computeRows();

        // Comp take lane: click picks the whole pass; dragging paints only the
        // chosen region into the active comp. Defer the edit until mouseUp so a
        // swipe never briefly replaces the whole take first.
        for (const auto& lane : computeTakeLanes (rows))
            if (e.position.y >= (float) lane.y && e.position.y < (float) (lane.y + compLaneHeight()))
            {
                const double start = model.clipStartSeconds (lane.clip);
                const double end = start + model.clipLengthSeconds (lane.clip);
                const float x0 = jmax ((float) headerWidth, xForTime (start));
                const float x1 = xForTime (end);
                if (e.position.x >= x0 && e.position.x <= x1)
                {
                    if (e.mods.isPopupMenu())
                        return;
                    dragMode = Drag::takeComp;
                    compDragTake = lane.clip;
                    compDragAnchor = jlimit (
                        start, end,
                        snapTime (timeForX (e.position.x), e.mods.isAltDown()));
                    compDragFrom = compDragTo = compDragAnchor;
                    return;
                }
            }

        // An exposed clip envelope lives above the ordinary clip move surface.
        // Only point handles consume a single click; the rest of the clip keeps
        // all of its familiar move/trim/fade gestures.
        if (clipEnvelopeClip.isValid() && clipEnvelopeParam.isNotEmpty())
        {
            const int trackIndex = model.tracks().indexOf (model.trackForClip (clipEnvelopeClip));
            if (const auto* envelopeRow = rowForTrack (trackIndex, rows))
            {
                const auto bounds = clipBounds (clipEnvelopeClip, *envelopeRow);
                if (e.position.x >= (float) headerWidth && bounds.contains (e.position))
                {
                    // As on an automation lane: the Pen draws a point where it
                    // is pressed and keeps hold of it, the Eraser removes the
                    // point it is pressed on. A double-click does either.
                    const auto pressed = clipEnvelopePointNear (
                        clipEnvelopeClip, clipEnvelopeParam, bounds, e.position);
                    if (tool == Tool::erase && pressed.isValid() && ! e.mods.isPopupMenu())
                    {
                        model.undo.beginNewTransaction ("Edit clip envelope");
                        model.removeAutomationPoint (pressed);
                        repaint();
                        return;
                    }
                    if (tool == Tool::draw && ! pressed.isValid() && ! e.mods.isPopupMenu())
                    {
                        model.undo.beginNewTransaction ("Edit clip envelope");
                        const double local = snapTime (timeForX (e.position.x), false)
                                           - model.clipStartSeconds (clipEnvelopeClip);
                        draggedPoint = model.addClipAutomationPoint (
                            clipEnvelopeClip, clipEnvelopeParam,
                            jlimit (0.0, model.clipLengthSeconds (clipEnvelopeClip), local),
                            clipEnvelopeValueForY (clipEnvelopeParam, bounds, e.position.y));
                        dragClip = clipEnvelopeClip;
                        selectedClip = clipEnvelopeClip;
                        selectedTrack = trackIndex;
                        dragMode = Drag::clipAutoPoint;
                        repaint();
                        return;
                    }
                    if (auto point = pressed; point.isValid())
                    {
                        if (e.mods.isPopupMenu())
                        {
                            showClipEnvelopePointMenu (point);
                            return;
                        }
                        model.undo.beginNewTransaction ("Move clip envelope point");
                        draggedPoint = point;
                        dragClip = clipEnvelopeClip;
                        selectedClip = clipEnvelopeClip;
                        selectedTrack = trackIndex;
                        dragMode = Drag::clipAutoPoint;
                        clipEnvelopePressOnPoint = true;   // if it does not move, its menu opens
                        return;
                    }
                }
            }
        }

        // Clip gestures first — they sit on top of everything in the lane.
        if (auto hit = hitTestClip (e.position, rows); hit.zone != Zone::none)
        {
            // Grabbing a clip that's already in the marquee selection keeps the
            // whole set (so the group moves together); grabbing any other clip
            // resets the selection to just that one.
            if (selectedClips.indexOf (hit.clip) < 0)
            {
                selectedClips.clearQuick();
                selectedClips.add (hit.clip);
            }
            selectedClip  = hit.clip;
            selectedTrack = hit.trackIndex;
            dragClip      = hit.clip;
            dragOrigStart  = model.clipStartSeconds (hit.clip);
            dragOrigLength = model.clipLengthSeconds (hit.clip);
            dragOrigOffset = model.clipOffsetSeconds (hit.clip);
            dragOrigFadeIn  = model.clipFadeInSeconds (hit.clip);
            dragOrigFadeOut = model.clipFadeOutSeconds (hit.clip);
            dragOrigGainDb  = ProjectModel::getClipGainDb (hit.clip);
            dragOrigLooping = ProjectModel::getClipLooping (hit.clip);
            dragAutoLooped  = false;
            dragOrigTrack   = hit.trackIndex;
            dragSnapAnchorOffset = 0.0;
            dragSnapAnchorIsTransient = false;
            dragSnapKind = arrangement_snap::Kind::none;
            dragRollLeft = dragRollRight = ValueTree();

            if (e.mods.isPopupMenu())
            {
                showClipMenu (hit.clip);
                dragClip = ValueTree();
                repaint();
                return;
            }

            // A non-select tool acts on the clip immediately - one click, one
            // edit, no modifier to remember.
            if (tool != Tool::select && applyToolTo (hit.clip, timeForX (e.position.x)))
            {
                dragClip = ValueTree();
                repaint();
                return;
            }

            switch (hit.zone)
            {
                case Zone::body:
                    if (e.mods.isShiftDown() || clipDrag == ClipDrag::slip)
                    {
                        model.undo.beginNewTransaction ("Slip clip content");
                        dragMode = Drag::clipSlip;
                    }
                    else
                    {
                        model.undo.beginNewTransaction ("Move clip");
                        dragMode = Drag::clipMove;
                    }
                    break;
                case Zone::gainLine:
                    model.undo.beginNewTransaction ("Clip gain");
                    dragMode = Drag::clipGain;
                    break;
                case Zone::edgeL:
                case Zone::edgeR:
                {
                    // Cmd/Ctrl + drag an AUDIO clip's edge = time-stretch (rubber-band
                    // the audio); Shift + a SHARED edge = roll; plain drag = trim.
                    auto src = model.getSourceById (hit.clip[ids::contentRef]);
                    const bool audio   = src.isValid() && src[ids::type].toString() == "audio";
                    const bool stretch = (e.mods.isCommandDown() || e.mods.isCtrlDown()
                                          || clipDrag == ClipDrag::stretch) && audio;
                    const bool left    = hit.zone == Zone::edgeL;
                    if ((e.mods.isShiftDown() || clipDrag == ClipDrag::roll) && ! stretch)
                    {
                        const double boundary = left ? dragOrigStart
                                                     : dragOrigStart + dragOrigLength;
                        for (auto candidate : hit.clip.getParent())
                        {
                            if (candidate == hit.clip || ! candidate.hasType (ids::Clip))
                                continue;

                            const double candidateStart = model.clipStartSeconds (candidate);
                            const double candidateEnd = candidateStart
                                                      + model.clipLengthSeconds (candidate);
                            if (left && std::abs (candidateEnd - boundary) <= 1.0e-4)
                            {
                                dragRollLeft = candidate;
                                dragRollRight = hit.clip;
                                break;
                            }
                            if (! left && std::abs (candidateStart - boundary) <= 1.0e-4)
                            {
                                dragRollLeft = hit.clip;
                                dragRollRight = candidate;
                                break;
                            }
                        }

                        if (dragRollLeft.isValid() && dragRollRight.isValid())
                        {
                            model.undo.beginNewTransaction ("Roll clip boundary");
                            dragRollBoundary = boundary;
                            dragMode = Drag::clipRoll;
                        }
                        else
                        {
                            dragClip = ValueTree();
                            if (onStatus) onStatus ("Roll edit needs two clips sharing that edge");
                        }
                    }
                    else if (stretch)
                    {
                        model.undo.beginNewTransaction ("Stretch clip");
                        dragOrigStretch = ProjectModel::getClipStretchRatio (hit.clip);
                        dragMode = left ? Drag::clipStretchL : Drag::clipStretchR;
                    }
                    else
                    {
                        model.undo.beginNewTransaction ("Trim clip");
                        dragOrigClipCopy = hit.clip.createCopy();
                        dragMode = left ? Drag::clipTrimL : Drag::clipTrimR;
                    }
                    break;
                }
                case Zone::fadeIn:  model.undo.beginNewTransaction ("Fade in");    dragMode = Drag::clipFadeIn;  break;
                case Zone::fadeOut: model.undo.beginNewTransaction ("Fade out");   dragMode = Drag::clipFadeOut; break;
                case Zone::none:
                default: break;
            }

            // Capture phase-locked EditGroup peer snapshots for every clip drag
            // mode so multi-mic recordings move, trim, roll, stretch, and fade
            // in exact sample-locked unison.
            groupEditOrig.clear();
            groupRollPairs.clear();
            if (dragMode == Drag::clipMove)
            {
                groupMoveOrig.clear();
                auto appendMoveClip = [&] (const ValueTree& c)
                {
                    if (! c.isValid()) return;
                    for (const auto& existing : groupMoveOrig)
                        if (existing.first == c) return;
                    groupMoveOrig.push_back ({ c, model.clipStartSeconds (c) });
                };
                for (auto& c : selectedClips)
                    for (auto peer : model.findEditGroupPeerClips (c))
                        appendMoveClip (peer);
                for (auto peer : model.findEditGroupPeerClips (hit.clip))
                    appendMoveClip (peer);

                // A visible transient close to the grab point becomes the
                // clip's sync anchor. The boundary remains the anchor elsewhere,
                // so ordinary clip dragging keeps its established feel.
                if (transientSnap)
                {
                    const double grabbedAt = timeForX (e.position.x);
                    const double grabThreshold = 12.0 / juce::jmax (1.0f, pxPerSecond);
                    double nearestDistance = grabThreshold;
                    for (double transient : transientTimesForClip (hit.clip))
                    {
                        const double distance = std::abs (transient - grabbedAt);
                        if (distance <= nearestDistance)
                        {
                            nearestDistance = distance;
                            dragSnapAnchorOffset = transient - dragOrigStart;
                            dragSnapAnchorIsTransient = true;
                        }
                    }
                }
            }
            else if (dragMode == Drag::clipTrimL || dragMode == Drag::clipTrimR
                     || dragMode == Drag::clipStretchL || dragMode == Drag::clipStretchR
                     || dragMode == Drag::clipFadeIn || dragMode == Drag::clipFadeOut)
            {
                for (auto peer : model.findEditGroupPeerClips (hit.clip))
                {
                    if (! peer.isValid()) continue;
                    GroupEditOrig snap;
                    snap.clip        = peer;
                    snap.origCopy    = peer.createCopy();
                    snap.origStart   = model.clipStartSeconds (peer);
                    snap.origLength  = model.clipLengthSeconds (peer);
                    snap.origOffset  = model.clipOffsetSeconds (peer);
                    snap.origStretch = ProjectModel::getClipStretchRatio (peer);
                    snap.origLooping = ProjectModel::getClipLooping (peer);
                    groupEditOrig.push_back (std::move (snap));
                }
            }
            else if (dragMode == Drag::clipRoll && dragRollLeft.isValid() && dragRollRight.isValid())
            {
                groupRollPairs.push_back ({ dragRollLeft, dragRollRight });
                const auto leaderTrack = dragRollLeft.getParent().getParent();
                for (auto peerTrack : model.activeEditGroupPeers (leaderTrack, false))
                {
                    if (peerTrack == leaderTrack) continue;
                    ValueTree peerL, peerR;
                    for (auto c : peerTrack.getChildWithName (ids::Clips))
                    {
                        const double cs = model.clipStartSeconds (c);
                        const double ce = cs + model.clipLengthSeconds (c);
                        if (std::abs (ce - dragRollBoundary) <= 2.0e-3) peerL = c;
                        if (std::abs (cs - dragRollBoundary) <= 2.0e-3) peerR = c;
                    }
                    if (peerL.isValid() && peerR.isValid())
                        groupRollPairs.push_back ({ peerL, peerR });
                }
            }
            repaint();
            return;
        }

        const auto* row = rowAt (e.position.y, rows);
        if (row == nullptr)
        {
            // Empty space below the tracks: right-click to add a track.
            if (e.mods.isPopupMenu())
                showAddTrackMenu();
            return;
        }

        const bool inHeader = e.position.x < (float) headerWidth;
        const bool inAuto   = row->yAuto >= 0 && e.position.y >= (float) row->yAuto;

        if (inHeader)
        {
            // Group collapse triangle (bus/return): hide/show its member lanes.
            if (row->isGroup && TimelineHeaderLayout::hit (headerLayoutInput (*row), TimelineHeaderLayout::Part::triangle)
                                    .contains (e.position))
            {
                const auto id = model.tracks().getChild (row->trackIndex)[ids::id].toString();
                if (isGroupCollapsed (id)) collapsedGroups.erase (id);
                else                       collapsedGroups.insert (id);
                repaint();
                return;
            }

            // Comp-takes badge: expand/collapse the track's take lanes
            // (synced across active comp-linked EditGroup peers).
            if (auto tb = TimelineHeaderLayout::hit (headerLayoutInput (*row), TimelineHeaderLayout::Part::takes);
                ! tb.isEmpty() && tb.contains (e.position))
            {
                const auto track = model.tracks().getChild (row->trackIndex);
                const auto trackId = trackIdForIndex (row->trackIndex);
                const bool expand = takesExpanded.count (trackId) == 0;
                for (const auto& peer : model.activeEditGroupPeers (track, true))
                {
                    const auto pid = peer[ids::id].toString();
                    if (pid.isEmpty()) continue;
                    if (expand) takesExpanded.insert (pid);
                    else        takesExpanded.erase (pid);
                }
                repaint();
                return;
            }

            if (inAuto)
            {
                // The lane's header: its mode button chooses how the track's
                // automation is written; the rest opens the lane's options.
                if (const auto al = autoLaneAt (e.position.y, computeAutoLanes (rows)))
                {
                    if (TimelineHeaderLayout::laneModeButton (headerWidth, al->y, automationLaneHeight())
                            .contains (e.position))
                        showAutoModeMenu (al->trackIndex);
                    else
                        showAutoLaneMenu (al->trackIndex, al->param);
                }
                return;
            }

            // Right-click a track header, outside its automation lane.
            if (e.mods.isPopupMenu())
            {
                showTrackColourMenu (model.tracks().getChild (row->trackIndex));
                return;
            }

            // The chip at the left of the header opens the same track options
            // (rename, colour, freeze, duplicate, delete) without a right-click.
            if (headerPart (*row, TimelineHeaderLayout::Part::chip).contains (e.position))
            {
                selectedTrack = row->trackIndex;
                repaint();
                showTrackColourMenu (model.tracks().getChild (row->trackIndex));
                return;
            }

            auto headerTrack = model.tracks().getChild (row->trackIndex);
            if (! row->isFolder)
            {
                // Mute / Solo / Arm (undoable, mirrors the mixer strip).
                const auto hb = headerButtons (*row);
                if (hb.mute.contains (e.position))
                {
                    model.undo.beginNewTransaction ("Mute");
                    model.setTrackMute (headerTrack, ! ProjectModel::getTrackMute (headerTrack));
                    repaint();
                    return;
                }
                if (hb.solo.contains (e.position))
                {
                    model.undo.beginNewTransaction ("Solo");
                    model.setTrackSolo (headerTrack, ! ProjectModel::getTrackSolo (headerTrack));
                    repaint();
                    return;
                }
                if (hb.hasArm && hb.arm.contains (e.position))
                {
                    model.undo.beginNewTransaction ("Arm track");
                    model.setTrackArmed (headerTrack, ! ProjectModel::getTrackArmed (headerTrack));
                    repaint();
                    return;
                }

                const auto badge = headerPart (*row, TimelineHeaderLayout::Part::automation);
                if (badge.contains (e.position))
                {
                    const auto trackId = trackIdForIndex (row->trackIndex);
                    if (autoOpen.count (trackId))
                        autoOpen.erase (trackId);
                    else
                        autoOpen[trackId] = StringArray { shownParam (row->trackIndex) };
                    repaint();
                    return;
                }
            }

            // Bottom few pixels of the header resize the lane instead of
            // starting a reorder - the same grab convention as a clip edge.
            if (e.position.y >= headerPart (*row, TimelineHeaderLayout::Part::resizeGrab).getY())
            {
                selectedTrack = row->trackIndex;
                dragMode = Drag::trackResize;
                dragTrackIndex = row->trackIndex;
                // The STORED height, not the on-screen one: row->h has the
                // vertical zoom baked in, and we write back unzoomed values.
                dragOrigTrackH = ProjectModel::getTrackHeight (
                    model.tracks().getChild (row->trackIndex), trackHeight);
                model.undo.beginNewTransaction ("Track height");
                repaint();
                return;
            }

            selectedTrack = row->trackIndex;
            dragMode = Drag::trackDrag;        // reorder, route to bus, or organise in folder
            dragTrackIndex = row->trackIndex;
            dragMoved = false;
            trackDropBus = {};
            trackDropFolder = {};
            trackDropIndex = -1;
            repaint();
            return;
        }

        if (inAuto)
        {
            const auto autoLanes = computeAutoLanes (rows);
            const auto al = autoLaneAt (e.position.y, autoLanes);
            if (! al)
                return;

            auto track = model.tracks().getChild (al->trackIndex);
            auto lane  = ProjectModel::getLane (track, al->param);

            // The Pen draws a point where it is pressed (and keeps hold of it,
            // so it can be dragged into place); the Eraser removes the point
            // it is pressed on. A double-click does either with any tool.
            if (tool == Tool::erase && lane.isValid() && e.position.x >= (float) headerWidth)
            {
                if (auto point = pointNear (lane, *al, e.position); point.isValid())
                {
                    model.undo.beginNewTransaction ("Delete automation point");
                    model.removeAutomationPoint (point);
                    repaint();
                }
                return;
            }
            if (tool == Tool::draw && e.position.x >= (float) headerWidth
                && ! (lane.isValid() && pointNear (lane, *al, e.position).isValid()))
            {
                lane = model.getOrCreateLane (track, al->param);
                model.undo.beginNewTransaction ("Add automation point");
                draggedPoint = model.addAutomationPoint (lane, timeForX (e.position.x),
                                                         valueForY (e.position.y, *al));
                dragMode = Drag::autoPoint;
                repaint();
                return;
            }

            if (lane.isValid())
            {
                if (auto point = pointNear (lane, *al, e.position); point.isValid())
                {
                    model.undo.beginNewTransaction ("Move automation point");
                    draggedPoint = point;
                    dragMode = Drag::autoPoint;
                    return;
                }
                // A bend handle between two points: drag it to curve the segment;
                // right-click straightens it.
                if (auto seg = curveHandleNear (lane, *al, e.position); seg.isValid())
                {
                    if (e.mods.isPopupMenu())
                    {
                        model.undo.beginNewTransaction ("Straighten segment");
                        model.setAutomationPointCurve (seg, 0.0f);
                        repaint();
                        return;
                    }
                    model.undo.beginNewTransaction ("Curve automation segment");
                    draggedPoint = seg;
                    dragMode = Drag::autoCurve;
                    return;
                }
            }
            return;
        }

        // Right-click on an empty MIDI lane: create an empty clip to draw into.
        if (e.mods.isPopupMenu())
        {
            auto track = model.tracks().getChild (row->trackIndex);
            if (track[ids::kind].toString() == "midi")
            {
                const double t = snapTime (timeForX (e.position.x), false);
                PopupMenu menu;
                menu.addItem (1, "Create MIDI clip");
                menu.showMenuAsync (PopupMenu::Options(),
                    [this, track, t] (int result) mutable
                    {
                        if (result != 1)
                            return;
                        model.undo.beginNewTransaction ("Create MIDI clip");
                        const double fourBeats = 4.0 * 60.0 / model.getBpm();
                        model.addClip (track, model.addMidiSource(), t, fourBeats, "MIDI clip");
                    });
            }
            return;
        }

        // Draw tool on an empty MIDI lane: place a one-bar clip to draw into,
        // which is the whole point of having a pen. Audio lanes have nothing to
        // draw, so the tool falls through to a normal click there.
        if (tool == Tool::draw)
        {
            auto track = model.tracks().getChild (row->trackIndex);
            if (track.isValid() && track[ids::kind].toString() == "midi")
            {
                model.undo.beginNewTransaction ("Draw MIDI clip");
                const double start = snapTime (timeForX (e.position.x), false);
                const double startQ = model.secondsToBeats (start);
                const double bar = model.beatSpanToSeconds (
                    startQ, model.timeSignatureMap().quartersPerBarAt (startQ));
                selectedClip = model.addClip (track, model.addMidiSource(),
                                              start, bar, "MIDI clip");
                selectedTrack = row->trackIndex;
                repaint();
                return;
            }
        }

        // Empty lane: a drag rubber-bands a multi-selection; a plain click
        // clears the selection and seeks (resolved in mouseUp).
        selectedClip = ValueTree();
        selectedClips.clearQuick();
        dragMode = Drag::marquee;
        marqueeStart = e.position;
        marqueeRect = {};
        repaint();
    }

    bool TimelineView::routingWouldCycle (const juce::String& draggedId, const juce::String& busId) const
    {
        // Routing dragged → bus loops if bus (or its output chain) leads back to dragged.
        auto node = model.getTrackById (busId);
        for (int hops = 0; node.isValid() && hops < 256; ++hops)
        {
            if (node[ids::id].toString() == draggedId)
                return true;
            node = model.getTrackById (ProjectModel::getTrackOutput (node));
        }
        return false;
    }

    void TimelineView::mouseDrag (const MouseEvent& e)
    {
        if ((dragMode == Drag::chordMove || dragMode == Drag::chordResizeL
             || dragMode == Drag::chordResizeR) && selectedChord.isValid())
        {
            const bool noSnap = e.mods.isAltDown();
            const double dt = (double) (e.position.x - dragAnchor.x) / pxPerSecond;
            if (dragMode == Drag::chordMove)
            {
                const double proposed = snapTime (chordDragStart + dt, noSnap);
                const double start = chord_track::clampedMoveStart (
                    proposed, chordDragLength, chordPreviousEnd, chordNextStart);
                model.setChordSpanSeconds (selectedChord, start, chordDragLength);
            }
            else if (dragMode == Drag::chordResizeL)
            {
                const double end = chordDragStart + chordDragLength;
                const double start = jlimit (
                    chordPreviousEnd, end - 0.05,
                    snapTime (chordDragStart + dt, noSnap));
                model.setChordSpanSeconds (selectedChord, start, end - start);
            }
            else
            {
                double end = snapTime (chordDragStart + chordDragLength + dt, noSnap);
                if (chordNextStart >= 0.0) end = jmin (end, chordNextStart);
                end = jmax (chordDragStart + 0.05, end);
                model.setChordSpanSeconds (selectedChord, chordDragStart,
                                           end - chordDragStart);
            }
            if (e.getDistanceFromDragStart() > 3) dragMoved = true;
            repaint();
            return;
        }

        if (dragMode == Drag::takeComp)
        {
            if (! compDragTake.isValid())
                return;
            const double start = model.clipStartSeconds (compDragTake);
            const double end = start + model.clipLengthSeconds (compDragTake);
            const double at = jlimit (
                start, end,
                snapTime (timeForX (e.position.x), e.mods.isAltDown()));
            compDragFrom = jmin (compDragAnchor, at);
            compDragTo   = jmax (compDragAnchor, at);
            if (e.getDistanceFromDragStart() > 3)
                dragMoved = true;
            repaint();
            return;
        }

        if (dragMode == Drag::marquee)
        {
            if (e.getDistanceFromDragStart() > 3) dragMoved = true;
            marqueeRect = Rectangle<float> (marqueeStart, e.position)
                              .getIntersection ({ (float) headerWidth, (float) rulerHeight,
                                                  (float) (getWidth() - headerWidth),
                                                  (float) (getHeight() - rulerHeight - navStripH) });
            updateMarqueeSelection (marqueeRect);
            repaint();
            return;
        }

        if (dragMode == Drag::trackResize)
        {
            if (auto track = model.tracks().getChild (dragTrackIndex); track.isValid())
            {
                // Live resize: the model clamps, so dragging past the limits
                // just stops rather than doing something strange. The mouse
                // delta is in screen px, so divide by the zoom to get back to
                // the stored (unzoomed) height - otherwise the lane would run
                // away from the cursor whenever vertical zoom is not 1.
                model.setTrackHeight (track, dragOrigTrackH
                                                 + juce::roundToInt (e.getDistanceFromDragStartY()
                                                                     / (vZoom * densityScale())));
                repaint();
            }
            return;
        }

        if (dragMode == Drag::trackDrag)
        {
            if (! dragMoved && e.getDistanceFromDragStart() < 6)
                return;
            dragMoved = true;

            const auto rows  = computeRows();
            const auto* over = rowAt (e.position.y, rows);
            trackDropBus = {};
            trackDropFolder = {};
            trackDropIndex = -1;
            if (over != nullptr && over->trackIndex != dragTrackIndex)
            {
                const auto overTrack = model.tracks().getChild (over->trackIndex);
                if (over->isFolder)
                    trackDropFolder = overTrack[ids::id].toString();
                else if (over->isGroup)
                    trackDropBus = overTrack[ids::id].toString();   // drop onto a bus → route there
                else
                    trackDropIndex = over->trackIndex;              // otherwise reorder before this lane
            }
            repaint();
            return;
        }

        if (dragMode == Drag::scrub)
        {
            if (onSeek) onSeek (snapTime (timeForX (e.position.x), e.mods.isAltDown()));
            repaint();
            return;
        }

        if (dragMode == Drag::loopRegion)
        {
            if (e.getDistanceFromDragStart() > 3)
                dragMoved = true;
            if (dragMoved)
            {
                const bool noSnap = e.mods.isAltDown();
                const double t      = snapTime (timeForX (e.position.x), noSnap);
                const double anchor = snapTime (loopDragStart, noSnap);
                loopStart = jmin (anchor, t);
                loopEnd   = jmax (anchor, t);
                repaint();
            }
            return;
        }

        if (dragMode == Drag::timeRegion)
        {
            if (e.getDistanceFromDragStart() > 3)
                dragMoved = true;
            if (dragMoved)
            {
                const bool noSnap = e.mods.isAltDown();
                const double at = snapTime (timeForX (e.position.x), noSnap);
                const double anchor = snapTime (timeRangeDragStart, noSnap);
                timeRange.setFromDrag (anchor, at);
                repaint();
            }
            return;
        }

        if (dragMode == Drag::timeEdgeL || dragMode == Drag::timeEdgeR)
        {
            const double at = snapTime (timeForX (e.position.x), e.mods.isAltDown());
            timeRange.moveEdge (dragMode == Drag::timeEdgeL ? 1 : 2, at);
            dragMoved = true;
            repaint();
            return;
        }

        if (dragMode == Drag::loopEdgeL || dragMode == Drag::loopEdgeR)
        {
            const double t = snapTime (jmax (0.0, timeForX (e.position.x)), e.mods.isAltDown());
            if (dragMode == Drag::loopEdgeL) loopStart = jmin (t, loopEnd - 0.05);
            else                             loopEnd   = jmax (t, loopStart + 0.05);
            dragMoved = true;
            repaint();
            return;
        }

        const auto rows = computeRows();
        const bool noSnap = e.mods.isAltDown();
        const double dt = (double) (e.position.x - dragAnchor.x) / pxPerSecond;

        if (e.getDistanceFromDragStart() > 3)
            dragMoved = true;

        switch (dragMode)
        {
            case Drag::clipMove:
            {
                const double rawStart = dragOrigStart + dt;
                const auto snapped = snapTimeMagneticResult (
                    rawStart + dragSnapAnchorOffset, noSnap, dragClip);
                const double newStart = arrangement_snap::startForSnappedAnchor (
                    snapped.time, dragSnapAnchorOffset);
                dragSnapKind = snapped.kind;
                model.moveClip (dragClip, newStart);

                if (groupMoveOrig.size() > 1)
                {
                    // Group move: shift every selected clip by the SAME delta,
                    // clamped against the earliest clip so hitting time 0 never
                    // crushes relative spacing between selected clips.
                    double minOrigStart = dragOrigStart;
                    for (const auto& pr : groupMoveOrig)
                        if (pr.first.isValid())
                            minOrigStart = jmin (minOrigStart, pr.second);
                    const double applied = jmax (-minOrigStart, newStart - dragOrigStart);
                    model.moveClip (dragClip, jmax (0.0, dragOrigStart + applied));
                    for (auto& pr : groupMoveOrig)
                        if (pr.first.isValid() && pr.first != dragClip)
                            model.moveClip (pr.first, jmax (0.0, pr.second + applied));
                }
                // Vertical: hop to a compatible content lane (audio→audio or
                // MIDI→MIDI). The model repeats this validation so imports or
                // future callers cannot sneak a clip onto a bus/VCA/wrong lane.
                else if (const auto* row = rowAt (e.position.y, rows))
                {
                    auto destTrack = model.tracks().getChild (row->trackIndex);
                    const auto source = model.getSourceById (dragClip[ids::contentRef]);
                    const auto contentKind = source.getProperty (ids::type).toString();
                    if (row->trackIndex != model.tracks().indexOf (dragClip.getParent().getParent())
                        && destTrack[ids::kind].toString() == contentKind
                        && e.position.y < (float) (row->yTrack + row->h))
                    {
                        if (model.moveClipToTrack (dragClip, destTrack))
                            selectedTrack = row->trackIndex;
                    }
                }
                break;
            }

            case Drag::clipSlip:
                // Moving the visible content right reveals earlier source
                // material, hence the inverse sign. Clip bounds and lane stay
                // fixed and the source offset clamps at its natural beginning.
                model.slipClipContentByTimelineDelta (
                    dragClip, dragOrigOffset, dragOrigStart, dt);
                break;

            case Drag::clipRoll:
            {
                const auto snapped = snapTimeMagneticResult (
                    dragRollBoundary + dt, noSnap, {}, true);
                dragSnapKind = snapped.kind;
                if (groupRollPairs.size() > 1)
                {
                    for (auto& pr : groupRollPairs)
                        if (pr.first.isValid() && pr.second.isValid())
                            model.rollClipBoundary (pr.first, pr.second, snapped.time);
                }
                else
                {
                    model.rollClipBoundary (dragRollLeft, dragRollRight, snapped.time);
                }
                break;
            }

            case Drag::clipGain:
            {
                float dbPerPixel = 0.5f;
                if (const auto* row = rowForTrack (dragOrigTrack, rows))
                {
                    const auto bounds = clipBounds (dragClip, *row);
                    const float header = jmin (15.0f, bounds.getHeight() * 0.32f);
                    dbPerPixel = 36.0f / jmax (12.0f, bounds.getHeight() - header - 6.0f);
                }
                if (e.mods.isShiftDown())
                    dbPerPixel = 0.1f;
                const float db = dragOrigGainDb
                               - (e.position.y - dragAnchor.y) * dbPerPixel;
                model.setClipGainDb (dragClip, std::round (db * 10.0f) / 10.0f);
                break;
            }

            case Drag::clipAutoPoint:
            {
                if (! dragClip.isValid() || ! draggedPoint.isValid()
                    || clipEnvelopeParam.isEmpty())
                    break;
                const int trackIndex = model.tracks().indexOf (model.trackForClip (dragClip));
                if (const auto* row = rowForTrack (trackIndex, rows))
                {
                    const auto bounds = clipBounds (dragClip, *row);
                    const double local = snapTime (timeForX (e.position.x), noSnap)
                                       - model.clipStartSeconds (dragClip);
                    model.moveClipAutomationPoint (
                        dragClip, draggedPoint,
                        jlimit (0.0, model.clipLengthSeconds (dragClip), local),
                        clipEnvelopeValueForY (clipEnvelopeParam, bounds, e.position.y));
                }
                break;
            }

            case Drag::clipTrimL:
            {
                // The left edge moves; the audio/MIDI underneath stays anchored.
                // Always map relative to `dragOrigClipCopy` (the unmutated clip
                // snapshot from mouseDown) so repeated drag events never
                // compound `contentOffset`, and allow leftward un-trimming back
                // toward contentOffset == 0.
                const auto& refClip = dragOrigClipCopy.isValid() ? dragOrigClipCopy : dragClip;
                const auto snapped = snapTimeMagneticResult (
                    dragOrigStart + dt, noSnap, dragClip, true);
                dragSnapKind = snapped.kind;

                // Estimate local source-per-output slope for leftward un-trimming
                // and tiny zero-cross adjustments.
                const double probeOut = jmin (0.01, jmax (1.0e-4, dragOrigLength * 0.5));
                const double probeSrc = model.clipSourceOffsetAtOutput (refClip, probeOut) - dragOrigOffset;
                const double baseSlope = probeSrc > 1.0e-9 ? probeSrc / probeOut : 1.0;
                const double maxReveal = dragOrigOffset > 0.0
                    ? jmin (dragOrigStart, dragOrigOffset / jmax (1.0e-6, baseSlope))
                    : 0.0;

                double newStart = jlimit (jmax (0.0, dragOrigStart - maxReveal),
                                          dragOrigStart + dragOrigLength - 0.05,
                                          snapped.time);
                double delta = newStart - dragOrigStart;

                auto offsetForDelta = [&] (double d) -> double
                {
                    if (d >= 0.0)
                        return model.clipSourceOffsetAtOutput (refClip, d);
                    return jmax (0.0, dragOrigOffset + d * baseSlope);
                };

                const double mappedOffset = offsetForDelta (delta);
                const double snappedOffset = noSnap
                    ? mappedOffset : snapContentToZeroCross (refClip, mappedOffset);
                const double sourcePerOutput = std::abs (delta) > 1.0e-8
                    ? (mappedOffset - dragOrigOffset) / delta : baseSlope;
                delta = jlimit (-maxReveal, dragOrigLength - 0.05,
                                delta + (snappedOffset - mappedOffset) / jmax (1.0e-6, sourcePerOutput));

                // Phase-locked multi-track trim: clamp `delta` against the
                // tightest valid bound across every EditGroup peer, then apply
                // the EXACT same delta to all peers so phase lock never drifts.
                if (groupEditOrig.size() > 1)
                {
                    double minDelta = -maxReveal;
                    double maxDelta = dragOrigLength - 0.05;
                    for (const auto& peer : groupEditOrig)
                    {
                        if (! peer.clip.isValid()) continue;
                        const double pProbe = jmin (0.01, jmax (1.0e-4, peer.origLength * 0.5));
                        const double pSrc = model.clipSourceOffsetAtOutput (peer.origCopy, pProbe) - peer.origOffset;
                        const double pSlope = pSrc > 1.0e-9 ? pSrc / pProbe : 1.0;
                        const double pReveal = peer.origOffset > 0.0
                            ? jmin (peer.origStart, peer.origOffset / jmax (1.0e-6, pSlope)) : 0.0;
                        minDelta = jmax (minDelta, -pReveal);
                        maxDelta = jmin (maxDelta, peer.origLength - 0.05);
                    }
                    delta = jlimit (minDelta, maxDelta, delta);
                    for (auto& peer : groupEditOrig)
                    {
                        if (! peer.clip.isValid()) continue;
                        const double pProbe = jmin (0.01, jmax (1.0e-4, peer.origLength * 0.5));
                        const double pSrc = model.clipSourceOffsetAtOutput (peer.origCopy, pProbe) - peer.origOffset;
                        const double pSlope = pSrc > 1.0e-9 ? pSrc / pProbe : 1.0;
                        const double pOffset = delta >= 0.0
                            ? model.clipSourceOffsetAtOutput (peer.origCopy, delta)
                            : jmax (0.0, peer.origOffset + delta * pSlope);
                        model.trimClip (peer.clip, peer.origStart + delta,
                                        peer.origLength - delta, pOffset);
                    }
                }
                else
                {
                    newStart = dragOrigStart + delta;
                    model.trimClip (dragClip, newStart, dragOrigLength - delta,
                                    offsetForDelta (delta));
                }
                break;
            }

            case Drag::clipTrimR:
            {
                const auto snapped = snapTimeMagneticResult (
                    dragOrigStart + dragOrigLength + dt, noSnap, dragClip, true);
                dragSnapKind = snapped.kind;
                double newEnd = jmax (dragOrigStart + 0.05,
                                      snapped.time);
                const double threshold = juce::jmax (0.01, 2.0 / (double) pxPerSecond);
                bool makeLoop = ! dragOrigLooping && music::rightEdgeDragCreatesLoop (
                    dragOrigLength, newEnd - dragOrigStart, threshold);

                if (! makeLoop)
                {
                    // The right edge's content time is offset + length; snap THAT
                    // and translate back into a clip end. Once extending into
                    // repeats there is no new source boundary to zero-cross-snap.
                    const double contentEnd = dragOrigOffset + (newEnd - dragOrigStart);
                    newEnd = dragOrigStart
                        + ((noSnap ? contentEnd : snapContentToZeroCross (dragClip, contentEnd))
                           - dragOrigOffset);
                    newEnd = jmax (dragOrigStart + 0.05, newEnd);
                    makeLoop = ! dragOrigLooping && music::rightEdgeDragCreatesLoop (
                        dragOrigLength, newEnd - dragOrigStart, threshold);
                }

                // Keep the preview reversible while the mouse is down: loop
                // dividers appear on crossing and disappear when dragged back.
                if (! dragOrigLooping)
                {
                    if (makeLoop && ! ProjectModel::getClipLooping (dragClip))
                        model.setClipLoopLengthSeconds (dragClip, dragOrigLength);
                    else if (! makeLoop && ProjectModel::getClipLooping (dragClip))
                        model.setClipLoopEnabled (dragClip, false);
                }
                dragAutoLooped = makeLoop;

                if (groupEditOrig.size() > 1)
                {
                    double deltaEnd = newEnd - (dragOrigStart + dragOrigLength);
                    for (const auto& peer : groupEditOrig)
                        if (peer.clip.isValid())
                            deltaEnd = jmax (deltaEnd, 0.05 - peer.origLength);
                    for (auto& peer : groupEditOrig)
                    {
                        if (! peer.clip.isValid()) continue;
                        if (! peer.origLooping)
                        {
                            if (makeLoop && ! ProjectModel::getClipLooping (peer.clip))
                                model.setClipLoopLengthSeconds (peer.clip, peer.origLength);
                            else if (! makeLoop && ProjectModel::getClipLooping (peer.clip))
                                model.setClipLoopEnabled (peer.clip, false);
                        }
                        model.trimClip (peer.clip, peer.origStart,
                                        peer.origLength + deltaEnd, peer.origOffset);
                    }
                }
                else
                {
                    model.trimClip (dragClip, dragOrigStart, newEnd - dragOrigStart, dragOrigOffset);
                }
                break;
            }

            case Drag::clipStretchR:
            {
                const auto snapped = snapTimeMagneticResult (
                    dragOrigStart + dragOrigLength + dt, noSnap, dragClip);
                dragSnapKind = snapped.kind;
                // Right edge moves; the SAME source content stretches to fill the
                // new length (contentOffset unchanged). The stretch ratio scales
                // with the length change; the engine warps/bakes it (G1).
                const double newEnd = jmax (dragOrigStart + 0.05,
                                            snapped.time);
                const double newLen = newEnd - dragOrigStart;
                const double mult   = newLen / jmax (1.0e-6, dragOrigLength);
                if (groupEditOrig.size() > 1)
                {
                    for (auto& peer : groupEditOrig)
                    {
                        if (! peer.clip.isValid()) continue;
                        model.setClipLengthSeconds (peer.clip, jmax (0.05, peer.origLength * mult), &model.undo);
                        model.setClipStretchRatio  (peer.clip, peer.origStretch * mult);
                    }
                }
                else
                {
                    model.setClipLengthSeconds (dragClip, newLen, &model.undo);
                    model.setClipStretchRatio  (dragClip, dragOrigStretch * mult);
                }
                break;
            }

            case Drag::clipStretchL:
            {
                // Left edge moves, right edge anchored; same content stretches to
                // fill the new length (contentOffset unchanged).
                const double oldRight = dragOrigStart + dragOrigLength;
                const auto snapped = snapTimeMagneticResult (
                    dragOrigStart + dt, noSnap, dragClip);
                dragSnapKind = snapped.kind;
                const double newStart = jlimit (0.0, oldRight - 0.05,
                                                snapped.time);
                const double newLen = oldRight - newStart;
                const double mult   = newLen / jmax (1.0e-6, dragOrigLength);
                if (groupEditOrig.size() > 1)
                {
                    for (auto& peer : groupEditOrig)
                    {
                        if (! peer.clip.isValid()) continue;
                        const double pRight = peer.origStart + peer.origLength;
                        const double pLen   = jmax (0.05, peer.origLength * mult);
                        const double pStart = jmax (0.0, pRight - pLen);
                        model.setClipStartSeconds  (peer.clip, pStart, &model.undo);
                        model.setClipLengthSeconds (peer.clip, pRight - pStart, &model.undo);
                        model.setClipStretchRatio  (peer.clip, peer.origStretch * mult);
                    }
                }
                else
                {
                    model.setClipStartSeconds  (dragClip, newStart, &model.undo);
                    model.setClipLengthSeconds (dragClip, newLen,   &model.undo);
                    model.setClipStretchRatio  (dragClip, dragOrigStretch * mult);
                }
                break;
            }

            case Drag::clipFadeIn:
            {
                const double fadeIn = jlimit (0.0, model.clipLengthSeconds (dragClip), dragOrigFadeIn + dt);
                if (groupEditOrig.size() > 1)
                    for (auto& peer : groupEditOrig)
                        if (peer.clip.isValid())
                            model.setClipFades (peer.clip,
                                                jmin (fadeIn, model.clipLengthSeconds (peer.clip)),
                                                model.clipFadeOutSeconds (peer.clip));
                else
                    model.setClipFades (dragClip, fadeIn, model.clipFadeOutSeconds (dragClip));
                break;
            }

            case Drag::clipFadeOut:
            {
                const double fadeOut = jlimit (0.0, model.clipLengthSeconds (dragClip), dragOrigFadeOut - dt);
                if (groupEditOrig.size() > 1)
                    for (auto& peer : groupEditOrig)
                        if (peer.clip.isValid())
                            model.setClipFades (peer.clip,
                                                model.clipFadeInSeconds (peer.clip),
                                                jmin (fadeOut, model.clipLengthSeconds (peer.clip)));
                else
                    model.setClipFades (dragClip, model.clipFadeInSeconds (dragClip), fadeOut);
                break;
            }

            case Drag::autoPoint:
            {
                if (! draggedPoint.isValid())
                    break;
                auto lane  = draggedPoint.getParent();
                auto track = lane.getParent().getParent();
                const int trackIndex = model.tracks().indexOf (track);
                // The point belongs to a specific lane, so the value scale comes
                // from THAT lane rather than whichever one happens to be first.
                if (const auto al = autoLaneFor (trackIndex, lane[ids::paramRef].toString(),
                                                  computeAutoLanes (rows)))
                    model.moveAutomationPoint (draggedPoint,
                                               timeForX (e.position.x),
                                               valueForY (e.position.y, *al));
                break;
            }

            case Drag::autoCurve:
            {
                if (! draggedPoint.isValid())
                    break;
                auto lane  = draggedPoint.getParent();
                const int i = lane.indexOf (draggedPoint);
                if (i < 0 || i + 1 >= lane.getNumChildren())
                    break;
                auto b = lane.getChild (i + 1);
                auto track = lane.getParent().getParent();
                const int trackIndex = model.tracks().indexOf (track);
                const auto al = autoLaneFor (trackIndex, lane[ids::paramRef].toString(),
                                              computeAutoLanes (rows));
                if (! al)
                    break;

                const float va = draggedPoint[ids::value], vb = b[ids::value];
                if (std::abs (vb - va) < 1.0e-6f)
                    break;   // flat segment: nothing to bend

                // Where (as a 0..1 fraction of the segment's value span) is the
                // cursor at the time-midpoint? Invert shapeFraction(0.5, c) for c.
                const float cursorVal = valueForY (e.position.y, *al);
                const float targetFrac = jlimit (0.02f, 0.98f, (cursorVal - va) / (vb - va));

                // shapeFraction(0.5, c) decreases as c grows → bisect for the bend.
                float lo = -1.0f, hi = 1.0f;
                for (int it = 0; it < 24; ++it)
                {
                    const float mid = 0.5f * (lo + hi);
                    if (automation::shapeFraction (0.5f, mid) > targetFrac) lo = mid;
                    else                                                    hi = mid;
                }
                model.setAutomationPointCurve (draggedPoint, 0.5f * (lo + hi));
                break;
            }

            case Drag::loopRegion:   // handled before the switch
            case Drag::scrub:        // handled before the switch
            case Drag::loopEdgeL:
            case Drag::loopEdgeR:
            case Drag::timeRegion:
            case Drag::timeEdgeL:
            case Drag::timeEdgeR:
            case Drag::chordMove:
            case Drag::chordResizeL:
            case Drag::chordResizeR:
            case Drag::trackDrag:
            case Drag::trackResize:   // handled before the switch
            case Drag::marquee:       // handled before the switch
            case Drag::takeComp:      // handled before the switch
            case Drag::none:
            default:
                break;
        }
    }

    void TimelineView::mouseUp (const MouseEvent& e)
    {
        // A press on a clip envelope point that did not move it opens the
        // point's menu: what a right-click on it does. The menu opens once
        // the rest of this has put the drag away.
        if (dragMode == Drag::clipAutoPoint && clipEnvelopePressOnPoint && draggedPoint.isValid()
            && ! e.mouseWasDraggedSinceMouseDown())
            showClipEnvelopePointMenu (draggedPoint);
        clipEnvelopePressOnPoint = false;

        if (dragMode == Drag::chordMove || dragMode == Drag::chordResizeL
            || dragMode == Drag::chordResizeR)
        {
            if (dragMoved && selectedChord.isValid() && onStatus)
                onStatus ("Chord " + chordDisplayLabel (selectedChord) + juce::String::fromUTF8 (" · ")
                          + String (model.chordStartSeconds (selectedChord), 2) + juce::String::fromUTF8 ("–")
                          + String (model.chordStartSeconds (selectedChord)
                                  + model.chordLengthSeconds (selectedChord), 2) + " s");
            // A press on the chord that was already selected, without moving
            // it, opens its menu: the first press selects, the second offers
            // edit, duplicate and delete. A double-click still edits it.
            const bool openMenu = ! dragMoved && chordPressWasSelected && selectedChord.isValid()
                               && e.getNumberOfClicks() == 1;
            chordPressWasSelected = false;
            dragMode = Drag::none;
            repaint();
            if (openMenu)
                showChordMenu (e.position);
            return;
        }

        if (dragMode == Drag::takeComp)
        {
            if (compDragTake.isValid())
            {
                if (dragMoved && compDragTo - compDragFrom >= 0.05)
                {
                    if (model.compTakeRange (compDragTake, compDragFrom, compDragTo).isValid()
                        && onStatus)
                        onStatus ("Comped take region " + String (compDragFrom, 2)
                                  + juce::String::fromUTF8 ("–") + String (compDragTo, 2) + " s");
                }
                else if (! dragMoved)
                {
                    model.activateTake (compDragTake);
                }
            }
            compDragTake = {};
            dragMode = Drag::none;
            repaint();
            return;
        }

        if (dragMode == Drag::marquee)
        {
            if (! dragMoved && onSeek)      // a plain click just seeks (snapped)
                onSeek (snapTime (timeForX (e.position.x), e.mods.isAltDown()));
            marqueeRect = {};
            dragMode = Drag::none;
            repaint();
            return;
        }

        if (dragMode == Drag::trackResize)
        {
            dragMode = Drag::none;
            dragTrackIndex = -1;
            return;
        }

        if (dragMode == Drag::trackDrag)
        {
            if (dragMoved && dragTrackIndex >= 0)
            {
                auto dragged = model.tracks().getChild (dragTrackIndex);
                const auto draggedId = dragged[ids::id].toString();

                if (trackDropFolder.isNotEmpty() && trackDropFolder != draggedId
                    && model.canSetTrackFolder (dragged, trackDropFolder))
                {
                    model.undo.beginNewTransaction ("Move track into folder");
                    model.setTrackFolder (dragged, trackDropFolder);
                }
                else if (trackDropBus.isNotEmpty() && trackDropBus != draggedId
                    && ! routingWouldCycle (draggedId, trackDropBus))
                {
                    model.undo.beginNewTransaction ("Route to group");
                    model.setTrackOutput (dragged, trackDropBus);   // join the bus's group
                }
                else if (trackDropIndex >= 0 && trackDropIndex != dragTrackIndex)
                {
                    model.undo.beginNewTransaction ("Reorder track");
                    model.moveTrack (dragTrackIndex, trackDropIndex);
                }
            }
            dragMode = Drag::none;
            dragTrackIndex = -1;
            trackDropBus = {};
            trackDropFolder = {};
            trackDropIndex = -1;
            repaint();
            return;
        }

        if (dragMode == Drag::scrub)
        {
            dragMode = Drag::none;
            repaint();
            return;
        }

        if (dragMode == Drag::loopRegion)
        {
            if (dragMoved && loopEnd - loopStart >= 0.02)
            {
                loopOn = true;                        // a real drag draws/keeps the loop
                if (onLoopChanged) onLoopChanged (true, loopStart, loopEnd);
            }
            else
            {
                loopOn    = loopOrigOn;
                loopStart = loopOrigStart;
                loopEnd   = loopOrigEnd;
                if (onSeek)
                {
                    // Snapped, like every other timeline gesture: an unsnapped
                    // playhead is why "play from the top of bar 9" used to need
                    // three attempts. Alt is the momentary override, as ever.
                    onSeek (snapTime (loopDragStart, e.mods.isAltDown()));
                }
            }
            dragMode = Drag::none;
            repaint();
            return;
        }

        if (dragMode == Drag::timeRegion)
        {
            if (! dragMoved || ! timeRange.isValid())
                timeRange.clear();
            else if (onStatus)
                onStatus ("Time selection " + String (timeRange.start, 2) + juce::String::fromUTF8 ("–")
                          + String (timeRange.end, 2) + juce::String::fromUTF8 (" s · Shift-drag edges to resize"));
            dragMode = Drag::none;
            repaint();
            return;
        }

        if (dragMode == Drag::timeEdgeL || dragMode == Drag::timeEdgeR)
        {
            if (onStatus)
                onStatus ("Time selection " + String (timeRange.start, 2) + juce::String::fromUTF8 ("–")
                          + String (timeRange.end, 2) + " s");
            dragMode = Drag::none;
            repaint();
            return;
        }

        if (dragMode == Drag::loopEdgeL || dragMode == Drag::loopEdgeR)
        {
            if (onLoopChanged) onLoopChanged (true, loopStart, loopEnd);
            dragMode = Drag::none;
            repaint();
            return;
        }

        if (dragMode == Drag::clipMove && dragClip.isValid() && dragMoved
            && isOverTray && isOverTray (e.getScreenPosition()))
        {
            // Dropped onto the tray: stash it, and spring EVERY dragged clip
            // back to where the drag began (stashing never moves the original).
            if (groupMoveOrig.size() > 1)
            {
                for (auto& pr : groupMoveOrig)
                    if (pr.first.isValid())
                        model.moveClip (pr.first, pr.second);
            }
            else
            {
                auto origTrack = model.tracks().getChild (dragOrigTrack);
                model.moveClipToTrack (dragClip, origTrack);
                model.moveClip (dragClip, dragOrigStart);
            }
            if (onStashClip) onStashClip (dragClip);   // host prompts for name + category
            else             model.stashClipToTray (dragClip);
        }
        else if ((dragMode == Drag::clipMove || dragMode == Drag::clipRoll
                  || dragMode == Drag::clipTrimL
                  || dragMode == Drag::clipTrimR || dragMode == Drag::clipStretchR
                  || dragMode == Drag::clipStretchL)
                 && dragMoved && dragClip.isValid())
        {
            // Crossfades follow the clips: refresh the lane it left and the
            // lane it landed on.
            model.applyAutoCrossfades (dragClip.getParent().getParent());
            if (auto orig = model.tracks().getChild (dragOrigTrack);
                orig.isValid() && model.tracks().indexOf (dragClip.getParent().getParent()) != dragOrigTrack)
                model.applyAutoCrossfades (orig);

            // Group move / trim / stretch / roll: refresh every affected peer track.
            if (dragMode == Drag::clipMove && groupMoveOrig.size() > 1)
                for (auto& pr : groupMoveOrig)
                    if (pr.first.isValid())
                        model.applyAutoCrossfades (pr.first.getParent().getParent());
            for (auto& peer : groupEditOrig)
                if (peer.clip.isValid())
                    model.applyAutoCrossfades (peer.clip.getParent().getParent());
            for (auto& pr : groupRollPairs)
                if (pr.first.isValid())
                    model.applyAutoCrossfades (pr.first.getParent().getParent());
        }

        if (dragMode == Drag::clipTrimR && dragAutoLooped && ! dragOrigLooping && onStatus)
            onStatus (juce::String::fromUTF8 ("Loop enabled — the original clip span is now the repeat unit"));

        if (dragMode == Drag::clipSlip && dragMoved && dragClip.isValid() && onStatus)
            onStatus ("Slipped content to " + String (model.clipOffsetSeconds (dragClip), 3) + " s");

        if (dragMode == Drag::clipRoll && dragMoved && dragRollRight.isValid() && onStatus)
            onStatus ("Rolled edit point to "
                      + String (model.clipStartSeconds (dragRollRight), 3) + " s");

        if (dragMode == Drag::clipGain && dragMoved && dragClip.isValid() && onStatus)
        {
            const float db = ProjectModel::getClipGainDb (dragClip);
            onStatus ("Clip gain " + String (db >= 0.0f ? "+" : "") + String (db, 1) + " dB");
        }

        if (dragMoved && dragSnapKind == arrangement_snap::Kind::transient && onStatus
            && ! (dragMode == Drag::clipMove && isOverTray
                  && isOverTray (e.getScreenPosition())))
            onStatus ("Snapped arrangement edit to audio transient");

        dragMode = Drag::none;
        dragClip = ValueTree();
        dragRollLeft = dragRollRight = ValueTree();
        draggedPoint = ValueTree();
        dragSnapAnchorOffset = 0.0;
        dragSnapAnchorIsTransient = false;
        dragSnapKind = arrangement_snap::Kind::none;
    }

    void TimelineView::mouseDoubleClick (const MouseEvent& e)
    {
        if (e.position.y >= (float) chordLaneTop && e.position.y < (float) rulerHeight
            && e.position.x >= (float) headerWidth)
        {
            if (const auto hit = chordHitAt (e.position); hit.chord.isValid())
            {
                promptChord (hit.chord, model.chordStartSeconds (hit.chord),
                             model.chordLengthSeconds (hit.chord));
            }
            else
            {
                const double start = snapTime (timeForX (e.position.x), false);
                const double q = model.secondsToBeats (start);
                const double bar = model.beatSpanToSeconds (
                    q, model.timeSignatureMap().quartersPerBarAt (q));
                promptChord ({}, start, bar);
            }
            return;
        }

        // Double-click the resize edge to go back to the default lane height -
        // the way out of a drag that went somewhere silly.
        if (e.position.x < (float) headerWidth && e.position.y >= (float) rulerHeight)
        {
            for (const auto& row : computeRows())
                if (e.position.y >= headerPart (row, TimelineHeaderLayout::Part::resizeGrab).getY()
                    && e.position.y <= (float) (row.yTrack + row.h))
                {
                    model.undo.beginNewTransaction ("Reset track height");
                    model.setTrackHeight (model.tracks().getChild (row.trackIndex), trackHeight);
                    repaint();
                    return;
                }
        }

        // Shift-double-click clears only the edit range; a plain double-click
        // keeps its established meaning of clearing only the transport loop.
        if (e.position.y < (float) timingRulerHeight && e.position.x >= (float) headerWidth
            && e.mods.isShiftDown() && timeRange.contains (timeForX (e.position.x)))
        {
            timeRange.clear();
            if (onStatus) onStatus ("Time selection cleared");
            repaint();
            return;
        }

        // Double-click the loop region on the ruler to clear it.
        if (e.position.y < (float) timingRulerHeight && e.position.x >= (float) headerWidth
            && loopOn && loopEnd > loopStart)
        {
            const double t = timeForX (e.position.x);
            if (t >= loopStart && t <= loopEnd)
            {
                loopOn = false;
                loopStart = loopEnd = 0.0;
                if (onLoopChanged) onLoopChanged (false, 0.0, 0.0);
                repaint();
                return;
            }
        }

        const auto rows = computeRows();

        if (clipEnvelopeClip.isValid() && clipEnvelopeParam.isNotEmpty())
        {
            const int trackIndex = model.tracks().indexOf (model.trackForClip (clipEnvelopeClip));
            if (const auto* row = rowForTrack (trackIndex, rows))
            {
                const auto bounds = clipBounds (clipEnvelopeClip, *row);
                if (e.position.x >= (float) headerWidth && bounds.contains (e.position))
                {
                    model.undo.beginNewTransaction ("Edit clip envelope");
                    if (auto point = clipEnvelopePointNear (
                            clipEnvelopeClip, clipEnvelopeParam, bounds, e.position);
                        point.isValid())
                    {
                        model.removeAutomationPoint (point);
                    }
                    else
                    {
                        const double local = snapTime (timeForX (e.position.x), false)
                                           - model.clipStartSeconds (clipEnvelopeClip);
                        model.addClipAutomationPoint (
                            clipEnvelopeClip, clipEnvelopeParam,
                            jlimit (0.0, model.clipLengthSeconds (clipEnvelopeClip), local),
                            clipEnvelopeValueForY (clipEnvelopeParam, bounds, e.position.y));
                    }
                    repaint();
                    return;
                }
            }
        }

        // The gain line is a direct manipulation surface, so double-clicking it
        // returns to unity instead of opening the clip editor.
        if (auto hit = hitTestClip (e.position, rows); hit.zone == Zone::gainLine)
        {
            model.undo.beginNewTransaction ("Reset clip gain");
            model.setClipGainDb (hit.clip, 0.0f);
            if (onStatus) onStatus ("Clip gain reset to 0.0 dB");
            repaint();
            return;
        }

        // Double-click a track header (left of the timeline, below the ruler)
        // renames the track in place.
        if (e.position.x < (float) headerWidth && e.position.y >= (float) rulerHeight)
        {
            if (const auto* row = rowAt (e.position.y, rows))
                startTrackRename (model.tracks().getChild (row->trackIndex), *row);
            return;
        }

        if (auto hit = hitTestClip (e.position, rows); hit.zone != Zone::none)
        {
            openClipEditor (hit.clip);
            return;
        }

        // Double-click an empty MIDI lane: create a clip and open it in one
        // gesture (same result as right-click > "Create MIDI clip", but faster
        // and more discoverable — this is how you START a drum/MIDI part).
        if (auto* clipRow = rowAt (e.position.y, rows);
            clipRow != nullptr && e.position.x >= (float) headerWidth
            && (clipRow->yAuto < 0 || e.position.y < (float) clipRow->yAuto))
        {
            auto track = model.tracks().getChild (clipRow->trackIndex);
            if (track[ids::kind].toString() == "midi")
            {
                const double t = snapTime (timeForX (e.position.x), false);
                model.undo.beginNewTransaction ("Create MIDI clip");
                const double fourBeats = 4.0 * 60.0 / model.getBpm();
                auto newClip = model.addClip (track, model.addMidiSource(), t, fourBeats, "MIDI clip");
                if (onOpenMidiClip) onOpenMidiClip (newClip);
                return;
            }
        }

        const auto al = autoLaneAt (e.position.y, computeAutoLanes (rows));
        if (! al || e.position.x < (float) headerWidth)
            return;

        auto track = model.tracks().getChild (al->trackIndex);
        auto lane  = model.getOrCreateLane (track, al->param);

        if (auto point = pointNear (lane, *al, e.position); point.isValid())
        {
            model.undo.beginNewTransaction ("Delete automation point");
            model.removeAutomationPoint (point);
        }
        else
        {
            model.undo.beginNewTransaction ("Add automation point");
            model.addAutomationPoint (lane,
                                      timeForX (e.position.x),
                                      valueForY (e.position.y, *al));
        }
    }

    int TimelineView::loopEdgeHit (float x) const
    {
        if (! (loopOn && loopEnd > loopStart))
            return 0;
        const float grab = loopGrabPx;
        if (std::abs (x - xForTime (loopStart)) <= grab) return 1;
        if (std::abs (x - xForTime (loopEnd))   <= grab) return 2;
        return 0;
    }

    int TimelineView::timeRangeEdgeHit (float x) const
    {
        const double tolerance = (double) loopGrabPx / juce::jmax (1.0f, pxPerSecond);
        return timeRange.edgeNear (timeForX (x), tolerance);
    }

    static String chordDisplayLabel (const ValueTree& chord)
    {
        if (chord[ids::name].toString().trim().isNotEmpty())
            return chord[ids::name].toString().trim();
        const auto qualityText = chord[ids::quality].toString().toStdString();
        return chord_track::displayName (
            (int) chord.getProperty (ids::root, 0),
            chord_track::qualityFromId (qualityText),
            (int) chord.getProperty (ids::inversion, 0));
    }

    Rectangle<float> TimelineView::chordBounds (const ValueTree& chord) const
    {
        const float x0 = xForTime (model.chordStartSeconds (chord));
        const float x1 = xForTime (model.chordStartSeconds (chord)
                                  + model.chordLengthSeconds (chord));
        return { x0, (float) chordLaneTop + 2.0f,
                 jmax (4.0f, x1 - x0), (float) chordLaneHeight - 4.0f };
    }

    TimelineView::ChordHit TimelineView::chordHitAt (Point<float> pos) const
    {
        if (pos.x < (float) headerWidth || pos.y < (float) chordLaneTop
            || pos.y >= (float) rulerHeight)
            return {};
        for (int i = model.chords().getNumChildren(); --i >= 0;)
        {
            auto chord = model.chords().getChild (i);
            const auto bounds = chordBounds (chord);
            if (! bounds.expanded (0.0f, 2.0f).contains (pos)) continue;
            if (std::abs (pos.x - bounds.getX()) <= 6.0f)
                return { chord, ChordZone::edgeL };
            if (std::abs (pos.x - bounds.getRight()) <= 6.0f)
                return { chord, ChordZone::edgeR };
            return { chord, ChordZone::body };
        }
        return {};
    }

    juce::String TimelineView::dragModeSummary() const
    {
        juce::StringArray parts;
        if (rulerDrag == RulerDrag::timeRange) parts.add ("Range");
        if (rulerDrag == RulerDrag::scrub)     parts.add ("Scrub");
        if (clipDrag == ClipDrag::slip)        parts.add ("Slip");
        if (clipDrag == ClipDrag::roll)        parts.add ("Roll");
        if (clipDrag == ClipDrag::stretch)     parts.add ("Stretch");
        return parts.joinIntoString (" + ");
    }

    // Everything the timeline did only with a modifier key, a right-click on
    // the ruler or a double-click in the chord lane, as one menu.
    void TimelineView::showOptionsMenu (juce::Component* target)
    {
        PopupMenu menu;
        menu.addSectionHeader ("Dragging on the ruler");
        menu.addItem (1, "Sets the loop", true, rulerDrag == RulerDrag::loop);
        menu.addItem (2, "Selects a time range (Shift-drag)", true, rulerDrag == RulerDrag::timeRange);
        menu.addItem (3, "Scrubs the playhead (Ctrl / Cmd-drag)", true, rulerDrag == RulerDrag::scrub);

        menu.addSectionHeader ("Dragging a clip");
        menu.addItem (10, "Moves it; its edges trim", true, clipDrag == ClipDrag::moveAndTrim);
        menu.addItem (11, "Slips its content inside it (Shift-drag)", true, clipDrag == ClipDrag::slip);
        menu.addItem (12, "Edges roll the cut between two clips (Shift on an edge)", true,
                      clipDrag == ClipDrag::roll);
        menu.addItem (13, "Edges stretch audio (Ctrl / Cmd on an edge)", true,
                      clipDrag == ClipDrag::stretch);

        menu.addSeparator();
        PopupMenu follow;
        follow.addItem (20, "Off", true, followMode == FollowMode::off);
        follow.addItem (21, "Page at screen edge", true, followMode == FollowMode::page);
        follow.addItem (22, "Continuous with look-ahead", true, followMode == FollowMode::continuous);
        menu.addSubMenu ("Follow the playhead", follow);
        menu.addItem (30, juce::String::fromUTF8 ("Markers, tempo and time at the playhead\xE2\x80\xA6"));
        menu.addItem (31, juce::String::fromUTF8 ("Add a chord at the playhead\xE2\x80\xA6"));

        const auto safe = Component::SafePointer<TimelineView> (this);
        menu.showMenuAsync (PopupMenu::Options().withTargetComponent (target),
            [safe] (int result)
            {
                if (safe == nullptr || result <= 0) return;
                auto& t = *safe;
                if (result >= 1 && result <= 3)
                    t.setRulerDrag (result == 2 ? RulerDrag::timeRange
                                  : result == 3 ? RulerDrag::scrub : RulerDrag::loop);
                else if (result >= 10 && result <= 13)
                    t.setClipDrag (result == 11 ? ClipDrag::slip
                                 : result == 12 ? ClipDrag::roll
                                 : result == 13 ? ClipDrag::stretch : ClipDrag::moveAndTrim);
                else if (result >= 20 && result <= 22)
                    t.setFollowMode (result == 21 ? FollowMode::page
                                   : result == 22 ? FollowMode::continuous : FollowMode::off, true);
                else if (result == 30)
                    // The ruler's own menu, as a right-click at the playhead opens it.
                    t.showRulerMenu ({ t.xForTime (t.playheadSeconds), 4.0f });
                else if (result == 31)
                {
                    const double start = t.snapTime (t.playheadSeconds, false);
                    const double q = t.model.secondsToBeats (start);
                    t.promptChord ({}, start, t.model.beatSpanToSeconds (
                                                  q, t.model.timeSignatureMap().quartersPerBarAt (q)));
                }
            });
    }

    void TimelineView::showChordMenu (Point<float> pos)
    {
        const auto hit = chordHitAt (pos);
        const double at = snapTime (timeForX (pos.x), false);
        PopupMenu menu;
        if (hit.chord.isValid())
        {
            menu.addSectionHeader (chordDisplayLabel (hit.chord));
            menu.addItem (1, "Edit chord...");
            menu.addItem (2, "Duplicate after this chord");
            menu.addSeparator();
            menu.addItem (3, "Delete chord");
        }
        else
        {
            menu.addItem (4, "Add chord here...");
        }
        const auto safe = Component::SafePointer<TimelineView> (this);
        // Beside the chord (or the spot in the lane) it is about, not under the
        // whole timeline.
        menu.showMenuAsync (PopupMenu::Options()
                                .withTargetComponent (this)
                                .withTargetScreenArea (localAreaToGlobal (
                                    Rectangle<int> ((int) pos.x, chordLaneTop, 1, chordLaneHeight))),
            [safe, chord = hit.chord, at] (int result)
            {
                if (safe == nullptr || result == 0) return;
                if (result == 1)
                    safe->promptChord (chord, safe->model.chordStartSeconds (chord),
                                       safe->model.chordLengthSeconds (chord));
                else if (result == 2)
                {
                    const double start = safe->model.chordStartSeconds (chord)
                                       + safe->model.chordLengthSeconds (chord);
                    safe->model.addChord (
                        start, safe->model.chordLengthSeconds (chord),
                        (int) chord.getProperty (ids::root, 0),
                        chord[ids::quality].toString(),
                        (int) chord.getProperty (ids::inversion, 0),
                        chord[ids::name].toString());
                }
                else if (result == 3)
                {
                    if (safe->selectedChord == chord) safe->selectedChord = {};
                    safe->model.removeChord (chord);
                }
                else if (result == 4)
                {
                    const double q = safe->model.secondsToBeats (at);
                    const double bar = safe->model.beatSpanToSeconds (
                        q, safe->model.timeSignatureMap().quartersPerBarAt (q));
                    safe->promptChord ({}, at, bar);
                }
                safe->repaint();
            });
    }

    void TimelineView::promptChord (ValueTree existing, double startSeconds,
                                    double lengthSeconds)
    {
        auto window = std::make_shared<AlertWindow> (
            existing.isValid() ? "Edit chord" : "Add chord",
            "Harmony regions follow musical bars when the tempo changes. Drag their body or edges "
            "in the CHORDS lane to adjust the span.", MessageBoxIconType::NoIcon);
        StringArray roots;
        for (int i = 0; i < 12; ++i) roots.add (chord_track::rootName (i));
        window->addComboBox ("root", roots, "Root");
        window->getComboBoxComponent ("root")->setSelectedId (
            (int) existing.getProperty (ids::root, 0) + 1, dontSendNotification);

        StringArray qualities;
        for (int i = 0; i < chord_track::qualityCount; ++i)
            qualities.add (chord_track::qualityName (static_cast<chord_track::Quality> (i)));
        window->addComboBox ("quality", qualities, "Quality");
        int qualityIndex = 0;
        if (existing.isValid())
        {
            const auto qualityText = existing[ids::quality].toString().toStdString();
            qualityIndex = (int) chord_track::qualityFromId (qualityText);
        }
        window->getComboBoxComponent ("quality")->setSelectedId (
            qualityIndex + 1, dontSendNotification);
        window->addComboBox ("inversion",
                             { "Root position", "First inversion", "Second inversion",
                               "Third inversion" }, "Voicing / bass");
        window->getComboBoxComponent ("inversion")->setSelectedId (
            (int) existing.getProperty (ids::inversion, 0) + 1, dontSendNotification);

        const double startQ = model.secondsToBeats (startSeconds);
        const double bar = model.beatSpanToSeconds (
            startQ, model.timeSignatureMap().quartersPerBarAt (startQ));
        window->addTextEditor ("bars", String (lengthSeconds / jmax (0.01, bar), 3),
                               "Length (bars)");
        window->addTextEditor ("name", existing[ids::name].toString(),
                               "Custom label (blank = chord symbol)");
        window->addButton (existing.isValid() ? "Apply" : "Add", 1,
                           KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        applyAlertActionRole (*window, existing.isValid() ? "Apply" : "Add", ActionRole::primary);
        applyAlertActionRole (*window, "Cancel", ActionRole::quiet);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe = Component::SafePointer<TimelineView> (this), window,
             existing, startSeconds, bar] (int result)
            {
                if (safe == nullptr || result != 1) return;
                const int root = jlimit (0, 11,
                    window->getComboBoxComponent ("root")->getSelectedId() - 1);
                const int chosenQuality = jlimit (0, chord_track::qualityCount - 1,
                    window->getComboBoxComponent ("quality")->getSelectedId() - 1);
                const auto quality = static_cast<chord_track::Quality> (chosenQuality);
                const int inversion = jlimit (0, 3,
                    window->getComboBoxComponent ("inversion")->getSelectedId() - 1);
                const double length = jmax (0.05,
                    window->getTextEditorContents ("bars").getDoubleValue() * bar);
                const auto name = window->getTextEditorContents ("name").trim();
                if (existing.isValid())
                {
                    safe->model.undo.beginNewTransaction ("Edit chord");
                    safe->model.setChordDefinition (
                        existing, root, chord_track::qualityId (quality), inversion, name);
                    safe->model.setChordSpanSeconds (existing, startSeconds, length);
                    safe->selectedChord = existing;
                }
                else
                {
                    safe->selectedChord = safe->model.addChord (
                        startSeconds, length, root, chord_track::qualityId (quality),
                        inversion, name);
                }
                safe->repaint();
            }), false);
    }

    // ── Markers ─────────────────────────────────────────────────────────────────
    juce::ValueTree TimelineView::markerAt (float x) const
    {
        ValueTree best;
        float bestDist = 7.0f;   // grab radius in px
        for (const auto m : model.markers())
        {
            // A section is grabbed at either EDGE, not its start alone: the
            // middle of the band belongs to the loop-drag gesture, so a section
            // never becomes a wall you cannot draw a loop across.
            const float mx = xForTime (model.markerTimeSeconds (m));
            float d = std::abs (mx - x);
            if (ProjectModel::isSection (m))
            {
                const float ex = xForTime (model.markerTimeSeconds (m) + model.markerLengthSeconds (m));
                d = jmin (d, std::abs (ex - x));
            }
            if (d < bestDist) { best = m; bestDist = d; }
        }
        return best;
    }

    juce::ValueTree TimelineView::tempoPointAt (float x) const
    {
        ValueTree best;
        float bestDist = 7.0f;
        for (const auto point : model.tempoPoints())
        {
            const float px = xForTime (model.beatsToSeconds (
                (double) point.getProperty (ids::time, 0.0)));
            if (const float d = std::abs (px - x); d < bestDist)
            {
                best = point;
                bestDist = d;
            }
        }
        return best;
    }

    juce::ValueTree TimelineView::timeSignaturePointAt (float x) const
    {
        ValueTree best;
        float bestDist = 7.0f;
        for (const auto point : model.timeSignaturePoints())
        {
            const float px = xForTime (model.beatsToSeconds (
                (double) point.getProperty (ids::time, 0.0)));
            if (const float d = std::abs (px - x); d < bestDist)
            {
                best = point;
                bestDist = d;
            }
        }
        return best;
    }

    void TimelineView::showRulerMenu (Point<float> pos)
    {
        const double clickTime = timeForX (pos.x);
        auto m = markerAt (pos.x);
        auto tempoPoint = tempoPointAt (pos.x);
        auto meterPoint = timeSignaturePointAt (pos.x);

        // Arrangement edits follow the dedicated cyan time selection. The
        // purple loop remains transport/section state and can differ freely.
        const bool   haveLoop = loopOn && loopEnd > loopStart;
        const bool   haveTime = timeRange.isValid();
        const double insertAt  = haveTime ? timeRange.start : snapTime (clickTime, false);
        const double insertQ   = model.secondsToBeats (insertAt);
        const double oneBar    = model.beatSpanToSeconds (
            insertQ, model.timeSignatureMap().quartersPerBarAt (insertQ));
        const double insertDur = haveTime ? timeRange.length() : oneBar;
        const double cutEnd    = haveTime ? timeRange.end : insertAt;

        PopupMenu menu;
        menu.addItem (60, "Show bars and beats", true, ! rulerMinSec);
        menu.addItem (61, "Show minutes and seconds", true, rulerMinSec);
        menu.addSeparator();
        menu.addItem (62, "Snap audio trims to zero-crossings", true, zeroCrossSnap);
        menu.addItem (64, "Snap arrangement edits to transient markers", true, transientSnap);
        menu.addSeparator();
        menu.addItem (1, "Add marker at playhead");
        menu.addItem (2, "Add marker here");
        // Sections remain tied to the transport loop because their workflow
        // intentionally previews the repeated musical span.
        menu.addItem (7, "Add section from loop region", haveLoop);
        menu.addSeparator();
        menu.addItem (70, "Add tempo change here...");
        menu.addItem (71, "Add tempo ramp ending here...");
        menu.addItem (72, "Add time signature change here...");
        menu.addItem (78, insertQ < 1.0e-6 ? "Set song key..." : "Set key from this bar...");
        if (tempoPoint.isValid())
        {
            menu.addItem (73, "Edit tempo point...");
            menu.addItem (74, "Ramp to next tempo", true,
                          tempoPoint.getProperty (ids::curve).toString() == "linear");
            menu.addItem (75, "Delete tempo point",
                          model.tempoPoints().indexOf (tempoPoint) > 0);
        }
        if (meterPoint.isValid())
        {
            menu.addItem (76, "Edit time signature point...");
            menu.addItem (77, "Delete time signature point",
                          model.timeSignaturePoints().indexOf (meterPoint) > 0);
        }
        menu.addSeparator();
        menu.addItem (5, haveTime ? "Insert time at selection (selection length)" : "Insert 1 bar here");
        menu.addItem (6, "Cut time selection (close gap)", haveTime);
        menu.addItem (63, "Clear time selection", haveTime);
        if (m.isValid())
        {
            menu.addSeparator();
            menu.addItem (3, "Rename \"" + m[ids::name].toString() + "\"...");
            if (ProjectModel::isSection (m))
                menu.addItem (8, "Set section span from loop region", haveLoop);

            struct MarkerSwatch { const char* name; juce::uint32 argb; };
            static const MarkerSwatch mswatch[] = {
                { "Red",    0xffd2534f }, { "Orange", 0xffd9822b }, { "Yellow", 0xffd8bf3a },
                { "Green",  0xff4f9d5d }, { "Teal",   0xff3fa3a3 }, { "Blue",   0xff4a7fd4 },
                { "Purple", 0xff8b5fd0 }, { "Pink",   0xffcc5f96 },
            };
            PopupMenu markerColours;
            markerColours.addItem (50, "Default", true, ! ProjectModel::hasMarkerColour (m));
            markerColours.addSeparator();
            for (int i = 0; i < 8; ++i)
                markerColours.addItem (51 + i, mswatch[i].name, true,
                                       ProjectModel::hasMarkerColour (m)
                                           && (juce::uint32) (int) m[ids::colour] == mswatch[i].argb);
            menu.addSubMenu ("Marker colour", markerColours);
            menu.addItem (4, "Delete marker");
        }
        menu.showMenuAsync (PopupMenu::Options(),
            [this, clickTime, m, tempoPoint, meterPoint,
             insertAt, insertQ, insertDur, cutEnd] (int r)
            {
                if (r == 1)      model.addMarker (playheadSeconds, "Marker");
                else if (r == 2) model.addMarker (clickTime, "Marker");
                else if (r == 3) promptRenameMarker (m);
                else if (r == 4) model.removeMarker (m);
                else if (r == 8 && m.isValid())
                {
                    model.undo.beginNewTransaction ("Section span");
                    model.setMarkerTimeSeconds (m, loopStart, &model.undo);
                    model.setMarkerLengthSeconds (m, loopEnd - loopStart);
                }
                else if (r == 7)
                {
                    auto section = model.addSection (loopStart, loopEnd - loopStart, "Section");
                    promptRenameMarker (section);   // name it while you still know what it is
                }
                else if (r == 5) model.insertTime (insertAt, insertDur);
                else if (r == 6)
                {
                    model.removeTime (insertAt, cutEnd);
                    clearTimeRange();
                }
                else if (r == 60 || r == 61) setRulerMinSec (r == 61);
                else if (r == 62) zeroCrossSnap = ! zeroCrossSnap;
                else if (r == 63) clearTimeRange();
                else if (r == 64)
                {
                    transientSnap = ! transientSnap;
                    if (onStatus)
                        onStatus (transientSnap
                            ? juce::String::fromUTF8 ("Transient magnets on · detect markers in the clip editor")
                            : "Transient magnets off");
                    repaint();
                }
                else if (r == 70) promptTempoPoint (insertQ);
                else if (r == 71) promptTempoPoint (insertQ, {}, true);
                else if (r == 72) promptTimeSignaturePoint (insertQ);
                else if (r == 78) promptKeySignaturePoint (insertQ);
                else if (r == 73) promptTempoPoint (
                    (double) tempoPoint.getProperty (ids::time, 0.0), tempoPoint);
                else if (r == 74) model.setTempoPointRampToNext (
                    tempoPoint, tempoPoint.getProperty (ids::curve).toString() != "linear");
                else if (r == 75) model.removeTempoPoint (tempoPoint);
                else if (r == 76) promptTimeSignaturePoint (
                    (double) meterPoint.getProperty (ids::time, 0.0), meterPoint);
                else if (r == 77) model.removeTimeSignaturePoint (meterPoint);
                else if (r == 50) model.clearMarkerColour (m);
                else if (r >= 51 && r <= 58)
                {
                    static const juce::uint32 argb[] = {
                        0xffd2534f, 0xffd9822b, 0xffd8bf3a, 0xff4f9d5d,
                        0xff3fa3a3, 0xff4a7fd4, 0xff8b5fd0, 0xffcc5f96 };
                    model.setMarkerColourArgb (m, (int) argb[r - 51]);
                }
                repaint();
            });
    }

    void TimelineView::promptTempoPoint (double quarter, ValueTree existing,
                                         bool rampFromPrevious)
    {
        const double initial = existing.isValid()
            ? (double) existing.getProperty (ids::bpm, 120.0)
            : model.tempoMap().bpmAtQuarter (quarter);
        auto* aw = new AlertWindow (existing.isValid() ? "Edit tempo" : "Add tempo change",
                                    juce::String::fromUTF8 ("Tempo at this musical position (20–300 BPM)"),
                                    MessageBoxIconType::NoIcon);
        aw->addTextEditor ("bpm", String (initial, 1), "BPM");
        aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create (
            [this, aw, quarter, existing, rampFromPrevious] (int r)
            {
                if (r == 1)
                {
                    const double bpm = aw->getTextEditorContents ("bpm").getDoubleValue();
                    if (existing.isValid())
                        model.setTempoPoint (existing, quarter, bpm);
                    else
                        model.addTempoPoint (quarter, bpm, rampFromPrevious);
                }
                repaint();
            }), true);
    }

    void TimelineView::promptTimeSignaturePoint (double quarter, ValueTree existing)
    {
        const auto initial = existing.isValid()
            ? music::TimeSig { (int) existing.getProperty (ids::num, 4),
                               (int) existing.getProperty (ids::den, 4) }
            : model.timeSignatureMap().atQuarter (quarter);
        auto* aw = new AlertWindow (existing.isValid() ? "Edit time signature"
                                                       : "Add time signature change",
                                    "The denominator must be 1, 2, 4, 8, 16, or 32.",
                                    MessageBoxIconType::NoIcon);
        aw->addTextEditor ("num", String (initial.num), "Beats per bar");
        aw->addTextEditor ("den", String (initial.den), "Beat unit");
        aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create (
            [this, aw, quarter, existing] (int r)
            {
                if (r == 1)
                {
                    const int num = aw->getTextEditorContents ("num").getIntValue();
                    const int den = aw->getTextEditorContents ("den").getIntValue();
                    if (existing.isValid())
                        model.setTimeSignaturePoint (existing, quarter, num, den);
                    else
                        model.addTimeSignaturePoint (quarter, num, den);
                }
                repaint();
            }), true);
    }

    void TimelineView::promptKeySignaturePoint (double quarter)
    {
        // Same modes, in the same order, as the MIDI editor's scale list, so a
        // key set here means the same thing everywhere it is read.
        static const juce::StringArray roots { "C", "C#", "D", "Eb", "E", "F",
                                               "F#", "G", "Ab", "A", "Bb", "B" };
        static const juce::StringArray modes { "No key", "Major", "Minor", "Dorian",
                                               "Phrygian", "Lydian", "Mixolydian", "Pentatonic" };
        const auto current = model.keySignatureMap().atQuarter (quarter);
        auto* aw = new AlertWindow (quarter < 1.0e-6 ? "Song key" : "Key from this bar",
                                    "Key changes start on the nearest bar line.",
                                    MessageBoxIconType::NoIcon);
        aw->addComboBox ("root", roots, "Root");
        aw->addComboBox ("mode", modes, "Mode");
        aw->getComboBoxComponent ("root")->setSelectedItemIndex (juce::jlimit (0, 11, current.root),
                                                                 dontSendNotification);
        aw->getComboBoxComponent ("mode")->setSelectedItemIndex (juce::jlimit (0, 7, current.mode),
                                                                 dontSendNotification);
        aw->addButton ("OK", 1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create (
            [this, aw, quarter] (int r)
            {
                if (r == 1)
                    model.addKeySignaturePoint (quarter,
                        aw->getComboBoxComponent ("root")->getSelectedItemIndex(),
                        aw->getComboBoxComponent ("mode")->getSelectedItemIndex());
                repaint();
            }), true);
    }

    void TimelineView::promptRenameMarker (ValueTree marker)
    {
        if (! marker.isValid())
            return;
        auto* aw = new AlertWindow ("Rename marker", {}, MessageBoxIconType::NoIcon);
        aw->addTextEditor ("n", marker[ids::name].toString());
        aw->addButton ("OK",     1, KeyPress (KeyPress::returnKey));
        aw->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        aw->enterModalState (true, ModalCallbackFunction::create (
            [this, aw, marker] (int r)
            {
                if (r == 1)
                    model.renameMarker (marker, aw->getTextEditorContents ("n").trim());
                repaint();
            }), true);
    }

    // Right-click in the empty area below the tracks → add a new track.
    void TimelineView::showAddTrackMenu()
    {
        if (! onAddTrack)
            return;

        PopupMenu menu;
        menu.addSectionHeader ("Add track");
        menu.addItem (1, "Audio track");
        menu.addItem (2, "MIDI track");
        menu.addSeparator();
        menu.addItem (3, "Group bus");
        menu.addItem (4, "Return track");
        menu.addItem (7, "Folder track (no audio routing)");
        menu.addSeparator();
        // A track template IS a channel strip on a new track - the strip preset
        // already carries the fader, input stage and plugin chain, so there is
        // no second format to save, keep in sync, or explain.
        menu.addItem (5, juce::String::fromUTF8 ("Audio track from channel strip\xE2\x80\xA6"));
        menu.addItem (6, juce::String::fromUTF8 ("MIDI track from channel strip\xE2\x80\xA6"));
        menu.showMenuAsync (PopupMenu::Options(),
            [this] (int r)
            {
                if (r == 0) return;
                if (r == 5 || r == 6)
                {
                    if (onAddTrackFromStrip) onAddTrackFromStrip (r == 5 ? "audio" : "midi");
                    return;
                }
                onAddTrack (r == 1 ? "audio" : r == 2 ? "midi" : r == 3 ? "bus"
                           : r == 4 ? "return" : "folder");
            });
    }

    // ── Clip menu / rename / delete ─────────────────────────────────────────────
    bool TimelineView::canSplitClipAtPlayhead (const ValueTree& clip) const
    {
        if (! clip.isValid())
            return false;
        const double cs = model.clipStartSeconds (clip), cl = model.clipLengthSeconds (clip);
        return playheadSeconds > cs + 1.0e-4 && playheadSeconds < cs + cl - 1.0e-4;
    }

    void TimelineView::openClipEditor (ValueTree clip)
    {
        if (! clip.isValid())
            return;
        // MIDI clips open the piano roll; audio clips open the audio editor.
        auto source = model.getSourceById (clip[ids::contentRef]);
        if (source[ids::type].toString() == "midi" && onOpenMidiClip)
            onOpenMidiClip (clip);
        else if (source[ids::type].toString() == "audio" && onOpenAudioClip)
            onOpenAudioClip (clip);
        else
            startRename (clip);
    }

    void TimelineView::showClipMenu (ValueTree clip, juce::Component* target)
    {
        auto options = PopupMenu::Options();
        if (target != nullptr)
            options = options.withTargetComponent (target);
        buildClipMenu (clip).showMenuAsync (options,
            [safe = Component::SafePointer<TimelineView> (this), clip] (int result)
            {
                if (safe != nullptr && result > 0)
                    safe->performClipCommand (result, clip);
            });
    }

    juce::PopupMenu TimelineView::buildClipMenu (ValueTree clip)
    {
        const bool canSplit = canSplitClipAtPlayhead (clip);

        const int curve = (int) clip.getProperty (ids::fadeCurve, 1);
        PopupMenu fadeCurveMenu;
        fadeCurveMenu.addItem (10, "Linear",      true, curve == 0);
        fadeCurveMenu.addItem (11, "Equal power", true, curve == 1);
        fadeCurveMenu.addItem (12, "S-curve",     true, curve == 2);

        // Clip gain (trim): tick the step nearest the clip's current gain.
        const float gainDb = ProjectModel::getClipGainDb (clip);
        const int   steps[] = { -12, -6, -3, 0, 3, 6 };
        PopupMenu gainMenu;
        for (int i = 0; i < 6; ++i)
            gainMenu.addItem (20 + i, (steps[i] > 0 ? "+" : "") + String (steps[i]) + " dB",
                              true, std::abs (gainDb - (float) steps[i]) < 1.5f);
        // Fine steps from wherever the gain is now: what a Shift-drag on the
        // clip's gain line does.
        gainMenu.addSeparator();
        gainMenu.addItem (26, "Louder by 0.5 dB");
        gainMenu.addItem (27, "Quieter by 0.5 dB");

        // Audio clips can follow the project tempo (time-stretch) or be pinned.
        auto src = model.getSourceById (clip[ids::contentRef]);
        const bool isAudio = src.isValid() && src[ids::type].toString() == "audio";

        // Clip colour: a small fixed palette plus "use the track colour", which
        // is the default (no colour property at all).
        struct ClipSwatch { const char* name; juce::uint32 argb; };
        static const ClipSwatch swatches[] = {
            { "Red",    0xffd2534f }, { "Orange", 0xffd9822b }, { "Yellow", 0xffd8bf3a },
            { "Green",  0xff4f9d5d }, { "Teal",   0xff3fa3a3 }, { "Blue",   0xff4a7fd4 },
            { "Purple", 0xff8b5fd0 }, { "Pink",   0xffcc5f96 },
        };
        PopupMenu colourMenu;
        colourMenu.addItem (40, "Use track colour", true, ! ProjectModel::hasClipColour (clip));
        colourMenu.addSeparator();
        for (int i = 0; i < 8; ++i)
            colourMenu.addItem (41 + i, swatches[i].name, true,
                                ProjectModel::hasClipColour (clip)
                                    && (juce::uint32) (int) clip.getProperty (ids::colour) == swatches[i].argb);

        PopupMenu envelopeMenu;
        const bool editingGain = clipEnvelopeClip == clip
                              && clipEnvelopeParam == ids::gainDb.toString();
        const bool editingPan = clipEnvelopeClip == clip
                             && clipEnvelopeParam == ids::pan.toString();
        const auto gainLane = ProjectModel::getClipLane (clip, ids::gainDb.toString());
        const auto panLane = ProjectModel::getClipLane (clip, ids::pan.toString());
        envelopeMenu.addItem (50, "Edit gain envelope", isAudio, editingGain);
        envelopeMenu.addItem (51, "Edit pan envelope", isAudio, editingPan);
        envelopeMenu.addItem (52, "Hide envelope editor", editingGain || editingPan);
        envelopeMenu.addSeparator();
        envelopeMenu.addItem (53, "Clear gain envelope", gainLane.isValid());
        envelopeMenu.addItem (54, "Clear pan envelope", panLane.isValid());
        envelopeMenu.addSeparator();
        envelopeMenu.addSectionHeader ("Simplify active envelope");
        const auto activeClipLane = editingGain ? gainLane : editingPan ? panLane : ValueTree();
        const bool canSimplifyEnvelope = activeClipLane.isValid()
                                      && activeClipLane.getNumChildren() > 2;
        envelopeMenu.addItem (56, "Light", canSimplifyEnvelope);
        envelopeMenu.addItem (57, "Medium", canSimplifyEnvelope);
        envelopeMenu.addItem (58, "Strong", canSimplifyEnvelope);

        // Glue is only offered when it would actually work: two or more MIDI
        // clips on one track, with the clicked one among them. Greying it out
        // (rather than hiding it) is what teaches the rule.
        bool canGlue = selectedClips.size() > 1 && selectedClips.indexOf (clip) >= 0;
        if (canGlue)
        {
            auto trk = clip.getParent().getParent();
            for (auto& c : selectedClips)
            {
                auto cs2 = model.getSourceById (c[ids::contentRef]);
                if (c.getParent().getParent() != trk
                    || ! cs2.isValid() || cs2[ids::type].toString() != "midi")
                { canGlue = false; break; }
            }
        }

        PopupMenu menu;
        menu.addItem (1, "Rename...");
        menu.addItem (30, "Mute clip", true, ProjectModel::getClipMuted (clip));
        menu.addItem (31, "Loop contents", true, ProjectModel::getClipLooping (clip));
        menu.addSubMenu ("Clip colour", colourMenu);
        menu.addSeparator();
        menu.addItem (6, "Split at playhead", canSplit);
        menu.addItem (33, "Strip silence", isAudio);
        menu.addItem (32, "Glue selection into one clip ("
                          + String (selectedClips.size()) + " MIDI clips)", canGlue);
        // Audio's answer to glue. It has to render, so it is a different verb -
        // and the render is of the CLIPS, not the channel strip.
        {
            double a = 0.0, b = 0.0;
            const bool canConsolidate = isAudio && onConsolidate != nullptr
                                     && getSelectionSpan (a, b) && b > a;
            menu.addItem (34, "Consolidate selection to one audio clip", canConsolidate);
        }
        {
            const auto selection = currentClipSelection();
            auto sourceTrack = model.trackForClip (clip);
            bool canBounce = onBounceSelection != nullptr && ! selection.isEmpty()
                          && sourceTrack.isValid()
                          && (sourceTrack[ids::kind].toString() == "audio"
                              || sourceTrack[ids::kind].toString() == "midi");
            for (const auto selected : selection)
                canBounce = canBounce && model.trackForClip (selected) == sourceTrack;
            menu.addItem (36, "Bounce selection in place -> new audio track", canBounce);
        }
        menu.addItem (2, "Duplicate (copy)");
        menu.addItem (3, "Duplicate (linked clone)");
        menu.addSubMenu ("Fade curve", fadeCurveMenu);
        menu.addSubMenu ("Clip gain", gainMenu);
        if (isAudio)
            menu.addSubMenu ("Clip envelopes", envelopeMenu);
        if (isAudio)
        {
            menu.addItem (8, "Follow tempo", true, ProjectModel::getClipFollowTempo (clip));
            menu.addItem (35, "Detect tempo from audio...");
            menu.addItem (37, "Chop into samples...", onChopAudioClip != nullptr);
            menu.addItem (9, "Open in Dish Soap Audio...");
        }
        menu.addSeparator();
        menu.addItem (4, "Add to Dumpster");
        menu.addSeparator();
        menu.addItem (5, "Delete");
        menu.addItem (7, "Ripple delete (close gap)");

        return menu;
    }

    // Carries out one clip command. `result` is the id of an item in
    // buildClipMenu; the indentation is the menu callback's this was lifted from.
    void TimelineView::performClipCommand (int result, ValueTree clip)
    {
        if (! clip.isValid())
            return;
            {
                switch (result)
                {
                    case 1: startRename (clip); break;
                    case 2: model.undo.beginNewTransaction ("Duplicate clip");
                            model.duplicateClipCopy (clip);
                            model.applyAutoCrossfades (clip.getParent().getParent());
                            break;
                    case 3: model.undo.beginNewTransaction ("Clone clip");
                            model.duplicateClipClone (clip);
                            model.applyAutoCrossfades (clip.getParent().getParent());
                            break;
                    case 4: if (onStashClip) onStashClip (clip);   // host prompts for name + category
                            else { model.undo.beginNewTransaction ("Stash to tray"); model.stashClipToTray (clip); }
                            break;
                    case 5: model.undo.beginNewTransaction ("Delete clip");
                            selectedClips.removeAllInstancesOf (clip);
                            if (selectedClip == clip) selectedClip = selectedClips.isEmpty() ? ValueTree() : selectedClips.getFirst();
                            if (clipEnvelopeClip == clip)
                            {
                                clipEnvelopeClip = ValueTree();
                                clipEnvelopeParam.clear();
                            }
                            for (auto tr : model.removeClipWithEditGroup (clip))
                                model.applyAutoCrossfades (tr);
                            break;
                    case 6: if (auto right = model.splitClip (clip, playheadSeconds); right.isValid())
                                selectOnlyClip (right);
                            break;
                    case 7: selectedClips.removeAllInstancesOf (clip);
                            if (selectedClip == clip) selectedClip = selectedClips.isEmpty() ? ValueTree() : selectedClips.getFirst();
                            model.rippleDeleteClip (clip);
                            break;
                    case 8: model.undo.beginNewTransaction ("Follow tempo");
                            model.setClipFollowTempo (clip, ! ProjectModel::getClipFollowTempo (clip));
                            break;
                    case 9: if (onOpenExternal) onOpenExternal (clip);   // Dish Soap Audio round-trip
                            break;
                    case 35: if (onDetectTempo) onDetectTempo (clip); break;
                    case 37: if (onChopAudioClip) onChopAudioClip (clip); break;
                    case 33: stripSilence (clip); break;
                    case 34: if (onConsolidate) onConsolidate(); break;
                    case 36: if (onBounceSelection) onBounceSelection(); break;
                    case 32: {
                             model.undo.beginNewTransaction ("Glue clips");
                             auto glued = model.glueClips (selectedClips);
                             selectedClips.clearQuick();
                             selectedClip = glued;
                             if (glued.isValid()) selectedClips.add (glued);
                             break;
                             }
                    case 30: {
                             model.undo.beginNewTransaction ("Mute clip");
                             const bool newState = ! ProjectModel::getClipMuted (clip);
                             applyToClipSelection (clip, [this, newState] (ValueTree& c) { model.setClipMuted (c, newState); });
                             break;
                    }
                    case 31: {
                             model.undo.beginNewTransaction ("Loop clip contents");
                             const bool on = ! ProjectModel::getClipLooping (clip);
                             applyToClipSelection (clip, [this, on] (ValueTree& c) { model.setClipLoopEnabled (c, on); });
                             break;
                    }
                    case 40: model.undo.beginNewTransaction ("Clip colour");
                             applyToClipSelection (clip, [this] (ValueTree& c) { model.clearClipColour (c); });
                             break;
                    case 50: activateClipEnvelope (clip, ids::gainDb.toString()); break;
                    case 51: activateClipEnvelope (clip, ids::pan.toString()); break;
                    case 52: clipEnvelopeClip = ValueTree();
                             clipEnvelopeParam.clear();
                             repaint();
                             break;
                    case 53:
                    case 54: {
                             const auto param = result == 53 ? ids::gainDb.toString()
                                                             : ids::pan.toString();
                             model.undo.beginNewTransaction ("Clear clip envelope");
                             model.clearClipAutomationLane (clip, param);
                             if (clipEnvelopeClip == clip && clipEnvelopeParam == param)
                             {
                                 clipEnvelopeClip = ValueTree();
                                 clipEnvelopeParam.clear();
                             }
                             repaint();
                             break;
                    }
                    case 56:
                    case 57:
                    case 58: {
                             if (clipEnvelopeClip != clip || clipEnvelopeParam.isEmpty()) break;
                             auto lane = ProjectModel::getClipLane (clip, clipEnvelopeParam);
                             if (! lane.isValid()) break;
                             const int strength = result - 56;
                             static const float gainTolerance[] = { 0.15f, 0.4f, 1.0f };
                             static const float panTolerance[] = { 0.005f, 0.015f, 0.04f };
                             model.undo.beginNewTransaction ("Simplify clip envelope");
                             const int removed = model.thinAutomationLane (
                                 lane, clipEnvelopeParam == ids::pan.toString()
                                         ? panTolerance[strength] : gainTolerance[strength]);
                             if (onStatus)
                                 onStatus (removed > 0 ? "Simplified clip envelope: removed "
                                                        + String (removed) + " points"
                                                      : "Clip envelope already fits that tolerance");
                             repaint();
                             break;
                    }
                    case 10:
                    case 11:
                    case 12:
                            model.undo.beginNewTransaction ("Fade curve");
                            model.setClipFadeCurve (clip, result - 10);
                            break;
                    default:
                        if (result >= 20 && result <= 25)
                        {
                            static const float dbs[] = { -12, -6, -3, 0, 3, 6 };
                            model.undo.beginNewTransaction ("Clip gain");
                            model.setClipGainDb (clip, dbs[result - 20]);
                        }
                        else if (result == 26 || result == 27)
                        {
                            model.undo.beginNewTransaction ("Clip gain");
                            model.setClipGainDb (clip, ProjectModel::getClipGainDb (clip)
                                                           + (result == 26 ? 0.5f : -0.5f));
                        }
                        else if (result >= 41 && result <= 48)
                        {
                            static const juce::uint32 argb[] = {
                                0xffd2534f, 0xffd9822b, 0xffd8bf3a, 0xff4f9d5d,
                                0xff3fa3a3, 0xff4a7fd4, 0xff8b5fd0, 0xffcc5f96 };
                            const juce::uint32 picked = argb[result - 41];
                            model.undo.beginNewTransaction ("Clip colour");
                            applyToClipSelection (clip, [this, picked] (ValueTree& c) { model.setClipColourArgb (c, picked); });
                        }
                        break;
                }
            }
    }

    // Deleting a track takes its clips with it, which no other timeline action
    // does, so it asks first - and says how much is at stake rather than a bare
    // "are you sure".
    void TimelineView::confirmDeleteTrack (ValueTree track)
    {
        if (! track.isValid())
            return;

        const auto name  = track[ids::name].toString();
        const auto clips = track.getChildWithName (ids::Clips);
        const int  n     = clips.isValid() ? clips.getNumChildren() : 0;

        juce::String msg = "Delete \"" + name + "\"?";
        if (n > 0)
            msg << "\n\nIts " << juce::String (n) << (n == 1 ? " clip goes" : " clips go")
                << " too. Undo brings the whole track back.";
        else
            msg << "\n\nUndo brings it back.";

        auto* w = new AlertWindow ("Delete track", msg, MessageBoxIconType::QuestionIcon);
        w->addButton ("Delete", 1);
        w->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        applyAlertActionRole (*w, "Delete", ActionRole::danger);
        applyAlertActionRole (*w, "Cancel", ActionRole::quiet);
        w->enterModalState (true, ModalCallbackFunction::create (
            [safe = Component::SafePointer<TimelineView> (this), track] (int r)
            {
                if (safe == nullptr || r != 1) return;
                safe->model.undo.beginNewTransaction ("Delete track");
                safe->selectedClip = ValueTree();
                safe->selectedClips.clearQuick();
                safe->model.removeTrack (track);
                safe->selectedTrack = juce::jlimit (0, jmax (0, safe->model.tracks().getNumChildren() - 1),
                                                    safe->selectedTrack);
                safe->repaint();
            }), true);
    }

    void TimelineView::showAutomationLane (ValueTree track, const String& param)
    {
        const int index = model.tracks().indexOf (track);
        if (index < 0 || param.isEmpty()) return;
        const auto trackId = track[ids::id].toString();
        autoOpen[trackId].addIfNotAlreadyThere (param);
        selectTrack (track, true);
        if (const auto lane = autoLaneFor (index, param, computeAutoLanes (computeRows())))
        {
            const int bottom = getHeight() - navStripH;
            if (lane->y < rulerHeight) viewTop -= rulerHeight - lane->y;
            else if (lane->y + automationLaneHeight() > bottom)
                viewTop += lane->y + automationLaneHeight() - bottom;
            clampViewTop();
            updateNavWidgets();
        }
        repaint();
    }

    // Which automation params this track shows. A checklist rather than a
    // cycle, because "gain AND pan at once" is the whole point of having more
    // than one lane.
    void TimelineView::showAutoLaneMenu (int trackIndex, const String& clickedParam)
    {
        const auto refs = availableParamRefs (trackIndex);
        const auto menuTrack = model.tracks().getChild (trackIndex);
        const auto trackId = menuTrack.isValid() ? menuTrack[ids::id].toString() : String();
        const auto it = autoOpen.find (trackId);
        const auto params = it != autoOpen.end() ? it->second : StringArray();

        PopupMenu m;
        m.addSectionHeader ("Automation lanes");
        for (int i = 0; i < refs.size(); ++i)
            if (! refs[i].startsWith ("pl_"))
                m.addItem (100 + i, paramDisplayName (refs[i]), true, params.contains (refs[i]));
        StringArray grouped;
        for (const auto plugin : ProjectModel::getPlugins (menuTrack))
        {
            PopupMenu parameters;
            const auto prefix = "pl_" + plugin[ids::id].toString() + "_";
            for (int i = 0; i < refs.size(); ++i)
                if (refs[i].startsWith (prefix))
                {
                    parameters.addItem (100 + i, paramDisplayName (refs[i]),
                                        true, params.contains (refs[i]));
                    grouped.add (refs[i]);
                }
            if (parameters.getNumItems() > 0)
                m.addSubMenu (plugin[ids::name].toString(), parameters);
        }
        for (int i = 0; i < refs.size(); ++i)
            if (refs[i].startsWith ("pl_") && ! grouped.contains (refs[i]))
                m.addItem (100 + i, paramDisplayName (refs[i]), true, params.contains (refs[i]));
        m.addSeparator();
        // Never let the last lane be ticked away from here - closing the whole
        // strip is the header badge's job, and a track with an open-but-empty
        // automation area just looks broken.
        m.addItem (1, "Hide this lane", params.size() > 1);
        m.addItem (2, "Hide all automation");
        m.addSeparator();
        m.addSectionHeader ("Simplify points");
        const auto clickedLane = ProjectModel::getLane (menuTrack, clickedParam);
        const bool canSimplify = clickedLane.isValid() && clickedLane.getNumChildren() > 2;
        m.addItem (10, "Light", canSimplify);
        m.addItem (11, "Medium", canSimplify);
        m.addItem (12, "Strong", canSimplify);
        // What a right-click on a segment's bend handle does to that one
        // segment, for the whole lane. (Dragging a handle back to the middle
        // straightens just that segment.)
        m.addSeparator();
        m.addItem (13, "Straighten every curve in this lane",
                   clickedLane.isValid() && clickedLane.getNumChildren() > 0);

        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this),
            [this, safe = Component::SafePointer<TimelineView> (this), menuTrack,
             clickedParam, refs] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                const int trackIndex = model.tracks().indexOf (menuTrack);
                if (trackIndex < 0) return;
                const auto menuTrackId = menuTrack[ids::id].toString();
                if (r == 2) { autoOpen.erase (menuTrackId); repaint(); return; }

                if (r == 13)
                {
                    auto lane = ProjectModel::getLane (model.tracks().getChild (trackIndex), clickedParam);
                    if (! lane.isValid()) return;
                    model.undo.beginNewTransaction ("Straighten automation");
                    for (auto point : lane)
                        model.setAutomationPointCurve (point, 0.0f);
                    repaint();
                    return;
                }

                if (r >= 10 && r <= 12)
                {
                    auto targetTrack = model.tracks().getChild (trackIndex);
                    auto lane = ProjectModel::getLane (targetTrack, clickedParam);
                    if (! lane.isValid()) return;
                    const int strength = r - 10;
                    static const float dbTolerance[] = { 0.1f, 0.35f, 0.8f };
                    static const float unitTolerance[] = { 0.004f, 0.012f, 0.03f };
                    const bool unitScale = clickedParam == ids::pan.toString()
                                        || clickedParam == "mute"
                                        || clickedParam.startsWith ("pl_")
                                        || clickedParam.startsWith ("native_");
                    model.undo.beginNewTransaction ("Simplify automation");
                    const int removed = model.thinAutomationLane (
                        lane, unitScale ? unitTolerance[strength] : dbTolerance[strength]);
                    if (onStatus)
                        onStatus (removed > 0 ? "Simplified " + paramDisplayName (clickedParam)
                                               + ": removed " + String (removed) + " points"
                                             : paramDisplayName (clickedParam)
                                               + " already fits that tolerance");
                    repaint();
                    return;
                }

                auto& list = autoOpen[menuTrackId];
                if (r == 1)
                {
                    list.removeString (clickedParam);
                    if (list.isEmpty()) autoOpen.erase (menuTrackId);
                }
                else if (r >= 100 && r < 100 + refs.size())
                {
                    const auto& ref = refs[r - 100];
                    if (list.contains (ref))
                    {
                        list.removeString (ref);
                        if (list.isEmpty()) autoOpen.erase (menuTrackId);
                    }
                    else
                    {
                        // Keep display order matching availableParamRefs, so
                        // the lanes do not shuffle as you tick them on.
                        list.add (ref);
                        StringArray ordered;
                        for (const auto& candidate : refs)
                            if (list.contains (candidate)) ordered.add (candidate);
                        list = ordered;
                        showAutomationLane (menuTrack, ref);
                    }
                }
                repaint();
            });
    }

    // Cut the silent stretches out of one audio clip, leaving the audible parts
    // where they were. This is a punch per gap, not a ripple - a stripped take
    // must still line up with everything recorded alongside it.
    void TimelineView::stripSilence (ValueTree clip)
    {
        if (! clip.isValid() || ! sampleForClip)
            return;

        auto sample = sampleForClip (clip);
        if (sample == nullptr || sample->sampleRate <= 0.0)
        {
            if (onStatus) onStatus ("Strip silence needs an audio clip.");
            return;
        }

        const double winStart = model.clipOffsetSeconds (clip);
        const double winLen   = model.clipLengthSeconds (clip);
        const double clipStart = model.clipStartSeconds (clip);
        const double loopSec = model.clipLoopLengthSeconds (clip);
        const auto source = model.getSourceById (clip[ids::contentRef].toString());
        const auto warpMap = source.isValid() ? model.clipWarpMap (clip, source)
                                              : ProjectModel::ClipWarpMap {};
        const double effectiveOutSpan = loopSec > 1.0e-9 ? jmin (winLen, loopSec) : winLen;
        const double sourceSpan = source.isValid() && ! warpMap.points.empty()
            ? (loopSec > 1.0e-9 && loopSec < winLen
                   ? jmax (0.0, model.clipSourceOffsetAtOutput (clip, loopSec - 1.0e-6) - winStart)
                   : warpMap.sourceSpanSeconds)
            : effectiveOutSpan;

        auto sourceToOutput = [&] (double srcOffset) -> double
        {
            if (warpMap.points.size() < 2)
                return srcOffset;
            for (size_t i = 0; i + 1 < warpMap.points.size(); ++i)
            {
                const auto& a = warpMap.points[i];
                const auto& b = warpMap.points[i + 1];
                if (srcOffset <= b.sourceSeconds || i + 2 == warpMap.points.size())
                {
                    const double ds = b.sourceSeconds - a.sourceSeconds;
                    const double f = ds > 1.0e-9 ? jlimit (0.0, 1.0, (srcOffset - a.sourceSeconds) / ds) : 0.0;
                    return a.outputSeconds + f * (b.outputSeconds - a.outputSeconds);
                }
            }
            return warpMap.outputSpanSeconds;
        };

        const auto firstSample = (juce::int64) std::llround (winStart * sample->sampleRate);
        const auto count = (int) juce::jlimit<juce::int64> (
            0, std::numeric_limits<int>::max(),
            (juce::int64) std::llround (sourceSpan * sample->sampleRate));
        const auto windowBuffer = sample->readRange (firstSample, count);
        const auto spans = audioedit::findSilentSpans (windowBuffer, sample->sampleRate);
        auto track = clip.getParent().getParent();

        // Collect the timeline ranges first (mapped back from source seconds to
        // clip output seconds, and repeated across loop cycles if looped), then
        // apply them BACK TO FRONT.
        std::vector<std::pair<double, double>> ranges;
        const int numCycles = loopSec > 1.0e-9 ? jmax (1, (int) std::ceil (winLen / loopSec)) : 1;
        for (int cyc = 0; cyc < numCycles; ++cyc)
        {
            const double cycStart = cyc * (loopSec > 1.0e-9 ? loopSec : winLen);
            const double cycEnd   = jmin (winLen, cycStart + effectiveOutSpan);
            for (const auto& sp : spans)
            {
                const double from = jlimit (0.0, cycEnd - cycStart, sourceToOutput (sp.start));
                const double to   = jlimit (0.0, cycEnd - cycStart, sourceToOutput (sp.end));
                if (to - from < 0.05)
                    continue;   // too short to be worth an edit after clipping
                ranges.push_back ({ clipStart + cycStart + from, clipStart + cycStart + to });
            }
        }

        if (ranges.empty())
        {
            if (onStatus) onStatus ("Nothing quiet enough to strip in that clip.");
            return;
        }

        model.undo.beginNewTransaction ("Strip silence");
        for (int i = (int) ranges.size(); --i >= 0;)
            model.clearClipRange (track, ranges[(size_t) i].first, ranges[(size_t) i].second);

        selectedClip = ValueTree();
        selectedClips.clearQuick();
        if (onStatus)
            onStatus ("Stripped " + String ((int) ranges.size())
                      + (ranges.size() == 1 ? " silent gap." : " silent gaps.") + " Undo restores it.");
        repaint();
    }

    void TimelineView::showTrackColourMenu (ValueTree track)
    {
        if (! track.isValid())
            return;

        struct Sw { const char* name; Colour col; };
        const Sw sw[] = {
            { "Coral",  c::tDrum }, { "Teal",  c::tBass }, { "Blue",   c::tKeys },
            { "Cyan",   c::tVox  }, { "Purple", c::tSyn }, { "Violet", c::accent },
            { "Amber",  c::warning }, { "Slate", c::dim } };

        PopupMenu m;
        const auto kind = track[ids::kind].toString();
        // The header's chip opens this menu, so it also carries what a
        // double-click on the header does: rename, and reset the row's height.
        m.addItem (7, juce::String::fromUTF8 ("Rename\xE2\x80\xA6"));
        m.addItem (8, "Reset height", ProjectModel::getTrackHeight (track, trackHeight) != trackHeight);
        m.addSeparator();
        if (kind == "audio" || kind == "midi")
        {
            m.addItem (2, ProjectModel::isTrackFrozen (track)
                              ? "Unfreeze track (restore clips + inserts)"
                              : "Freeze track (reversible audio print)");
            if (kind == "midi" && ProjectModel::getInstrument (track).isValid())
                m.addItem (5, juce::String::fromUTF8 ("Auto-sample instrument\xE2\x80\xA6"));
            m.addSeparator();
        }
        PopupMenu folderMenu;
        std::vector<String> folderIds;
        const auto currentFolder = ProjectModel::getTrackFolder (track);
        folderMenu.addItem (100, "Top level (no folder)", true, currentFolder.isEmpty());
        for (const auto candidate : model.tracks())
            if (candidate[ids::kind].toString() == "folder" && candidate != track)
            {
                const auto folderId = candidate[ids::id].toString();
                folderIds.push_back (folderId);
                folderMenu.addItem (101 + (int) folderIds.size() - 1,
                                    candidate[ids::name].toString(),
                                    model.canSetTrackFolder (track, folderId),
                                    currentFolder == folderId);
            }
        m.addSubMenu ("Place in folder", folderMenu);

        std::vector<String> editGroupIds;
        if (kind == "audio" || kind == "midi")
        {
            PopupMenu groupMenu;
            const auto currentGroupId = ProjectModel::getTrackEditGroup (track);
            groupMenu.addItem (200, "None (ungrouped)", true, currentGroupId.isEmpty());
            for (const auto eg : model.editGroups())
            {
                const auto gid = eg[ids::id].toString();
                editGroupIds.push_back (gid);
                const bool on = ProjectModel::isEditGroupEnabled (eg);
                groupMenu.addItem (201 + (int) editGroupIds.size() - 1,
                                   eg[ids::name].toString() + (on ? String() : String (" (suspended)")),
                                   true, currentGroupId == gid);
            }
            groupMenu.addSeparator();
            groupMenu.addItem (290, "New Edit & Comp Group");
            if (auto curGroup = model.getEditGroupById (currentGroupId); curGroup.isValid())
            {
                groupMenu.addSeparator();
                groupMenu.addItem (291, "Group Active (Enabled)", true,
                                   ProjectModel::isEditGroupEnabled (curGroup));
                groupMenu.addItem (292, "Link Editing (Split / Trim / Move / Warp)", true,
                                   ProjectModel::isEditGroupEditLinked (curGroup));
                groupMenu.addItem (293, "Link Comping (Takes / Quick-Swipe)", true,
                                   ProjectModel::isEditGroupCompLinked (curGroup));
                groupMenu.addItem (294, "Phase-Lock Alignment", true,
                                   ProjectModel::isEditGroupPhaseLocked (curGroup));
                groupMenu.addSeparator();
                groupMenu.addItem (295, "Delete Edit Group");
            }
            m.addSubMenu ("Edit & Comp Group", groupMenu);
        }

        if (kind != "folder")
            m.addItem (3, juce::String::fromUTF8 ("Modulation\xE2\x80\xA6"));
        m.addSeparator();
        m.addItem (6, "Duplicate track");
        // Disabled on the last track: a project with no tracks has no usable
        // state, and greying it out says so better than an error afterwards.
        m.addItem (4, juce::String::fromUTF8 ("Delete track\xE2\x80\xA6"),
                   model.tracks().getNumChildren() > 1);
        m.addSeparator();
        m.addItem (1, "Auto colour");
        m.addSeparator();
        std::vector<Colour> cols;
        for (int i = 0; i < (int) (sizeof (sw) / sizeof (sw[0])); ++i)
        {
            PopupMenu::Item it (sw[i].name);
            it.itemID = 10 + i;
            it.colour = sw[i].col;   // swatch as the item's text colour
            m.addItem (it);
            cols.push_back (sw[i].col);
        }

        m.showMenuAsync (PopupMenu::Options(),
            [this, track, cols, folderIds, editGroupIds] (int r) mutable
            {
                if (r == 7)
                {
                    // A closing menu hands the keyboard back to whatever had it,
                    // which would take it from the name editor and close it at
                    // once. Start the rename after that has happened.
                    Component::SafePointer<TimelineView> safe (this);
                    Timer::callAfterDelay (120, [safe, track]
                    {
                        if (safe == nullptr || ! track.isValid())
                            return;
                        const int index = safe->model.tracks().indexOf (track);
                        for (const auto& row : safe->computeRows())
                            if (row.trackIndex == index)
                            {
                                safe->startTrackRename (track, row);
                                break;
                            }
                    });
                }
                else if (r == 8)
                {
                    model.undo.beginNewTransaction ("Track height");
                    model.setTrackHeight (track, trackHeight);
                    repaint();
                }
                else if (r == 2)
                {
                    if (onFlattenTrack) onFlattenTrack (track);
                }
                else if (r == 5)
                {
                    if (onAutoSampleTrack) onAutoSampleTrack (track);
                }
                else if (r == 3)
                {
                    if (onOpenModulation) onOpenModulation (track);
                }
                else if (r == 4)
                {
                    confirmDeleteTrack (track);
                }
                else if (r == 6)
                {
                    model.undo.beginNewTransaction ("Duplicate track");
                    const auto duplicate = model.duplicateTrack (track);
                    if (duplicate.isValid())
                        selectedTrack = model.tracks().indexOf (duplicate);
                    repaint();
                }
                else if (r == 100 || (r >= 101 && r < 101 + (int) folderIds.size()))
                {
                    model.undo.beginNewTransaction ("Move track to folder");
                    model.setTrackFolder (track, r == 100 ? String()
                                                           : folderIds[(size_t) (r - 101)]);
                    repaint();
                }
                else if (r == 200 || (r >= 201 && r < 201 + (int) editGroupIds.size()))
                {
                    model.undo.beginNewTransaction ("Assign edit group");
                    model.setTrackEditGroup (track, r == 200 ? String()
                                                             : editGroupIds[(size_t) (r - 201)]);
                    repaint();
                }
                else if (r == 290)
                {
                    auto group = model.addEditGroup ({});
                    if (group.isValid())
                        model.setTrackEditGroup (track, group[ids::id].toString());
                    repaint();
                }
                else if (r >= 291 && r <= 295)
                {
                    if (auto cur = model.getEditGroupById (ProjectModel::getTrackEditGroup (track)); cur.isValid())
                    {
                        if (r == 295)
                        {
                            model.removeEditGroup (cur);
                        }
                        else
                        {
                            model.undo.beginNewTransaction ("Edit group settings");
                            if (r == 291) model.setEditGroupEnabled   (cur, ! ProjectModel::isEditGroupEnabled (cur));
                            if (r == 292) model.setEditGroupLinkEdit  (cur, ! ProjectModel::isEditGroupEditLinked (cur));
                            if (r == 293) model.setEditGroupLinkComp  (cur, ! ProjectModel::isEditGroupCompLinked (cur));
                            if (r == 294) model.setEditGroupPhaseLock (cur, ! ProjectModel::isEditGroupPhaseLocked (cur));
                        }
                        repaint();
                    }
                }
                else if (r == 1)
                {
                    model.undo.beginNewTransaction ("Track colour");
                    model.clearTrackColour (track);
                    repaint();
                }
                else if (r >= 10 && r < 10 + (int) cols.size())
                {
                    model.undo.beginNewTransaction ("Track colour");
                    model.setTrackColour (track, cols[(size_t) (r - 10)].getARGB());
                    repaint();
                }
            });
    }

    void TimelineView::startRename (ValueTree clip)
    {
        const auto rows = computeRows();
        const int trackIndex = model.tracks().indexOf (clip.getParent().getParent());
        const auto* row = rowForTrack (trackIndex, rows);
        if (row == nullptr)
            return;

        renameClip = clip;
        renameEditor = std::make_unique<TextEditor>();
        renameEditor->setText (clip[ids::name].toString());
        renameEditor->setBounds (clipBounds (clip, *row).toNearestInt()
                                     .withHeight (22).translated (0, 4));
        renameEditor->setColour (TextEditor::backgroundColourId, c::surface3);
        addAndMakeVisible (*renameEditor);
        renameEditor->grabKeyboardFocus();
        renameEditor->selectAll();

        auto commit = [this]
        {
            if (renameClip.isValid() && renameEditor != nullptr)
            {
                model.undo.beginNewTransaction ("Rename clip");
                model.setClipName (renameClip, renameEditor->getText());
            }
            renameEditor.reset();
            renameClip = ValueTree();
        };
        renameEditor->onReturnKey   = commit;
        renameEditor->onFocusLost   = commit;
        renameEditor->onEscapeKey   = [this] { renameEditor.reset(); renameClip = ValueTree(); };
    }

    void TimelineView::startTrackRename (ValueTree track, const Row& row)
    {
        if (! track.isValid())
            return;

        renameClip = ValueTree();      // this is a track rename, not a clip one
        renameTrack = track;
        renameEditor = std::make_unique<TextEditor>();
        renameEditor->setText (track[ids::name].toString());
        renameEditor->setBounds (headerPart (row, TimelineHeaderLayout::Part::renameEditor).toNearestInt());
        renameEditor->setColour (TextEditor::backgroundColourId, c::surface3);
        addAndMakeVisible (*renameEditor);
        renameEditor->grabKeyboardFocus();
        renameEditor->selectAll();

        auto commit = [this]
        {
            if (renameTrack.isValid() && renameEditor != nullptr)
            {
                model.undo.beginNewTransaction ("Rename track");
                model.setTrackName (renameTrack, renameEditor->getText());
            }
            renameEditor.reset();
            renameTrack = ValueTree();
        };
        renameEditor->onReturnKey = commit;
        // Started from a menu, the menu's closing window hands the keyboard back
        // to the timeline a moment after this editor has taken it. Losing focus
        // that soon is not the user clicking away, so take it back instead of
        // committing an unchanged name and vanishing.
        const auto openedAt = Time::getMillisecondCounter();
        renameEditor->onFocusLost = [this, commit, openedAt]
        {
            if (renameEditor != nullptr && Time::getMillisecondCounter() - openedAt < 500)
            {
                Component::SafePointer<TimelineView> safe (this);
                MessageManager::callAsync ([safe]
                {
                    if (safe != nullptr && safe->renameEditor != nullptr)
                        safe->renameEditor->grabKeyboardFocus();
                });
                return;
            }
            commit();
        };
        renameEditor->onEscapeKey = [this] { renameEditor.reset(); renameTrack = ValueTree(); };
    }

    void TimelineView::updateMarqueeSelection (const juce::Rectangle<float>& rect)
    {
        selectedClips.clearQuick();
        for (const auto& row : computeRows())
        {
            auto track = model.tracks().getChild (row.trackIndex);
            for (const auto clip : track.getChildWithName (ids::Clips))
                if (clipBounds (clip, row).intersects (rect))
                    selectedClips.add (clip);
        }
        selectedClip = selectedClips.isEmpty() ? ValueTree() : selectedClips.getFirst();
    }

    void TimelineView::deleteSelectedClip()
    {
        // Group delete (marquee selection of >1 clip).
        if (selectedClips.size() > 1)
        {
            model.undo.beginNewTransaction ("Delete clips");
            juce::Array<juce::ValueTree> tracks;
            juce::Array<juce::ValueTree> toDelete;
            for (auto& cp : selectedClips)
                for (auto peer : model.findEditGroupPeerClips (cp))
                    if (peer.isValid() && ! toDelete.contains (peer))
                        toDelete.add (peer);
            for (auto& cp : toDelete)
                if (cp.isValid())
                {
                    auto tr = cp.getParent().getParent();
                    if (tr.isValid() && ! tracks.contains (tr)) tracks.add (tr);
                    model.removeClip (cp);
                }
            selectedClips.clearQuick();
            selectedClip = ValueTree();
            for (auto& tr : tracks) model.applyAutoCrossfades (tr);
            repaint();
            return;
        }

        if (selectedClip.isValid())
        {
            model.undo.beginNewTransaction ("Delete clip");
            auto affected = model.removeClipWithEditGroup (selectedClip);
            selectedClip = ValueTree();
            selectedClips.clearQuick();
            for (auto& tr : affected)
                model.applyAutoCrossfades (tr);
        }
    }

    // The mouse pointer says which tool is live, because a modal tool you cannot
    // see is how you delete a clip you meant to select.
    void TimelineView::updateToolCursor()
    {
        switch (tool)
        {
            case Tool::split: setMouseCursor (juce::MouseCursor::IBeamCursor);        break;
            case Tool::draw:  setMouseCursor (juce::MouseCursor::CrosshairCursor);    break;
            case Tool::erase: setMouseCursor (juce::MouseCursor::PointingHandCursor); break;
            case Tool::mute:  setMouseCursor (juce::MouseCursor::PointingHandCursor); break;
            case Tool::select:
            default:          setMouseCursor (juce::MouseCursor::NormalCursor);       break;
        }
    }

    bool TimelineView::applyToolTo (const ValueTree& clip, double atSeconds)
    {
        if (! clip.isValid()) return false;

        switch (tool)
        {
            case Tool::split:
            {
                // Snapped, like every other timeline edit - an unsnapped split
                // is a clip boundary you can never line anything up with.
                const double t = snapTime (atSeconds, false);
                model.undo.beginNewTransaction ("Split clip");
                if (auto right = model.splitClip (clip, t); right.isValid())
                    selectOnlyClip (right);
                return true;
            }

            case Tool::erase:
            {
                model.undo.beginNewTransaction ("Erase clip");
                // Erasing the clip you had selected must clear the selection
                // too, or later edits act on a dead handle.
                for (auto peer : model.findEditGroupPeerClips (clip))
                {
                    selectedClips.removeAllInstancesOf (peer);
                    if (selectedClip == peer) selectedClip = ValueTree();
                }
                for (auto tr : model.removeClipWithEditGroup (clip))
                    model.applyAutoCrossfades (tr);
                return true;
            }

            case Tool::mute:
            {
                model.undo.beginNewTransaction ("Mute clip");
                const bool targetMuted = ! ProjectModel::getClipMuted (clip);
                for (auto peer : model.findEditGroupPeerClips (clip))
                    model.setClipMuted (peer, targetMuted);
                return true;
            }

            case Tool::draw:
                // Over an existing clip the pen has nothing to add; fall
                // through to the normal gesture rather than doing nothing.
            case Tool::select:
            default:
                return false;
        }
    }

    void TimelineView::splitClipAtPlayhead()
    {
        // True when the playhead sits strictly inside a clip (can't split at an edge).
        auto contains = [this] (const ValueTree& clip)
        {
            const double s = model.clipStartSeconds (clip);
            return playheadSeconds > s + 1.0e-4
                && playheadSeconds < s + model.clipLengthSeconds (clip) - 1.0e-4;
        };

        // Prefer the selected clip; otherwise grab whatever clip the playhead is
        // over on the selected track — so you don't have to click the clip first.
        ValueTree target;
        if (selectedClip.isValid() && contains (selectedClip))
            target = selectedClip;
        else if (auto track = model.tracks().getChild (selectedTrack); track.isValid())
            for (auto clip : track.getChildWithName (ids::Clips))
                if (contains (clip)) { target = clip; break; }

        if (target.isValid())
            if (auto right = model.splitClip (target, playheadSeconds); right.isValid())
                selectOnlyClip (right);
    }

    void TimelineView::duplicateSelectedClip()
    {
        if (selectedClip.isValid())
        {
            model.undo.beginNewTransaction ("Duplicate clip");
            auto dup = model.duplicateClipCopy (selectedClip);
            model.applyAutoCrossfades (selectedClip.getParent().getParent());
            if (dup.isValid())
                selectOnlyClip (dup);
            else
                repaint();
        }
    }

    // Right-clicking one clip of a marquee selection should act on the whole
    // selection - toggling mute or colour on eight clips one at a time is the
    // kind of thing that makes a DAW feel slow.
    void TimelineView::applyToClipSelection (const ValueTree& clicked,
                                             const std::function<void (ValueTree&)>& fn)
    {
        if (selectedClips.size() > 1 && selectedClips.contains (clicked))
        {
            for (auto& c : selectedClips)
                if (c.isValid()) fn (c);
        }
        else
        {
            auto c = clicked;
            fn (c);
        }
        repaint();
    }

    // ── Clip clipboard ────────────────────────────────────────────────────────
    juce::Array<juce::ValueTree> TimelineView::currentClipSelection() const
    {
        juce::Array<juce::ValueTree> sel;
        if (selectedClips.size() > 1)
        {
            for (auto& c : selectedClips)
                if (c.isValid()) sel.add (c);
        }
        else if (selectedClip.isValid())
        {
            sel.add (selectedClip);
        }
        return sel;
    }

    juce::Array<juce::ValueTree> TimelineView::getSelectedClips() const
    {
        return currentClipSelection();
    }

    void TimelineView::selectOnlyClip (ValueTree clip)
    {
        selectedClips.clearQuick();
        selectedClip = clip;
        if (clip.isValid())
        {
            selectedClips.add (clip);
            if (auto track = model.trackForClip (clip); track.isValid())
                selectedTrack = model.tracks().indexOf (track);
        }
        repaint();
    }

    bool TimelineView::copySelectedClips()
    {
        auto sel = currentClipSelection();
        if (sel.isEmpty()) return false;
        model.copyClipsToClipboard (sel);
        return true;
    }

    bool TimelineView::cutSelectedClips()
    {
        if (! copySelectedClips()) return false;
        deleteSelectedClip();          // already handles the multi-selection case + crossfades
        return true;
    }

    bool TimelineView::pasteClipsAtPlayhead()
    {
        if (! model.clipboardHasClips()) return false;

        auto track = model.tracks().getChild (selectedTrack);
        if (! track.isValid()) return false;

        auto pasted = model.pasteClipboard (track, playheadSeconds);
        if (pasted.isEmpty()) return false;

        // Select what was just pasted — the user's next action almost always
        // targets it (nudge, drag, delete).
        selectedClips.clearQuick();
        for (auto& c : pasted) selectedClips.add (c);
        selectedClip = pasted.getFirst();

        juce::Array<juce::ValueTree> touched;
        for (auto& c : pasted)
            if (auto tr = c.getParent().getParent(); tr.isValid() && ! touched.contains (tr))
                touched.add (tr);
        for (auto& tr : touched) model.applyAutoCrossfades (tr);

        repaint();
        return true;
    }

    void TimelineView::rippleDeleteSelectedClip()
    {
        if (selectedClip.isValid())
        {
            selectedClips.removeAllInstancesOf (selectedClip);
            model.rippleDeleteClip (selectedClip);
            selectedClip = selectedClips.isEmpty() ? ValueTree() : selectedClips.getFirst();
            repaint();
        }
    }

    void TimelineView::zoomIn()  { zoomBy (1.4f); }
    void TimelineView::zoomOut() { zoomBy (1.0f / 1.4f); }

    void TimelineView::zoomBy (float factor)
    {
        suspendFollowForNavigation();
        // Keep the centre of the view fixed as the zoom changes.
        const double half = (double) (getWidth() - headerWidth) * 0.5;
        const double centreSec = viewStart + half / pxPerSecond;
        pxPerSecond = jlimit (kMinPxPerSecond, kMaxPxPerSecond, pxPerSecond * factor);
        viewStart = jmax (0.0, centreSec - half / pxPerSecond);
        updateNavWidgets();
        repaint();
    }

    void TimelineView::addMarkerAtPlayhead()
    {
        model.addMarker (playheadSeconds, "Marker");
        repaint();
    }

    void TimelineView::zoomToFit()
    {
        suspendFollowForNavigation();
        double maxEnd = 0.0;
        for (const auto track : model.tracks())
            for (const auto clip : track.getChildWithName (ids::Clips))
                maxEnd = jmax (maxEnd, model.clipStartSeconds (clip) + model.clipLengthSeconds (clip));
        if (maxEnd <= 0.0)
            maxEnd = 16.0;   // empty arrangement: show a sensible default window

        const double span = maxEnd * 1.04;   // a little breathing room on the right
        const int    vw   = jmax (100, getWidth() - headerWidth);
        pxPerSecond = jlimit (kMinPxPerSecond, kMaxPxPerSecond, (float) ((double) vw / span));
        viewStart = 0.0;
        updateNavWidgets();
        repaint();
    }

    // Frame the clip selection, or the loop region when nothing is selected -
    // the loop IS the time selection everywhere else in the app, so treating it
    // as one here keeps a single mental model.
    double TimelineView::snapContentToZeroCross (const ValueTree& clip, double contentSeconds) const
    {
        if (! zeroCrossSnap || ! sampleForClip)
            return contentSeconds;

        auto sample = sampleForClip (clip);
        if (sample == nullptr || sample->getNumSamples() < 2 || sample->sampleRate <= 0.0)
            return contentSeconds;

        const auto idx = (juce::int64) std::llround (contentSeconds * sample->sampleRate);
        // Search a couple of milliseconds either way: far enough to find a
        // crossing in anything with content, close enough that the edge stays
        // where the grid put it. A wider search would silently undo the snap.
        const int window = (int) (sample->sampleRate * 0.002);
        const auto first = idx - juce::jmax (1, window);
        const int localCentre = juce::jmax (1, window);
        const auto around = sample->readRange (first, localCentre * 2 + 1);
        const int snapped = audioedit::nearestZeroCrossing (
            around, 0, localCentre, juce::jmax (1, window));
        return (double) (first + snapped) / sample->sampleRate;
    }

    bool TimelineView::getSelectionSpan (double& fromSeconds, double& toSeconds) const
    {
        if (timeRange.isValid())
        {
            fromSeconds = timeRange.start;
            toSeconds = timeRange.end;
            return true;
        }
        double from = 1.0e18, to = 0.0;
        for (auto& c : selectedClips)
            if (c.isValid())
            {
                from = jmin (from, model.clipStartSeconds (c));
                to   = jmax (to,   model.clipStartSeconds (c) + model.clipLengthSeconds (c));
            }
        if (to <= from && selectedClip.isValid())
        {
            from = model.clipStartSeconds (selectedClip);
            to   = from + model.clipLengthSeconds (selectedClip);
        }
        if (to <= from)
            return false;

        fromSeconds = from;
        toSeconds   = to;
        return true;
    }

    void TimelineView::zoomToSelection()
    {
        suspendFollowForNavigation();
        double from = 1.0e18, to = 0.0;

        if (timeRange.isValid())
        {
            from = timeRange.start;
            to = timeRange.end;
        }

        if (to <= from)
            for (auto& c : selectedClips)
                if (c.isValid())
                {
                    from = jmin (from, model.clipStartSeconds (c));
                    to   = jmax (to,   model.clipStartSeconds (c) + model.clipLengthSeconds (c));
                }

        if (to <= from && selectedClip.isValid())
        {
            from = model.clipStartSeconds (selectedClip);
            to   = from + model.clipLengthSeconds (selectedClip);
        }
        if (to <= from && loopOn && loopEnd > loopStart)
        {
            from = loopStart;
            to   = loopEnd;
        }
        if (to <= from)
        {
            zoomToFit();      // nothing to frame: the next most useful answer
            return;
        }

        // A little margin either side, so the selection does not sit flush
        // against the edges where its handles would be unreachable.
        const double pad = (to - from) * 0.05;
        const double span = (to - from) + pad * 2.0;
        const int    vw   = jmax (100, getWidth() - headerWidth);
        pxPerSecond = jlimit (kMinPxPerSecond, kMaxPxPerSecond, (float) ((double) vw / span));
        viewStart = jmax (0.0, from - pad);
        updateNavWidgets();
        repaint();
    }

    void TimelineView::nudgeSelectedClip (int dir)
    {
        if (! selectedClip.isValid() && selectedClips.isEmpty())
            return;
        auto stepForQuarter = [&] (double q)
        {
            const int n = (int) (sizeof (kSnap) / sizeof (kSnap[0]));
            const auto& option = kSnap[(size_t) jlimit (0, n - 1, snapIndex)];
            return ! snapEnabled() ? model.timeSignatureMap().quartersPerBeatAt (q)
                 : option.bar      ? model.timeSignatureMap().quartersPerBarAt (q)
                                   : option.quarters;
        };

        juce::Array<ValueTree> nudgeTargets;
        auto addNudgeTarget = [&] (const ValueTree& c)
        {
            for (auto peer : model.findEditGroupPeerClips (c))
                if (peer.isValid() && ! nudgeTargets.contains (peer))
                    nudgeTargets.add (peer);
        };
        if (selectedClips.size() > 1)
            for (const auto& c : selectedClips) addNudgeTarget (c);
        else if (selectedClip.isValid())
            addNudgeTarget (selectedClip);

        if (nudgeTargets.size() > 1)
        {
            double minQ = std::numeric_limits<double>::max();
            for (const auto& c : nudgeTargets)
                if (c.isValid())
                    minQ = jmin (minQ, model.secondsToBeats (model.clipStartSeconds (c)));
            if (minQ == std::numeric_limits<double>::max())
                return;
            const double deltaQ = jmax (-minQ, dir * stepForQuarter (minQ));
            if (std::abs (deltaQ) <= 1.0e-12)
                return;

            model.undo.beginNewTransaction ("Nudge clips");
            juce::Array<ValueTree> touched;
            for (auto& c : nudgeTargets)
            {
                if (! c.isValid()) continue;
                const double q = model.secondsToBeats (model.clipStartSeconds (c));
                model.moveClip (c, model.beatsToSeconds (jmax (0.0, q + deltaQ)));
                if (auto tr = c.getParent().getParent(); tr.isValid() && ! touched.contains (tr))
                    touched.add (tr);
            }
            for (auto& tr : touched)
                model.applyAutoCrossfades (tr);
        }
        else if (selectedClip.isValid())
        {
            model.undo.beginNewTransaction ("Nudge clip");
            const double q = model.secondsToBeats (model.clipStartSeconds (selectedClip));
            const double stepQ = stepForQuarter (q);
            model.moveClip (selectedClip, model.beatsToSeconds (jmax (0.0, q + dir * stepQ)));
            model.applyAutoCrossfades (selectedClip.getParent().getParent());
        }
        repaint();
    }

    // ── Drag-and-drop from browser / tray ───────────────────────────────────────
    // -- Keyboard navigation ----------------------------------------------------
    void TimelineView::announce (const juce::String& what)
    {
        if (onStatus) onStatus (what);
        // postAnnouncement is JUCE's "say this now" channel - it does not need
        // the timeline to be the focused control, which it cannot be.
        juce::AccessibilityHandler::postAnnouncement (
            what, juce::AccessibilityHandler::AnnouncementPriority::medium);
    }

    void TimelineView::scrollTimeIntoView (double seconds)
    {
        const double visible = jmax (0.1, (double) (getWidth() - headerWidth) / pxPerSecond);
        if (seconds < viewStart || seconds > viewStart + visible * 0.9)
            viewStart = jmax (0.0, seconds - visible * 0.25);
        updateNavWidgets();
    }

    void TimelineView::scrollTrackIntoView (int trackIndex)
    {
        auto rows = computeRows();          // yTrack already has viewTop applied
        const auto* row = rowForTrack (trackIndex, rows);
        if (row == nullptr) return;

        const int bottom = getHeight() - navStripH;
        if (row->yTrack < rulerHeight)           viewTop -= (rulerHeight - row->yTrack);
        else if (row->yTrack + row->h > bottom)  viewTop += (row->yTrack + row->h - bottom);
        clampViewTop();
        updateNavWidgets();
    }

    void TimelineView::selectAdjacentTrack (int dir)
    {
        const int n = model.tracks().getNumChildren();
        if (n == 0) return;

        selectedTrack = jlimit (0, n - 1, selectedTrack + dir);
        scrollTrackIntoView (selectedTrack);
        repaint();

        const auto track = model.tracks().getChild (selectedTrack);
        auto kind = track[ids::kind].toString();
        if (kind.isEmpty()) kind = "audio";
        const int clips = track.getChildWithName (ids::Clips).getNumChildren();
        announce (track[ids::name].toString() + " - " + kind + " track, "
                  + String (clips) + (clips == 1 ? " clip" : " clips"));
    }

    void TimelineView::selectTrack (ValueTree track, bool reveal)
    {
        const int index = TrackSelectionBinding::indexInTracks (model.tracks(), track);
        if (index < 0)
            return;

        selectedTrack = index;
        bool selectionBelongsToTrack = ! selectedClip.isValid()
            || model.trackForClip (selectedClip) == track;
        for (const auto& clip : selectedClips)
            selectionBelongsToTrack = selectionBelongsToTrack
                && model.trackForClip (clip) == track;
        if (! selectionBelongsToTrack)
        {
            selectedClip = {};
            selectedClips.clearQuick();
        }
        if (reveal)
            scrollTrackIntoView (selectedTrack);
        repaint();
    }

    void TimelineView::selectAdjacentClip (int dir)
    {
        const auto track = model.tracks().getChild (selectedTrack);
        if (! track.isValid()) return;

        // Clips are not stored in time order, so walk by start time: index
        // order would jump about on screen for no reason the user can see.
        juce::Array<juce::ValueTree> clips;
        for (auto c : track.getChildWithName (ids::Clips))
            clips.add (c);

        if (clips.isEmpty())
        {
            announce ("No clips on " + track[ids::name].toString());
            return;
        }

        std::sort (clips.begin(), clips.end(),
                   [this] (const ValueTree& a, const ValueTree& b)
                   { return model.clipStartSeconds (a) < model.clipStartSeconds (b); });

        int index = -1;
        if (selectedClip.isValid() && selectedClip.getParent().getParent() == track)
            index = clips.indexOf (selectedClip);

        if (index < 0)
        {
            // Nothing selected on this track yet: enter from the playhead,
            // which is where attention already is.
            index = dir > 0 ? 0 : clips.size() - 1;
            for (int i = 0; i < clips.size(); ++i)
                if (model.clipStartSeconds (clips[i]) >= playheadSeconds)
                {
                    index = dir > 0 ? i : jmax (0, i - 1);
                    break;
                }
        }
        else
        {
            index = jlimit (0, clips.size() - 1, index + dir);
        }

        auto clip = clips[index];
        selectedClips.clearQuick();
        selectedClips.add (clip);
        selectedClip = clip;

        const double start = model.clipStartSeconds (clip);
        scrollTimeIntoView (start);
        scrollTrackIntoView (selectedTrack);
        repaint();

        const int bar = model.timeSignatureMap().toBarBeatAtQuarter (
            model.secondsToBeats (start)).bar;
        announce (clip[ids::name].toString() + " - bar " + String (bar) + ", "
                  + String (model.clipLengthSeconds (clip), 2) + " seconds");
    }

    bool TimelineView::isInterestedInDragSource (const SourceDetails& details)
    {
        const auto desc = details.description.toString();
        return desc.startsWith ("file:") || desc.startsWith ("lslot:");
    }

    void TimelineView::itemDropped (const SourceDetails& details)
    {
        const auto desc = details.description.toString();
        const auto pos  = details.localPosition.toFloat();
        const auto rows = computeRows();

        const auto* row = rowAt (pos.y, rows);
        const int trackIdx = row != nullptr && ! row->isFolder ? row->trackIndex : -1;
        const double t = snapTime (timeForX (pos.x), false);

        const bool audioTarget = trackIdx >= 0
            && model.tracks().getChild (trackIdx)[ids::kind].toString() == "audio";
        if (audioTarget && desc.startsWith ("file:") && onFileDropped)
            onFileDropped (juce::File (desc.substring (5)), trackIdx, t);
        else if (trackIdx >= 0 && desc.startsWith ("lslot:") && onLauncherDropped)
            onLauncherDropped (desc.substring (6), trackIdx, t,
                               ModifierKeys::getCurrentModifiers().isAltDown());

        dropTime = -1.0; dropTrack = -1; dropY = -1; dropFileCount = 0;
        dropValid = dropCreatesTracks = false;
        repaint();
    }

    void TimelineView::itemDragMove (const SourceDetails& details)
    {
        // Live feedback while dragging a file/tray clip over the timeline: the
        // snapped drop time + destination lane, painted as a line + highlight.
        const auto pos  = details.localPosition.toFloat();
        const auto rows = computeRows();
        const auto* row = rowAt (pos.y, rows);

        const double t = snapTime (timeForX (pos.x), false);
        const int trk = row != nullptr && ! row->isFolder ? row->trackIndex : -1;
        bool valid = trk >= 0;
        if (details.description.toString().startsWith ("file:") && trk >= 0)
            valid = model.tracks().getChild (trk)[ids::kind].toString() == "audio";
        if (! approximatelyEqual (t, dropTime) || trk != dropTrack || valid != dropValid)
        {
            dropTime  = t;
            dropTrack = trk;
            dropY = (int) pos.y;
            dropFileCount = details.description.toString().startsWith ("file:") ? 1 : 0;
            dropValid = valid;
            dropCreatesTracks = false;
            repaint();
        }
    }

    void TimelineView::itemDragExit (const SourceDetails&)
    {
        dropTime = -1.0; dropTrack = -1; dropY = -1; dropFileCount = 0;
        dropValid = dropCreatesTracks = false;
        repaint();
    }

    bool TimelineView::isInterestedInFileDrag (const StringArray& files)
    {
        return ! audio_file_drop::acceptedFiles (files).isEmpty();
    }

    void TimelineView::fileDragEnter (const StringArray& files, int x, int y)
    {
        fileDragMove (files, x, y);
    }

    void TimelineView::fileDragMove (const StringArray& files, int x, int y)
    {
        const auto accepted = audio_file_drop::acceptedFiles (files);
        const auto rows = computeRows();
        const auto* row = rowAt ((float) y, rows);
        const int trackIndex = row != nullptr && ! row->isFolder ? row->trackIndex : -1;
        const bool createsTracks = row == nullptr && y >= rulerHeight;
        const bool validTrack = trackIndex >= 0
            && model.tracks().getChild (trackIndex)[ids::kind].toString() == "audio";

        const double time = snapTime (timeForX ((float) x), false);
        const bool valid = ! accepted.isEmpty() && (validTrack || createsTracks);
        if (! approximatelyEqual (dropTime, time) || dropTrack != trackIndex
            || dropValid != valid || dropCreatesTracks != createsTracks
            || dropFileCount != accepted.size() || dropY != y)
        {
            dropTime = time;
            dropTrack = trackIndex;
            dropY = y;
            dropFileCount = accepted.size();
            dropValid = valid;
            dropCreatesTracks = createsTracks;
            repaint();
        }
    }

    void TimelineView::fileDragExit (const StringArray&)
    {
        dropTime = -1.0; dropTrack = -1; dropY = -1; dropFileCount = 0;
        dropValid = dropCreatesTracks = false;
        repaint();
    }

    void TimelineView::filesDropped (const StringArray& files, int x, int y)
    {
        fileDragMove (files, x, y);
        const auto accepted = audio_file_drop::acceptedFiles (files);
        if (dropValid && ! accepted.isEmpty() && onExternalFilesDropped)
            onExternalFilesDropped (accepted, dropCreatesTracks ? -1 : dropTrack, dropTime);
        fileDragExit (files);
    }

    // ── Paint ───────────────────────────────────────────────────────────────────
    void TimelineView::paint (Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());

        const auto rows = computeRows();
        const double visibleSeconds = (double) (getWidth() - headerWidth) / pxPerSecond;

        // Musical grid in BEAT space, projected through the tempo map. Seconds
        // are uneven across tempo ramps, so stepping a constant number of
        // seconds would draw a grid that visibly drifts away from MIDI.
        const auto tempoMap = model.tempoMap();
        const auto meterMap = model.timeSignatureMap();
        const double visibleEndSec = viewStart + visibleSeconds;
        const double firstVisibleQ = tempoMap.toQuarters (viewStart);
        const double lastVisibleQ  = tempoMap.toQuarters (visibleEndSec);

        struct GridLine { double quarter = 0.0, seconds = 0.0; bool beat = false, bar = false; };
        std::vector<GridLine> gridLines;
        auto addGrid = [&] (double q, bool beat, bool bar)
        {
            if (q < firstVisibleQ - 1.0e-7 || q > lastVisibleQ + 1.0e-7)
                return;
            for (auto& line : gridLines)
                if (std::abs (line.quarter - q) < 1.0e-7)
                {
                    line.beat = line.beat || beat;
                    line.bar  = line.bar  || bar;
                    return;
                }
            gridLines.push_back ({ q, tempoMap.toSeconds (q), beat, bar });
        };

        const int snapCount = (int) (sizeof (kSnap) / sizeof (kSnap[0]));
        const auto& snap = kSnap[(size_t) jlimit (0, snapCount - 1, snapIndex)];
        double subQ = snap.bar ? meterMap.quartersPerBarAt (firstVisibleQ)
                              : snap.quarters;
        if (subQ <= 0.0)
            subQ = meterMap.quartersPerBeatAt (firstVisibleQ);
        while (tempoMap.secondsBetween (firstVisibleQ, firstVisibleQ + subQ) * pxPerSecond < 9.0)
            subQ *= 2.0;
        const bool showSubdiv = tempoMap.secondsBetween (firstVisibleQ,
                                                         firstVisibleQ + subQ) * pxPerSecond >= 7.0;
        if (showSubdiv)
            for (double q = std::floor (firstVisibleQ / subQ) * subQ;
                 q <= lastVisibleQ + subQ * 0.5; q += subQ)
                addGrid (q, false, false);

        // Beat and bar grids restart at each meter point. Meter changes inserted
        // by the editor are bar-aligned, but restarting also gives deterministic
        // behaviour for imported files with a partial-bar change.
        for (size_t i = 0; i < meterMap.points.size(); ++i)
        {
            const auto& mp = meterMap.points[i];
            const double segmentEnd = i + 1 < meterMap.points.size()
                                    ? meterMap.points[i + 1].quarter : lastVisibleQ;
            if (segmentEnd < firstVisibleQ || mp.quarter > lastVisibleQ)
                continue;
            const double beatQ = 4.0 / (double) mp.signature.den;
            const double barQ  = beatQ * (double) mp.signature.num;
            const double begin = std::max (firstVisibleQ, mp.quarter);
            double q = mp.quarter + std::floor ((begin - mp.quarter) / beatQ) * beatQ;
            while (q < begin - 1.0e-7) q += beatQ;
            for (; q <= std::min (segmentEnd, lastVisibleQ) + 1.0e-7; q += beatQ)
            {
                const double bars = (q - mp.quarter) / barQ;
                const bool onBar = std::abs (bars - std::round (bars)) < 1.0e-7;
                addGrid (q, true, onBar);
            }
        }
        std::sort (gridLines.begin(), gridLines.end(),
                   [] (const GridLine& a, const GridLine& b) { return a.quarter < b.quarter; });

        // Count Source references so clones can wear a link badge.
        std::map<String, int> refCount;
        for (const auto track : model.tracks())
            for (const auto clip : track.getChildWithName (ids::Clips))
                ++refCount[clip[ids::contentRef].toString()];
        for (const auto trayClip : model.clipTray())
            ++refCount[trayClip[ids::contentRef].toString()];

        // Ruler — a bar/beat timing strip: prominent bar numbers up top, ticks
        // hanging from the baseline (bar = tall, beat = short, subdivision =
        // tiny and only when the zoom leaves room), closed by a hairline.
        theme::chrome::bar (g, Rectangle<float> (0.0f, 0.0f,
                                                  (float) getWidth(), (float) rulerHeight),
                            c::surface2);

        // The ruler's fixed header is a labelled equipment bay, visually
        // distinct from musical time while the real controls remain on top.
        g.setColour (c::bg.withAlpha (0.30f));
        g.fillRect (0, 0, headerWidth, rulerHeight);
        g.setColour (c::accent2.withAlpha (0.42f));
        g.fillRect (headerWidth - 1, 0, 1, rulerHeight);

        if (rulerMinSec)
        {
            // Time ruler: pick the coarsest step that still leaves ~60 px
            // between labels, so the strip stays readable at every zoom
            // instead of turning into a smear of numbers.
            static const double kSteps[] = { 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 15.0,
                                             30.0, 60.0, 120.0, 300.0, 600.0 };
            double step = kSteps[12];
            for (double candidate : kSteps)
                if (candidate * pxPerSecond >= 60.0) { step = candidate; break; }

            const double firstT = std::floor (viewStart / step) * step;
            for (double t = firstT; t < viewStart + visibleSeconds; t += step)
            {
                const float x = xForTime (t);
                if (x < (float) headerWidth) continue;

                // A tall tick every whole minute gives the eye an anchor the
                // numbers alone do not.
                const bool onMinute = std::abs (std::remainder (t, 60.0)) < step * 0.25;
                g.setColour (onMinute ? c::dim : c::lineSoft);
                g.drawVerticalLine ((int) x,
                                    (float) timingRulerHeight - (onMinute ? 11.0f : 6.0f),
                                    (float) timingRulerHeight);

                const int    total = (int) std::floor (t);
                const int    mins  = total / 60;
                const double frac  = t - std::floor (t);
                String label = String (mins) + ":" + String (total % 60).paddedLeft ('0', 2);
                if (step < 1.0)   // sub-second zoom: show tenths, or every label reads the same
                    label << "." << String ((int) std::round (frac * 10.0));

                g.setColour (c::text.withAlpha (0.85f));
                g.setFont (theme::type::mono (10.0f));
                g.drawText (label, (int) x + 4, 0, 52, timingRulerHeight - 9,
                            Justification::centredLeft);
            }
            g.setColour (c::line);
            g.fillRect (0, timingRulerHeight - 1, getWidth(), 1);
        }
        else
        for (const auto& line : gridLines)
        {
            const float x = xForTime (line.seconds);
            if (x < (float) headerWidth) continue;
            if (! line.bar && ! line.beat && ! showSubdiv) continue;
            const float tickTop = (float) timingRulerHeight
                                - (line.bar ? 11.0f : line.beat ? 6.0f : 3.0f);
            g.setColour (line.bar ? c::dim
                                  : line.beat ? c::lineSoft : c::lineSoft.withMultipliedAlpha (0.5f));
            g.drawVerticalLine ((int) x, tickTop, (float) timingRulerHeight);
            // Bar number - bold and bright. When bars are close together only
            // every 2nd / 4th / 8th... bar is numbered (1, 5, 9, ...) so the
            // ruler stays readable when a whole song is zoomed to fit.
            if (line.bar)
            {
                const double barWidthSec = tempoMap.secondsBetween (
                    line.quarter, line.quarter + meterMap.quartersPerBarAt (line.quarter));
                const double barWidthPx = barWidthSec * pxPerSecond;
                int stride = 1;
                while (barWidthPx * stride < 28.0 && stride < 1024)
                    stride *= 2;
                const int barNum = meterMap.toBarBeatAtQuarter (line.quarter + 1.0e-8).bar;
                if ((barNum - 1) % stride != 0)
                    continue;
                g.setColour (c::text.withAlpha (0.85f));
                g.setFont (theme::type::ui (11.0f, true));
                g.drawText (String (barNum), (int) x + 4, 0, 44,
                            timingRulerHeight - 9, Justification::centredLeft);
            }
        }
        if (! rulerMinSec)
        {
            g.setColour (c::line);
            g.fillRect (0, timingRulerHeight - 1, getWidth(), 1);
        }

        // Tempo and meter events live on the ruler itself. Tempo is the violet
        // top chip; time signature is the smaller lower chip. Their exact
        // x-position is projected through the tempo map, so ramps remain honest.
        for (const auto point : model.tempoPoints())
        {
            const double q = (double) point.getProperty (ids::time, 0.0);
            const float x = xForTime (tempoMap.toSeconds (q));
            if (x < (float) headerWidth || x > (float) getWidth()) continue;
            const String label = String ((double) point.getProperty (ids::bpm, 120.0), 1)
                               + (point.getProperty (ids::curve).toString() == "linear" ? juce::String::fromUTF8 ("↗") : "");
            const float w = 42.0f; // room for "300.0↗" without measuring on every paint
            g.setColour (c::accent.withAlpha (0.92f));
            g.fillRoundedRectangle (x, 1.0f, w, 10.0f, 2.5f);
            g.setColour (c::accentInk);
            g.setFont (theme::type::mono (8.5f));
            g.drawText (label, Rectangle<float> (x + 3.0f, 1.0f, w - 5.0f, 10.0f),
                        Justification::centredLeft);
        }
        for (const auto point : model.timeSignaturePoints())
        {
            const double q = (double) point.getProperty (ids::time, 0.0);
            const float x = xForTime (tempoMap.toSeconds (q));
            if (x < (float) headerWidth || x > (float) getWidth()) continue;
            const String label = String ((int) point.getProperty (ids::num, 4))
                               + "/" + String ((int) point.getProperty (ids::den, 4));
            g.setColour (c::surface3.withAlpha (0.95f));
            g.fillRoundedRectangle (x, 12.0f, 25.0f, 10.0f, 2.5f);
            g.setColour (c::text);
            g.setFont (theme::type::mono (8.5f));
            g.drawText (label, Rectangle<float> (x, 12.0f, 25.0f, 10.0f),
                        Justification::centred);
        }

        // Dedicated project harmony lane. Its own darker bed separates chord
        // regions from transport loops, tempo chips and arrangement clips.
        g.setColour (c::bg.withAlpha (0.42f));
        g.fillRect (0, chordLaneTop, getWidth(), chordLaneHeight);
        g.setColour (c::line);
        g.fillRect (0, chordLaneTop, getWidth(), 1);
        g.fillRect (0, rulerHeight - 1, getWidth(), 1);
        g.setColour (c::accent2.withAlpha (0.78f));
        g.setFont (theme::type::ui (10.0f, true));
        g.drawText ("CHORDS", 12, chordLaneTop, headerWidth - 16, chordLaneHeight,
                    Justification::centredLeft);
        g.setColour (c::accent2.withAlpha (0.42f));
        g.fillRect (headerWidth - 1, chordLaneTop, 1, chordLaneHeight);

        // "Add track", in the corner above the headers.
        {
            const auto add = addTrackButtonBounds().toFloat();
            g.setColour (c::surface2);
            g.fillRoundedRectangle (add, theme::radius::md);
            g.setColour (c::line);
            g.drawRoundedRectangle (add.reduced (0.5f), theme::radius::md, 1.0f);

            const String label ("Add track");
            const auto font = theme::type::ui (13.0f);
            const float textW = GlyphArrangement::getStringWidth (font, label);
            const float iconW = 12.0f, between = 8.0f;
            float x = add.getCentreX() - (iconW + between + textW) * 0.5f;
            g.setColour (c::dim);
            g.fillRect (x, add.getCentreY() - 0.75f, iconW, 1.5f);
            g.fillRect (x + iconW * 0.5f - 0.75f, add.getCentreY() - iconW * 0.5f, 1.5f, iconW);
            g.setFont (font);
            g.drawText (label, Rectangle<float> (x + iconW + between, add.getY(), textW + 2.0f, add.getHeight()),
                        Justification::centredLeft, false);
        }

        // Clip the scrollable track lanes/headers to below the ruler, so vertical
        // scrolling never paints over it (ruler + playhead + markers draw outside).
        { Graphics::ScopedSaveState laneClip (g);
          g.reduceClipRegion (0, rulerHeight, getWidth(), getHeight() - rulerHeight - navStripH);

        for (const auto& row : rows)
        {
            auto track = model.tracks().getChild (row.trackIndex);
            const int y = row.yTrack;
            auto lane = Rectangle<int> (0, y, getWidth(), row.h);

            // Header — a mounted channel header with a kind-colour wash. It is
            // deliberately more substantial than the lane, so names and track
            // state remain the first thing the eye finds.
            const bool selected = row.trackIndex == selectedTrack;
            const auto tint = trackTint (track);
            auto header = lane.removeFromLeft (headerWidth).reduced (0, 1).toFloat();
            g.setColour (selected ? c::surface3 : c::surface2);
            g.fillRect (header);
            g.setColour (tint);
            g.fillRect (0, y + 1, 4, row.h - 2);
            if (selected)
            {
                g.setColour (c::accent2);
                g.fillRect (4, y + 1, 2, row.h - 2);
            }

            using Part = TimelineHeaderLayout::Part;
            const bool frozen = ProjectModel::isTrackFrozen (track);
            const float trackDelayMs = ProjectModel::getTrackDelayMs (track);
            const auto kind = track[ids::kind].toString();

            // Track-options chip: the track's colour and kind. Pressing it opens
            // rename, colour, freeze, duplicate and delete.
            {
                const auto chip = headerPart (row, Part::chip);
                g.setColour (tint.withAlpha (0.24f));
                g.fillRoundedRectangle (chip, theme::radius::md + 2.0f);
                g.setColour (tint.withAlpha (0.55f));
                g.drawRoundedRectangle (chip.reduced (0.5f), theme::radius::md + 2.0f, 1.0f);

                auto icon = Drawable::parseSVGPath (
                      kind == "audio"  ? "M4 10v4M8 6v12M12 3v18M16 7v10M20 10v4"
                    : kind == "midi"   ? "M9 18V5l10-2v13M9 18a3 3 0 1 1-6 0a3 3 0 0 1 6 0M19 16a3 3 0 1 1-6 0a3 3 0 0 1 6 0"
                    : kind == "return" ? "M9 14L4 9l5-5M4 9h10a6 6 0 0 1 6 6v5"
                    : kind == "bus"    ? "M4 8h16M4 16h16M14 4l6 4-6 4M10 12l-6 4 6 4"
                                       : "M3 6.5A1.5 1.5 0 0 1 4.5 5h4.2l2 2.2h8.8A1.5 1.5 0 0 1 21 8.7v8.8a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 17.5z");
                icon.applyTransform (AffineTransform::scale (18.0f / 24.0f)
                                         .translated (chip.getCentreX() - 9.0f, chip.getCentreY() - 9.0f));
                g.setColour (tint.brighter (0.25f));
                g.strokePath (icon, PathStrokeType (1.75f, PathStrokeType::curved, PathStrokeType::rounded));
            }

            g.setColour (c::text);
            g.setFont (theme::type::heading());
            g.drawText (track[ids::name].toString(),
                        headerPart (row, Part::name).toNearestInt(),
                        Justification::centredLeft);

            // Second line: the track's kind, plus a compact edit-group badge when grouped.
            if (const auto kindArea = headerPart (row, Part::kind); ! kindArea.isEmpty())
            {
                const auto kindText = kind == "audio" ? String ("Audio") : kind == "midi" ? String ("MIDI")
                    : kind.isEmpty() ? String() : kind.substring (0, 1).toUpperCase() + kind.substring (1);
                g.setColour (c::dim);
                g.setFont (theme::type::ui (11.0f));
                g.drawText (kindText, kindArea.toNearestInt(), Justification::centredLeft);

                if (const auto gid = ProjectModel::getTrackEditGroup (track); gid.isNotEmpty())
                {
                    if (const auto eg = model.getEditGroupById (gid); eg.isValid())
                    {
                        const int groupIdx = model.editGroups().indexOf (eg) + 1;
                        const bool active = ProjectModel::isEditGroupEnabled (eg);
                        const auto label = "G" + String (juce::jmax (1, groupIdx));
                        auto badge = Rectangle<float> (
                            kindArea.getX() + 34.0f, kindArea.getY() + 1.0f,
                            22.0f, jmax (11.0f, kindArea.getHeight() - 2.0f));
                        if (badge.getRight() <= kindArea.getRight())
                        {
                            if (active)
                            {
                                g.setColour (c::accent2.withAlpha (0.85f));
                                g.fillRoundedRectangle (badge, 3.0f);
                                g.setColour (c::accentInk);
                            }
                            else
                            {
                                g.setColour (c::line);
                                g.drawRoundedRectangle (badge, 3.0f, 1.0f);
                                g.setColour (c::dim);
                            }
                            g.setFont (theme::type::ui (8.5f, true));
                            g.drawText (label, badge.toNearestInt(), Justification::centred);
                        }
                    }
                }
            }
            if (const auto frz = headerPart (row, Part::frozenBadge); frozen && ! frz.isEmpty())
            {
                g.setColour (c::accent.withAlpha (0.9f));
                g.fillRoundedRectangle (frz, 3.0f);
                g.setColour (c::accentInk);
                g.setFont (theme::type::ui (8.5f, true));
                g.drawText ("FROZEN", frz.toNearestInt(), Justification::centred);
            }
            if (const auto delayBadge = headerPart (row, Part::delayBadge); ! delayBadge.isEmpty())
            {
                g.setColour (c::surface3);
                g.fillRoundedRectangle (delayBadge, 3.0f);
                g.setColour (trackDelayMs < 0.0f ? c::good : c::accent2);
                g.setFont (theme::type::mono (8.0f));
                g.drawText ((trackDelayMs > 0.0f ? "+" : "")
                                + String (trackDelayMs, 1) + "ms",
                            delayBadge.toNearestInt(), Justification::centred);
            }

            // Group (bus/return) collapse triangle: ▾ expanded, ▸ collapsed.
            if (row.isGroup)
            {
                const auto tr = groupTriangle (row);
                const bool collapsed = isGroupCollapsed (track[ids::id].toString());
                Path tri;
                if (collapsed)
                    tri.addTriangle (tr.getX(), tr.getY(), tr.getX(), tr.getBottom(), tr.getRight(), tr.getCentreY());
                else
                    tri.addTriangle (tr.getX(), tr.getY(), tr.getRight(), tr.getY(), tr.getCentreX(), tr.getBottom());
                g.setColour (c::dim);
                g.fillPath (tri);
            }

            // Comp-takes toggle (audio tracks with stashed takes): "Tn".
            if (auto tb = takesBadge (row); ! tb.isEmpty())
            {
                const bool open = takesExpanded.count (track[ids::id].toString()) > 0;
                g.setColour (open ? c::accent : c::surface3);
                g.fillRoundedRectangle (tb, 3.0f);
                g.setColour (open ? c::accentInk : c::dim);
                g.setFont (theme::type::ui (9.0f, true));
                g.drawText ("T" + String (ProjectModel::getTakes (track).getNumChildren()),
                            tb.toNearestInt(), Justification::centred);
            }

            if (! row.isFolder)
            {
                // Mute / Solo / Arm / Automation: full-size lit buttons at the header's right.
                const auto hb = headerButtons (row);
                auto drawHdrBtn = [&] (Rectangle<float> rb, const char* label, bool on, Colour onCol)
                {
                    g.setColour (c::shadowSm);
                    g.fillRoundedRectangle (rb.translated (0.0f, 1.0f), theme::radius::md);
                    g.setGradientFill ({ (on ? onCol : c::surface3).brighter (0.06f),
                                         rb.getX(), rb.getY(),
                                         (on ? onCol : c::surface3).darker (0.05f),
                                         rb.getX(), rb.getBottom(), false });
                    g.fillRoundedRectangle (rb, theme::radius::md);
                    g.setColour (on ? onCol.brighter (0.25f) : c::line);
                    g.drawRoundedRectangle (rb.reduced (0.5f), theme::radius::md, 1.0f);
                    g.setColour (on ? c::accentInk : c::dim);
                    g.setFont (theme::type::ui (12.0f, true));
                    g.drawText (label, rb.toNearestInt(), Justification::centred);
                };
                drawHdrBtn (hb.mute, "M", ProjectModel::getTrackMute (track), c::rec);
                drawHdrBtn (hb.solo, "S", ProjectModel::getTrackSolo (track), c::good);
                if (hb.hasArm)
                    drawHdrBtn (hb.arm, "R", ProjectModel::getTrackArmed (track), c::rec);

                // A opens the track's automation lanes. It also shows red while
                // the track is in a mode that writes automation, so that is
                // visible from here even with the lanes closed.
                const bool open = autoOpen.count (track[ids::id].toString()) > 0;
                const auto mode = ProjectModel::getTrackAutoMode (track);
                const bool writing = mode == ProjectModel::AutoMode::touch
                                  || mode == ProjectModel::AutoMode::latch
                                  || mode == ProjectModel::AutoMode::write;
                drawHdrBtn (headerPart (row, Part::automation), "A", open || writing,
                            writing ? c::rec : c::accent);
            }

            // Lane background: a faint zebra stripe for scannability (blended
            // toward the text colour so it reads on light and dark themes),
            // with a faint accent wash on the selected track's lane.
            auto laneBg = (row.trackIndex % 2 == 0) ? c::surface : c::surface.interpolatedWith (c::text, 0.025f);
            if (selected) laneBg = laneBg.overlaidWith (c::accent.withAlpha (0.05f));
            g.setColour (laneBg);
            g.fillRect (lane.reduced (0, 1));

            // Grid: bar lines are the primary guide, beats a much fainter
            // secondary. Finer subdivisions are intentionally NOT drawn in the
            // lane (they clutter it) — the ruler still ticks them, and snapping
            // still uses them.
            for (const auto& line : gridLines)
            {
                const float x = xForTime (line.seconds);
                if (x < (float) headerWidth) continue;
                if (! line.bar && ! line.beat) continue;
                g.setColour (line.bar ? c::lineSoft : c::lineSoft.withMultipliedAlpha (0.5f));
                g.drawVerticalLine ((int) x, (float) y, (float) (y + row.h));
            }

            // Row divider — a hairline between track rows so they're scannable
            // (clips sit inset from the bottom edge, so this never gets covered).
            g.setColour (c::line.withAlpha (0.55f));
            g.fillRect (0, y + row.h - 1, getWidth(), 1);

            // Clips.
            for (const auto clip : track.getChildWithName (ids::Clips))
            {
                const auto r = clipBounds (clip, row);
                if (r.getRight() < (float) headerWidth || r.getX() > (float) getWidth())
                    continue;

                // A clip that begins left of the view (zoomed/scrolled in) would
                // otherwise paint its body + label over the track header column —
                // clip it to the lane so it's cut cleanly at the header edge.
                Graphics::ScopedSaveState clipToLane (g);
                g.reduceClipRegion (headerWidth, 0, getWidth() - headerWidth, getHeight());

                auto clipSource = model.getSourceById (clip[ids::contentRef]);
                const bool isMidi = clipSource[ids::type].toString() == "midi";
                const bool isSel = clipSelected (clip);
                // A clip can override the track's tint; most never do, and then
                // it inherits so a track still reads as one colour.
                const bool clipMuted = ProjectModel::getClipMuted (clip);
                auto clipTint = ProjectModel::hasClipColour (clip)
                                    ? Colour (ProjectModel::getClipColourArgb (clip))
                                    : trackTint (track);
                // A muted clip drains toward the background: still legible, but
                // obviously not part of the mix.
                if (clipMuted)
                    clipTint = clipTint.withSaturation (0.12f).interpolatedWith (c::surface2, 0.45f);
                const bool glossyClip = theme::chrome::glossy();
                const float cr = glossyClip ? theme::radius::md : theme::radius::sm;
                // Title/fade ink: dark on the light-topped gel, else the theme ink.
                const auto clipInk = glossyClip ? juce::Colours::black.withAlpha (0.72f)
                                                : c::accentInk;

                // A header band carries the name so it never fights the note /
                // waveform preview; the preview lives in the area below it.
                const float headH    = jmin (15.0f, r.getHeight() * 0.32f);
                const auto  contentR = r.withTrimmedTop (headH);

                if (glossyClip)
                {
                    // Gel clip: saturated tint lifted toward white at the top and
                    // darkened at the bottom, a top sheen strip, and a soft drop
                    // shadow — the Aero "gel" look.
                    g.setColour (c::shadow);
                    g.fillRoundedRectangle (r.translated (0.0f, 1.5f), cr);

                    g.setGradientFill ({ clipTint.interpolatedWith (juce::Colours::white, 0.12f), r.getX(), r.getY(),
                                         clipTint.interpolatedWith (juce::Colours::black, 0.30f), r.getX(), r.getBottom(), false });
                    g.fillRoundedRectangle (r, cr);

                    auto strip = r.withHeight (14.0f).reduced (1.5f, 1.5f);
                    g.setGradientFill ({ juce::Colours::white.withAlpha (0.45f), r.getX(), r.getY(),
                                         juce::Colours::white.withAlpha (0.0f),  r.getX(), strip.getBottom(), false });
                    g.fillRoundedRectangle (strip, cr - 2.0f);

                    g.setColour (isSel ? c::accent : clipTint.darker (0.45f));
                    g.drawRoundedRectangle (r, cr, isSel ? 2.0f : 1.0f);
                }
                else
                {
                    // Top-lit gradient fill in the track's tint — selected clips sit
                    // brighter and wear a light outline.
                    g.setColour (c::shadowSm);
                    g.fillRoundedRectangle (r.translated (0.0f, 1.5f), cr);
                    g.setGradientFill ({ clipTint.brighter (0.10f).withAlpha (isSel ? 1.0f : 0.88f),
                                         r.getX(), r.getY(),
                                         clipTint.darker (0.18f).withAlpha (isSel ? 1.0f : 0.88f),
                                         r.getX(), r.getBottom(), false });
                    g.fillRoundedRectangle (r, cr);
                    g.setColour (juce::Colours::white.withAlpha (isSel ? 0.16f : 0.08f));
                    g.fillRoundedRectangle (r.withHeight (2.0f).reduced (2.0f, 0.0f), 1.0f);
                    // Selected clip wears a clear accent border so the selection
                    // reads at a glance (was a faint near-tint outline).
                    if (isSel)
                    {
                        g.setColour (c::accent.withAlpha (0.20f));
                        g.drawRoundedRectangle (r.expanded (1.5f), cr + 1.5f, 3.0f);
                    }
                    g.setColour (isSel ? c::accent2 : clipTint.brighter (0.35f));
                    g.drawRoundedRectangle (r, cr, isSel ? 2.5f : 1.0f);
                }

                // Header band (rounded top corners, squared where it meets the
                // content) — a darker strip the name sits in.
                {
                    auto band = r.withHeight (headH);
                    g.setColour (juce::Colours::black.withAlpha (glossyClip ? 0.16f : 0.26f));
                    g.fillRoundedRectangle (band, cr);
                    g.fillRect (band.getX(), band.getBottom() - cr, band.getWidth(), cr);
                }

                // A looping clip marks where each repetition starts, so a long
                // clip made of repeats reads differently from one long take.
                if (const double loopSec = model.clipLoopLengthSeconds (clip); loopSec > 0.01)
                {
                    Graphics::ScopedSaveState loopState (g);
                    g.reduceClipRegion (r.getSmallestIntegerContainer());
                    g.setColour (clipInk.withAlpha (0.30f));
                    const double clipLenSec = model.clipLengthSeconds (clip);
                    for (double t = loopSec; t < clipLenSec; t += loopSec)
                    {
                        const float lx = r.getX() + (float) (t * pxPerSecond);
                        if (lx >= r.getRight()) break;
                        g.drawLine (lx, r.getY() + headH, lx, r.getBottom(), 1.0f);
                    }

                    // Chained drum variations wear A/B/C labels in each repeat,
                    // so the arrangement shows its form without opening the
                    // editor. A one-variation legacy loop stays visually quiet.
                    const auto chain = model.getDrumPatternChain (clip);
                    if (ProjectModel::getDrumVariationCount (clipSource) > 1)
                    {
                        g.setFont (theme::type::mono (9.0f));
                        g.setColour (clipInk.withAlpha (0.70f));
                        int rep = 0;
                        for (double t = 0.0; t < clipLenSec; t += loopSec, ++rep)
                        {
                            const float lx = r.getX() + (float) (t * pxPerSecond);
                            if (lx >= r.getRight()) break;
                            const int variation = chain[
                                (size_t) (rep % (int) chain.size())];
                            g.drawText (String::charToString (
                                            (juce::juce_wchar) ('A' + variation)),
                                        (int) lx + 3, (int) (r.getY() + headH + 1.0f),
                                        12, 11, Justification::centredLeft);
                        }
                    }
                }

                // Muted clips also get diagonal hatching: colour alone is not a
                // safe signal (theme, track tint and colour-blindness all move
                // it), and "why is this silent" must be answerable at a glance.
                if (clipMuted)
                {
                    Graphics::ScopedSaveState hatchState (g);
                    g.reduceClipRegion (r.getSmallestIntegerContainer());
                    g.setColour (juce::Colours::black.withAlpha (0.18f));
                    for (float x = r.getX() - r.getHeight(); x < r.getRight(); x += 9.0f)
                        g.drawLine (x, r.getBottom(), x + r.getHeight(), r.getY(), 1.5f);
                }

                // MIDI clips wear a mini note preview (in the content area below
                // the header band).
                if (isMidi)
                {
                    g.setColour (clipInk.withAlpha (0.85f));
                    const double offset  = model.clipOffsetSeconds (clip);
                    const double clipLen = model.clipLengthSeconds (clip);
                    for (const auto note : ProjectModel::getNotes (clipSource))
                    {
                        const double rel = (model.noteStartSeconds (note) - offset) / clipLen;
                        if (rel < 0.0 || rel >= 1.0) continue;
                        const float nx = r.getX() + (float) rel * r.getWidth();
                        const float nw = jmax (2.0f,
                            (float) (model.noteLengthSeconds (note) / clipLen) * r.getWidth());
                        const float frac = jlimit (0.0f, 1.0f,
                                                   (float) ((int) note[ids::note] - 36) / 48.0f);
                        const float ny = contentR.getBottom() - 4.0f - frac * (contentR.getHeight() - 8.0f);
                        g.fillRect (nx, ny, jmin (nw, r.getRight() - nx), 3.0f);
                    }
                }
                else   // audio clips wear their waveform (cached thumbnail)
                {
                    if (auto* thumb = thumbnailFor (File (clipSource[ids::file].toString()));
                        thumb != nullptr && thumb->getTotalLength() > 0.0)
                    {
                        const double offset  = model.clipOffsetSeconds (clip);
                        const double clipLen = model.clipLengthSeconds (clip);
                        // A stretched / tempo-warped clip plays clipLen / timeRatio
                        // seconds of source across its (wider or narrower) width, so
                        // draw THAT source span - the waveform then visibly stretches
                        // with the clip instead of pulling in more source at the same
                        // density (which read as "the waveform doesn't update").
                        const double origBpm = clip.getProperty (ids::originalBpm, model.getBpm());
                        const bool   follows = (bool) clip.getProperty (ids::followTempo, true);
                        const double stretch = ProjectModel::getClipStretchRatio (clip);
                        double srcSpan = clipLen / juce::jmax (0.1, stretch);
                        if (follows)
                        {
                            const double sourceBeat = ProjectModel::sourceBeatAtTime (
                                clipSource, offset, origBpm);
                            const double endBeat = sourceBeat
                                + (double) clip.getProperty (ids::length, 0.0) / stretch;
                            srcSpan = ProjectModel::sourceTimeAtBeat (
                                clipSource, endBeat, origBpm) - offset;
                        }
                        g.setColour (c::accentInk.withAlpha (0.7f));
                        thumb->drawChannel (g, contentR.reduced (3.0f, 2.0f).toNearestInt(),
                                            offset, offset + srcSpan, 0, 0.9f);
                    }

                    // Elastic anchors are visible on the arrangement too, so a
                    // transient correction never hides inside the clip editor.
                    if (ProjectModel::getClipFollowTempo (clip))
                    {
                        const double startQ = (double) clip.getProperty (ids::start, 0.0);
                        const double endQ = startQ + (double) clip.getProperty (ids::length, 0.0);
                        const double offset = model.clipOffsetSeconds (clip);
                        const double origBpm = clip.getProperty (ids::originalBpm, model.getBpm());
                        const double sourceBeat = ProjectModel::sourceBeatAtTime (
                            clipSource, offset, origBpm);
                        const double stretch = ProjectModel::getClipStretchRatio (clip);
                        const auto tempo = model.tempoMap();
                        g.setColour (c::warning.withAlpha (0.78f));
                        for (const auto& marker : ProjectModel::getWarpMarkers (clipSource))
                        {
                            const double q = startQ + (marker.beat - sourceBeat) * stretch;
                            if (q <= startQ || q >= endQ) continue;
                            const float x = xForTime (tempo.toSeconds (q));
                            g.drawVerticalLine ((int) x, contentR.getY(), contentR.getBottom());
                            juce::Path diamond;
                            diamond.startNewSubPath (x, contentR.getY());
                            diamond.lineTo (x + 3.5f, contentR.getY() + 3.5f);
                            diamond.lineTo (x, contentR.getY() + 7.0f);
                            diamond.lineTo (x - 3.5f, contentR.getY() + 3.5f);
                            diamond.closeSubPath();
                            g.fillPath (diamond);
                        }
                    }
                }

                // Clip-local gain/pan envelopes travel with the clip through
                // moves, trims, splits and copies. When neither exists, retain
                // the fast single-line clip-gain gesture.
                if (! isMidi && r.getWidth() > 18.0f)
                {
                    const auto gainLane = ProjectModel::getClipLane (clip, ids::gainDb.toString());
                    const auto panLane = ProjectModel::getClipLane (clip, ids::pan.toString());
                    const bool editorActive = clipEnvelopeClip == clip
                                           && clipEnvelopeParam.isNotEmpty();
                    const String shownEnvelope = editorActive ? clipEnvelopeParam
                                               : gainLane.isValid() ? ids::gainDb.toString()
                                               : panLane.isValid() ? ids::pan.toString() : String();
                    auto envelopeLane = ProjectModel::getClipLane (clip, shownEnvelope);

                    if (envelopeLane.isValid() && envelopeLane.getNumChildren() > 0)
                    {
                        std::vector<automation::Point> points;
                        points.reserve ((size_t) envelopeLane.getNumChildren());
                        for (auto point : envelopeLane)
                            points.push_back ({ model.clipAutomationPointSeconds (clip, point),
                                                (float) point[ids::value],
                                                (float) point.getProperty (ids::curve, 0.0f) });

                        const float referenceValue = shownEnvelope == ids::pan.toString() ? 0.0f : 0.0f;
                        const float referenceY = clipEnvelopeYForValue (shownEnvelope, r, referenceValue);
                        g.setColour (juce::Colours::white.withAlpha (0.12f));
                        g.drawHorizontalLine ((int) referenceY, r.getX() + 4.0f, r.getRight() - 4.0f);

                        Path envelopePath;
                        const int samples = jlimit (8, 160, (int) r.getWidth() / 3);
                        const double length = model.clipLengthSeconds (clip);
                        for (int sample = 0; sample <= samples; ++sample)
                        {
                            const double local = length * (double) sample / (double) samples;
                            const float x = xForTime (model.clipStartSeconds (clip) + local);
                            const float envelopeY = clipEnvelopeYForValue (
                                shownEnvelope, r, automation::evaluate (points, local));
                            if (sample == 0) envelopePath.startNewSubPath (x, envelopeY);
                            else             envelopePath.lineTo (x, envelopeY);
                        }
                        g.setColour (juce::Colours::black.withAlpha (0.5f));
                        g.strokePath (envelopePath, PathStrokeType (editorActive ? 3.8f : 2.8f));
                        g.setColour ((editorActive ? c::accent : juce::Colours::white)
                                         .withAlpha (editorActive ? 0.98f : 0.72f));
                        g.strokePath (envelopePath, PathStrokeType (editorActive ? 1.9f : 1.2f));

                        if (editorActive)
                        {
                            const double clipLength = model.clipLengthSeconds (clip);
                            for (auto point : envelopeLane)
                            {
                                const double local = model.clipAutomationPointSeconds (clip, point);
                                if (local < -1.0e-8 || local > clipLength + 1.0e-8) continue;
                                const float px = xForTime (model.clipStartSeconds (clip) + local);
                                const float py = clipEnvelopeYForValue (
                                    shownEnvelope, r, (float) point[ids::value]);
                                const bool moving = dragMode == Drag::clipAutoPoint
                                                 && draggedPoint == point;
                                Rectangle<float> handle (px - (moving ? 4.5f : 3.5f),
                                                         py - (moving ? 4.5f : 3.5f),
                                                         moving ? 9.0f : 7.0f,
                                                         moving ? 9.0f : 7.0f);
                                g.setColour (juce::Colours::black.withAlpha (0.65f));
                                g.fillEllipse (handle.expanded (1.0f));
                                g.setColour (c::accent);
                                g.fillEllipse (handle);
                            }

                            if (r.getWidth() > 82.0f)
                            {
                                Rectangle<float> tag (r.getRight() - 76.0f, r.getY() + 2.0f,
                                                      72.0f, 14.0f);
                                g.setColour (c::surface.withAlpha (0.93f));
                                g.fillRoundedRectangle (tag, 3.0f);
                                g.setColour (c::accent);
                                g.drawRoundedRectangle (tag, 3.0f, 1.0f);
                                g.setFont (theme::type::mono (8.5f));
                                g.drawText (shownEnvelope == ids::pan.toString()
                                                ? "CLIP PAN" : "CLIP GAIN",
                                            tag.toNearestInt(), Justification::centred);
                            }
                        }
                    }
                    else
                    {
                        const float gy = clipGainLineY (clip, r);
                        const bool active = dragMode == Drag::clipGain && dragClip == clip;
                        const bool hover = hoverGainClip == clip;
                        const float x0 = r.getX() + 5.0f;
                        const float x1 = r.getRight() - 5.0f;
                        g.setColour (juce::Colours::black.withAlpha (0.38f));
                        g.drawLine (x0, gy, x1, gy, active || hover ? 3.6f : 2.6f);
                        g.setColour ((active || hover ? c::accent : juce::Colours::white)
                                         .withAlpha (active ? 1.0f : hover ? 0.92f : 0.68f));
                        g.drawLine (x0, gy, x1, gy, active || hover ? 1.8f : 1.1f);
                        const float radius = active || hover ? 4.0f : 3.0f;
                        Rectangle<float> handle (r.getCentreX() - radius, gy - radius,
                                                 radius * 2.0f, radius * 2.0f);
                        g.setColour (juce::Colours::black.withAlpha (0.55f));
                        g.fillEllipse (handle.expanded (1.0f));
                        g.setColour (active || hover ? c::accent
                                                    : juce::Colours::white.withAlpha (0.85f));
                        g.fillEllipse (handle);
                    }
                }

                // Fade ramps: a line from each top corner down to where the
                // fade ends — the visual grammar every DAW shares.
                const double fIn  = model.clipFadeInSeconds (clip);
                const double fOut = model.clipFadeOutSeconds (clip);
                g.setColour (c::accentInk.withAlpha (0.55f));
                if (fIn > 0.0)
                {
                    const float fx = xForTime (model.clipStartSeconds (clip) + fIn);
                    g.drawLine (r.getX(), r.getBottom(), fx, r.getY(), 1.4f);
                }
                if (fOut > 0.0)
                {
                    const float fx = xForTime (model.clipStartSeconds (clip)
                                               + model.clipLengthSeconds (clip) - fOut);
                    g.drawLine (fx, r.getY(), r.getRight(), r.getBottom(), 1.4f);
                }

                // Fade handles (always grabbable at the corners) — a light dot
                // with a dark ring so they stay visible on any clip tint; the
                // hovered handle grows and lights accent.
                auto fadeHandle = [&] (float cx, int side)
                {
                    const bool hov = clip == hoverFadeClip && side == hoverFadeSide;
                    const float rad = hov ? 5.0f : 4.0f;
                    juce::Rectangle<float> h (cx - rad, r.getY() - 1.0f, rad * 2.0f, rad * 2.0f);
                    g.setColour (hov ? c::accent : juce::Colours::white.withAlpha (0.92f));
                    g.fillEllipse (h);
                    g.setColour (hov ? juce::Colours::white : clipInk.withAlpha (0.85f));
                    g.drawEllipse (h, 1.2f);
                };
                fadeHandle (r.getX() + (float) (fIn * pxPerSecond), 1);
                fadeHandle (r.getRight() - (float) (fOut * pxPerSecond), 2);

                // Name (in the header band) + link badge for shared Sources.
                auto textArea = r.withHeight (headH).reduced (7.0f, 0.0f).toNearestInt();
                g.setColour (clipInk);
                g.setFont (theme::type::ui (11.5f, true));
                g.drawText (clip[ids::name].toString(), textArea, Justification::centredLeft);

                if (refCount[clip[ids::contentRef].toString()] > 1)
                {
                    // Two interlocked rings = "linked".
                    auto cx = r.getRight() - 16.0f, cy = r.getBottom() - 11.0f;
                    g.setColour (c::accentInk);
                    g.drawEllipse (cx,        cy, 7.0f, 7.0f, 1.4f);
                    g.drawEllipse (cx + 4.5f, cy, 7.0f, 7.0f, 1.4f);
                }

                // Manual time-stretch badge (e.g. "1.5x") so a stretched clip reads
                // at a glance. Tempo-follow warp isn't badged — that's the norm.
                const double stretch = ProjectModel::getClipStretchRatio (clip);
                if (std::abs (stretch - 1.0) > 1.0e-3 && r.getWidth() > 34.0f)
                {
                    auto label = String (stretch, 2).trimCharactersAtEnd ("0")
                                                    .trimCharactersAtEnd (".") + "x";
                    const auto stretchMode = dsp::stretchModeFromIndex (
                        ProjectModel::getClipStretchMode (clip));
                    if (stretchMode != dsp::StretchMode::poly)
                        label += " " + String (dsp::stretchModeName (stretchMode));
                    const auto font = theme::type::caption();
                    const float tw = GlyphArrangement::getStringWidth (font, label) + 8.0f;
                    Rectangle<float> tag (r.getRight() - tw - 3.0f, r.getY() + 3.0f, tw, 13.0f);
                    g.setColour (c::accent.withAlpha (0.9f));
                    g.fillRoundedRectangle (tag, 3.0f);
                    g.setColour (c::accentInk);
                    g.setFont (font);
                    g.drawText (label, tag.toNearestInt(), Justification::centred);
                }

                // Tempo-warp bake status (audio clips that are following tempo):
                // a small dot in the bottom-left corner. Amber = playing the
                // instant varispeed while the selected render catches up;
                // green = the requested algorithm has landed.
                if (warpStatusFor && clipSource[ids::type].toString() == "audio"
                    && r.getWidth() > 26.0f)
                {
                    if (const int st = warpStatusFor (clip); st > 0)
                    {
                        const float rad = 3.6f;
                        Rectangle<float> dot (r.getX() + 9.0f - rad,
                                              r.getBottom() - 9.0f - rad, rad * 2.0f, rad * 2.0f);
                        g.setColour (Colours::black.withAlpha (0.35f));   // contrast over the waveform
                        g.fillEllipse (dot.expanded (1.5f));
                        g.setColour (st == 2 ? c::good       // baked
                                             : c::warning);  // live repitch
                        g.fillEllipse (dot);
                    }
                }
            }

            // Session ownership: while a Dumpster clip plays on this track its
            // arrangement is muted - dim the clip lane and tag it so the silence
            // reads as intentional (Session took over), not broken.
            if (sessionOwnsTrack && sessionOwnsTrack (row.trackIndex))
            {
                g.setColour (c::surface.withAlpha (0.60f));
                g.fillRect (Rectangle<int> (headerWidth, y, getWidth() - headerWidth, row.h)
                                .reduced (0, 1));
                Rectangle<float> tag ((float) headerWidth + 6.0f, (float) y + 5.0f, 62.0f, 14.0f);
                g.setColour (c::accent);
                g.fillRoundedRectangle (tag, 3.0f);
                g.setColour (c::accentInk);
                g.setFont (theme::type::ui (9.0f, true));
                g.drawText ("SESSION", tag.toNearestInt(), Justification::centred);
            }

            // Automation lanes: a track can show several at once, so this
            // paints one per open param rather than one per track.
            for (const auto& al : computeAutoLanes (rows))
            {
                if (al.trackIndex != row.trackIndex)
                    continue;
                const auto param = al.param;
                auto area = Rectangle<int> (0, al.y, getWidth(), automationLaneHeight());

                auto head = area.removeFromLeft (headerWidth);
                g.setColour (c::surface2.darker (0.15f));
                g.fillRect (head.reduced (0, 1));

                // The parameter this lane shows (press for the lane's options)
                // and the track's automation mode (press to choose it).
                {
                    const auto paramButton = TimelineHeaderLayout::laneParamButton (
                        headerWidth, al.y, automationLaneHeight());
                    g.setColour (c::surface2);
                    g.fillRoundedRectangle (paramButton, theme::radius::md);
                    g.setColour (c::line);
                    g.drawRoundedRectangle (paramButton.reduced (0.5f), theme::radius::md, 1.0f);
                    auto text = paramButton.toNearestInt().reduced (10, 0);
                    g.setColour (c::dim);
                    g.setFont (theme::type::caption());
                    g.drawText (String::fromUTF8 ("\xe2\x96\xbe"), text.removeFromRight (14),
                                Justification::centred);
                    g.setColour (c::text);
                    g.setFont (theme::type::ui (12.0f));
                    g.drawText (paramDisplayName (param), text, Justification::centredLeft, true);

                    const auto modeButton = TimelineHeaderLayout::laneModeButton (
                        headerWidth, al.y, automationLaneHeight());
                    const auto mode = ProjectModel::getTrackAutoMode (track);
                    const bool writing = mode == ProjectModel::AutoMode::touch
                                      || mode == ProjectModel::AutoMode::latch
                                      || mode == ProjectModel::AutoMode::write;
                    const bool off = mode == ProjectModel::AutoMode::off;
                    g.setColour (writing ? c::rec : off ? c::surface3 : c::accent.withAlpha (0.20f));
                    g.fillRoundedRectangle (modeButton, theme::radius::md);
                    g.setColour (writing ? c::rec.brighter (0.25f) : c::line);
                    g.drawRoundedRectangle (modeButton.reduced (0.5f), theme::radius::md, 1.0f);
                    g.setColour (writing ? c::accentInk : off ? c::dim : c::text);
                    g.setFont (theme::type::ui (11.0f, true));
                    g.drawText (ProjectModel::autoModeName (mode), modeButton.toNearestInt(),
                                Justification::centred, false);
                }

                g.setColour (c::bg.brighter (0.03f));
                g.fillRect (area.reduced (0, 1));

                auto lane2 = ProjectModel::getLane (track, param);
                g.setColour (c::good.withAlpha (0.9f));
                if (lane2.isValid() && lane2.getNumChildren() > 0)
                {
                    Path path;
                    const int n = lane2.getNumChildren();
                    auto first = lane2.getChild (0);
                    const float y0 = yForValue (first[ids::value], al);
                    path.startNewSubPath ((float) headerWidth, y0);
                    path.lineTo (xForTime (model.pointTimeSeconds (first)), y0);

                    // Each segment follows its own curve bend (sampled into a
                    // short poly-line); a straight segment collapses to one line.
                    for (int i = 1; i < n; ++i)
                    {
                        auto a = lane2.getChild (i - 1);
                        auto b = lane2.getChild (i);
                        const float xa = xForTime (model.pointTimeSeconds (a));
                        const float xb = xForTime (model.pointTimeSeconds (b));
                        const float va = a[ids::value], vb = b[ids::value];
                        const float curve = (float) a.getProperty (ids::curve, 0.0f);

                        if (std::abs (curve) < 1.0e-4f)
                        {
                            path.lineTo (xb, yForValue (vb, al));
                        }
                        else
                        {
                            constexpr int steps = 18;
                            for (int s = 1; s <= steps; ++s)
                            {
                                const float t = (float) s / (float) steps;
                                const float v = va + automation::shapeFraction (t, curve) * (vb - va);
                                path.lineTo (xa + (xb - xa) * t, yForValue (v, al));
                            }
                        }
                    }

                    auto last = lane2.getChild (n - 1);
                    path.lineTo ((float) getWidth(),
                                 yForValue (last[ids::value], al));
                    g.strokePath (path, PathStrokeType (1.6f));

                    for (auto p : lane2)
                    {
                        const float px = xForTime (model.pointTimeSeconds (p));
                        const float py = yForValue (p[ids::value], al);
                        g.fillEllipse (px - pointRadius, py - pointRadius,
                                       pointRadius * 2.0f, pointRadius * 2.0f);
                    }

                    // Bend handles: a hollow square at each grabbable segment's
                    // midpoint (drag to curve, right-click to straighten).
                    for (int i = 0; i + 1 < n; ++i)
                    {
                        const auto h = curveHandlePos (lane2.getChild (i), al);
                        if (h.x < (float) headerWidth)
                            continue;
                        const float r = pointRadius - 0.5f;
                        const bool bent = std::abs ((float) lane2.getChild (i).getProperty (ids::curve, 0.0f)) > 1.0e-4f;
                        g.setColour (bent ? c::accent : c::good.withAlpha (0.55f));
                        g.fillRect (h.x - r, h.y - r, r * 2.0f, r * 2.0f);
                    }
                }
                else
                {
                    g.setColour (c::faint);
                    g.setFont (theme::type::body());
                    g.drawText ("double-click to add automation",
                                area, Justification::centred);
                }
            }
        }
        }   // end clipped track-lane region

        // Dedicated edit range: cyan lower-ruler strip + restrained lane wash.
        // It remains visually distinct from the purple transport loop even
        // when both happen to cover the same time.
        if ((timeRange.isValid() || dragMode == Drag::timeRegion)
            && timeRange.end > timeRange.start)
        {
            const float left = jmax ((float) headerWidth, xForTime (timeRange.start));
            const float right = jmin ((float) getWidth(), xForTime (timeRange.end));
            if (right > left)
            {
                g.setColour (c::accent2.withAlpha (0.11f));
                g.fillRect (left, (float) rulerHeight, right - left,
                            (float) (getHeight() - rulerHeight - navStripH));
                g.setColour (c::accent2.withAlpha (0.82f));
                g.fillRect (left, (float) rulerHeight - 5.0f, right - left, 5.0f);
                g.fillRect (left, (float) rulerHeight - 7.0f, 2.0f,
                            (float) (getHeight() - rulerHeight + 7 - navStripH));
                g.fillRect (right - 2.0f, (float) rulerHeight - 7.0f, 2.0f,
                            (float) (getHeight() - rulerHeight + 7 - navStripH));

                const auto label = "TIME " + String (timeRange.length(), 2) + " s";
                auto labelBounds = Rectangle<float> (
                    left + 5.0f, (float) rulerHeight - 19.0f,
                    jmax (0.0f, jmin (right - left - 10.0f, 100.0f)), 13.0f);
                if (labelBounds.getWidth() > 36.0f)
                {
                    g.setColour (c::accent2);
                    g.setFont (theme::type::caption());
                    g.drawText (label, labelBounds.toNearestInt(), Justification::centredLeft, true);
                }
            }
        }

        // Trim grips on the selected clip: its two edges are what you drag to
        // trim it, so mark them.
        if (selectedClip.isValid())
        {
            const auto owner = selectedClip.getParent().getParent();
            for (const auto& row : rows)
            {
                if (model.tracks().getChild (row.trackIndex) != owner)
                    continue;
                Graphics::ScopedSaveState clipToLanes (g);
                g.reduceClipRegion (headerWidth, rulerHeight, getWidth() - headerWidth,
                                    getHeight() - rulerHeight - navStripH);
                const auto r = clipBounds (selectedClip, row);
                if (r.getWidth() >= 32.0f)
                {
                    const float gripH = jmin (24.0f, r.getHeight() - 10.0f);
                    g.setColour (c::text.withAlpha (0.92f));
                    g.fillRoundedRectangle (r.getX() + 3.0f, r.getCentreY() - gripH * 0.5f, 4.0f, gripH, 2.0f);
                    g.fillRoundedRectangle (r.getRight() - 7.0f, r.getCentreY() - gripH * 0.5f, 4.0f, gripH, 2.0f);
                }
                break;
            }
        }

        // Loop/cycle region.
        if ((loopOn || dragMode == Drag::loopRegion) && loopEnd > loopStart)
        {
            const float lx = jmax ((float) headerWidth, xForTime (loopStart));
            const float rx = jmax ((float) headerWidth, xForTime (loopEnd));
            if (rx > lx)
            {
                g.setColour (c::accent.withAlpha (loopOn ? 0.30f : 0.18f));
                g.fillRect (lx, 0.0f, rx - lx, (float) rulerHeight);          // ruler band
                g.setColour (c::accent.withAlpha (0.06f));
                g.fillRect (lx, (float) rulerHeight, rx - lx,                 // faint over lanes
                            (float) (getHeight() - rulerHeight));
                g.setColour (c::accent);
                g.fillRect (lx, 0.0f, 1.5f, (float) getHeight());            // edges
                g.fillRect (rx - 1.5f, 0.0f, 1.5f, (float) getHeight());

                // The edges are thin lines; a tab on each shows where to take hold.
                if (loopOn)
                    for (const float x : { lx, rx })
                        if (x > (float) headerWidth + 1.0f)
                            g.fillRoundedRectangle (x - 5.0f, ((float) timingRulerHeight - 22.0f) * 0.5f,
                                                    10.0f, 22.0f, 4.0f);
            }
        }

        // Sections first, UNDER the point markers: a section is a background
        // band, a marker is a flag, and a flag on top of a band reads correctly
        // while the reverse would hide it.
        for (const auto m : model.markers())
        {
            if (! ProjectModel::isSection (m))
                continue;
            const double from = model.markerTimeSeconds (m);
            const double to   = from + model.markerLengthSeconds (m);
            const float x0 = xForTime (from), x1 = xForTime (to);
            if (x1 < (float) headerWidth || x0 > (float) getWidth())
                continue;

            const Colour sc = ProjectModel::hasMarkerColour (m)
                                ? Colour ((juce::uint32) (int) m[ids::colour])
                                : c::accent2;
            const float lx = jmax ((float) headerWidth, x0);
            const float rx = jmin ((float) getWidth(), x1);

            // A band across the ruler, plus a very faint wash down the lanes so
            // the section is findable while you are working in the tracks.
            g.setColour (sc.withAlpha (0.20f));
            g.fillRect (lx, 14.0f, rx - lx, (float) timingRulerHeight - 15.0f);
            g.setColour (sc.withAlpha (0.045f));
            g.fillRect (lx, (float) rulerHeight, rx - lx, (float) (getHeight() - rulerHeight - navStripH));
            g.setColour (sc.withAlpha (0.55f));
            g.fillRect (lx, 14.0f, 1.5f, (float) timingRulerHeight - 15.0f);
            g.fillRect (rx - 1.5f, 14.0f, 1.5f, (float) timingRulerHeight - 15.0f);

            g.setColour (sc.brighter (0.4f));
            g.setFont (theme::type::ui (10.0f, true));
            g.drawText (m[ids::name].toString(), (int) lx + 5, timingRulerHeight - 13,
                        (int) jmax (10.0f, rx - lx - 8.0f), 12, Justification::centredLeft);
        }

        // Chord regions are painted above loop/section washes and carry edge
        // handles so move vs resize is obvious without hovering.
        for (const auto chord : model.chords())
        {
            auto bounds = chordBounds (chord);
            if (bounds.getRight() < (float) headerWidth || bounds.getX() > (float) getWidth())
                continue;
            bounds = bounds.withLeft (jmax ((float) headerWidth, bounds.getX()))
                           .withRight (jmin ((float) getWidth(), bounds.getRight()));
            const bool selected = chord == selectedChord;
            const auto fill = selected ? c::accent : c::accent2;
            g.setGradientFill ({ fill.brighter (0.12f).withAlpha (selected ? 0.90f : 0.68f),
                                 bounds.getX(), bounds.getY(),
                                 fill.darker (0.22f).withAlpha (selected ? 0.82f : 0.58f),
                                 bounds.getX(), bounds.getBottom(), false });
            g.fillRoundedRectangle (bounds, 3.0f);
            g.setColour (selected ? c::accent2 : fill.brighter (0.28f));
            g.fillRect (bounds.getX(), bounds.getY() + 2.0f, 2.0f,
                        bounds.getHeight() - 4.0f);
            g.fillRect (bounds.getRight() - 2.0f, bounds.getY() + 2.0f, 2.0f,
                        bounds.getHeight() - 4.0f);
            g.setColour (c::accentInk);
            g.setFont (theme::type::ui (10.0f, true));
            g.drawFittedText (chordDisplayLabel (chord), bounds.reduced (6.0f, 0.0f).toNearestInt(),
                              Justification::centredLeft, 1);
            g.setColour (selected ? c::accent2 : c::line);
            g.drawRoundedRectangle (bounds, 3.0f, selected ? 1.5f : 1.0f);
        }

        // Arrangement markers: a labelled chip on the ruler + a faint guide line.
        for (const auto m : model.markers())
        {
            if (ProjectModel::isSection (m))
                continue;   // drawn above, as a band
            const float mx = xForTime (model.markerTimeSeconds (m));
            if (mx < (float) headerWidth || mx > (float) getWidth())
                continue;
            // Marker colour: absent = the default accent, so a project only
            // shows colour where someone asked for it.
            const Colour mc = ProjectModel::hasMarkerColour (m)
                                ? Colour ((juce::uint32) (int) m[ids::colour])
                                : c::accent2;
            g.setColour (mc.withAlpha (0.22f));
            g.drawVerticalLine ((int) mx, (float) rulerHeight, (float) getHeight());
            g.setColour (mc);
            g.fillRect (mx, 0.0f, 1.0f, (float) rulerHeight);

            const auto name = m[ids::name].toString();
            const auto font = theme::type::ui (10.0f, true);
            const float tw = jmin (96.0f, GlyphArrangement::getStringWidth (font, name) + 8.0f);
            g.setColour (mc);
            g.fillRoundedRectangle (mx + 1.0f, 1.0f, tw, 12.0f, 2.0f);
            // Chip text picks black or white by the chip's own brightness, so a
            // pale marker colour stays readable instead of white-on-yellow.
            g.setColour (mc.getPerceivedBrightness() > 0.6f ? Colours::black : c::accentInk);
            g.setFont (font);
            g.drawText (name, (int) mx + 5, 1, (int) tw - 6, 12, Justification::centredLeft);
        }

        // Comp take lanes — a thin lane per stashed take, under its track.
        for (const auto& lane : computeTakeLanes (rows))
        {
            auto track = model.tracks().getChild (lane.trackIndex);
            g.setColour (c::surface2);
            g.fillRect (0, lane.y, headerWidth, compLaneHeight());
            g.setColour (c::bg.brighter (0.02f));
            g.fillRect (headerWidth, lane.y, getWidth() - headerWidth, compLaneHeight());
            g.setColour (c::lineSoft);
            g.drawHorizontalLine (lane.y, 0.0f, (float) getWidth());
            g.setColour (c::dim);
            g.setFont (theme::type::ui (10.0f));
            g.drawText ("take: click / drag", 12, lane.y, headerWidth - 16, compLaneHeight(),
                        Justification::centredLeft);

            const float x0 = jmax ((float) headerWidth, xForTime (model.clipStartSeconds (lane.clip)));
            const float x1 = xForTime (model.clipStartSeconds (lane.clip) + model.clipLengthSeconds (lane.clip));
            if (x1 > (float) headerWidth)
            {
                auto box = Rectangle<float> (x0, (float) lane.y + 3.0f,
                                             jmax (4.0f, x1 - x0), (float) compLaneHeight() - 6.0f);
                g.setColour (trackTint (track).withAlpha (0.45f));
                g.fillRoundedRectangle (box, 3.0f);
                g.setColour (c::accent2);
                g.drawRoundedRectangle (box, 3.0f, 1.0f);

                if (dragMode == Drag::takeComp && dragMoved && lane.clip == compDragTake)
                {
                    const float sx0 = jmax (box.getX(), xForTime (compDragFrom));
                    const float sx1 = jmin (box.getRight(), xForTime (compDragTo));
                    if (sx1 > sx0)
                    {
                        auto selected = Rectangle<float> (
                            sx0, box.getY(), sx1 - sx0, box.getHeight());
                        g.setColour (c::accent.withAlpha (0.55f));
                        g.fillRoundedRectangle (selected, 3.0f);
                        g.setColour (c::accent);
                        g.drawRoundedRectangle (selected, 3.0f, 1.5f);
                    }
                }
            }
        }

        // Track-drag feedback: outline the target folder/bus, or show a reorder line.
        if (dragMode == Drag::trackDrag && dragMoved)
        {
            const auto dr = computeRows();
            const auto targetGroup = trackDropFolder.isNotEmpty()
                                       ? trackDropFolder : trackDropBus;
            if (targetGroup.isNotEmpty())
            {
                for (const auto& row : dr)
                    if (model.tracks().getChild (row.trackIndex)[ids::id].toString() == targetGroup)
                    {
                        g.setColour ((trackDropFolder.isNotEmpty() ? c::good : c::accent)
                                         .withAlpha (0.85f));
                        g.drawRect (0, row.yTrack, getWidth(), row.h, 2);
                        break;
                    }
            }
            else if (trackDropIndex >= 0)
            {
                for (const auto& row : dr)
                    if (row.trackIndex == trackDropIndex)
                    {
                        g.setColour (c::accent);
                        g.fillRect (0, row.yTrack - 1, getWidth(), 2);
                        break;
                    }
            }
        }

        // External-drag drop indicator: highlight the destination lane and mark
        // the snapped drop time with an accent line.
        if (dropTime >= 0.0)
        {
            if (const auto* row = rowForTrack (dropTrack, rows))
            {
                const auto feedback = dropValid ? c::good : c::rec;
                g.setColour (feedback.withAlpha (0.09f));
                g.fillRect (headerWidth, row->yTrack, getWidth() - headerWidth, row->h);
                const float dx = xForTime (dropTime);
                if (dx >= (float) headerWidth)
                {
                    g.setColour (feedback);
                    g.fillRect (dx - 1.0f, (float) row->yTrack, 2.0f, (float) row->h);
                }
            }

            if (dropFileCount > 0)
            {
                String message;
                if (! dropValid)
                    message = "Audio files need an audio track";
                else if (dropCreatesTracks)
                    message = "Create " + String (dropFileCount)
                            + (dropFileCount == 1 ? " audio track" : " audio tracks")
                            + " at the snapped time";
                else
                    message = "Place " + String (dropFileCount)
                            + (dropFileCount == 1 ? " file" : " files in order")
                            + " on " + model.tracks().getChild (dropTrack)[ids::name].toString();

                const int width = jmin (getWidth() - headerWidth - 20, 360);
                auto badge = Rectangle<int> (
                    jlimit (headerWidth + 10, jmax (headerWidth + 10, getWidth() - width - 10),
                            (int) xForTime (dropTime) + 8),
                    jlimit (rulerHeight + 4, jmax (rulerHeight + 4, getHeight() - 32), dropY - 28),
                    width, 24).toFloat();
                const auto feedback = dropValid ? c::good : c::rec;
                g.setColour (c::surface.withAlpha (0.96f));
                g.fillRoundedRectangle (badge, 5.0f);
                g.setColour (feedback);
                g.drawRoundedRectangle (badge, 5.0f, 1.2f);
                g.setFont (theme::type::body());
                g.drawText (message, badge.toNearestInt().reduced (8, 0), Justification::centredLeft, true);
            }
        }

        // Clip-move feedback: a dashed ghost at the ORIGINAL position (from -> to
        // reads at a glance) and a guide at the active boundary/transient anchor.
        if (dragMode == Drag::clipMove && dragMoved && dragClip.isValid())
        {
            if (const auto* origRow = rowForTrack (dragOrigTrack, rows))
            {
                const float gx = xForTime (dragOrigStart);
                const float gw = (float) (dragOrigLength * pxPerSecond);
                if (gx + gw > (float) headerWidth)
                {
                    Path outline;
                    outline.addRoundedRectangle (Rectangle<float> (gx, (float) origRow->yTrack + 4.0f,
                                                                   gw, (float) origRow->h - 8.0f),
                                                 theme::radius::sm);
                    Path dashed;
                    const float dashes[] = { 4.0f, 3.0f };
                    PathStrokeType (1.2f).createDashedStroke (dashed, outline, dashes, 2);
                    g.setColour (c::text.withAlpha (0.35f));
                    g.fillPath (dashed);
                }
            }

            if (const auto* curRow = rowForTrack (
                    model.tracks().indexOf (dragClip.getParent().getParent()), rows))
            {
                const float sx = xForTime (model.clipStartSeconds (dragClip)
                                           + dragSnapAnchorOffset);
                if (sx >= (float) headerWidth)
                {
                    g.setColour ((dragSnapAnchorIsTransient ? c::warning : c::accent)
                                     .withAlpha (0.88f));
                    g.fillRect (sx - 0.75f, (float) curRow->yTrack, 1.5f, (float) curRow->h);
                }
            }
        }

        // A roll affects both clips, so draw one emphatic shared edit point
        // through the complete lane rather than making either clip look active
        // on its own.
        if (dragMode == Drag::clipRoll && dragMoved && dragRollRight.isValid())
        {
            const int trackIndex = model.tracks().indexOf (
                dragRollRight.getParent().getParent());
            if (const auto* row = rowForTrack (trackIndex, rows))
            {
                const float bx = xForTime (model.clipStartSeconds (dragRollRight));
                g.setColour (c::accent.withAlpha (0.95f));
                g.fillRect (bx - 1.0f, (float) row->yTrack, 2.0f, (float) row->h);
                g.drawHorizontalLine (row->yTrack + 5, bx - 6.0f, bx + 6.0f);
                g.drawHorizontalLine (row->yTrack + row->h - 6, bx - 6.0f, bx + 6.0f);
            }
        }

        // When a magnet resolves specifically to an audio transient, call it
        // out in the ruler. The amber diamond matches the warp markers drawn
        // inside clips, so the reason for the snap is visible during the drag.
        if (dragMoved && dragSnapKind == arrangement_snap::Kind::transient)
        {
            double snappedAt = -1.0;
            if (dragMode == Drag::clipMove && dragClip.isValid())
                snappedAt = model.clipStartSeconds (dragClip) + dragSnapAnchorOffset;
            else if (dragMode == Drag::clipRoll && dragRollRight.isValid())
                snappedAt = model.clipStartSeconds (dragRollRight);
            else if (dragClip.isValid()
                     && (dragMode == Drag::clipTrimL || dragMode == Drag::clipStretchL))
                snappedAt = model.clipStartSeconds (dragClip);
            else if (dragClip.isValid()
                     && (dragMode == Drag::clipTrimR || dragMode == Drag::clipStretchR))
                snappedAt = model.clipStartSeconds (dragClip) + model.clipLengthSeconds (dragClip);

            const float tx = xForTime (snappedAt);
            if (snappedAt >= 0.0 && tx >= (float) headerWidth && tx <= (float) getWidth())
            {
                g.setColour (c::warning.withAlpha (0.24f));
                g.fillRect (tx - 0.75f, (float) rulerHeight, 1.5f,
                            (float) (getHeight() - rulerHeight - navStripH));
                g.setColour (c::warning);
                Path diamond;
                diamond.startNewSubPath (tx, 2.0f);
                diamond.lineTo (tx + 5.0f, 7.0f);
                diamond.lineTo (tx, 12.0f);
                diamond.lineTo (tx - 5.0f, 7.0f);
                diamond.closeSubPath();
                g.fillPath (diamond);
                g.setFont (theme::type::caption());
                g.drawText ("TRANSIENT", (int) tx + 7, 1, 72, 13,
                            Justification::centredLeft, true);
            }
        }

        // Marquee rubber-band (multi-select drag).
        if (dragMode == Drag::marquee && ! marqueeRect.isEmpty())
        {
            g.setColour (c::accent.withAlpha (0.12f));
            g.fillRect (marqueeRect);
            g.setColour (c::accent.withAlpha (0.75f));
            g.drawRect (marqueeRect, 1.0f);
        }

        // Live record span: from the punch-in to the playhead, on the ARMED
        // lanes only - the point is which tracks are about to gain a clip.
        if (recordActive && playheadSeconds > recordStart)
        {
            const float x0 = jmax ((float) headerWidth, xForTime (recordStart));
            const float x1 = jmax (x0, xForTime (playheadSeconds));
            if (x1 > x0)
            {
                auto rows = computeRows();
                auto tracks = model.tracks();
                for (const auto& row : rows)
                {
                    const auto track = tracks.getChild (row.trackIndex);
                    if (! ProjectModel::getTrackArmed (track))
                        continue;
                    Rectangle<float> band (x0, (float) row.yTrack + 4.0f,
                                           x1 - x0, (float) row.h - 8.0f);
                    g.setColour (c::rec.withAlpha (0.16f));
                    g.fillRoundedRectangle (band, 3.0f);
                    g.setColour (c::rec.withAlpha (0.8f));
                    g.fillRect (x0, band.getY(), 2.0f, band.getHeight());   // the punch-in edge
                }
            }
        }

        // Playhead — a crisp stem with a compact cap on the ruler.
        const float px = xForTime (playheadSeconds);
        if (px >= (float) headerWidth)
            theme::chrome::playhead (g, px, (float) rulerHeight, (float) getHeight());
    }
}
