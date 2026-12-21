#include "PianoRollEditor.h"
#include "EmptyState.h"
#include "theme/Tokens.h"
#include "ActionButton.h"
#include "../model/Automation.h"
#include <algorithm>
#include <limits>

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;

    PianoRollEditor::PianoRollEditor (ProjectModel& m) : model (m)
    {
        model.state.addListener (this);
        setWantsKeyboardFocus (true);
        setOpaque (true);
    }

    PianoRollEditor::~PianoRollEditor()
    {
        model.state.removeListener (this);
    }

    void PianoRollEditor::setClip (ValueTree newClip)
    {
        setClips (newClip, {});
    }

    void PianoRollEditor::setClips (ValueTree newClip,
                                    const Array<ValueTree>& selectedClips)
    {
        clip = newClip;
        editClips = midi_multiclip::uniqueEditableClips (model, clip, selectedClips);
        multiClipOn = editClips.size() > 1;
        selection.clear();
        dragMode = Drag::none;
        dragNote = {};
        dragCcPoint = {};
        dragCcLane = -1;
        dragOrigPositions.clear();
        dragOrigVelocities.clear();
        stepChord.clear();
        hoverLenHandle = false;
        viewStart = 0.0;
        foldDirty = true;

        // Show the controller lanes that already have data; else a mod-wheel lane.
        ccLanes.clear();
        for (auto lane : ProjectModel::getControllers (source()))
        {
            const auto paramRef = lane[ids::paramRef].toString();
            if (ProjectModel::controllerToMidi (paramRef, 0.0f).has_value())
                ccLanes.push_back (paramRef);
        }
        if (ccLanes.empty())
            ccLanes.push_back ("cc1");

        viewStart = contentStartSeconds();
        repaint();
    }

    void PianoRollEditor::valueTreeChildRemoved (ValueTree&, ValueTree& child, int)
    {
        foldDirty = true;

        for (int i = selection.size(); --i >= 0;)
            if (selection.getReference (i) == child
                || selection.getReference (i).isAChildOf (child))
                selection.remove (i);

        if (dragNote.isValid() && (dragNote == child || dragNote.isAChildOf (child)))
            dragNote = {};
        if (dragCcPoint.isValid()
            && (dragCcPoint == child || dragCcPoint.isAChildOf (child)))
            dragCcPoint = {};

        if (clip.isValid() && (clip == child || clip.isAChildOf (child)))
            setClips ({}, {});
        else
        {
            reconcileEditableClips();
            repaint();
        }
    }

    void PianoRollEditor::reconcileEditableClips (bool sourceChanged)
    {
        const auto current = midi_multiclip::uniqueEditableClips (model, clip, editClips);
        if (current == editClips && ! sourceChanged) return;
        editClips = current;
        multiClipOn = multiClipOn && editClips.size() > 1;
        const auto editable = editableNotes();
        for (int i = selection.size(); --i >= 0;)
            if (std::find (editable.begin(), editable.end(), selection[i]) == editable.end())
                selection.remove (i);
        // A layer/owner change during a gesture invalidates its saved positions.
        dragMode = Drag::none;
        dragNote = {};
        dragCcPoint = {};
        dragOrigPositions.clear();
        dragOrigVelocities.clear();
        foldDirty = true;
        if (onViewChanged) onViewChanged();
    }

    void PianoRollEditor::setMultiClipEditing (bool on)
    {
        const bool enabled = on && editClips.size() > 1;
        if (multiClipOn == enabled)
            return;
        multiClipOn = enabled;
        selection.clear();
        foldDirty = true;
        viewStart = jmax (contentStartSeconds(), viewStart);
        repaint();
        if (onViewChanged) onViewChanged();
    }

    ValueTree PianoRollEditor::source() const
    {
        return clip.isAChildOf (model.state)
            ? model.getSourceById (clip[ids::contentRef]) : ValueTree();
    }
    ValueTree PianoRollEditor::notes() const    { return ProjectModel::getNotes (source()); }

    ValueTree PianoRollEditor::sourceForNote (const ValueTree& note) const
    {
        auto notesTree = note.getParent();
        auto sourceTree = notesTree.getParent();
        return sourceTree.hasType (ids::Source) ? sourceTree : ValueTree();
    }

    ValueTree PianoRollEditor::ownerClipForNote (const ValueTree& note) const
    {
        const auto noteSource = sourceForNote (note);
        const auto sourceId = noteSource[ids::id].toString();
        for (const auto& candidate : editClips)
            if (candidate[ids::contentRef].toString() == sourceId)
                return candidate;
        return clip;
    }

    std::vector<ValueTree> PianoRollEditor::editableNotes() const
    {
        std::vector<ValueTree> result;
        const int count = isMultiClipEditing() ? editClips.size() : jmin (1, editClips.size());
        // Background owners first, active owner last: painting and reverse
        // hit-testing both give the active clip precedence on exact overlaps.
        for (int i = count; --i >= 0;)
        {
            const auto src = model.getSourceById (editClips[i][ids::contentRef]);
            for (const auto note : ProjectModel::getNotes (src))
                result.push_back (note);
        }
        return result;
    }

    double PianoRollEditor::editorTimeForSourceTime (const ValueTree& owner,
                                                      double sourceSeconds) const
    {
        return midi_multiclip::toEditorTime (model, clip, owner, sourceSeconds);
    }

    double PianoRollEditor::sourceTimeForEditorTime (const ValueTree& owner,
                                                      double editorSeconds) const
    {
        return midi_multiclip::fromEditorTime (model, clip, owner, editorSeconds);
    }

    double PianoRollEditor::editorStartForNote (const ValueTree& note) const
    {
        return editorTimeForSourceTime (ownerClipForNote (note), model.noteStartSeconds (note));
    }

    double PianoRollEditor::editorEndForNote (const ValueTree& note) const
    {
        return editorTimeForSourceTime (
            ownerClipForNote (note),
            model.noteStartSeconds (note) + model.noteLengthSeconds (note));
    }

    bool PianoRollEditor::noteBelongsToActiveClip (const ValueTree& note) const
    {
        return ownerClipForNote (note) == clip;
    }

    // ── Geometry ────────────────────────────────────────────────────────────────
    float PianoRollEditor::xForTime (double t) const
    {
        return (float) keysWidth + (float) ((t - viewStart) * pxPerSecond);
    }

    double PianoRollEditor::timeForX (float x) const
    {
        const double time = viewStart + (double) (x - keysWidth) / pxPerSecond;
        return isMultiClipEditing() ? time : jmax (0.0, time);
    }

    void PianoRollEditor::rebuildFoldPitches()
    {
        foldPitches.clear();
        if (source().isValid())
            for (auto n : editableNotes())
            {
                const int p = (int) n[ids::note];
                if (std::find (foldPitches.begin(), foldPitches.end(), p) == foldPitches.end())
                    foldPitches.push_back (p);
            }
        std::sort (foldPitches.begin(), foldPitches.end(), std::greater<int>());
        foldDirty = false;
    }

    float PianoRollEditor::yForNote (int note) const
    {
        if (folded())
        {
            // Exact row if the pitch is in the fold list; otherwise the nearest
            // listed row. "Nearest" only happens transiently (e.g. a scale-snap
            // draw onto a new pitch mid-gesture, while the list is frozen) and
            // self-corrects when the list rebuilds at gesture end.
            int best = 0;
            for (int i = 0; i < (int) foldPitches.size(); ++i)
            {
                if (foldPitches[(size_t) i] == note) { best = i; break; }
                if (std::abs (foldPitches[(size_t) i] - note)
                    < std::abs (foldPitches[(size_t) best] - note))
                    best = i;
            }
            return topRulerH + (float) (best - foldOffset()) * noteHeight;
        }
        return topRulerH + (float) (topNote - note) * noteHeight;
    }

    int PianoRollEditor::noteForY (float y) const
    {
        const int offsetRow = (int) std::floor ((y - topRulerH) / noteHeight);
        if (folded())
        {
            const int row = offsetRow + foldOffset();
            return foldPitches[(size_t) jlimit (0, (int) foldPitches.size() - 1, row)];
        }
        return jlimit (0, 127, topNote - offsetRow);
    }

    int PianoRollEditor::visibleNoteRows() const
    {
        return jmax (1, (int) ((gridHeight() - topRulerH) / noteHeight));
    }

    double PianoRollEditor::visibleSeconds() const
    {
        return jmax (0.1, (double) (getWidth() - keysWidth) / pxPerSecond);
    }

    double PianoRollEditor::contentEndSeconds() const
    {
        double end = clip.isValid()
            ? model.clipOffsetSeconds (clip) + model.midiClipSourceLengthSeconds (clip) : 4.0;
        if (source().isValid())
            for (auto n : editableNotes())
                end = jmax (end, editorEndForNote (n));
        if (isMultiClipEditing())
            for (const auto& owner : editClips)
                end = jmax (end, editorTimeForSourceTime (
                    owner, model.clipOffsetSeconds (owner)
                         + model.midiClipSourceLengthSeconds (owner)));
        return jmax (end, viewStart + visibleSeconds());
    }

    double PianoRollEditor::contentStartSeconds() const
    {
        double start = 0.0;
        if (isMultiClipEditing())
        {
            for (const auto& owner : editClips)
                start = jmin (start, editorTimeForSourceTime (
                    owner, model.clipOffsetSeconds (owner)));
            for (const auto& note : editableNotes())
                start = jmin (start, editorStartForNote (note));
        }
        return start;
    }

    void PianoRollEditor::setTopNote (int n)
    {
        const int lo = jlimit (0, 127, visibleNoteRows() - 1);
        const int clamped = jlimit (lo, 127, n);
        if (clamped == topNote) return;
        topNote = clamped;
        repaint();
        if (onViewChanged) onViewChanged();
    }

    void PianoRollEditor::setViewStart (double s)
    {
        const double clamped = jmax (contentStartSeconds(), s);
        if (std::abs (clamped - viewStart) < 1.0e-9) return;
        viewStart = clamped;
        repaint();
        if (onViewChanged) onViewChanged();
    }

    float PianoRollEditor::clipEndX() const
    {
        if (! clip.isValid()) return (float) keysWidth;
        return xForTime (model.clipOffsetSeconds (clip)
                         + model.midiClipSourceLengthSeconds (clip));
    }

    bool PianoRollEditor::overLengthHandle (juce::Point<float> p) const
    {
        return p.y < topRulerH && std::abs (p.x - clipEndX()) <= 14.0f;
    }

    float PianoRollEditor::gridHeight() const
    {
        return jmax (0.0f, (float) getHeight() - velLane() - ccStackHeight());
    }

    // ── CC / controller lane helpers ─────────────────────────────────────────
    juce::String PianoRollEditor::ccLaneLabel (const juce::String& pr)
    {
        const int channel = ProjectModel::controllerChannel (pr);
        const auto base = ProjectModel::controllerBaseParamRef (pr);
        juce::String label;
        if (base == "pitchbend") label = "Pitch";
        else if (base == "chanpress") label = "Press";
        else if (base.startsWith ("keypress"))
        {
            const int note = jlimit (0, 127, base.substring (8).getIntValue());
            label = "Poly " + juce::MidiMessage::getMidiNoteName (note, true, true, 3);
        }
        else if (base == "cc1")  label = "Mod";
        else if (base == "cc11") label = "Expr";
        else if (base == "cc7")  label = "Vol";
        else if (base == "cc10") label = "Pan";
        else if (base == "cc64") label = "Sust";
        else if (base == "cc74") label = "Cutoff";
        else if (base == "cc71") label = "Reso";
        else if (base.startsWith ("cc")) label = "CC" + base.substring (2);
        else label = base;
        return channel == 1 ? label : "Ch " + juce::String (channel) + juce::String::fromUTF8 (" · ") + label;
    }

    int PianoRollEditor::ccLaneAtY (float y) const
    {
        const float top = (float) getHeight() - ccStackHeight();
        if (y < top || ccLanes.empty()) return -1;
        return jlimit (0, (int) ccLanes.size() - 1, (int) ((y - top) / ccLaneH));
    }

    ValueTree PianoRollEditor::ccModelLane (int i) const
    {
        if (i < 0 || i >= (int) ccLanes.size()) return {};
        return ProjectModel::getControllerLane (source(), ccLanes[(size_t) i]);
    }

    ValueTree PianoRollEditor::ccPointAt (int laneIndex, juce::Point<float> p) const
    {
        auto lane = ccModelLane (laneIndex);
        if (! lane.isValid()) return {};
        const float top = ccLaneTop (laneIndex);
        for (auto pt : lane)
        {
            const float px = xForTime (model.pointTimeSeconds (pt));
            const float py = ccYForValue (top, (float) pt[ids::value]);
            if (p.getDistanceFrom ({ px, py }) <= 6.0f)
                return pt;
        }
        return {};
    }

    juce::Rectangle<float> PianoRollEditor::addLaneButton() const
    {
        // A full-size button at the foot of the velocity-lane header column.
        return { 4.0f, gridHeight() + velLane() - 40.0f, (float) keysWidth - 8.0f, 36.0f };
    }

    void PianoRollEditor::addCcLane()
    {
        // Pick the first common controller not already shown.
        for (const char* pr : { "cc1", "cc11", "cc74", "pitchbend", "cc7", "cc10", "cc64", "cc71",
                                "chanpress", "keypress60" })
            if (std::find (ccLanes.begin(), ccLanes.end(), juce::String (pr)) == ccLanes.end())
            {
                ccLanes.push_back (pr);
                if (onViewChanged) onViewChanged();
                resized(); repaint();
                return;
            }
    }

    void PianoRollEditor::showCcPicker (int laneIndex)
    {
        if (laneIndex < 0 || laneIndex >= (int) ccLanes.size()) return;
        juce::PopupMenu m;
        const std::pair<const char*, const char*> common[] = {
            {"cc1","Mod wheel (1)"}, {"cc11","Expression (11)"}, {"cc7","Volume (7)"},
            {"cc10","Pan (10)"}, {"cc74","Filter cutoff (74)"}, {"cc71","Resonance (71)"},
            {"cc64","Sustain (64)"}, {"pitchbend","Pitch bend"}, {"chanpress","Channel pressure"} };
        int id = 1;
        const auto currentRef = ccLanes[(size_t) laneIndex];
        const auto currentBase = ProjectModel::controllerBaseParamRef (currentRef);
        const int currentChannel = ProjectModel::controllerChannel (currentRef);
        for (auto& c : common) m.addItem (id++, c.second, true, currentBase == c.first);
        m.addItem (100, "Other CC number...");
        m.addItem (101, "Polyphonic pressure note...", true,
                   currentBase.startsWith ("keypress"));
        m.addItem (102, "MIDI channel...", true, currentChannel != 1);
        m.addSeparator();
        juce::PopupMenu thin;
        thin.addItem (301, "Light (1 MIDI step)");
        thin.addItem (302, "Medium (2 steps)");
        thin.addItem (303, "Strong (4 steps)");
        thin.addItem (304, "Maximum (8 steps)");
        const auto modelLane = ccModelLane (laneIndex);
        m.addSubMenu ("Thin recorded points", thin,
                      modelLane.isValid() && modelLane.getNumChildren() > 2);
        m.addItem (200, "Remove this lane");

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
            [this, laneIndex] (int r)
            {
                if (r == 0 || laneIndex >= (int) ccLanes.size()) return;
                if (r == 200) { ccLanes.erase (ccLanes.begin() + laneIndex); resized(); repaint(); return; }
                if (r >= 301 && r <= 304)
                {
                    if (auto lane = ccModelLane (laneIndex); lane.isValid())
                    {
                        static const int midiSteps[] { 1, 2, 4, 8 };
                        model.undo.beginNewTransaction ("Thin CC points");
                        model.thinControllerLane (lane,
                            (float) midiSteps[r - 301] / 127.0f);
                        repaint();
                    }
                    return;
                }
                const int channel = ProjectModel::controllerChannel (
                    ccLanes[(size_t) laneIndex]);
                if (r == 100)
                {
                    auto* aw = new juce::AlertWindow ("CC number", "Controller number (0-127):",
                                                      juce::MessageBoxIconType::NoIcon);
                    aw->addTextEditor ("n", "74");
                    aw->addButton ("OK", 1); aw->addButton ("Cancel", 0);
                    aw->enterModalState (true, juce::ModalCallbackFunction::create (
                        [this, aw, laneIndex] (int res)
                        {
                            if (res == 1 && laneIndex < (int) ccLanes.size())
                            {
                                const int n = jlimit (0, 127, aw->getTextEditorContents ("n").getIntValue());
                                const int ch = ProjectModel::controllerChannel (
                                    ccLanes[(size_t) laneIndex]);
                                ccLanes[(size_t) laneIndex] = ProjectModel::controllerParamRef (
                                    "cc" + juce::String (n), ch);
                                repaint();
                            }
                            delete aw;
                        }), false);
                    return;
                }
                if (r == 101)
                {
                    const auto current = ProjectModel::controllerBaseParamRef (
                        ccLanes[(size_t) laneIndex]);
                    const int defaultNote = current.startsWith ("keypress")
                        ? jlimit (0, 127, current.substring (8).getIntValue()) : 60;
                    auto window = std::make_shared<juce::AlertWindow> (
                        "Polyphonic pressure lane",
                        "Choose the MIDI note whose individual key pressure this lane controls.",
                        juce::MessageBoxIconType::NoIcon);
                    window->addTextEditor ("note", juce::String (defaultNote),
                                           "MIDI note (0-127)");
                    window->addButton ("Use note", 1, juce::KeyPress (juce::KeyPress::returnKey));
                    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    juce::Component::SafePointer<PianoRollEditor> safe (this);
                    window->enterModalState (true, juce::ModalCallbackFunction::create (
                        [safe, window, laneIndex] (int result)
                        {
                            if (safe == nullptr || result != 1
                                || laneIndex >= (int) safe->ccLanes.size())
                                return;
                            const int note = jlimit (0, 127,
                                window->getTextEditorContents ("note").getIntValue());
                            const int ch = ProjectModel::controllerChannel (
                                safe->ccLanes[(size_t) laneIndex]);
                            safe->ccLanes[(size_t) laneIndex] = ProjectModel::controllerParamRef (
                                "keypress" + juce::String (note), ch);
                            safe->repaint();
                        }), false);
                    return;
                }
                if (r == 102)
                {
                    auto window = std::make_shared<juce::AlertWindow> (
                        "Controller MIDI channel", "Choose this controller lane's MIDI channel.",
                        juce::MessageBoxIconType::NoIcon);
                    window->addTextEditor ("channel", juce::String (channel), "MIDI channel (1-16)");
                    window->addButton ("Use channel", 1, juce::KeyPress (juce::KeyPress::returnKey));
                    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    juce::Component::SafePointer<PianoRollEditor> safe (this);
                    window->enterModalState (true, juce::ModalCallbackFunction::create (
                        [safe, window, laneIndex] (int result)
                        {
                            if (safe == nullptr || result != 1
                                || laneIndex >= (int) safe->ccLanes.size())
                                return;
                            const int ch = jlimit (1, 16,
                                window->getTextEditorContents ("channel").getIntValue());
                            safe->ccLanes[(size_t) laneIndex] = ProjectModel::controllerParamRef (
                                ProjectModel::controllerBaseParamRef (
                                    safe->ccLanes[(size_t) laneIndex]), ch);
                            safe->repaint();
                        }), false);
                    return;
                }
                static const char* prs[] = { "cc1","cc11","cc7","cc10","cc74","cc71","cc64","pitchbend","chanpress" };
                ccLanes[(size_t) laneIndex] = ProjectModel::controllerParamRef (
                    prs[r - 1], channel);
                repaint();
            });
    }

    void PianoRollEditor::showCcPointMenu (int laneIndex, ValueTree point)
    {
        if (! point.isValid()) return;
        const float current = juce::jlimit (-1.0f, 1.0f,
            (float) point.getProperty (ids::curve, 0.0f));
        juce::PopupMenu curve;
        const struct { int id; const char* name; float value; } choices[] {
            { 10, "Linear",          0.0f },
            { 11, "Ease in (gentle)", 0.25f },
            { 12, "Ease in",          0.50f },
            { 13, "Ease in (strong)", 1.00f },
            { 21, "Ease out (gentle)",-0.25f },
            { 22, "Ease out",         -0.50f },
            { 23, "Ease out (strong)",-1.00f } };
        for (const auto& choice : choices)
            curve.addItem (choice.id, choice.name, true,
                           std::abs (current - choice.value) < 0.01f);

        juce::PopupMenu menu;
        menu.addSubMenu ("Curve to next point", curve,
                         point.getParent().indexOf (point) + 1 < point.getParent().getNumChildren());
        menu.addSeparator();
        menu.addItem (1, "Delete point");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),   // at the point
            [safe = juce::Component::SafePointer<PianoRollEditor> (this),
             point, laneIndex] (int result) mutable
            {
                if (safe == nullptr || ! point.isValid() || result == 0) return;
                if (result == 1)
                {
                    safe->model.undo.beginNewTransaction ("Delete CC point");
                    safe->model.removeAutomationPoint (point);
                }
                else
                {
                    float value = 0.0f;
                    if      (result == 11) value =  0.25f;
                    else if (result == 12) value =  0.50f;
                    else if (result == 13) value =  1.00f;
                    else if (result == 21) value = -0.25f;
                    else if (result == 22) value = -0.50f;
                    else if (result == 23) value = -1.00f;
                    safe->model.undo.beginNewTransaction ("Shape CC curve");
                    safe->model.setAutomationPointCurve (point, value);
                }
                juce::ignoreUnused (laneIndex);
                safe->repaint();
            });
    }

    // Topmost note whose horizontal span contains x — used by the velocity lane,
    // where the bar lives under the note regardless of pitch.
    ValueTree PianoRollEditor::noteAtX (float x) const
    {
        auto list = editableNotes();
        for (int i = (int) list.size(); --i >= 0;)
        {
            const auto r = noteBounds (list[(size_t) i]);
            if (x >= r.getX() && x <= jmax (r.getRight(), r.getX() + 4.0f))
                return list[(size_t) i];
        }
        return {};
    }

    // A drag can take a note down to the quietest value, 1, but never to 0:
    // a note-on with velocity 0 is a note-off, so the note would not sound.
    static constexpr float quietestVelocity = 1.0f / 127.0f;

    float PianoRollEditor::laneVelocityAt (float laneY) const
    {
        // Top of the lane = velocity 1.0, bottom = the quietest.
        return jlimit (quietestVelocity, 1.0f, 1.0f - (laneY - gridHeight()) / velLaneH);
    }

    void PianoRollEditor::setVelocityFromLane (const ValueTree& note, float laneY)
    {
        model.setNoteVelocity (note, laneVelocityAt (laneY));
    }

    // ── Velocity for the selection ───────────────────────────────────────────
    static int toMidiVelocity (float velocity)
    {
        return jlimit (0, 127, (int) std::lround (velocity * 127.0f));
    }

    void PianoRollEditor::setSelectionVelocity (int midiVelocity)
    {
        if (selection.isEmpty())
            return;
        const float v = (float) jlimit (1, 127, midiVelocity) / 127.0f;
        model.undo.beginNewTransaction ("Set velocity");
        for (auto& n : selection)
            if (n.isValid())
                model.setNoteVelocity (n, v);
        repaint();
    }

    int PianoRollEditor::selectionVelocity() const
    {
        int shared = -1;
        for (const auto& n : selection)
        {
            const int v = toMidiVelocity ((float) n[ids::velocity]);
            if (shared >= 0 && v != shared)
                return -1;
            shared = v;
        }
        return shared;
    }

    int PianoRollEditor::parseVelocity (const juce::String& text)
    {
        const auto t = text.trim();
        if (t.isEmpty() || ! t.containsOnly ("0123456789") || t.length() > 6)
            return -1;
        return jlimit (1, 127, t.getIntValue());
    }

    void PianoRollEditor::showVelocityMenu (juce::Component* target)
    {
        if (selection.isEmpty())
            return;
        const int current = selectionVelocity();
        const int count = selection.size();
        juce::PopupMenu m;
        m.addSectionHeader (count == 1 ? juce::String ("Velocity of 1 note")
                                       : "Velocity of " + juce::String (count) + " notes");
        const int presets[] = { 30, 60, 90, 110, 127 };
        for (int i = 0; i < 5; ++i)
            m.addItem (1 + i, juce::String (presets[i]), true, current == presets[i]);
        m.addSeparator();
        m.addItem (10, current > 0 ? "Type a value (now " + juce::String (current) + ")..."
                                   : juce::String ("Type a value..."));

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target != nullptr ? target : this),
            [safe = juce::Component::SafePointer<PianoRollEditor> (this), presets] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                if (r == 10)               safe->askForVelocity();
                else if (r >= 1 && r <= 5) safe->setSelectionVelocity (presets[r - 1]);
            });
    }

    void PianoRollEditor::askForVelocity()
    {
        if (selection.isEmpty())
            return;
        const int count = selection.size();
        const int current = selectionVelocity();
        auto win = std::make_shared<juce::AlertWindow> (
            "Set velocity",
            (count == 1 ? juce::String ("How hard the note is played")
                        : "How hard the " + juce::String (count) + " selected notes are played")
                + ", from 1 (softest) to 127 (hardest).",
            juce::MessageBoxIconType::NoIcon);
        win->addTextEditor ("vel", current > 0 ? juce::String (current) : juce::String(),
                            "Velocity (1-127)");
        if (auto* editor = win->getTextEditor ("vel"))
        {
            editor->setInputRestrictions (3, "0123456789");
            editor->selectAll();
        }
        win->addButton ("Set", 1, juce::KeyPress (juce::KeyPress::returnKey));
        win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        applyAlertActionRole (*win, "Set", ActionRole::primary);
        applyAlertActionRole (*win, "Cancel", ActionRole::quiet);

        win->enterModalState (true, juce::ModalCallbackFunction::create (
            [safe = juce::Component::SafePointer<PianoRollEditor> (this), win] (int r)
            {
                if (safe == nullptr || r != 1) return;
                const int v = parseVelocity (win->getTextEditorContents ("vel"));
                if (v > 0)
                    safe->setSelectionVelocity (v);
            }), false);
    }

    juce::String PianoRollEditor::velocityDragText() const
    {
        if (dragMode == Drag::velLane)
            return lastLaneVelocity > 0.0f ? "Velocity " + juce::String (toMidiVelocity (lastLaneVelocity))
                                           : juce::String();
        if (dragMode != Drag::velocity || ! dragNote.isValid())
            return {};

        auto text = "Velocity " + juce::String (toMidiVelocity ((float) dragNote[ids::velocity]));
        if (dragOrigVelocities.size() > 1)
        {
            // Every selected note moves by the same amount, so say by how much.
            int change = 0;
            for (const auto& [note, original] : dragOrigVelocities)
                if (note == dragNote)
                    change = toMidiVelocity ((float) note[ids::velocity]) - toMidiVelocity (original);
            text << "  (" << (int) dragOrigVelocities.size() << " notes, "
                 << (change >= 0 ? "+" : "") << change << ")";
        }
        return text;
    }

    Rectangle<float> PianoRollEditor::noteBounds (const ValueTree& note) const
    {
        const double start = editorStartForNote (note);
        const float x = xForTime (start);
        const float w = jmax (6.0f, (float) ((editorEndForNote (note) - start) * pxPerSecond));
        return { x, yForNote (note[ids::note]), w, noteHeight - 1.0f };
    }

    ValueTree PianoRollEditor::noteAt (Point<float> pos) const
    {
        auto list = editableNotes();
        // Reverse order so the most recently added wins on overlap.
        for (int i = (int) list.size(); --i >= 0;)
            if (noteBounds (list[(size_t) i]).contains (pos))
                return list[(size_t) i];
        return {};
    }

    bool PianoRollEditor::isOnRightEdge (const ValueTree& note, Point<float> pos) const
    {
        const auto r = noteBounds (note);
        return pos.x > r.getRight() - rightEdgeZone (r.getWidth()) && r.contains (pos);
    }

    bool PianoRollEditor::isOnLeftEdge (const ValueTree& note, Point<float> pos) const
    {
        const auto r = noteBounds (note);
        // Narrower than the right edge and only on notes wide enough to have
        // two distinct edges, so a short note stays draggable rather than
        // becoming all-handle.
        const float zone = leftEdgeZone (r.getWidth());
        return zone > 0.0f && pos.x < r.getX() + zone && r.contains (pos);
    }

    // ── Editing ─────────────────────────────────────────────────────────────────
    void PianoRollEditor::quantizeSelection()
    {
        if (! source().isValid())
            return;

        quantizeSelection (quantizeOpts);
    }

    void PianoRollEditor::quantizeSelection (const music::QuantizeOptions& opts)
    {
        if (! source().isValid())
            return;

        model.undo.beginNewTransaction ("Quantize");
        const double step = gridStep();

        // The index feeds the humanize jitter, so each note gets its own offset
        // and re-running with the same settings gives the same result.
        int index = 0;
        auto applyTo = [&] (ValueTree note)
        {
            const auto owner = ownerClipForNote (note);
            const double target = music::quantizeTime (
                editorStartForNote (note), step, groove, opts, index++);
            model.moveNote (note, note[ids::note],
                            sourceTimeForEditorTime (owner, target));
        };

        if (! selection.isEmpty())
            for (auto& n : selection) applyTo (n);
        else
            for (auto n : editableNotes()) applyTo (n);
    }

    // ── Note-length + pitch conform ──────────────────────────────────────────
    void PianoRollEditor::quantizeLengths()
    {
        if (! source().isValid()) return;
        const double step = gridStep();
        if (step <= 0.0) return;

        model.undo.beginNewTransaction ("Quantize lengths");
        auto applyTo = [&] (ValueTree note)
        {
            // Round the END to the grid, then keep at least one step - a note
            // rounded down to zero length would silently vanish.
            const auto owner = ownerClipForNote (note);
            const double startEditor = editorStartForNote (note);
            const double endEditor = music::quantizeTime (editorEndForNote (note), step);
            const double sourceStart = model.noteStartSeconds (note);
            const double sourceEnd = sourceTimeForEditorTime (
                owner, jmax (startEditor + step, endEditor));
            model.resizeNote (note, jmax (0.01, sourceEnd - sourceStart));
        };

        if (! selection.isEmpty()) for (auto& n : selection) applyTo (n);
        else                       for (auto  n : editableNotes()) applyTo (n);
        repaint();
    }

    void PianoRollEditor::setSelectionLength (double gridMultiple)
    {
        if (! source().isValid()) return;
        const double len = gridStep() * gridMultiple;
        if (len <= 0.0) return;

        model.undo.beginNewTransaction ("Set note length");
        if (! selection.isEmpty()) for (auto& n : selection) model.resizeNote (n, len);
        else                       for (auto  n : editableNotes()) model.resizeNote (n, len);
        repaint();
    }

    void PianoRollEditor::conformToScale()
    {
        if (! source().isValid() || scaleMode <= 0)
            return;   // "No scale" selected: nothing to conform to

        model.undo.beginNewTransaction ("Conform to scale");
        auto applyTo = [&] (ValueTree note)
        {
            const int pitch = music::snapToScale ((int) note[ids::note], scaleRoot, scaleMode);
            model.moveNote (note, pitch, model.noteStartSeconds (note));
        };

        if (! selection.isEmpty()) for (auto& n : selection) applyTo (n);
        else                       for (auto  n : editableNotes()) applyTo (n);
        repaint();
    }

    void PianoRollEditor::extractGrooveFromSelection()
    {
        if (selection.size() < 2 || gridStep() <= 0.0)
            return;

        // One bar of slots at the current grid: the cycle a groove repeats on.
        const auto ts = model.timeSignatureMap().atQuarter (
            (double) clip.getProperty (ids::start, 0.0));
        const double barSeconds = music::secondsPerBar (model.getBpm(), ts);
        const int cycle = juce::jlimit (2, 64, (int) std::lround (barSeconds / gridStep()));

        std::vector<double> times;
        for (auto& n : selection)
            if (n.isValid()) times.push_back (editorStartForNote (n));

        groove = music::extractGroove (times, gridStep(), cycle);
        grooveName = "MIDI selection";
        grooveId.clear();
        repaint();
    }

    void PianoRollEditor::showQuantizeMenu (juce::Component* target)
    {
        juce::PopupMenu strengthMenu;
        const int strengths[] = { 100, 75, 50, 25 };
        for (int i = 0; i < 4; ++i)
            strengthMenu.addItem (100 + i, juce::String (strengths[i]) + "%", true,
                                  std::abs (quantizeOpts.strength - strengths[i] / 100.0) < 0.01);

        juce::PopupMenu swingMenu;
        const int swings[] = { 0, 20, 40, 55, 66 };
        for (int i = 0; i < 5; ++i)
            swingMenu.addItem (200 + i, swings[i] == 0 ? "Off" : juce::String (swings[i]) + "%", true,
                               std::abs (quantizeOpts.swing - swings[i] / 100.0) < 0.01);

        juce::PopupMenu humanMenu;
        const int humanMs[] = { 0, 5, 10, 20 };
        for (int i = 0; i < 4; ++i)
            humanMenu.addItem (300 + i, humanMs[i] == 0 ? "Off" : juce::String (humanMs[i]) + " ms", true,
                               std::abs (quantizeOpts.humanizeSeconds - humanMs[i] / 1000.0) < 0.0005);

        juce::PopupMenu lengthMenu;
        lengthMenu.addItem (400, "Quantize note ends to grid");
        lengthMenu.addSeparator();
        lengthMenu.addItem (401, "Set length: 1 grid step");
        lengthMenu.addItem (402, "Set length: 2 steps");
        lengthMenu.addItem (403, "Set length: 4 steps");
        lengthMenu.addItem (404, "Set length: half a step");

        juce::PopupMenu projectGrooves;
        const auto savedGrooves = model.grooves();
        for (int i = 0; i < savedGrooves.getNumChildren(); ++i)
        {
            const auto item = savedGrooves.getChild (i);
            const double stepBeats = ProjectModel::grooveStepBeats (item);
            const auto gridLabel = std::abs (stepBeats - 0.25) < 1.0e-8 ? "1/16"
                                 : std::abs (stepBeats - 0.5) < 1.0e-8 ? "1/8"
                                 : String (stepBeats, 3) + " beats";
            projectGrooves.addItem (500 + i,
                item.getProperty (ids::name, "Groove").toString() + juce::String::fromUTF8 (" · ") + gridLabel,
                ProjectModel::grooveTemplate (item).valid(),
                grooveId == item.getProperty (ids::id).toString());
        }

        juce::PopupMenu m;
        m.addItem (1, "Quantize now");
        m.addItem (5, groove.valid() ? juce::String::fromUTF8 ("Clear active groove · ") + grooveName
                                     : "No active groove",
                   groove.valid());
        m.addItem (6, "Learn groove from selection", selection.size() >= 2);
        m.addSubMenu ("Project groove library", projectGrooves,
                      savedGrooves.getNumChildren() > 0);
        m.addItem (9, "Delete active project groove", grooveId.isNotEmpty());
        m.addItem (3, "Conform pitches to scale", scaleMode > 0);
        m.addItem (8, "Conform pitches to chord track", hasChordTrack());
        m.addSubMenu ("Note length", lengthMenu);
        m.addSeparator();
        m.addItem (7, "Logical transform...");
        m.addSeparator();
        m.addSubMenu ("Strength", strengthMenu);
        m.addSubMenu ("Swing", swingMenu);
        m.addSubMenu ("Humanize", humanMenu);
        m.addSeparator();
        m.addItem (2, "New humanize pattern");   // reroll the deterministic jitter

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
            [safe = juce::Component::SafePointer<PianoRollEditor> (this)] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                auto& o = safe->quantizeOpts;
                if      (r == 1)                 { safe->quantizeSelection (o); return; }
                else if (r == 3)                 { safe->conformToScale(); return; }
                else if (r == 5)
                {
                    safe->groove = {};
                    safe->grooveName.clear();
                    safe->grooveId.clear();
                    safe->repaint();
                    return;
                }
                else if (r == 6)                 { safe->extractGrooveFromSelection(); return; }
                else if (r == 7)                 { safe->showLogicalTransformEditor(); return; }
                else if (r == 8)                 { safe->conformToChordTrack(); return; }
                else if (r == 9)
                {
                    auto item = safe->model.grooves().getChildWithProperty (ids::id,
                                                                            safe->grooveId);
                    if (item.isValid()) safe->model.removeGrooveTemplate (item);
                    safe->groove = {};
                    safe->grooveName.clear();
                    safe->grooveId.clear();
                    safe->repaint();
                    return;
                }
                else if (r == 400)               { safe->quantizeLengths(); return; }
                else if (r == 401)               { safe->setSelectionLength (1.0); return; }
                else if (r == 402)               { safe->setSelectionLength (2.0); return; }
                else if (r == 403)               { safe->setSelectionLength (4.0); return; }
                else if (r == 404)               { safe->setSelectionLength (0.5); return; }
                else if (r == 2)                 o.seed++;
                else if (r >= 100 && r < 200)    o.strength        = (100 - (r - 100) * 25) / 100.0;
                else if (r >= 200 && r < 300)    o.swing           = std::array<double,5>{ 0.0, 0.2, 0.4, 0.55, 0.66 }[(size_t) (r - 200)];
                else if (r >= 300 && r < 400)    o.humanizeSeconds = std::array<double,4>{ 0.0, 0.005, 0.01, 0.02 }[(size_t) (r - 300)];
                else if (r >= 500)
                {
                    const auto item = safe->model.grooves().getChild (r - 500);
                    const auto loaded = ProjectModel::grooveTemplate (item);
                    const double stepBeats = ProjectModel::grooveStepBeats (item);
                    if (! loaded.valid() || stepBeats <= 0.0) return;
                    safe->groove = loaded;
                    safe->grooveName = item.getProperty (ids::name, "Project groove").toString();
                    safe->grooveId = item.getProperty (ids::id).toString();
                    const double divisor = 1.0 / stepBeats;
                    safe->setGridDivisor (divisor);
                    if (safe->onGridDivisorRequested)
                        safe->onGridDivisorRequested (divisor);
                    AccessibilityHandler::postAnnouncement (
                        safe->grooveName + " groove loaded",
                        AccessibilityHandler::AnnouncementPriority::medium);
                }
            });
    }

    midi_transform::NoteFacts PianoRollEditor::logicalFactsForNote (
        const ValueTree& note) const
    {
        const auto owner = ownerClipForNote (note);
        const double step = jmax (1.0e-9, gridStep());
        return {
            (int) note[ids::note],
            jlimit (0, 127, roundToInt ((float) note[ids::velocity] * 127.0f)),
            ProjectModel::getNoteChannel (note),
            model.midiSourceSecondsToSongSeconds (owner, model.noteStartSeconds (note)),
            model.noteLengthSeconds (note) / step,
            model.noteLengthSeconds (note)
        };
    }

    void PianoRollEditor::applyLogicalTransform (midi_transform::Filter filter,
                                                  midi_transform::Action action,
                                                  double amount,
                                                  bool selectionScope)
    {
        filter.normalise();
        Array<ValueTree> candidates;
        if (selectionScope)
            candidates = selection;
        else
            for (auto note : editableNotes()) candidates.add (note);

        Array<ValueTree> matched;
        for (auto& note : candidates)
            if (note.isValid()
                && midi_transform::matches (filter, logicalFactsForNote (note)))
                matched.add (note);

        const auto announce = [] (const String& text)
        {
            AccessibilityHandler::postAnnouncement (
                text, AccessibilityHandler::AnnouncementPriority::medium);
        };

        if (action == midi_transform::Action::selectMatches)
        {
            selection = matched;
            repaint();
            announce (String (matched.size()) + " matching MIDI notes selected");
            return;
        }
        if (matched.isEmpty())
        {
            announce ("No MIDI notes matched the logical filter");
            return;
        }

        static const char* undoNames[] {
            "Select MIDI matches", "Delete MIDI matches", "Transpose MIDI matches",
            "Adjust MIDI velocity", "Set MIDI velocity", "Scale MIDI velocity",
            "Set MIDI note length", "Set MIDI channel", "Quantize MIDI matches",
            "Mirror MIDI pitches", "Reverse MIDI timing" };
        const int actionIndex = jlimit (1, 11, (int) action) - 1;
        model.undo.beginNewTransaction (undoNames[actionIndex]);

        if (action == midi_transform::Action::deleteMatches)
        {
            selection.clearQuick();
            for (auto& note : matched)
                if (note.isValid()) model.removeNote (note);
        }
        else if (action == midi_transform::Action::reverseTiming)
        {
            // Reverse each Source independently. A cross-Source reversal could
            // ask an early clip to hold a negative source time; grouping keeps
            // every result inside the range that Source already occupied.
            StringArray sourceIds;
            std::vector<Array<ValueTree>> groups;
            for (auto& note : matched)
            {
                const auto sourceId = sourceForNote (note)[ids::id].toString();
                int group = sourceIds.indexOf (sourceId);
                if (group < 0)
                {
                    sourceIds.add (sourceId);
                    groups.emplace_back();
                    group = (int) groups.size() - 1;
                }
                groups[(size_t) group].add (note);
            }
            for (auto& group : groups)
            {
                double first = 1.0e12, last = -1.0e12;
                for (auto& note : group)
                {
                    const double start = editorStartForNote (note);
                    first = jmin (first, start);
                    last = jmax (last, start);
                }
                for (auto& note : group)
                {
                    const auto owner = ownerClipForNote (note);
                    const double reversed = midi_transform::reversedStart (
                        editorStartForNote (note), first, last);
                    model.moveNote (note, note[ids::note],
                                    sourceTimeForEditorTime (owner, reversed));
                }
            }
            selection = matched;
        }
        else
        {
            for (auto& note : matched)
            {
                const auto facts = logicalFactsForNote (note);
                const auto changed = midi_transform::applyScalar (
                    action, facts, amount, gridStep());
                switch (action)
                {
                    case midi_transform::Action::transpose:
                    case midi_transform::Action::mirrorPitch:
                        model.moveNote (note, changed.pitch, model.noteStartSeconds (note));
                        break;
                    case midi_transform::Action::addVelocity:
                    case midi_transform::Action::setVelocity:
                    case midi_transform::Action::scaleVelocityPercent:
                        model.setNoteVelocity (note, (float) changed.velocity / 127.0f);
                        break;
                    case midi_transform::Action::setLengthSteps:
                        model.resizeNote (note, changed.lengthSeconds);
                        break;
                    case midi_transform::Action::setChannel:
                        model.setNoteChannel (note, changed.channel);
                        break;
                    case midi_transform::Action::quantizeStarts:
                    {
                        const auto owner = ownerClipForNote (note);
                        const double target = midi_transform::quantizedStart (
                            editorStartForNote (note), gridStep());
                        model.moveNote (note, note[ids::note],
                                        sourceTimeForEditorTime (owner, target));
                        break;
                    }
                    case midi_transform::Action::selectMatches:
                    case midi_transform::Action::deleteMatches:
                    case midi_transform::Action::reverseTiming:
                        break;
                }
            }
            selection = matched;
        }
        foldDirty = true;
        repaint();
        announce (String (matched.size()) + " MIDI notes transformed");
    }

    void PianoRollEditor::showLogicalTransformEditor()
    {
        auto window = std::make_shared<AlertWindow> (
            "MIDI logical transform",
            "Filter the current selection or every editable clip, then apply one action. "
            "Ranges are inclusive; -1 or 0 disables the optional time/length bounds.",
            MessageBoxIconType::NoIcon);
        window->addComboBox ("scope", { "All editable notes", "Current selection only" },
                             "Scope");
        window->getComboBoxComponent ("scope")->setSelectedId (1, dontSendNotification);
        window->addComboBox (
            "action", { "Select matches", "Delete matches", "Transpose (semitones)",
                         "Add velocity", "Set velocity", "Scale velocity (%)",
                         "Set length (grid steps)", "Set MIDI channel", "Quantize starts",
                         "Mirror pitches around note", "Reverse timing" },
            "Action");
        auto* actionBox = window->getComboBoxComponent ("action");
        actionBox->setSelectedId (1, dontSendNotification);

        window->addTextEditor ("pitchLow", "0", "Pitch minimum (0-127)");
        window->addTextEditor ("pitchHigh", "127", "Pitch maximum (0-127)");
        window->addTextEditor ("velLow", "0", "Velocity minimum (0-127)");
        window->addTextEditor ("velHigh", "127", "Velocity maximum (0-127)");
        window->addTextEditor ("channel", "0", "Channel (0 = any, 1-16)");
        window->addTextEditor ("startMin", "-1", "Song start minimum, seconds (-1 = any)");
        window->addTextEditor ("startMax", "-1", "Song start maximum, seconds (-1 = any)");
        window->addTextEditor ("lengthMin", "0", "Length minimum, grid steps (0 = any)");
        window->addTextEditor ("lengthMax", "0", "Length maximum, grid steps (0 = any)");
        window->addTextEditor ("amount", "0", "Action value");

        auto* amountEditor = window->getTextEditor ("amount");
        actionBox->onChange = [actionBox, amountEditor]
        {
            static const char* defaults[] { "0", "0", "12", "10", "100", "110",
                                             "1", "1", "0", "60", "0" };
            static const char* help[] {
                "No value needed", "No value needed", "Signed semitones, e.g. -12 or 7",
                "Signed MIDI velocity change", "MIDI velocity 0-127", "Percentage, e.g. 80 or 120",
                "Length in current grid steps", "MIDI channel 1-16", "Uses the current grid",
                "MIDI pivot note, e.g. 60 for middle C", "No value needed" };
            const int index = jlimit (1, 11, actionBox->getSelectedId()) - 1;
            amountEditor->setText (defaults[index], false);
            amountEditor->setTooltip (help[index]);
        };
        actionBox->onChange();

        window->addButton ("Apply", 1, KeyPress (KeyPress::returnKey));
        window->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
        applyAlertActionRole (*window, "Apply", ActionRole::primary);
        applyAlertActionRole (*window, "Cancel", ActionRole::quiet);
        window->enterModalState (true, ModalCallbackFunction::create (
            [safe = Component::SafePointer<PianoRollEditor> (this), window] (int result)
            {
                if (safe == nullptr || result != 1) return;
                midi_transform::Filter filter;
                filter.pitchLow = window->getTextEditorContents ("pitchLow").getIntValue();
                filter.pitchHigh = window->getTextEditorContents ("pitchHigh").getIntValue();
                filter.velocityLow = window->getTextEditorContents ("velLow").getIntValue();
                filter.velocityHigh = window->getTextEditorContents ("velHigh").getIntValue();
                filter.channel = window->getTextEditorContents ("channel").getIntValue();
                filter.songStartMin = window->getTextEditorContents ("startMin").getDoubleValue();
                filter.songStartMax = window->getTextEditorContents ("startMax").getDoubleValue();
                filter.lengthStepsMin = window->getTextEditorContents ("lengthMin").getDoubleValue();
                filter.lengthStepsMax = window->getTextEditorContents ("lengthMax").getDoubleValue();
                const double amount = window->getTextEditorContents ("amount").getDoubleValue();
                const int actionId = jlimit (
                    1, 11, window->getComboBoxComponent ("action")->getSelectedId());
                safe->applyLogicalTransform (
                    filter, static_cast<midi_transform::Action> (actionId), amount,
                    window->getComboBoxComponent ("scope")->getSelectedId() == 2);
            }), false);
    }

    void PianoRollEditor::selectAll()
    {
        selection.clear();
        for (auto n : editableNotes())
            selection.add (n);
        repaint();
    }

    void PianoRollEditor::deleteSelection()
    {
        if (selection.isEmpty() || ! source().isValid())
            return;
        model.undo.beginNewTransaction ("Delete notes");
        auto removing = selection;
        selection.clear();
        for (auto& n : removing)
            model.removeNote (n);
        repaint();
    }

    void PianoRollEditor::duplicateSelection()
    {
        if (selection.isEmpty() || ! source().isValid())
            return;
        model.undo.beginNewTransaction ("Duplicate notes");

        // Offset the copies by the song-relative editor span, then map every
        // duplicate back into the Source that owns its original.
        double minStart = 1.0e12, maxEnd = -1.0e12;
        for (auto& n : selection)
        {
            const double s = editorStartForNote (n);
            minStart = jmin (minStart, s);
            maxEnd   = jmax (maxEnd, editorEndForNote (n));
        }
        const double step  = gridStep();
        double shift = jmax (step, maxEnd - minStart);
        shift = std::round (shift / step) * step;

        Array<ValueTree> copies;
        for (auto& n : selection)
        {
            const auto owner = ownerClipForNote (n);
            copies.add (model.duplicateNote (
                sourceForNote (n), n,
                sourceTimeForEditorTime (owner, editorStartForNote (n) + shift)));
        }
        selection = copies;
        repaint();
    }

    void PianoRollEditor::nudgeSelection (int timeSteps, int semitones)
    {
        if (selection.isEmpty() || ! source().isValid())
            return;
        model.undo.beginNewTransaction ("Nudge notes");
        const double dt = timeSteps * gridStep();

        // A background clip can legitimately appear at a negative editor
        // coordinate when it starts before the active clip. Clamp the GROUP
        // against each owning Source's zero, not against editor zero, so the
        // notes retain their relative spacing at the boundary.
        double constrainedDt = dt;
        for (const auto& n : selection)
        {
            const auto owner = ownerClipForNote (n);
            constrainedDt = jmax (constrainedDt,
                                  editorTimeForSourceTime (owner, 0.0)
                                    - editorStartForNote (n));
        }
        for (auto& n : selection)
        {
            const auto owner = ownerClipForNote (n);
            model.moveNote (n,
                            jlimit (0, 127, (int) n[ids::note] + semitones),
                            sourceTimeForEditorTime (
                                owner, editorStartForNote (n) + constrainedDt));
        }
        repaint();
    }

    void PianoRollEditor::transposeSelection (int semitones)
    {
        if (selection.isEmpty() || ! source().isValid())
            return;
        model.undo.beginNewTransaction ("Transpose notes");
        for (auto& n : selection)
            model.moveNote (n, jlimit (0, 127, (int) n[ids::note] + semitones),
                            model.noteStartSeconds (n));
        repaint();
    }

    double PianoRollEditor::pasteAnchorSourceTime() const
    {
        if (! clip.isValid())
            return viewStart;
        const double cs  = model.clipStartSeconds (clip);
        const double cl  = model.clipLengthSeconds (clip);
        if (playheadSong >= cs && playheadSong <= cs + cl)
            return model.songSecondsToMidiSourceSeconds (clip, playheadSong);
        return viewStart;
    }

    double PianoRollEditor::pasteAnchorSongTime() const
    {
        return clip.isValid()
            ? model.midiSourceSecondsToSongSeconds (clip, pasteAnchorSourceTime())
            : 0.0;
    }

    void PianoRollEditor::copySelection()
    {
        clipboard.clear();
        clipboardClip = clip;
        clipboardActiveSource = source();
        if (selection.isEmpty())
            return;
        double minStart = 1.0e12;
        for (auto& n : selection)
            minStart = jmin (minStart, editorStartForNote (n));
        const music::TempoMap sourceClock (model.getBpm());
        clipboardOriginQuarter = sourceClock.toQuarters (minStart);
        for (auto& n : selection)
            clipboard.push_back ({ n.createCopy(), sourceForNote (n),
                                   sourceClock.toQuarters (editorStartForNote (n) - minStart),
                                   (double) n[ids::start] });
    }

    void PianoRollEditor::cutSelection()
    {
        copySelection();
        deleteSelection();   // its own "Delete notes" transaction
    }

    void PianoRollEditor::pasteClipboard()          { pasteAt (music::quantizeTime (pasteAnchorSourceTime(), gridStep())); }

    // Paste-in-place: back where the block was copied from, unquantized - the
    // point is an exact round-trip, so nothing is allowed to move it.
    void PianoRollEditor::pasteClipboardInPlace()
    {
        if (clipboard.empty() || ! source().isValid())
            return;
        model.undo.beginNewTransaction ("Paste notes in place");
        Array<ValueTree> pasted;
        for (const auto& cn : clipboard)
        {
            auto destination = source();
            double quarter = clipboardOriginQuarter + cn.offsetQuarter;
            if (clip == clipboardClip && source() == clipboardActiveSource)
            {
                // Restore multiple owners only inside the original edit scope.
                // Never write a hidden or removed layer, even if a linked Source survives.
                bool ownerEditable = false;
                const int count = isMultiClipEditing() ? editClips.size() : jmin (1, editClips.size());
                for (int i = 0; i < count; ++i)
                    ownerEditable = ownerEditable
                        || model.getSourceById (editClips[i][ids::contentRef]) == cn.ownerSource;
                if (! ownerEditable) continue;
                destination = cn.ownerSource;
                quarter = cn.originalQuarter;
            }
            pasted.add (model.duplicateNoteBeats (destination, cn.templateNote, jmax (0.0, quarter)));
        }
        selection = pasted;
        repaint();
    }

    void PianoRollEditor::pasteAt (double anchor)
    {
        if (clipboard.empty() || ! source().isValid())
            return;
        model.undo.beginNewTransaction ("Paste notes");

        Array<ValueTree> pasted;
        const double anchorQuarter = music::TempoMap (model.getBpm()).toQuarters (anchor);
        for (const auto& cn : clipboard)
            pasted.add (model.duplicateNoteBeats (source(), cn.templateNote,
                                                jmax (0.0, anchorQuarter + cn.offsetQuarter)));
        selection = pasted;   // select what we just pasted, ready to nudge
        repaint();
    }

    // ── Generators ───────────────────────────────────────────────────────────────
    void PianoRollEditor::insertGenerated (const std::vector<ClipNote>& gen, const String& undoName)
    {
        if (gen.empty() || ! source().isValid())
            return;
        model.undo.beginNewTransaction (undoName);
        const double anchor = music::quantizeTime (pasteAnchorSourceTime(), gridStep());

        Array<ValueTree> added;
        for (const auto& g : gen)
            added.add (g.templateNote.isValid()
                ? model.duplicateNote (source(), g.templateNote,
                                       jmax (0.0, anchor + g.startOffset))
                : model.addNote (source(), jlimit (0, 127, g.note),
                                 jmax (0.0, anchor + g.startOffset), g.length, g.velocity));
        selection = added;
        repaint();
    }

    void PianoRollEditor::generateChord (int qualityIndex)
    {
        // Maj, Min, Maj7, Min7, Sus2, Sus4, Dim, Aug (semitone intervals).
        static const std::vector<std::vector<int>> qualities {
            {0,4,7}, {0,3,7}, {0,4,7,11}, {0,3,7,10}, {0,2,7}, {0,5,7}, {0,3,6}, {0,4,8} };
        if (qualityIndex < 0 || qualityIndex >= (int) qualities.size())
            return;

        const int root = 60 + scaleRoot;     // chord root near middle C, on the scale root
        const auto ts = model.timeSignatureMap().atQuarter (
            (double) clip.getProperty (ids::start, 0.0));
        const double len = music::secondsPerBar (model.getBpm(), ts);

        std::vector<ClipNote> gen;
        int idx = 0;
        for (int iv : qualities[(size_t) qualityIndex])
            gen.push_back ({ root + iv,
                             genOpts.humanize > 0.0
                                 ? jmax (0.0, music::jitterFor (genOpts.seed, idx++) * genOpts.humanize)
                                 : 0.0,
                             len, 0.85f });
        // Range past one octave doubles the root above - a fuller voicing
        // without changing the chord.
        if (genOpts.octaves >= 3)
            gen.push_back ({ root + 12, 0.0, len, 0.7f });
        insertGenerated (gen, "Insert chord");
    }

    void PianoRollEditor::generateChordFromTrack()
    {
        if (! source().isValid() || ! clip.isValid())
            return;

        const double anchorSong = pasteAnchorSongTime();
        const auto chord = model.chordAtSeconds (anchorSong);
        if (! chord.isValid())
        {
            AccessibilityHandler::postAnnouncement (
                "No chord-track region at the insert position",
                AccessibilityHandler::AnnouncementPriority::medium);
            return;
        }

        const int root = jlimit (0, 11, (int) chord.getProperty (ids::root, 0));
        const auto quality = chord_track::qualityFromId (
            chord.getProperty (ids::quality, "major").toString().toStdString());
        const auto& tones = chord_track::intervals (quality);
        if (tones.empty())
            return;

        const int inversion = jlimit (0, (int) tones.size() - 1,
                                      (int) chord.getProperty (ids::inversion, 0));
        const double anchorSource = music::quantizeTime (pasteAnchorSourceTime(), gridStep());
        const double chordEndSong = model.chordStartSeconds (chord)
                                  + model.chordLengthSeconds (chord);
        const double chordEndSource = model.songSecondsToMidiSourceSeconds (clip, chordEndSong);
        const double length = jmax (gridStep(), chordEndSource - anchorSource);

        // Keep the root close to middle C, then rotate the voicing upward for
        // inversions so pitches never cross or silently change chord identity.
        int rootPitch = 60 + root;
        if (rootPitch > 66) rootPitch -= 12;

        model.undo.beginNewTransaction ("Insert chord-track harmony");
        Array<ValueTree> added;
        for (int i = 0; i < (int) tones.size(); ++i)
        {
            const int toneIndex = (i + inversion) % (int) tones.size();
            const int octave = i + inversion >= (int) tones.size() ? 12 : 0;
            added.add (model.addNote (source(),
                jlimit (0, 127, rootPitch + tones[(size_t) toneIndex] + octave),
                jmax (0.0, anchorSource), length, 0.84f));
        }
        selection = added;
        foldDirty = true;
        repaint();

        const auto symbol = String (chord_track::displayName (root, quality, inversion));
        AccessibilityHandler::postAnnouncement (
            symbol + " inserted from chord track",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void PianoRollEditor::writeSelectionToChordTrack()
    {
        if (selection.size() < 2)
        {
            AccessibilityHandler::postAnnouncement (
                "Select at least two MIDI notes to detect a chord",
                AccessibilityHandler::AnnouncementPriority::medium);
            return;
        }

        std::vector<int> pitches;
        double firstSong = std::numeric_limits<double>::max();
        double lastSong = std::numeric_limits<double>::lowest();
        for (const auto& note : selection)
        {
            if (! note.isValid()) continue;
            const auto owner = ownerClipForNote (note);
            if (! owner.isValid()) continue;
            pitches.push_back ((int) note[ids::note]);
            firstSong = jmin (firstSong, model.midiSourceSecondsToSongSeconds (
                owner, model.noteStartSeconds (note)));
            lastSong = jmax (lastSong, model.midiSourceSecondsToSongSeconds (
                owner, model.noteStartSeconds (note) + model.noteLengthSeconds (note)));
        }

        const auto detected = chord_track::detect (pitches);
        if (! detected.valid || ! std::isfinite (firstSong) || ! std::isfinite (lastSong))
        {
            AccessibilityHandler::postAnnouncement (
                "The selected notes do not form a detectable chord",
                AccessibilityHandler::AnnouncementPriority::medium);
            return;
        }

        const double start = jmax (0.0, firstSong);
        const double length = jmax (gridStep(), lastSong - start);
        model.addChord (start, length, detected.root,
                        chord_track::qualityId (detected.quality));
        repaint();

        const auto symbol = String (chord_track::displayName (
            detected.root, detected.quality, 0));
        AccessibilityHandler::postAnnouncement (
            symbol + " written to chord track, "
                + String (roundToInt (detected.confidence * 100.0)) + " percent match",
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void PianoRollEditor::conformToChordTrack()
    {
        if (! source().isValid() || ! hasChordTrack())
            return;

        Array<ValueTree> candidates;
        if (! selection.isEmpty()) candidates = selection;
        else for (auto note : editableNotes()) candidates.add (note);

        model.undo.beginNewTransaction ("Conform MIDI to chord track");
        Array<ValueTree> affected;
        int skipped = 0;
        for (auto& note : candidates)
        {
            const auto owner = ownerClipForNote (note);
            const double songTime = model.midiSourceSecondsToSongSeconds (
                owner, model.noteStartSeconds (note));
            const auto chord = model.chordAtSeconds (songTime);
            if (! chord.isValid())
            {
                ++skipped;
                continue;
            }

            const int root = (int) chord.getProperty (ids::root, 0);
            const auto quality = chord_track::qualityFromId (
                chord.getProperty (ids::quality, "major").toString().toStdString());
            model.moveNote (note,
                chord_track::nearestPitch ((int) note[ids::note], root, quality),
                model.noteStartSeconds (note));
            affected.add (note);
        }

        if (! affected.isEmpty())
            selection = affected;
        foldDirty = true;
        repaint();
        AccessibilityHandler::postAnnouncement (
            String (affected.size()) + " MIDI notes conformed to the chord track"
                + (skipped > 0 ? ", " + String (skipped) + " outside chord regions skipped"
                               : String()),
            AccessibilityHandler::AnnouncementPriority::medium);
    }

    void PianoRollEditor::generateMelody (int styleIndex)
    {
        const auto degs = music::scaleDegrees (scaleMode);   // in-scale semitone offsets
        if (degs.empty())
            return;

        // A ~2-octave ladder of in-scale tones from the root.
        const int root = 60 + scaleRoot;
        std::vector<int> ladder;
        for (int oct = 0; oct < jlimit (1, 3, genOpts.octaves); ++oct)
            for (int d : degs)
                ladder.push_back (root + oct * 12 + d);
        const int N = (int) ladder.size();
        if (N == 0) return;

        const double step  = gridStep();
        const int    count = genOpts.count > 0 ? genOpts.count : 8;
        // Seeded, so "the same settings give the same melody" holds and "New
        // random pattern" is the one thing that changes it.
        Random rng ((juce::int64) (styleIndex * 911 + (int) genOpts.seed * 7919));

        std::vector<ClipNote> gen;
        for (int i = 0; i < count; ++i)
        {
            int idx;
            switch (styleIndex)
            {
                case 0:  idx = jmin (N - 1, i); break;                 // ascending
                case 1:  idx = jmax (0, N - 1 - i); break;             // descending
                case 3:  idx = jmin (N - 1, i <= count / 2 ? i : count - i); break;   // arch
                default: idx = rng.nextInt (N); break;                 // random walk
            }
            double start = i * step;
            if (genOpts.humanize > 0.0)
                start = jmax (0.0, start + music::jitterFor (genOpts.seed, i) * genOpts.humanize);
            gen.push_back ({ ladder[(size_t) idx], start, step * genOpts.gate,
                             0.78f + rng.nextFloat() * 0.12f });
        }
        insertGenerated (gen, "Generate melody");
    }

    void PianoRollEditor::generateArp (int styleIndex)
    {
        if (! source().isValid())
            return;

        model.undo.beginNewTransaction ("Arpeggiate");

        // A multi-clip selection can contain notes owned by several Sources.
        // Replacing the whole selection into source() moved every background
        // clip's chord into the active clip and deleted the originals. Build an
        // independent arpeggio per Source, using that Source's owning clip for
        // the shared editor-to-source time mapping.
        struct ArpGroup
        {
            ValueTree source;
            ValueTree owner;
            int channel = 1;
            Array<ValueTree> notes;
            double earliestEditorTime = std::numeric_limits<double>::max();
        };
        std::vector<ArpGroup> groups;

        for (const auto& note : selection)
        {
            const auto noteSource = sourceForNote (note);
            if (! noteSource.isValid())
                continue;
            const int channel = ProjectModel::getNoteChannel (note);
            auto group = std::find_if (groups.begin(), groups.end(),
                [&] (const ArpGroup& candidate)
                {
                    return candidate.source == noteSource
                        && candidate.channel == channel;
                });
            if (group == groups.end())
            {
                groups.push_back ({ noteSource, ownerClipForNote (note), channel, {} });
                group = std::prev (groups.end());
            }
            group->notes.add (note);
            group->earliestEditorTime = jmin (
                group->earliestEditorTime, editorStartForNote (note));
        }

        if (groups.empty())
            groups.push_back ({ source(), clip, 1, {}, pasteAnchorSourceTime() });

        const double step  = gridStep();
        const int    count = genOpts.count > 0 ? genOpts.count : 16;
        const int    octs  = jlimit (1, 3, genOpts.octaves);

        Array<ValueTree> added;
        for (auto& group : groups)
        {
            std::vector<int> pitches;
            for (const auto& note : group.notes)
                pitches.push_back ((int) note[ids::note]);
            if (pitches.empty())
                pitches = { 60 + scaleRoot, 64 + scaleRoot, 67 + scaleRoot };
            std::sort (pitches.begin(), pitches.end());
            pitches.erase (std::unique (pitches.begin(), pitches.end()), pitches.end());
            const int pitchCount = (int) pitches.size();

            std::vector<int> order;
            switch (styleIndex)
            {
                case 1: for (int i = pitchCount - 1; i >= 0; --i) order.push_back (i); break;
                case 2: for (int i = 0; i < pitchCount; ++i) order.push_back (i);
                        for (int i = pitchCount - 2; i > 0; --i) order.push_back (i); break;
                case 3: break;   // random (chosen below)
                default: for (int i = 0; i < pitchCount; ++i) order.push_back (i); break;
            }

            const double editorAnchor = music::quantizeTime (
                group.earliestEditorTime, step);
            const double sourceAnchor = group.notes.isEmpty()
                ? editorAnchor
                : sourceTimeForEditorTime (group.owner, editorAnchor);
            for (auto& note : group.notes)
                model.removeNote (note);

            Random rng ((juce::int64) (styleIndex * 131 + pitchCount * 7
                                       + (int) genOpts.seed * 7919));
            for (int i = 0; i < count; ++i)
            {
                const int orderIndex = styleIndex == 3
                    ? rng.nextInt (pitchCount)
                    : order[(size_t) (i % (int) order.size())];
                // Range: each full pass through the chord climbs an octave, then
                // wraps - the classic multi-octave arp.
                const int pass = (i / jmax (1, (int) order.size())) % octs;
                double start = sourceAnchor + i * step;
                if (genOpts.humanize > 0.0)
                    start = jmax (0.0, start
                        + music::jitterFor (genOpts.seed, i) * genOpts.humanize);
                auto generated = model.addNote (group.source,
                    jlimit (0, 127, pitches[(size_t) orderIndex] + pass * 12),
                    jmax (0.0, start), step * genOpts.gate, 0.8f);
                if (group.channel != 1)
                    model.setNoteChannel (generated, group.channel);
                added.add (generated);
            }
        }
        selection = added;
        repaint();
    }

    void PianoRollEditor::showGeneratorMenu (juce::Component* target)
    {
        juce::PopupMenu counts;
        counts.addItem (10, "Default", true, genOpts.count == 0);
        counts.addItem (11, "8 notes",  true, genOpts.count == 8);
        counts.addItem (12, "16 notes", true, genOpts.count == 16);
        counts.addItem (13, "32 notes", true, genOpts.count == 32);

        juce::PopupMenu octs;
        for (int i = 1; i <= 3; ++i)
            octs.addItem (20 + i, juce::String (i) + (i == 1 ? " octave" : " octaves"),
                          true, genOpts.octaves == i);

        juce::PopupMenu gates;
        const int gp[] = { 50, 75, 90, 100 };
        for (int i = 0; i < 4; ++i)
            gates.addItem (30 + i, juce::String (gp[i]) + "%", true,
                           std::abs (genOpts.gate - gp[i] / 100.0) < 0.01);

        juce::PopupMenu human;
        const int hm[] = { 0, 5, 10, 20 };
        for (int i = 0; i < 4; ++i)
            human.addItem (40 + i, hm[i] == 0 ? "Off" : juce::String (hm[i]) + " ms", true,
                           std::abs (genOpts.humanize - hm[i] / 1000.0) < 0.0005);

        juce::PopupMenu m;
        m.addSectionHeader ("Generator options");
        m.addSubMenu ("Length", counts);
        m.addSubMenu ("Range", octs);
        m.addSubMenu ("Gate", gates);
        m.addSubMenu ("Humanize", human);
        m.addSeparator();
        m.addItem (50, "New random pattern");

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
            [safe = juce::Component::SafePointer<PianoRollEditor> (this)] (int r)
            {
                if (safe == nullptr || r <= 0) return;
                auto& o = safe->genOpts;
                if      (r == 10)             o.count = 0;
                else if (r >= 11 && r <= 13)  o.count = 8 << (r - 11);
                else if (r >= 21 && r <= 23)  o.octaves = r - 20;
                else if (r >= 30 && r <= 33)  { const int gp2[] = { 50, 75, 90, 100 }; o.gate = gp2[r - 30] / 100.0; }
                else if (r >= 40 && r <= 43)  { const int hm2[] = { 0, 5, 10, 20 };    o.humanize = hm2[r - 40] / 1000.0; }
                else if (r == 50)             o.seed++;
            });
    }

    void PianoRollEditor::mouseDown (const MouseEvent& e)
    {
        if (! source().isValid())
            return;

        dragAnchor = e.position;
        dragMode = Drag::none;
        lassoRect = {};

        // Top ruler: grab the length handle to resize the clip; otherwise clicks
        // in the ruler do nothing (never draw notes up there).
        if (e.position.y < topRulerH)
        {
            if (overLengthHandle (e.position))
            {
                model.undo.beginNewTransaction ("Resize clip");
                dragMode = Drag::length;
            }
            return;
        }

        if (e.position.x < (float) keysWidth && e.position.y < gridHeight())
        {
            // Clicking the key column previews that pitch.
            if (onPreviewNote) onPreviewNote (noteForY (e.position.y), 0.8f);
            return;
        }

        // CC / controller lane stack at the very bottom.
        if (lanesShown() && e.position.y >= gridHeight() + velLane())
        {
            const int li = ccLaneAtY (e.position.y);
            if (li < 0) return;
            if (e.position.x < (float) keysWidth)   // lane header -> pick / remove controller
            {
                showCcPicker (li);
                return;
            }
            auto lane = model.getOrCreateControllerLane (source(), ccLanes[(size_t) li]);
            if (e.mods.isPopupMenu())
            {
                if (auto pt = ccPointAt (li, e.position); pt.isValid())
                    showCcPointMenu (li, pt);
                return;
            }
            if (tool == Tool::eraser)   // delete a point
            {
                if (auto pt = ccPointAt (li, e.position); pt.isValid())
                {
                    model.undo.beginNewTransaction ("Delete CC point");
                    model.removeAutomationPoint (pt);
                }
                return;
            }
            model.undo.beginNewTransaction ("Edit CC");
            dragMode   = Drag::ccLane;
            dragCcLane = li;
            ccPressOnExistingPoint = false;
            if (auto pt = ccPointAt (li, e.position); pt.isValid())
            {
                dragCcPoint = pt;                                // grab the existing point
                ccPressOnExistingPoint = true;
            }
            else                                                 // draw a new one
                dragCcPoint = model.addAutomationPoint (lane, jmax (0.0, timeForX (e.position.x)),
                                                        ccValueFromY (ccLaneTop (li), e.position.y));
            return;
        }

        // "+ CC" button in the velocity-lane header adds a controller lane.
        if (e.position.y >= gridHeight() && e.position.y < gridHeight() + velLane()
            && e.position.x < (float) keysWidth)
        {
            if (addLaneButton().contains (e.position)) addCcLane();
            return;
        }

        // Velocity lane: drag to set velocities. Starting on a bar edits that
        // note immediately; starting on empty space still arms the drag, so a
        // sweep can begin anywhere and paint across the bars it crosses.
        if (e.position.y >= gridHeight() && e.position.y < gridHeight() + velLane()
            && e.position.x >= (float) keysWidth)
        {
            model.undo.beginNewTransaction ("Velocity");
            dragMode = Drag::velLane;
            lastLanePos = e.position;
            velLaneSwept = false;
            velocityTipPos = e.position;
            lastLaneVelocity = laneVelocityAt (e.position.y);
            if (auto note = noteAtX (e.position.x); note.isValid())
            {
                dragNote = note;
                setVelocityFromLane (note, e.position.y);
            }
            repaint();
            return;
        }

        // Right-click a note opens its context menu (Delete is the first item,
        // so the old right-click-deletes habit costs one extra click rather
        // than disappearing). The eraser tool and double-click still delete
        // outright for anyone who wants the fast path.
        if (e.mods.isPopupMenu())
        {
            if (auto note = noteAt (e.position); note.isValid())
            {
                if (! selection.contains (note))
                {
                    selection.clear();
                    selection.add (note);
                    repaint();
                }
                showNoteMenu (note);
            }
            return;
        }

        // Eraser: delete the note under the cursor and keep erasing while dragging.
        if (tool == Tool::eraser)
        {
            model.undo.beginNewTransaction ("Erase notes");
            dragMode = Drag::erase;
            if (auto note = noteAt (e.position); note.isValid())
            {
                selection.removeFirstMatchingValue (note);
                model.removeNote (note);
                repaint();
            }
            return;
        }

        if (auto note = noteAt (e.position); note.isValid())
        {
            // ⌘-click toggles a note in/out of the selection (no drag).
            if (e.mods.isCommandDown())
            {
                if (selection.contains (note)) selection.removeFirstMatchingValue (note);
                else                           selection.add (note);
                repaint();
                return;
            }

            if (! selection.contains (note))
            {
                // Shift-click ADDS to the selection; a plain click replaces it.
                // (A shift-drag then adjusts velocity across the grown
                // selection, so the two meanings of Shift compose instead of
                // fighting.) With the Select tool a plain press adds too, so a
                // selection can be built without a modifier key; the cross on
                // the note bar, or a press on empty space, clears it.
                if (! e.mods.isShiftDown() && tool != Tool::marquee)
                    selection.clear();
                selection.add (note);
            }

            dragNote      = note;
            dragOrigStart = model.noteStartSeconds (note);
            dragOrigLen   = model.noteLengthSeconds (note);
            dragOrigEditorStart = editorStartForNote (note);
            dragOrigEditorEnd = editorEndForNote (note);
            dragOrigNote  = note[ids::note];

            if (e.mods.isShiftDown())
            {
                model.undo.beginNewTransaction ("Velocity");
                dragOrigVelocities.clear();
                for (auto& selected : selection)
                    dragOrigVelocities.push_back ({ selected, (float) selected[ids::velocity] });
                dragMode = Drag::velocity;
                velocityTipPos = e.position;
                repaint();
            }
            else if (isOnRightEdge (note, e.position))
            {
                model.undo.beginNewTransaction ("Resize note");
                dragMode = Drag::resize;
            }
            else if (isOnLeftEdge (note, e.position))
            {
                model.undo.beginNewTransaction ("Trim note start");
                dragMode = Drag::resizeLeft;
            }
            else
            {
                // Alt at DRAG START duplicates the selection and drags the
                // copies, leaving the originals in place. (Alt mid-drag is
                // still the momentary free-move; holding it from the start
                // gives you both, which is what you would want anyway.)
                if (e.mods.isAltDown())
                {
                    model.undo.beginNewTransaction ("Duplicate notes");
                    Array<ValueTree> copies;
                    for (auto& n : selection)
                    {
                        auto copy = model.duplicateNote (
                            sourceForNote (n), n, model.noteStartSeconds (n));
                        if (n == note)
                            dragNote = copy;
                        copies.add (copy);
                    }
                    selection = copies;
                }
                else
                {
                    model.undo.beginNewTransaction ("Move notes");
                }

                dragMode = Drag::move;
                dragOrigPositions.clear();
                for (auto& n : selection)
                    dragOrigPositions.push_back ({ n, { model.noteStartSeconds (n), n[ids::note] } });
            }
            repaint();
            return;
        }

        // Empty space: marquee tool (or ⌘) lasso-selects; otherwise pencil draws.
        if (tool == Tool::marquee || e.mods.isCommandDown())
        {
            // A press on empty space starts a fresh selection, so it also
            // clears one without dragging.
            if (! selection.isEmpty())
            {
                selection.clear();
                repaint();
            }
            dragMode = Drag::lasso;
            return;
        }

        // Draw a new note on the grid (scale-snapped when a scale is set). FLOOR
        // to the cell under the cursor — a click anywhere in a cell starts the
        // note at that cell, not the nearest gridline (which rounded forward).
        const double t = jmax (0.0, e.mods.isAltDown() ? timeForX (e.position.x)
                                                      : snapped (timeForX (e.position.x), true));
        // A swung cell has a different width from its neighbours. A click must
        // end at the next visible line, not at an unswung duration from its start.
        const double length = snapOn && ! e.mods.isAltDown()
            ? snapped (t + gridStep()) - t : gridStep();
        const int pitch = music::snapToScale (noteForY (e.position.y), scaleRoot, scaleMode);

        // The visual hit test above is the normal path. Also consult the MIDI
        // Source directly so a temporarily hidden/unpainted note can never be
        // duplicated by repeated pencil clicks (the old Dumpster-editor bug).
        if (auto existing = midi_multiclip::findNoteAtSourceStart (
                model, source(), pitch, t); existing.isValid())
        {
            selection.clear();
            selection.add (existing);
            repaint();
            return;
        }

        model.undo.beginNewTransaction ("Draw note");
        dragNote = model.addNote (source(), pitch, t, length, 0.8f);
        dragOrigStart = t;
        dragOrigLen   = model.noteLengthSeconds (dragNote);
        dragOrigEditorStart = t;
        dragOrigEditorEnd = t + dragOrigLen;
        dragMode = Drag::resize;            // keep dragging to stretch it
        selection.clear();
        selection.add (dragNote);
        if (onPreviewNote) onPreviewNote (pitch, 0.8f);
    }

    void PianoRollEditor::selectAdjacentNote (int dir)
    {
        if (! source().isValid()) return;

        juce::Array<juce::ValueTree> orderedNotes;
        for (auto n : editableNotes())
            orderedNotes.add (n);
        if (orderedNotes.isEmpty()) return;

        // Time order, then pitch, so chords read low-to-high rather than in
        // whatever order they happened to be drawn.
        std::sort (orderedNotes.begin(), orderedNotes.end(),
                   [this] (const juce::ValueTree& a, const juce::ValueTree& b)
                   {
                       const double sa = editorStartForNote (a), sb = editorStartForNote (b);
                       if (! juce::approximatelyEqual (sa, sb)) return sa < sb;
                       return (int) a[ids::note] < (int) b[ids::note];
                   });

        int index = selection.size() == 1 ? orderedNotes.indexOf (selection.getFirst()) : -1;
        index = index < 0 ? (dir > 0 ? 0 : orderedNotes.size() - 1)
                          : juce::jlimit (0, orderedNotes.size() - 1, index + dir);

        auto note = orderedNotes[index];
        selection.clearQuick();
        selection.add (note);

        const double start = editorStartForNote (note);
        const int    pitch = (int) note[ids::note];

        // Scroll both axes to it: landing on a note you cannot see is only
        // half an answer.
        const double span = visibleSeconds();
        if (start < viewStart || start > viewStart + span * 0.9)
            setViewStart (juce::jmax (contentStartSeconds(), start - span * 0.25));
        const int rows = visibleNoteRows();
        if (pitch > topNote)                 topNote = pitch;
        else if (pitch <= topNote - rows)    topNote = pitch + rows - 1;
        topNote = juce::jlimit (0, 127, topNote);
        repaint();

        if (onPreviewNote) onPreviewNote (pitch, (float) note[ids::velocity]);

        const auto name = juce::MidiMessage::getMidiNoteName (pitch, true, true, 3);
        juce::AccessibilityHandler::postAnnouncement (
            name + " at " + juce::String (start, 2) + " seconds, velocity "
                 + juce::String (juce::roundToInt (127.0f * (float) note[ids::velocity])),
            juce::AccessibilityHandler::AnnouncementPriority::medium);
    }

    void PianoRollEditor::stepRecordEvent (const juce::MidiMessage& m)
    {
        if (! stepRecordOn || ! source().isValid())
            return;

        if (m.isNoteOn())
        {
            const int channel = juce::jlimit (1, 16, m.getChannel());
            const bool firstKey = stepChord.empty();
            if (! stepChord.press (channel, m.getNoteNumber()))
                return;   // repeated key-down: neither duplicate nor wedge the cursor

            // First key of a group starts a fresh undo step; more keys while
            // any are held join the SAME step (that is what makes a chord land
            // on one step instead of arpeggiating across several).
            if (firstKey)
                model.undo.beginNewTransaction ("Step record");
            auto note = model.addNote (source(), m.getNoteNumber(), stepCursor,
                                       gridStep() * 0.9, m.getFloatVelocity());
            model.setNoteChannel (note, channel);
            repaint();
        }
        else if (m.isNoteOff())
        {
            if (stepChord.release (juce::jlimit (1, 16, m.getChannel()),
                                   m.getNoteNumber()))
            {
                stepCursor += gridStep();   // the group is complete: advance
                repaint();
            }
        }
    }

    void PianoRollEditor::splitAtPlayhead()
    {
        if (! clip.isValid() || playheadSong < 0.0)
            return;

        model.undo.beginNewTransaction ("Split notes");
        juce::Array<ValueTree> targets;
        if (! selection.isEmpty())
            targets = selection;
        else
            for (auto n : editableNotes()) targets.add (n);

        // Both halves end up selected, mirroring the timeline's split-then-
        // select behaviour.
        for (auto& n : targets)
        {
            const auto owner = ownerClipForNote (n);
            const double cs = model.clipStartSeconds (owner);
            const double cl = model.clipLengthSeconds (owner);
            if (playheadSong < cs || playheadSong > cs + cl)
                continue;
            const double t = model.songSecondsToMidiSourceSeconds (owner, playheadSong);
            if (auto right = model.splitNote (n, t); right.isValid())
                if (! selection.contains (right) && selection.contains (n))
                    selection.add (right);
        }
        repaint();
    }

    // ── Note context menu ────────────────────────────────────────────────────
    void PianoRollEditor::showNoteMenu (ValueTree note)
    {
        // Act on the whole selection when the clicked note is part of one -
        // the same rule as the timeline's clip menu, so there is one behaviour
        // to learn across the app.
        const bool multi = selection.size() > 1 && selection.contains (note);
        bool oneSource = true;
        const auto clickedSource = sourceForNote (note);
        if (multi)
            for (const auto& selected : selection)
                oneSource = oneSource && sourceForNote (selected) == clickedSource;
        const juce::String scope = multi ? " (" + juce::String (selection.size()) + " notes)" : juce::String();

        juce::PopupMenu lengths;
        lengths.addItem (10, "1 grid step");
        lengths.addItem (11, "2 steps");
        lengths.addItem (12, "4 steps");
        lengths.addItem (13, "Half a step");

        juce::PopupMenu vels;
        const int vv[] = { 30, 60, 90, 110, 127 };
        const int curVel = toMidiVelocity ((float) note[ids::velocity]);
        for (int i = 0; i < 5; ++i)
            vels.addItem (20 + i, juce::String (vv[i]), true, ! multi && curVel == vv[i]);
        vels.addSeparator();
        vels.addItem (25, multi ? juce::String ("Type a value...")
                                : "Type a value (now " + juce::String (curVel) + ")...");

        // Multi-note shaping only means something with more than one note, so
        // those entries are disabled rather than silently doing nothing.
        juce::PopupMenu shape;
        shape.addItem (30, "Legato (run each into the next)", multi);
        shape.addItem (31, "Velocity ramp up", multi);
        shape.addItem (32, "Velocity ramp down", multi);
        shape.addItem (33, "Even out velocities", multi);
        shape.addItem (34, "Randomise velocities", multi);

        // Probability + ratchets: step-sequencer expression on a normal note.
        // Ticks show the clicked note's current value so the menu doubles as a
        // read-out - you never have to open Properties to find out where it is.
        const double curProb = ProjectModel::getNoteProbability (note);
        const int    curRat  = ProjectModel::getNoteRatchet (note);

        juce::PopupMenu probs;
        const int pv[] = { 100, 90, 75, 50, 25, 10 };
        for (int i = 0; i < 6; ++i)
            probs.addItem (40 + i, juce::String (pv[i]) + "%", true,
                           juce::roundToInt (curProb * 100.0) == pv[i]);

        juce::PopupMenu ratchets;
        for (int i = 1; i <= 6; ++i)
            ratchets.addItem (50 + i, i == 1 ? juce::String ("Off (1)") : juce::String (i) + "x",
                              true, curRat == i);

        const auto curCondition = ProjectModel::getNoteCondition (note);
        const int curCycle = ProjectModel::getNoteConditionCycle (note);
        juce::PopupMenu conditions;
        conditions.addItem (60, "Always", true,
                            curCondition == music::NoteCondition::always);
        conditions.addItem (61, "Fill", true,
                            curCondition == music::NoteCondition::fill);
        conditions.addItem (62, "Not Fill", true,
                            curCondition == music::NoteCondition::notFill);
        conditions.addItem (63, "Previous note fired", true,
                            curCondition == music::NoteCondition::previous);
        conditions.addItem (64, "Previous note did not fire", true,
                            curCondition == music::NoteCondition::notPrevious);
        conditions.addSeparator();
        for (int cycle = 2; cycle <= 8; ++cycle)
            conditions.addItem (65 + cycle, "1 in " + juce::String (cycle) + " passes", true,
                                curCondition == music::NoteCondition::oneIn
                                    && curCycle == cycle);

        juce::PopupMenu m;
        m.addItem (1, "Delete" + scope);
        m.addItem (2, "Duplicate" + scope);
        m.addSeparator();
        m.addSubMenu ("Set length" + scope, lengths);
        m.addSubMenu ("Set velocity" + scope, vels);
        m.addSubMenu ("Shape" + scope, shape);
        m.addSubMenu ("Probability" + scope, probs);
        m.addSubMenu ("Ratchet" + scope, ratchets);
        m.addSubMenu ("Condition" + scope, conditions);

        // Per-note channel: what a multi-timbral instrument splits on, and how
        // one clip can drive several sounds at once.
        const int curChan = ProjectModel::getNoteChannel (note);
        juce::PopupMenu chans;
        for (int ch = 1; ch <= 16; ++ch)
            chans.addItem (80 + ch, juce::String (ch), true, curChan == ch);
        m.addSubMenu ("MIDI channel" + scope, chans);
        const auto zone = ProjectModel::getTrackMpeZone (
            model.trackForClip (ownerClipForNote (note)));
        m.addItem (5, "MPE expression...", zone.enabled);
        m.addItem (4, "Glue same-pitch notes" + scope, multi && oneSource);
        m.addSeparator();
        m.addItem (3, "Properties...");

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
            [safe = juce::Component::SafePointer<PianoRollEditor> (this), note, multi] (int r) mutable
            {
                if (safe == nullptr || r <= 0) return;
                auto& mdl = safe->model;

                auto forEach = [&] (const juce::String& undoName, auto&& fn)
                {
                    mdl.undo.beginNewTransaction (undoName);
                    if (multi) { for (auto& n : safe->selection) if (n.isValid()) fn (n); }
                    else       fn (note);
                    safe->repaint();
                };

                if (r == 1)
                {
                    mdl.undo.beginNewTransaction ("Delete notes");
                    if (multi)
                    {
                        auto sel = safe->selection;
                        safe->selection.clear();
                        for (auto& n : sel) if (n.isValid()) mdl.removeNote (n);
                    }
                    else
                    {
                        safe->selection.removeFirstMatchingValue (note);
                        mdl.removeNote (note);
                    }
                    safe->repaint();
                }
                else if (r == 2) safe->duplicateSelection();
                else if (r == 3) safe->showNoteProperties (note);
                else if (r == 5) safe->showNoteExpressionEditor (note);
                else if (r == 4)
                {
                    mdl.undo.beginNewTransaction ("Glue notes");
                    // Removal listeners prune selection synchronously. Work from
                    // a snapshot so those callbacks cannot mutate the collection
                    // participating in this edit, then keep only surviving notes.
                    const auto notesToGlue = safe->selection;
                    safe->selection.clear();
                    mdl.glueNotes (notesToGlue);
                    for (const auto& n : notesToGlue)
                        if (n.isValid() && n.getParent().isValid())
                            safe->selection.addIfNotAlreadyThere (n);
                    safe->repaint();
                }
                else if (r >= 10 && r <= 13)
                {
                    static const double mult[] = { 1.0, 2.0, 4.0, 0.5 };
                    const double len = safe->gridStep() * mult[r - 10];
                    forEach ("Set note length", [&] (ValueTree& n) { mdl.resizeNote (n, len); });
                }
                else if (r >= 20 && r <= 24)
                {
                    static const int vs[] = { 30, 60, 90, 110, 127 };
                    const float v = (float) vs[r - 20] / 127.0f;
                    forEach ("Set velocity", [&] (ValueTree& n) { mdl.setNoteVelocity (n, v); });
                }
                else if (r == 25)
                {
                    // The prompt acts on the selection; a lone right-clicked
                    // note becomes the selection so it is the one set.
                    if (! multi)
                    {
                        safe->selection.clear();
                        safe->selection.add (note);
                    }
                    safe->askForVelocity();
                }
                else if (r >= 30 && r <= 34) safe->shapeSelection (r);
                else if (r >= 40 && r <= 45)
                {
                    static const double ps[] = { 1.0, 0.9, 0.75, 0.5, 0.25, 0.1 };
                    const double p = ps[r - 40];
                    forEach ("Set note probability", [&] (ValueTree& n) { mdl.setNoteProbability (n, p); });
                }
                else if (r >= 51 && r <= 56)
                {
                    const int count = r - 50;
                    forEach ("Set note ratchet", [&] (ValueTree& n) { mdl.setNoteRatchet (n, count); });
                }
                else if (r >= 60 && r <= 64)
                {
                    static const music::NoteCondition values[] = {
                        music::NoteCondition::always, music::NoteCondition::fill,
                        music::NoteCondition::notFill, music::NoteCondition::previous,
                        music::NoteCondition::notPrevious };
                    const auto condition = values[r - 60];
                    forEach ("Set note condition", [&] (ValueTree& n)
                    {
                        mdl.setNoteCondition (n, condition);
                    });
                }
                else if (r >= 67 && r <= 73)
                {
                    const int cycle = r - 65;
                    forEach ("Set note condition", [&] (ValueTree& n)
                    {
                        mdl.setNoteCondition (n, music::NoteCondition::oneIn, cycle);
                    });
                }
                else if (r >= 81 && r <= 96)
                {
                    const int ch = r - 80;
                    forEach ("Set MIDI channel", [&] (ValueTree& n) { mdl.setNoteChannel (n, ch); });
                }
            });
    }

    // Legato / velocity shaping across the selection. Everything here needs the
    // notes in TIME order, which the selection is not, so it is sorted first.
    void PianoRollEditor::shapeSelection (int action)
    {
        if (selection.size() < 2) return;

        std::vector<ValueTree> ordered;
        for (auto& n : selection)
            if (n.isValid()) ordered.push_back (n);
        std::sort (ordered.begin(), ordered.end(),
                   [this] (const ValueTree& a, const ValueTree& b)
                   { return editorStartForNote (a) < editorStartForNote (b); });

        const int count = (int) ordered.size();
        if (count < 2) return;

        if (action == 30)   // legato
        {
            model.undo.beginNewTransaction ("Legato");
            struct LegatoGroup
            {
                ValueTree source;
                int channel = 1;
                std::vector<ValueTree> notes;
            };
            std::vector<LegatoGroup> groups;
            for (const auto& note : ordered)
            {
                const auto noteSource = sourceForNote (note);
                const int channel = ProjectModel::getNoteChannel (note);
                auto group = std::find_if (groups.begin(), groups.end(),
                    [&] (const LegatoGroup& candidate)
                    {
                        return candidate.source == noteSource
                            && candidate.channel == channel;
                    });
                if (group == groups.end())
                {
                    groups.push_back ({ noteSource, channel, {} });
                    group = std::prev (groups.end());
                }
                group->notes.push_back (note);
            }

            for (auto& group : groups)
            {
                std::vector<music::TimedSpan> spans;
                spans.reserve (group.notes.size());
                for (const auto& note : group.notes)
                    spans.push_back ({ editorStartForNote (note),
                                       editorEndForNote (note) - editorStartForNote (note) });
                music::applyLegato (spans);

                for (size_t i = 0; i < group.notes.size(); ++i)
                {
                    auto& note = group.notes[i];
                    const auto owner = ownerClipForNote (note);
                    const double sourceStart = model.noteStartSeconds (note);
                    const double sourceEnd = sourceTimeForEditorTime (
                        owner, spans[i].start + spans[i].length);
                    model.resizeNote (note, jmax (0.01, sourceEnd - sourceStart));
                }
            }
        }
        else if (action == 31 || action == 32)   // velocity ramp up / down
        {
            model.undo.beginNewTransaction ("Velocity ramp");
            const double from = action == 31 ? 0.25 : 1.0;
            const double to   = action == 31 ? 1.0  : 0.25;
            for (int i = 0; i < count; ++i)
                model.setNoteVelocity (ordered[(size_t) i],
                                       (float) music::rampAt (i, count, from, to));
        }
        else if (action == 33)   // even out (compress toward the mean)
        {
            model.undo.beginNewTransaction ("Even out velocities");
            double mean = 0.0;
            for (auto& n : ordered) mean += (double) (float) n[ids::velocity];
            mean /= (double) count;
            for (auto& n : ordered)
                model.setNoteVelocity (n, (float) music::compressToward ((double) (float) n[ids::velocity],
                                                                        mean, 0.35));
        }
        else if (action == 34)   // randomise, deterministically per press
        {
            model.undo.beginNewTransaction ("Randomise velocities");
            shapeSeed++;   // a different scatter each time you ask for one
            for (int i = 0; i < count; ++i)
            {
                const double v = (double) (float) ordered[(size_t) i][ids::velocity]
                               + music::jitterFor (shapeSeed, i) * 0.2;
                model.setNoteVelocity (ordered[(size_t) i], (float) jlimit (0.05, 1.0, v));
            }
        }

        repaint();
    }

    void PianoRollEditor::showNoteProperties (ValueTree note)
    {
        auto win = std::make_shared<juce::AlertWindow> ("Note properties", juce::String(),
                                                        juce::MessageBoxIconType::NoIcon);
        win->addTextEditor ("pitch", juce::String ((int) note[ids::note]), "Pitch (0-127)");
        win->addTextEditor ("start", juce::String (model.noteStartSeconds (note), 4), "Start (seconds)");
        win->addTextEditor ("len",   juce::String (model.noteLengthSeconds (note), 4), "Length (seconds)");
        win->addTextEditor ("vel",   juce::String ((int) std::lround ((float) note[ids::velocity] * 127.0f)),
                            "Velocity (1-127)");
        win->addTextEditor ("chan",  juce::String (ProjectModel::getNoteChannel (note)),
                            "MIDI channel (1-16)");
        win->addTextEditor ("prob",  juce::String (juce::roundToInt (ProjectModel::getNoteProbability (note) * 100.0)),
                            "Probability (0-100%)");
        win->addTextEditor ("rat",   juce::String (ProjectModel::getNoteRatchet (note)),
                            "Ratchet (1-8)");
        win->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        applyAlertActionRole (*win, "OK", ActionRole::primary);
        applyAlertActionRole (*win, "Cancel", ActionRole::quiet);

        win->enterModalState (true, juce::ModalCallbackFunction::create (
            [this, win, note] (int r) mutable
            {
                if (r != 1 || ! note.isValid()) return;
                model.undo.beginNewTransaction ("Note properties");
                const int pitch = jlimit (0, 127, win->getTextEditorContents ("pitch").getIntValue());
                const double st = jmax (0.0, win->getTextEditorContents ("start").getDoubleValue());
                const double ln = jmax (0.01, win->getTextEditorContents ("len").getDoubleValue());
                const int vel   = jlimit (1, 127, win->getTextEditorContents ("vel").getIntValue());
                model.moveNote (note, pitch, st);
                model.resizeNote (note, ln);
                model.setNoteVelocity (note, (float) vel / 127.0f);
                model.setNoteChannel (note, win->getTextEditorContents ("chan").getIntValue());
                model.setNoteProbability (note, win->getTextEditorContents ("prob").getDoubleValue() / 100.0);
                model.setNoteRatchet (note, win->getTextEditorContents ("rat").getIntValue());
                repaint();
            }), false);
    }

    void PianoRollEditor::showNoteExpressionEditor (ValueTree note)
    {
        const auto zone = ProjectModel::getTrackMpeZone (
            model.trackForClip (ownerClipForNote (note)));
        if (! note.isValid() || ! zone.enabled)
            return;

        auto endpoint = [&] (const juce::String& dimension, bool last, float fallback)
        {
            auto lane = ProjectModel::getNoteExpressionLane (note, dimension);
            if (! lane.isValid() || lane.getNumChildren() == 0) return fallback;
            return (float) lane.getChild (last ? lane.getNumChildren() - 1 : 0)
                .getProperty (ids::value, fallback);
        };
        const auto pitchSemis = [&] (float value)
        {
            return (value - 0.5f) * 2.0f * (float) zone.pitchRange;
        };

        auto win = std::make_shared<juce::AlertWindow> (
            "MPE note expression",
            "Set a start/end gesture for this note. Pitch uses semitones; pressure and timbre use percent.",
            juce::MessageBoxIconType::NoIcon);
        win->addTextEditor ("pitchStart", juce::String (pitchSemis (endpoint ("pitch", false, 0.5f)), 2),
                            "Pitch start (semitones)");
        win->addTextEditor ("pitchEnd", juce::String (pitchSemis (endpoint ("pitch", true, 0.5f)), 2),
                            "Pitch end (semitones)");
        win->addTextEditor ("pressureStart", juce::String (juce::roundToInt (
                                endpoint ("pressure", false, 0.0f) * 100.0f)), "Pressure start (%)");
        win->addTextEditor ("pressureEnd", juce::String (juce::roundToInt (
                                endpoint ("pressure", true, 0.0f) * 100.0f)), "Pressure end (%)");
        win->addTextEditor ("timbreStart", juce::String (juce::roundToInt (
                                endpoint ("timbre", false, 0.5f) * 100.0f)), "Timbre start (%)");
        win->addTextEditor ("timbreEnd", juce::String (juce::roundToInt (
                                endpoint ("timbre", true, 0.5f) * 100.0f)), "Timbre end (%)");
        win->addButton ("Apply", 1, juce::KeyPress (juce::KeyPress::returnKey));
        win->addButton ("Clear", 2);
        win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        applyAlertActionRole (*win, "Apply", ActionRole::primary);
        applyAlertActionRole (*win, "Clear", ActionRole::quietDanger);
        applyAlertActionRole (*win, "Cancel", ActionRole::quiet);
        win->enterModalState (true, juce::ModalCallbackFunction::create (
            [this, win, note, zone] (int result)
            {
                if (result == 0 || ! note.isValid()) return;
                model.undo.beginNewTransaction (result == 2 ? "Clear MPE expression"
                                                            : "Set MPE expression");
                for (const auto& dimension : { juce::String ("pitch"), juce::String ("pressure"),
                                                juce::String ("timbre") })
                    model.clearNoteExpression (note, dimension);
                if (result == 2) { repaint(); return; }

                const double lengthQ = (double) note.getProperty (ids::length, 0.0);
                const auto normPitch = [&] (const juce::String& field)
                {
                    const double semis = juce::jlimit (-(double) zone.pitchRange,
                                                       (double) zone.pitchRange,
                                                       win->getTextEditorContents (field).getDoubleValue());
                    return (float) (0.5 + semis / (2.0 * zone.pitchRange));
                };
                const auto normPercent = [&] (const juce::String& field)
                {
                    return (float) juce::jlimit (0.0, 1.0,
                        win->getTextEditorContents (field).getDoubleValue() / 100.0);
                };
                model.addNoteExpressionPoint (note, "pitch", 0.0, normPitch ("pitchStart"));
                model.addNoteExpressionPoint (note, "pitch", lengthQ, normPitch ("pitchEnd"));
                model.addNoteExpressionPoint (note, "pressure", 0.0, normPercent ("pressureStart"));
                model.addNoteExpressionPoint (note, "pressure", lengthQ, normPercent ("pressureEnd"));
                model.addNoteExpressionPoint (note, "timbre", 0.0, normPercent ("timbreStart"));
                model.addNoteExpressionPoint (note, "timbre", lengthQ, normPercent ("timbreEnd"));
                repaint();
            }), false);
    }

    void PianoRollEditor::mouseDrag (const MouseEvent& e)
    {
        const double dt = (double) (e.position.x - dragAnchor.x) / pxPerSecond;
        const bool freeTime = e.mods.isAltDown() || ! snapOn;
        const auto constrainedTime = [this, freeTime] (double t, double lower, double upper)
        {
            t = jlimit (lower, upper, t);
            if (freeTime) return t;
            auto result = snapped (t);
            // Choose a valid grid line before applying source/duration limits.
            // Clamping a snapped end directly to start + minimum duration would
            // leave a tiny off-grid note when dragging past its opposite edge.
            if (result < lower) result = snapped (snapped (lower, true) + gridStep());
            if (result > upper) result = snapped (upper, true);
            return jlimit (lower, upper, result);
        };

        // Length handle: set the clip's length to the (grid-snapped) drag time,
        // measured from the clip's start; keep at least one grid step.
        if (dragMode == Drag::length)
        {
            const double winStart = model.clipOffsetSeconds (clip);
            const double step = jmax (1.0e-3, gridStep());
            const double end  = std::round (timeForX (e.position.x) / step) * step;
            const double len  = jmax (step, end - winStart);
            model.setMidiClipSourceLengthSeconds (clip, len, &model.undo);
            repaint();
            return;
        }

        switch (dragMode)
        {
            case Drag::move:
            {
                double moved = ! freeTime
                    ? snapped (dragOrigEditorStart + dt) - dragOrigEditorStart
                    : dt;
                const int dNote = noteForY (e.position.y) - dragOrigNote;

                // Preserve the block when it reaches a Source boundary. The
                // boundary has a different editor coordinate for every owner.
                for (const auto& [n, orig] : dragOrigPositions)
                {
                    const auto owner = ownerClipForNote (n);
                    moved = jmax (moved,
                                  editorTimeForSourceTime (owner, 0.0)
                                    - editorTimeForSourceTime (owner, orig.first));
                }

                for (auto& [n, orig] : dragOrigPositions)
                {
                    const auto owner = ownerClipForNote (n);
                    const double originalEditor = editorTimeForSourceTime (owner, orig.first);
                    model.moveNote (n,
                                    jlimit (0, 127, orig.second + dNote),
                                    sourceTimeForEditorTime (
                                        owner, originalEditor + moved));
                }
                break;
            }

            case Drag::resize:
            {
                const auto owner = ownerClipForNote (dragNote);
                const double minimumEnd = editorTimeForSourceTime (owner, dragOrigStart + 0.01);
                const double sourceEnd = sourceTimeForEditorTime (
                    owner, constrainedTime (dragOrigEditorEnd + dt, minimumEnd,
                                             std::numeric_limits<double>::max()));
                model.resizeNote (dragNote, jmax (0.01, sourceEnd - dragOrigStart));
                break;
            }

            case Drag::resizeLeft:
            {
                // Trimming the START keeps the END where it is: move the start
                // and shorten by the same amount. Clamped so the start can
                // never cross its own end (which would invert the note).
                const auto owner = ownerClipForNote (dragNote);
                const double ownerStart = editorTimeForSourceTime (owner, 0.0);
                const double maximumStart = jmax (ownerStart, editorTimeForSourceTime (
                    owner, dragOrigStart + dragOrigLen - 0.01));
                const double newEditorStart = constrainedTime (
                    dragOrigEditorStart + dt, ownerStart, maximumStart);
                const double newStart = sourceTimeForEditorTime (owner, newEditorStart);
                const double end = dragOrigStart + dragOrigLen;
                model.moveNote (dragNote, dragNote[ids::note], newStart);
                model.resizeNote (dragNote, end - newStart);
                break;
            }

            case Drag::velocity:
            {
                const float dv = (dragAnchor.y - e.position.y) / 120.0f;
                // Apply the same delta to every selected note without flattening
                // their original dynamics to the velocity of the clicked note.
                for (auto& [note, originalVelocity] : dragOrigVelocities)
                    model.setNoteVelocity (note, jmax (quietestVelocity, originalVelocity + dv));
                velocityTipPos = e.position;
                repaint();
                break;
            }

            case Drag::lasso:
            {
                lassoRect = Rectangle<float>::leftTopRightBottom (
                    jmin (dragAnchor.x, e.position.x), jmin (dragAnchor.y, e.position.y),
                    jmax (dragAnchor.x, e.position.x), jmax (dragAnchor.y, e.position.y));
                selection.clear();
                for (auto n : editableNotes())
                    if (lassoRect.intersects (noteBounds (n)))
                        selection.add (n);
                repaint();
                break;
            }

            case Drag::velLane:
            {
                // Line-draw: every note bar swept over since the LAST mouse
                // event gets the velocity where the sweep crossed it, so a fast
                // diagonal drag paints a clean ramp instead of only touching
                // the notes that happened to receive a mouse event.
                const float x0 = lastLanePos.x, y0 = lastLanePos.y;
                const float x1 = e.position.x,  y1 = e.position.y;
                const float lo = jmin (x0, x1), hi = jmax (x0, x1);
                if (std::abs (x1 - dragAnchor.x) > 4.0f)
                    velLaneSwept = true;
                for (auto n : editableNotes())
                {
                    const float bx = xForTime (editorStartForNote (n));
                    if (bx < lo || bx > hi) continue;
                    if (n != dragNote)
                        velLaneSwept = true;
                    const float t = std::abs (x1 - x0) > 0.5f
                                        ? jlimit (0.0f, 1.0f, (bx - x0) / (x1 - x0)) : 1.0f;
                    setVelocityFromLane (n, y0 + (y1 - y0) * t);
                }
                // A pure vertical drag has a degenerate sweep; the grabbed note
                // still follows the cursor directly until the pointer sweeps
                // horizontally onto other notes.
                if (dragNote.isValid() && ! velLaneSwept)
                    setVelocityFromLane (dragNote, e.position.y);
                lastLanePos = e.position;
                velocityTipPos = e.position;
                lastLaneVelocity = laneVelocityAt (e.position.y);
                repaint();
                break;
            }

            case Drag::ccLane:
                if (dragCcPoint.isValid() && dragCcLane >= 0)
                {
                    const double step = e.mods.isAltDown() ? 0.0 : snapStep();   // Alt = free
                    const double t = step > 0.0 ? music::quantizeTime (timeForX (e.position.x), step)
                                                : timeForX (e.position.x);
                    model.moveAutomationPoint (dragCcPoint, jmax (0.0, t),
                                               ccValueFromY (ccLaneTop (dragCcLane), e.position.y));
                    repaint();
                }
                break;

            case Drag::erase:   // sweep-delete notes the cursor passes over
                if (auto note = noteAt (e.position); note.isValid())
                {
                    selection.removeFirstMatchingValue (note);
                    model.removeNote (note);
                    repaint();
                }
                break;

            case Drag::none:
            case Drag::draw:
            case Drag::length:   // handled before the switch
            default:
                break;
        }
    }

    void PianoRollEditor::mouseUp (const MouseEvent& e)
    {
        // A press on a controller point that did not move it opens the
        // point's menu (curve shape, delete): what a right-click on it does.
        if (dragMode == Drag::ccLane && ccPressOnExistingPoint && dragCcPoint.isValid()
            && ! e.mouseWasDraggedSinceMouseDown())
            showCcPointMenu (dragCcLane, dragCcPoint);
        ccPressOnExistingPoint = false;

        dragMode = Drag::none;
        dragNote = ValueTree();
        dragOrigVelocities.clear();
        lastLaneVelocity = -1.0f;
        dragCcPoint = ValueTree();
        dragCcLane = -1;
        lassoRect = {};
        // Edits made during the gesture were kept out of the fold list (it is
        // frozen mid-drag); refresh it now the gesture is over.
        foldDirty = true;
        repaint();
    }

    void PianoRollEditor::mouseMove (const MouseEvent& e)
    {
        const bool over = overLengthHandle (e.position);
        if (over != hoverLenHandle)
        {
            hoverLenHandle = over;
            repaint();
        }

        // Either end of a note resizes it, so both show the resize cursor -
        // without it the left edge is undiscoverable.
        bool onEdge = over;
        if (! onEdge)
            if (auto n = noteAt (e.position); n.isValid())
                onEdge = isOnRightEdge (n, e.position) || isOnLeftEdge (n, e.position);

        setMouseCursor (onEdge ? MouseCursor::LeftRightResizeCursor
                               : MouseCursor::NormalCursor);
    }

    void PianoRollEditor::mouseDoubleClick (const MouseEvent& e)
    {
        if (auto note = noteAt (e.position); note.isValid())
        {
            model.undo.beginNewTransaction ("Delete note");
            selection.removeFirstMatchingValue (note);
            model.removeNote (note);
        }
    }

    void PianoRollEditor::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& wheel)
    {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            // Ctrl/Cmd + wheel → zoom time around the cursor.
            const double anchorTime = timeForX (e.position.x);
            pxPerSecond = jlimit (40.0f, 800.0f, pxPerSecond * (1.0f + wheel.deltaY * 1.5f));
            viewStart = jmax (contentStartSeconds(),
                              anchorTime - (double) (e.position.x - keysWidth) / pxPerSecond);
        }
        else if (e.mods.isShiftDown() || (wheel.deltaX != 0.0f && wheel.deltaY == 0.0f))
        {
            // Shift + wheel (or a horizontal trackpad swipe) → pan time.
            const float d = wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
            viewStart = jmax (contentStartSeconds(),
                              viewStart - (double) d * 400.0 / pxPerSecond);
        }
        else
        {
            // Plain wheel → scroll pitch up/down (the DAW default).
            const int lo = jlimit (0, 127, visibleNoteRows() - 1);
            topNote = jlimit (lo, 127, topNote + (int) std::round (wheel.deltaY * 4.0f));
        }
        repaint();
        if (onViewChanged) onViewChanged();
    }

    void PianoRollEditor::zoomTime (float factor)
    {
        const float centreX = (float) keysWidth + (float) (getWidth() - keysWidth) * 0.5f;
        const double anchorTime = timeForX (centreX);
        pxPerSecond = jlimit (40.0f, 800.0f, pxPerSecond * factor);
        viewStart = jmax (contentStartSeconds(),
                          anchorTime - (double) (centreX - (float) keysWidth) / pxPerSecond);
        repaint();
        if (onViewChanged) onViewChanged();
    }

    // ── Paint ───────────────────────────────────────────────────────────────────
    void PianoRollEditor::paint (Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());
        if (! clip.isValid() || ! source().isValid())
        {
            paintEmptyState (g, getLocalBounds().reduced (20), EmptyStateIcon::notes,
                             "No MIDI clip open",
                             "Draw a clip on a MIDI track with the Pen tool, or select a clip "
                             "and press Edit, to edit its notes here.");
            return;
        }

        // The fold list rebuilds lazily and never mid-drag - rows shifting
        // under a vertical drag would move the ground under the edit.
        if (foldDirty && dragMode == Drag::none)
            rebuildFoldPitches();

        const float gh   = gridHeight();
        const int   rows = (int) std::ceil (gh / noteHeight) + 1;

        // The grid (rows, keys, gridlines, notes) is clipped above the velocity
        // lane so nothing bleeds into it.
        {
            Graphics::ScopedSaveState clipState (g);
            // Grid content sits BELOW the top length ruler.
            g.reduceClipRegion (Rectangle<int> (0, (int) topRulerH, getWidth(), (int) (gh - topRulerH)));

            // Pitch rows + key column.
            const int foldBase = folded() ? foldOffset() : 0;
            for (int r = 0; r < rows; ++r)
            {
                int note;
                if (folded())
                {
                    const int row = foldBase + r;
                    if (row >= (int) foldPitches.size())
                        break;
                    note = foldPitches[(size_t) row];
                }
                else
                {
                    note = topNote - r;
                }
                if (note < 0 || note > 127)
                    continue;
                const float y = yForNote (note);
                const int degree = note % 12;
                const bool black = degree == 1 || degree == 3 || degree == 6
                                || degree == 8 || degree == 10;

                // Row background: black-key rows darker; alternating octaves get
                // a subtly different tint so the pitch space has landmarks;
                // out-of-scale rows are clearly shadowed so the playable scale
                // reads at a glance.
                const bool inScale = music::isInScale (note, scaleRoot, scaleMode);
                const bool evenOct = ((note / 12) & 1) == 0;
                auto row = Rectangle<float> ((float) keysWidth, y,
                                             (float) getWidth() - keysWidth, noteHeight);
                g.setColour (black ? c::bg.darker (0.25f)
                                   : c::bg.brighter (evenOct ? 0.02f : 0.05f));
                g.fillRect (row);
                if (! inScale)
                {
                    g.setColour (Colours::black.withAlpha (0.5f));
                    g.fillRect (row);
                }
                g.setColour (c::lineSoft);
                g.drawHorizontalLine ((int) y, (float) keysWidth, (float) getWidth());

                // Key — out-of-scale keys are dimmed to mirror the grid shadow.
                auto key = Rectangle<float> (0.0f, y, (float) keysWidth, noteHeight);
                Colour keyCol = black ? Colour (0xff20232f) : Colour (0xffd8dce8);
                if (! inScale)
                    keyCol = keyCol.withMultipliedBrightness (black ? 0.65f : 0.45f);
                g.setColour (keyCol);
                g.fillRect (key.reduced (0.0f, 0.5f));
                if (degree == 0 || folded())
                {
                    g.setColour (black ? c::dim : Colour (0xff394056));
                    g.setFont (theme::type::meta());
                    g.drawText (String (music::noteName (note)) + String (music::octaveOf (note)),
                                key.reduced (4.0f, 0.0f), Justification::centredLeft);
                }
            }

            // Crisp hairline between the key column and the grid.
            g.setColour (c::line);
            g.drawVerticalLine (keysWidth, 0.0f, gh);

            // Beat/grid lines (from project bpm) — three weights: the bar "1"
            // reads strongest, then beats, then subdivisions.
            const double step = gridStep();
            const auto ts = model.timeSignatureMap().atQuarter (
                (double) clip.getProperty (ids::start, 0.0));
            const double beat = music::secondsPerBeat (model.getBpm(), ts);
            const double bar  = music::secondsPerBar (model.getBpm(), ts);
            const double visibleEnd = viewStart + (double) (getWidth() - keysWidth) / pxPerSecond;
            // Slot-indexed rather than time-stepped, because a swung grid's
            // lines are unevenly spaced - the shuffled off-beats have to be
            // drawn where notes will actually land, or the grid would lie.
            // Bar/beat weight is judged from the slot's STRAIGHT position, so
            // the downbeat stays the downbeat however hard the swing pushes.
            for (double slot = std::floor (viewStart / step) - 1.0; ; slot += 1.0)
            {
                const double straight = slot * step;
                const double t = music::swungSlotTime (slot, step, gridSwing);
                if (straight >= visibleEnd) break;

                const float x = xForTime (t);
                if (x < (float) keysWidth) continue;
                const bool isBar  = bar > 0.0 && std::abs (std::remainder (straight, bar)) < step * 0.25;
                const bool isBeat = std::abs (std::remainder (straight, beat)) < step * 0.25;
                g.setColour (isBar ? c::text.withAlpha (0.18f) : isBeat ? c::line : c::lineSoft);
                g.drawVerticalLine ((int) x, 0.0f, gh);
            }

            // Clip window shading: the part of the active Source the clip
            // doesn't play. In multi mode the other clips have different
            // windows, so one global shadow would falsely dim editable notes.
            const double winStart = model.clipOffsetSeconds (clip);
            const double winEnd   = winStart + model.midiClipSourceLengthSeconds (clip);
            if (! isMultiClipEditing())
            {
                g.setColour (Colours::black.withAlpha (0.35f));
                if (xForTime (winStart) > (float) keysWidth)
                    g.fillRect ((float) keysWidth, 0.0f, xForTime (winStart) - keysWidth, gh);
                if (xForTime (winEnd) < (float) getWidth())
                    g.fillRect (xForTime (winEnd), 0.0f,
                                (float) getWidth() - xForTime (winEnd), gh);
            }

            // Ghost notes: other MIDI clips' notes that fall inside this
            // clip's song-time window, drawn faintly UNDER the real notes.
            // Context only - not selectable, not editable.
            if (ghostsOn && clip.isValid())
            {
                double contextStart = model.clipStartSeconds (clip);
                double contextEnd = contextStart + model.clipLengthSeconds (clip);
                if (isMultiClipEditing())
                    for (const auto& editable : editClips)
                    {
                        const double start = model.clipStartSeconds (editable);
                        contextStart = jmin (contextStart, start);
                        contextEnd = jmax (contextEnd,
                                           start + model.clipLengthSeconds (editable));
                    }
                g.setColour (c::text.withAlpha (0.14f));

                for (const auto track : model.tracks())
                    for (const auto other : track.getChildWithName (ids::Clips))
                    {
                        if (other == clip) continue;
                        auto osrc = model.getSourceById (other[ids::contentRef]);
                        if (! osrc.isValid() || osrc[ids::type].toString() != "midi")
                            continue;
                        // Skip clones of the edited Source: their notes would
                        // draw exactly on top of the real ones.
                        if (other[ids::contentRef] == clip[ids::contentRef])
                            continue;
                        if (isMultiClipEditing())
                        {
                            bool editableSource = false;
                            for (const auto& editable : editClips)
                                editableSource = editableSource
                                    || editable[ids::contentRef] == other[ids::contentRef];
                            if (editableSource)
                                continue;
                        }

                        const double ocs  = model.clipStartSeconds (other);
                        const double ocl  = model.clipLengthSeconds (other);
                        // Song-time overlap or nothing to show.
                        if (ocs >= contextEnd || ocs + ocl <= contextStart) continue;

                        for (const auto n : ProjectModel::getNotes (osrc))
                        {
                            const double noteQ = (double) n.getProperty (ids::start, 0.0);
                            const double offQ = (double) other.getProperty (ids::contentOffset, 0.0);
                            const double lenQ = (double) other.getProperty (ids::length, 0.0);
                            if (noteQ < offQ || noteQ >= offQ + lenQ) continue;
                            const double songQ = (double) other.getProperty (ids::start, 0.0)
                                               + noteQ - offQ;
                            const double song = model.beatsToSeconds (songQ);
                            if (song < contextStart || song >= contextEnd) continue;

                            const int pitch = (int) n[ids::note];
                            // In fold mode a ghost on an unlisted pitch has no
                            // honest row to sit on - drawing it on the nearest
                            // row would lie about its pitch, so skip it.
                            if (folded()
                                && std::find (foldPitches.begin(), foldPitches.end(), pitch)
                                       == foldPitches.end())
                                continue;

                            const double songEnd = model.beatsToSeconds (
                                songQ + (double) n.getProperty (ids::length, 0.0));
                            const double srcT = model.songSecondsToMidiSourceSeconds (clip, song);
                            const double srcEnd = model.songSecondsToMidiSourceSeconds (clip, songEnd);
                            const float x = xForTime (srcT);
                            const float w = jmax (3.0f, (float) ((srcEnd - srcT) * pxPerSecond));
                            g.fillRoundedRectangle (x, yForNote (pitch) + 2.0f, w, noteHeight - 5.0f, 2.0f);
                        }
                    }
            }

            // Notes from every editable clip share one song-relative canvas.
            // The active clip keeps the keys colour; background clips get a
            // stable per-owner tint and left spine. Selection still wins.
            for (auto note : editableNotes())
            {
                const auto r = noteBounds (note);
                if (r.getRight() < (float) keysWidth || r.getX() > (float) getWidth())
                    continue;

                const float vel  = note[ids::velocity];
                const bool  sel  = selection.contains (note);
                const bool activeOwner = noteBelongsToActiveClip (note);
                const auto owner = ownerClipForNote (note);
                const int ownerIndex = jmax (0, editClips.indexOf (owner));
                const Colour ownerColour = activeOwner
                    ? c::tKeys : theme::trackDefaultColour (ownerIndex + 2);
                // Pitch-class hue: all Cs share a colour, all Gs another - the
                // twelve classes spread around the wheel.
                const Colour base = sel ? c::accent
                                  : colourByChannel
                                        ? Colour::fromHSV ((float) ((ProjectModel::getNoteChannel (note) - 1) % 16) / 16.0f,
                                                           0.55f, 0.88f, 1.0f)
                                  : colourByPitch
                                        ? Colour::fromHSV ((float) ((int) note[ids::note] % 12) / 12.0f,
                                                           0.52f, 0.86f, 1.0f)
                                        : ownerColour;

                if (theme::chrome::glossy())
                {
                    // Gel note: keys-tint gradient (lifted top, dark bottom) + a
                    // top sheen and soft drop shadow.
                    g.setColour (c::shadow);
                    g.fillRoundedRectangle (r.translated (0.0f, 1.0f), 4.0f);
                    g.setGradientFill ({ base.interpolatedWith (Colours::white, 0.16f), r.getX(), r.getY(),
                                         base.interpolatedWith (Colours::black, 0.28f), r.getX(), r.getBottom(), false });
                    g.fillRoundedRectangle (r, 4.0f);
                    g.setColour (Colours::white.withAlpha (0.30f));
                    g.fillRoundedRectangle (r.withHeight (jmax (2.0f, r.getHeight() * 0.5f)).reduced (1.0f, 0.8f), 3.0f);
                    g.setColour (sel ? c::accent.brighter (0.3f) : base.darker (0.4f));
                    g.drawRoundedRectangle (r, 4.0f, sel ? 1.8f : 1.0f);
                }

                else
                {
                    g.setColour (c::shadowSm);
                    g.fillRoundedRectangle (r.translated (0.0f, 1.0f), theme::radius::sm);
                    const auto noteColour = base.withAlpha (0.45f + 0.55f * vel);
                    g.setGradientFill ({ noteColour.brighter (0.10f), r.getX(), r.getY(),
                                         noteColour.darker (0.12f), r.getX(), r.getBottom(), false });
                    g.fillRoundedRectangle (r, 3.0f);
                    g.setColour (juce::Colours::white.withAlpha (sel ? 0.18f : 0.08f));
                    g.fillRoundedRectangle (r.withHeight (2.0f).reduced (1.5f, 0.0f), 1.0f);
                    // A darker stroke defines each note against neighbours; the
                    // selection wears a clear light outline instead.
                    g.setColour (sel ? c::accent2 : base.darker (0.45f).withAlpha (0.9f));
                    g.drawRoundedRectangle (r, 3.0f, sel ? 1.8f : 1.0f);
                }

                // A selected note shows where to take hold of it: a grip at
                // each end that resizes, the middle moves.
                if (sel && r.getWidth() >= 16.0f && r.getHeight() >= 10.0f)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.85f));
                    const float gripH = jmin (r.getHeight() - 6.0f, 12.0f);
                    const auto grip = [&] (float x)
                    {
                        g.fillRoundedRectangle (x, r.getCentreY() - gripH * 0.5f, 2.0f, gripH, 1.0f);
                    };
                    grip (r.getRight() - 4.5f);
                    if (leftEdgeZone (r.getWidth()) > 0.0f)
                        grip (r.getX() + 2.5f);
                }

                if (! activeOwner && ! sel)
                {
                    g.setColour (ownerColour.brighter (0.24f));
                    g.fillRoundedRectangle (r.getX() + 1.0f, r.getY() + 1.0f,
                                             2.0f, jmax (1.0f, r.getHeight() - 2.0f), 1.0f);
                }

                // Probability + ratchet markings. Both read at a glance without
                // opening a menu: a sub-100% note keeps only the left `p`
                // fraction lit (so the lit width IS the odds), and a ratcheted
                // note is divided into its retriggers.
                const double prob = ProjectModel::getNoteProbability (note);
                if (prob < 1.0 && r.getWidth() > 2.0f)
                {
                    auto dim = r.reduced (1.0f);
                    dim = dim.withTrimmedLeft ((float) (dim.getWidth() * prob));
                    g.setColour (c::bg.withAlpha (0.62f));
                    g.fillRect (dim);
                }

                const int ratchet = ProjectModel::getNoteRatchet (note);
                if (ratchet > 1 && r.getWidth() > 6.0f)
                {
                    g.setColour (c::bg.withAlpha (0.75f));
                    for (int d = 1; d < ratchet; ++d)
                    {
                        const float dx = r.getX() + r.getWidth() * (float) d / (float) ratchet;
                        g.fillRect (dx - 0.5f, r.getY() + 1.0f, 1.0f, r.getHeight() - 2.0f);
                    }
                }

                // A compact condition badge stays readable even on dense drum
                // parts: F / !F / P / !P / 1:N mirrors the menu terminology.
                juce::String conditionBadge;
                switch (ProjectModel::getNoteCondition (note))
                {
                    case music::NoteCondition::fill:        conditionBadge = "F"; break;
                    case music::NoteCondition::notFill:     conditionBadge = "!F"; break;
                    case music::NoteCondition::previous:    conditionBadge = "P"; break;
                    case music::NoteCondition::notPrevious: conditionBadge = "!P"; break;
                    case music::NoteCondition::oneIn:
                        conditionBadge = "1:" + juce::String (ProjectModel::getNoteConditionCycle (note));
                        break;
                    case music::NoteCondition::always: break;
                }
                if (conditionBadge.isNotEmpty() && r.getWidth() >= 15.0f)
                {
                    const float badgeW = juce::jmin (r.getWidth() - 2.0f,
                                                     conditionBadge.length() > 2 ? 19.0f : 13.0f);
                    auto badge = juce::Rectangle<float> (r.getRight() - badgeW - 1.0f,
                        r.getY() + 1.0f, badgeW, juce::jmin (10.0f, r.getHeight() - 2.0f));
                    g.setColour (c::bg.withAlpha (0.78f));
                    g.fillRoundedRectangle (badge, 2.0f);
                    g.setColour (c::text.withAlpha (0.95f));
                    g.setFont (juce::FontOptions (7.5f, juce::Font::bold));
                    g.drawFittedText (conditionBadge, badge.toNearestInt(),
                                      juce::Justification::centred, 1);
                }

                // Note-local MPE curves are drawn inside the note itself: cyan
                // pitch, amber pressure, green timbre. Their shared horizontal
                // scale makes the gesture readable without opening a lane.
                static const juce::String dimensions[] { "pitch", "pressure", "timbre" };
                static const Colour colours[] { Colour (0xff6fe7ff), Colour (0xffffb45b),
                                                 Colour (0xff73e6a5) };
                const double lengthQ = juce::jmax (
                    1.0e-9, (double) note.getProperty (ids::length, 0.0));
                for (int d = 0; d < 3; ++d)
                {
                    const auto expression = ProjectModel::getNoteExpressionLane (note, dimensions[d]);
                    if (! expression.isValid() || expression.getNumChildren() == 0)
                        continue;
                    juce::Path path;
                    bool first = true;
                    for (const auto point : expression)
                    {
                        const float px = r.getX() + r.getWidth() * (float) juce::jlimit (
                            0.0, 1.0, (double) point.getProperty (ids::time, 0.0) / lengthQ);
                        const float value = juce::jlimit (0.0f, 1.0f,
                            (float) point.getProperty (ids::value, 0.0f));
                        const float bandTop = r.getY() + 1.0f + (float) d * r.getHeight() / 3.0f;
                        const float bandH = r.getHeight() / 3.0f - 1.0f;
                        const float py = bandTop + (1.0f - value) * juce::jmax (1.0f, bandH);
                        if (first) { path.startNewSubPath (px, py); first = false; }
                        else       path.lineTo (px, py);
                    }
                    g.setColour (colours[d].withAlpha (sel ? 0.95f : 0.78f));
                    g.strokePath (path, juce::PathStrokeType (1.15f));
                }
            }

            if (! lassoRect.isEmpty())
            {
                g.setColour (c::accent.withAlpha (0.15f));
                g.fillRect (lassoRect);
                g.setColour (c::accent2);
                g.drawRect (lassoRect, 1.0f);
            }
        }

        // ── Clip-length ruler (top strip) ─────────────────────────────────────
        // Bar numbers + a highlighted span for the clip's length, ending in a
        // draggable handle. Drag it to make the clip longer/shorter (snapped to
        // the selected grid) — the audible/loop window follows.
        {
            const double winStart = model.clipOffsetSeconds (clip);
            const auto ts = model.timeSignatureMap().atQuarter (
                (double) clip.getProperty (ids::start, 0.0));
            const double bar = music::secondsPerBar (model.getBpm(), ts);
            const double visEnd = viewStart + (double) (getWidth() - keysWidth) / pxPerSecond;

            theme::chrome::bar (g, Rectangle<float> (0.0f, 0.0f,
                                                      (float) getWidth(), topRulerH),
                                c::surface2);

            // Bar ticks + numbers.
            if (bar > 0.0)
            {
                g.setFont (theme::type::meta());
                for (double t = std::floor (viewStart / bar) * bar; t < visEnd; t += bar)
                {
                    const float x = xForTime (t);
                    if (x < (float) keysWidth) continue;
                    g.setColour (c::lineSoft);
                    g.drawVerticalLine ((int) x, topRulerH - 5.0f, topRulerH);
                    g.setColour (c::dim);
                    g.drawText (String ((int) std::llround (t / bar) + 1),
                                (int) x + 3, 0, 32, (int) topRulerH - 3, Justification::centredLeft);
                }
            }

            // Background clip windows use the same colour as their notes.
            // They are real editable ranges, not ghost context; only the
            // active window keeps the resize handle.
            if (isMultiClipEditing())
                for (int i = 1; i < editClips.size(); ++i)
                {
                    const auto owner = editClips[i];
                    const double start = editorTimeForSourceTime (
                        owner, model.clipOffsetSeconds (owner));
                    const double end = editorTimeForSourceTime (
                        owner, model.clipOffsetSeconds (owner)
                             + model.midiClipSourceLengthSeconds (owner));
                    const float x0 = jmax ((float) keysWidth, xForTime (start));
                    const float x1 = jmin ((float) getWidth(), xForTime (end));
                    if (x1 <= x0) continue;
                    const auto colour = theme::trackDefaultColour (i + 2);
                    g.setColour (colour.withAlpha (0.16f));
                    g.fillRect (x0, 1.0f, x1 - x0, topRulerH - 2.0f);
                    g.setColour (colour.withAlpha (0.9f));
                    g.fillRect (x0, topRulerH - 3.0f, x1 - x0, 2.0f);
                }

            // The active clip-length span + end handle.
            const float sx = jmax ((float) keysWidth, xForTime (winStart));
            const float ex = clipEndX();
            if (ex > sx)
            {
                g.setColour (c::accent.withAlpha (0.30f));
                g.fillRect (sx, 1.0f, ex - sx, topRulerH - 2.0f);
            }

            // Project harmony stays visible while editing notes. Regions use
            // song time, then map into this clip's Source coordinates just as
            // the playhead and loop do, so tempo changes and clip offsets do
            // not make the chord guide drift away from the notes it describes.
            for (const auto chord : model.chords())
            {
                const double songStart = model.chordStartSeconds (chord);
                const double songEnd = songStart + model.chordLengthSeconds (chord);
                const float x0 = jmax ((float) keysWidth, xForTime (
                    model.songSecondsToMidiSourceSeconds (clip, songStart)));
                const float x1 = jmin ((float) getWidth(), xForTime (
                    model.songSecondsToMidiSourceSeconds (clip, songEnd)));
                if (x1 <= x0) continue;

                auto region = Rectangle<float> (x0, 2.0f, x1 - x0, topRulerH - 4.0f);
                g.setColour (Colour (0xff73e6a5).withAlpha (0.22f));
                g.fillRoundedRectangle (region, 2.5f);
                g.setColour (Colour (0xff73e6a5).withAlpha (0.72f));
                g.drawRoundedRectangle (region, 2.5f, 1.0f);

                const int root = (int) chord.getProperty (ids::root, 0);
                const auto quality = chord_track::qualityFromId (
                    chord.getProperty (ids::quality, "major").toString().toStdString());
                const int inversion = (int) chord.getProperty (ids::inversion, 0);
                auto label = chord.getProperty (ids::name).toString().trim();
                if (label.isEmpty())
                    label = chord_track::displayName (root, quality, inversion);
                g.setColour (c::text.withAlpha (0.94f));
                g.setFont (theme::type::meta());
                g.drawFittedText (label, region.reduced (4.0f, 0.0f).toNearestInt(),
                                  Justification::centredLeft, 1);
            }

            if (ex >= (float) keysWidth && ex <= (float) getWidth())
            {
                const bool active = dragMode == Drag::length || hoverLenHandle;
                g.setColour (active ? c::accent : c::accent2);
                g.fillRect (ex - 1.5f, 0.0f, 3.0f, topRulerH);
                Path tab;
                tab.addTriangle (ex - 6.0f, 0.0f, ex + 6.0f, 0.0f, ex, 7.0f);
                g.fillPath (tab);
            }

            g.setColour (c::line);
            g.fillRect (0.0f, topRulerH - 1.0f, (float) getWidth(), 1.0f);

            if (isMultiClipEditing())
            {
                const auto label = juce::String::fromUTF8 ("MULTI · ") + String (editClips.size()) + " CLIPS";
                g.setFont (theme::type::meta());
                const int width = 88;
                auto badge = Rectangle<int> (getWidth() - width - 5, 2, width, 13);
                g.setColour (c::accent.withAlpha (0.20f));
                g.fillRoundedRectangle (badge.toFloat(), 3.0f);
                g.setColour (c::accent2);
                g.drawText (label, badge, Justification::centred, true);
            }
        }

        // A short editor gives its whole height to the notes; the velocity and
        // controller lanes are drawn (and take presses) once there is room.
        if (lanesShown())
        {
            // ── Velocity lane ─────────────────────────────────────────────────────
            auto lane = Rectangle<float> (0.0f, gh, (float) getWidth(), velLane());
            theme::chrome::panel (g, lane, c::bg.darker (0.12f));
            g.setColour (c::line);
            g.drawHorizontalLine ((int) gh, 0.0f, (float) getWidth());
            g.setColour (c::dim);
            g.setFont (theme::type::caption());
            g.drawText ("VEL", Rectangle<float> (0.0f, gh, (float) keysWidth, velLane()).reduced (8.0f, 0.0f),
                        Justification::centredLeft);

            for (auto note : editableNotes())
            {
                const auto nb = noteBounds (note);
                const float bx = jmax ((float) keysWidth + 1.0f, nb.getX());
                if (bx > (float) getWidth() || nb.getRight() < (float) keysWidth)
                    continue;
                const float vel = note[ids::velocity];
                const float h   = jmax (2.0f, vel * (velLane() - 10.0f));
                const bool  sel = selection.contains (note);
                const auto owner = ownerClipForNote (note);
                const auto base = noteBelongsToActiveClip (note)
                    ? c::tKeys : theme::trackDefaultColour (jmax (0, editClips.indexOf (owner)) + 2);
                g.setColour ((sel ? c::accent : base).withAlpha (0.9f));
                g.fillRoundedRectangle (bx, gh + velLane() - 5.0f - h, 4.0f, h, 1.5f);
            }

            // "+ CC" button in the velocity header (adds a controller lane).
            {
                const auto b = addLaneButton();
                g.setColour (c::surface3);
                g.fillRoundedRectangle (b, 3.0f);
                g.setColour (c::accent2);
                g.setFont (theme::type::ui (11.0f, true));
                g.drawText ("+ CC", b.toNearestInt(), Justification::centred);
            }

            // ── CC / controller lanes ─────────────────────────────────────────────
            for (int i = 0; i < (int) ccLanes.size(); ++i)
            {
                const float top = ccLaneTop (i);
                g.setColour (c::bg.darker (0.14f));
                g.fillRect (0.0f, top, (float) getWidth(), ccLaneH);
                g.setColour (c::line);
                g.drawHorizontalLine ((int) top, 0.0f, (float) getWidth());

                // Header (click to change / remove the controller).
                g.setColour (c::surface2);
                g.fillRect (0.0f, top + 1.0f, (float) keysWidth, ccLaneH - 1.0f);
                g.setColour (c::accent2);
                g.setFont (theme::type::caption());
                g.drawText (ccLaneLabel (ccLanes[(size_t) i]),
                            Rectangle<float> (6.0f, top, (float) keysWidth - 8.0f, ccLaneH),
                            Justification::centredLeft);

                auto mlane = ccModelLane (i);
                if (! mlane.isValid())
                    continue;

                Graphics::ScopedSaveState clipToBody (g);
                g.reduceClipRegion (keysWidth, (int) top, getWidth() - keysWidth, (int) ccLaneH);

                g.setColour (c::accent.withAlpha (0.85f));
                juce::Path controllerPath;
                if (mlane.getNumChildren() > 0)
                {
                    auto first = mlane.getChild (0);
                    controllerPath.startNewSubPath (
                        xForTime (model.pointTimeSeconds (first)),
                        ccYForValue (top, (float) first[ids::value]));
                    for (int p = 0; p + 1 < mlane.getNumChildren(); ++p)
                    {
                        const auto a = mlane.getChild (p);
                        const auto b = mlane.getChild (p + 1);
                        const double ta = model.pointTimeSeconds (a);
                        const double tb = model.pointTimeSeconds (b);
                        const float va = (float) a[ids::value];
                        const float vb = (float) b[ids::value];
                        const float bend = juce::jlimit (-1.0f, 1.0f,
                            (float) a.getProperty (ids::curve, 0.0f));
                        for (int s = 1; s <= 16; ++s)
                        {
                            const float fraction = (float) s / 16.0f;
                            const float shaped = automation::shapeFraction (fraction, bend);
                            controllerPath.lineTo (
                                xForTime (ta + (tb - ta) * (double) fraction),
                                ccYForValue (top, va + (vb - va) * shaped));
                        }
                    }
                }
                g.strokePath (controllerPath, juce::PathStrokeType (1.4f));
                for (auto pt : mlane)
                {
                    const float px = xForTime (model.pointTimeSeconds (pt));
                    const float py = ccYForValue (top, (float) pt[ids::value]);
                    g.setColour (c::accent);
                    g.fillEllipse (px - 3.0f, py - 3.0f, 6.0f, 6.0f);
                    if (std::abs ((float) pt.getProperty (ids::curve, 0.0f)) > 1.0e-4f)
                    {
                        g.setColour (c::text.withAlpha (0.9f));
                        g.drawEllipse (px - 4.5f, py - 4.5f, 9.0f, 9.0f, 1.0f);
                    }
                }
            }
        }

        // ── Loop region ───────────────────────────────────────────────────────
        // Drawn UNDER the playhead and above the grid: the part of this clip the
        // transport will repeat. Mapped through the same song->source relation
        // as the playhead, and clipped to the clip's own span, so a loop that
        // only partly covers this clip shows only the part that applies.
        if (loopOn && loopEndSong > loopStartSong && clip.isValid())
        {
            const double clipStart = model.clipStartSeconds (clip);
            const double clipLen   = model.clipLengthSeconds (clip);
            const double s = jmax (loopStartSong, clipStart);
            const double e = jmin (loopEndSong, clipStart + clipLen);
            if (e > s)
            {
                const float x0 = xForTime (model.songSecondsToMidiSourceSeconds (clip, s));
                const float x1 = xForTime (model.songSecondsToMidiSourceSeconds (clip, e));
                const float lo = jmax (x0, (float) keysWidth);
                if (x1 > lo)
                {
                    Graphics::ScopedSaveState loopState (g);
                    g.reduceClipRegion (keysWidth, 0, getWidth() - keysWidth, getHeight());
                    g.setColour (c::accent2.withAlpha (0.10f));
                    g.fillRect (lo, 0.0f, x1 - lo, gridHeight());
                    // Edges marked, so the region reads as a span rather than a
                    // vague tint.
                    g.setColour (c::accent2.withAlpha (0.55f));
                    if (x0 >= (float) keysWidth) g.fillRect (x0 - 0.75f, 0.0f, 1.5f, gridHeight());
                    g.fillRect (x1 - 0.75f, 0.0f, 1.5f, gridHeight());
                }
            }
        }

        // ── Step cursor ───────────────────────────────────────────────────────
        if (stepRecordOn)
        {
            const float sx = xForTime (stepCursor);
            if (sx >= (float) keysWidth)
            {
                Path dash;
                dash.startNewSubPath (sx, 0.0f);
                dash.lineTo (sx, gridHeight());
                Path dashed;
                const float pattern[] = { 5.0f, 4.0f };
                PathStrokeType (1.6f).createDashedStroke (dashed, dash, pattern, 2);
                g.setColour (c::accent2);
                g.fillPath (dashed);
            }
        }

        // ── Playhead ──────────────────────────────────────────────────────────
        if (playheadSong >= 0.0)
        {
            const double clipStart = model.clipStartSeconds (clip);
            const double clipLen   = model.clipLengthSeconds (clip);
            if (playheadSong >= clipStart && playheadSong <= clipStart + clipLen)
            {
                const double srcT = model.songSecondsToMidiSourceSeconds (clip, playheadSong);
                const float  px   = xForTime (srcT);
                if (px >= (float) keysWidth)
                    theme::chrome::playhead (g, px, topRulerH, (float) getHeight());
            }
        }

        // ── Velocity read-out ─────────────────────────────────────────────────
        // While a velocity is being dragged, its number rides beside the
        // pointer, above it so the finger or cursor does not hide it.
        if (const auto text = velocityDragText(); text.isNotEmpty())
        {
            const auto font = theme::type::ui (13.0f, true);
            const float w = std::ceil (juce::GlyphArrangement::getStringWidth (font, text)) + 20.0f;
            const float h = 28.0f;
            auto tab = Rectangle<float> (velocityTipPos.x + 14.0f, velocityTipPos.y - h - 12.0f, w, h);
            if (tab.getRight() > (float) getWidth() - 4.0f)
                tab.setX (velocityTipPos.x - 14.0f - w);
            tab.setX (jmax ((float) keysWidth + 4.0f, tab.getX()));
            tab.setY (jlimit (4.0f, jmax (4.0f, (float) getHeight() - h - 4.0f), tab.getY()));
            g.setColour (c::shadowMd.withMultipliedAlpha (0.55f));
            g.fillRoundedRectangle (tab.translated (0.0f, 2.0f), 6.0f);
            g.setColour (c::surface2);
            g.fillRoundedRectangle (tab, 6.0f);
            g.setColour (c::accent);
            g.drawRoundedRectangle (tab.reduced (0.5f), 6.0f, 1.0f);
            g.setColour (c::text);
            g.setFont (font);
            g.drawText (text, tab, Justification::centred, false);
        }
    }
}
