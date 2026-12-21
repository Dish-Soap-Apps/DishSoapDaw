#include "DrumGridEditor.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;

    DrumGridEditor::DrumGridEditor (ProjectModel& m) : model (m)
    {
        model.state.addListener (this);
        setOpaque (true);
    }

    DrumGridEditor::~DrumGridEditor()
    {
        model.state.removeListener (this);
    }

    void DrumGridEditor::setClip (ValueTree newClip)
    {
        clip = newClip;
        draggingLength = false;
        hoverLenHandle = false;
        dragVelNote = {};
        viewStart = 0.0;
        repaint();
    }

    void DrumGridEditor::valueTreeChildRemoved (ValueTree& parent, ValueTree& child, int)
    {
        if (dragVelNote.isValid()
            && (dragVelNote == child || dragVelNote.isAChildOf (child)))
            dragVelNote = {};

        const bool documentContainerRemoved = parent == model.state
            && (child.hasType (ids::Tracks) || child.hasType (ids::ClipSources)
                || child.hasType (ids::ClipLauncher));
        const bool editedSourceRemoved = clip.isValid() && child.hasType (ids::Source)
            && child.getProperty (ids::id) == clip.getProperty (ids::contentRef);
        if (clip.isValid()
            && (clip == child || clip.isAChildOf (child)
                || documentContainerRemoved || editedSourceRemoved))
        {
            setClip ({});
            return;
        }

        repaint();
    }

    double DrumGridEditor::patternLengthSeconds() const
    {
        if (! clip.isValid()) return 0.0;
        const double loop = model.midiClipSourceLoopLengthSeconds (clip);
        return loop > 0.0 ? loop : model.midiClipSourceLengthSeconds (clip);
    }

    double DrumGridEditor::barLengthSeconds() const
    {
        if (! clip.isValid()) return 0.0;
        const double startQ = (double) clip.getProperty (ids::start, 0.0);
        const double barQ = model.timeSignatureMap().quartersPerBarAt (startQ);
        return music::TempoMap (model.getBpm()).toSeconds (barQ);
    }

    void DrumGridEditor::setPatternLengthSeconds (double seconds)
    {
        if (! clip.isValid()) return;
        model.undo.beginNewTransaction ("Pattern length");
        model.setMidiClipSourceLoopLengthSeconds (clip, seconds);
        repaint();
    }

    int DrumGridEditor::variationCount() const
    {
        return ProjectModel::getDrumVariationCount (baseSource());
    }

    int DrumGridEditor::variationIndex() const
    {
        return clip.isValid() ? model.getDrumPatternEdit (clip) : 0;
    }

    void DrumGridEditor::setVariationIndex (int index)
    {
        if (! clip.isValid()) return;
        model.undo.beginNewTransaction ("Select drum variation");
        model.setDrumPatternEdit (clip, index);
        viewStart = 0.0;
        repaint();
    }

    int DrumGridEditor::duplicateVariation()
    {
        if (! clip.isValid() || variationCount() >= 8)
            return variationIndex();
        model.undo.beginNewTransaction ("Duplicate drum variation");
        if (! model.addDrumVariation (baseSource(), variationIndex()).isValid())
            return variationIndex();

        const int created = variationCount() - 1;
        auto chain = patternChain();
        chain.push_back (created);   // A new variation is audible immediately
        model.setDrumPatternChain (clip, chain);
        model.setDrumPatternEdit (clip, created);
        viewStart = 0.0;
        repaint();
        return created;
    }

    void DrumGridEditor::removeVariation()
    {
        const int selected = variationIndex();
        if (! clip.isValid() || selected <= 0)
            return;   // A is the source's legacy note list
        model.undo.beginNewTransaction ("Remove drum variation");
        model.removeDrumVariation (baseSource(), selected);
        repaint();
    }

    std::vector<int> DrumGridEditor::patternChain() const
    {
        return clip.isValid() ? model.getDrumPatternChain (clip)
                              : std::vector<int> { 0 };
    }

    void DrumGridEditor::setPatternChain (const std::vector<int>& chain)
    {
        if (! clip.isValid()) return;
        model.undo.beginNewTransaction ("Drum pattern chain");
        model.setDrumPatternChain (clip, chain);
        repaint();
    }

    float DrumGridEditor::clipEndX() const
    {
        if (! clip.isValid()) return (float) padNameWidth;
        return xForTime (model.clipOffsetSeconds (clip) + patternLengthSeconds());
    }

    bool DrumGridEditor::overLengthHandle (juce::Point<float> p) const
    {
        return p.y < (float) topRulerH && std::abs (p.x - clipEndX()) <= 14.0f;
    }

    void DrumGridEditor::mouseDown (const MouseEvent& e)
    {
        if (! clip.isValid() || ! source().isValid())
            return;

        // Top ruler: grab the length handle to resize the clip; other ruler
        // clicks do nothing (never toggle a step up there).
        if (e.position.y < (float) topRulerH)
        {
            if (overLengthHandle (e.position))
            {
                model.undo.beginNewTransaction ("Resize clip");
                draggingLength = true;
            }
            return;
        }

        auto map = ProjectModel::getDrumMap (track());
        const int lane = (int) ((e.position.y - (float) topRulerH) / (float) laneHeight);
        if (lane < 0 || lane >= map.getNumChildren() || e.position.x < (float) padNameWidth)
        {
            if (lane >= 0 && lane < map.getNumChildren())
            {
                auto pad = map.getChild (lane);
                if (padMuteBounds (lane).contains (e.position))
                {
                    model.undo.beginNewTransaction ("Mute pad");
                    model.setPadMuted (pad, ! ProjectModel::getPadMuted (pad));
                    repaint();
                    return;
                }
                if (padSoloBounds (lane).contains (e.position))
                {
                    model.undo.beginNewTransaction ("Solo pad");
                    model.setPadSoloed (pad, ! ProjectModel::getPadSoloed (pad));
                    repaint();
                    return;
                }
                // The options button at the end of the row, or a right-click
                // anywhere on the pad's name.
                if (e.mods.isPopupMenu() || padOptionsBounds (lane).contains (e.position))
                {
                    showPadMenu (pad, lane);
                    return;
                }

                // Clicking the pad name previews its sound.
                if (onPreviewNote)
                    onPreviewNote (pad[ids::note], 0.9f);
            }
            return;
        }

        const int padNote = map.getChild (lane)[ids::note];
        const double step = gridStep();
        const double clickT = viewStart + (double) (e.position.x - padNameWidth) / pxPerSecond;
        // Match the painted swung column dividers: cell `cellIdx` spans
        // [swungSlotTime(cellIdx), swungSlotTime(cellIdx + 1)).
        double cellIdx = std::floor (clickT / step);
        while (music::swungSlotTime (cellIdx, step, gridSwing) > clickT)
            cellIdx -= 1.0;
        while (music::swungSlotTime (cellIdx + 1.0, step, gridSwing) <= clickT)
            cellIdx += 1.0;
        const double cellT = music::swungSlotTime (cellIdx, step, gridSwing);

        // Find this pad's note in the cell, if any. A note belongs to the cell
        // whose swung slot it is nearest to, which is exactly what the snap
        // rule answers - so placing and finding can never disagree.
        ValueTree hit;
        for (auto note : notes())
        {
            const double s = model.noteStartSeconds (note);
            if ((int) note[ids::note] == padNote
                && std::abs (music::snapToSwungGrid (s, step, gridSwing) - cellT) < 1.0e-6)
            {
                hit = note;
                break;
            }
        }

        // Right-click / alt clears the step outright, whatever its velocity.
        if (hit.isValid() && (e.mods.isPopupMenu() || e.mods.isAltDown()))
        {
            model.undo.beginNewTransaction ("Clear step");
            model.removeNote (hit);
            repaint();
            return;
        }

        if (! hit.isValid())
        {
            model.undo.beginNewTransaction ("Set step");
            dragVelNote = model.addNote (source(), padNote, cellT, step * 0.9, kStepVelocities[1]);
            dragStartVelocity = kStepVelocities[1];
            if (onPreviewNote) onPreviewNote (padNote, kStepVelocities[1]);
            repaint();
            return;
        }

        // An existing step cycles ghost -> normal -> accent -> off, so the three
        // levels a drum part actually needs are reachable by clicking, and a
        // fourth click still clears the step (the old behaviour).
        const float v = (float) hit[ids::velocity];
        int level = 0;
        for (int i = 0; i < 3; ++i)
            if (std::abs (v - kStepVelocities[i]) < std::abs (v - kStepVelocities[level]))
                level = i;

        if (level >= 2)
        {
            model.undo.beginNewTransaction ("Clear step");
            model.removeNote (hit);
        }
        else
        {
            model.undo.beginNewTransaction ("Step velocity");
            model.setNoteVelocity (hit, kStepVelocities[level + 1]);
            dragVelNote = hit;
            dragStartVelocity = kStepVelocities[level + 1];
            if (onPreviewNote) onPreviewNote (padNote, kStepVelocities[level + 1]);
        }
        repaint();
    }

    // Choke group: pads in the same group cut each other off (closed hat
    // kills open hat).
    void DrumGridEditor::showPadMenu (juce::ValueTree pad, int lane)
    {
        juce::PopupMenu chokeMenu;
        const int cur = ProjectModel::getPadChokeGroup (pad);
        chokeMenu.addItem (1, "None", true, cur == 0);
        for (int gsel = 1; gsel <= 4; ++gsel)
            chokeMenu.addItem (1 + gsel, "Group " + juce::String (gsel), true, cur == gsel);

        juce::PopupMenu m;
        m.addSectionHeader (pad[ids::name].toString());
        m.addItem (20, "Rename pad...");
        m.addItem (21, "Set MIDI note...");
        m.addSubMenu ("Choke group", chokeMenu);
        m.addSeparator();
        m.addItem (22, "Move up",   lane > 0);
        m.addItem (23, "Move down", lane < pad.getParent().getNumChildren() - 1);
        m.addSeparator();
        m.addItem (24, "Add pad below");
        // Removing a pad hides its notes rather than deleting them,
        // so this is safe to offer without a confirmation.
        m.addItem (25, "Remove pad (keeps its notes)");
        m.addSeparator();

        // Euclidean fills: spread N hits as evenly as possible over
        // the clip. One rule, and most of the patterns a drum part
        // is built from fall out of it - 4 is four-on-the-floor, 3
        // over 8 is the tresillo, 7 is the busy hat.
        juce::PopupMenu euclid;
        for (int pulses = 1; pulses <= 12; ++pulses)
            euclid.addItem (40 + pulses,
                            juce::String (pulses) + (pulses == 1 ? " hit" : " hits"));
        juce::PopupMenu rotate;
        rotate.addItem (70, "Rotate right");
        rotate.addItem (71, "Rotate left");
        m.addSubMenu ("Euclidean fill", euclid);
        m.addSubMenu ("Shift this lane", rotate);
        m.addItem (72, "Clear this lane");

        // Opens beside the pad's own options button, not the whole grid.
        m.showMenuAsync (juce::PopupMenu::Options()
                             .withTargetComponent (this)
                             .withTargetScreenArea (localAreaToGlobal (padOptionsBounds (lane).toNearestInt())),
            [safe = juce::Component::SafePointer<DrumGridEditor> (this), pad, lane] (int r) mutable
            {
                if (safe == nullptr || r <= 0) return;
                auto& mdl = safe->model;
                auto  dm  = pad.getParent();

                if (r >= 1 && r <= 5)
                {
                    mdl.undo.beginNewTransaction ("Choke group");
                    mdl.setPadChokeGroup (pad, r - 1);
                }
                else if (r == 20) safe->promptPadRename (pad);
                else if (r == 21) safe->promptPadNote (pad);
                else if (r == 22) { mdl.undo.beginNewTransaction ("Move pad"); mdl.movePad (dm, lane, lane - 1); }
                else if (r == 23) { mdl.undo.beginNewTransaction ("Move pad"); mdl.movePad (dm, lane, lane + 1); }
                else if (r == 24)
                {
                    mdl.undo.beginNewTransaction ("Add pad");
                    auto fresh = mdl.addPad (safe->track(), ProjectModel::firstFreePadNote (dm), "New pad");
                    if (fresh.isValid())
                        mdl.movePad (dm, dm.getNumChildren() - 1, lane + 1);
                }
                else if (r == 25) { mdl.undo.beginNewTransaction ("Remove pad"); mdl.removePad (pad); }
                else if (r >= 41 && r <= 52) safe->euclideanFill (pad, r - 40);
                else if (r == 70 || r == 71) safe->shiftLane (pad, r == 70 ? 1 : -1);
                else if (r == 72)
                {
                    mdl.undo.beginNewTransaction ("Clear lane");
                    safe->clearLane (pad);
                }

                safe->repaint();
            });
    }

    // Every note on this pad that the clip actually plays. Lane operations work
    // on exactly what you can see, so a hidden note outside the clip window is
    // never silently rewritten.
    juce::Array<juce::ValueTree> DrumGridEditor::laneNotes (const juce::ValueTree& pad) const
    {
        juce::Array<juce::ValueTree> out;
        if (! clip.isValid()) return out;

        const int padNote = pad[ids::note];
        const double winStart = model.clipOffsetSeconds (clip);
        const double winEnd   = winStart + patternLengthSeconds();

        for (auto note : notes())
        {
            const double t = model.noteStartSeconds (note);
            if ((int) note[ids::note] == padNote && t >= winStart && t < winEnd)
                out.add (note);
        }
        return out;
    }

    void DrumGridEditor::clearLane (juce::ValueTree pad)
    {
        for (auto& n : laneNotes (pad))
            model.removeNote (n);
    }

    // Replace this pad's part with an evenly-spread pattern over the clip.
    void DrumGridEditor::euclideanFill (juce::ValueTree pad, int pulses)
    {
        if (! clip.isValid()) return;

        const double step = gridStep();
        const double winStart = model.clipOffsetSeconds (clip);
        const int steps = (int) std::floor (patternLengthSeconds() / step + 1.0e-6);
        if (steps < 1 || step <= 0.0) return;

        const auto pattern = music::euclideanPattern (steps, pulses);
        const auto ts = model.timeSignatureMap().atQuarter (
            (double) clip.getProperty (ids::start, 0.0));
        const double beat = music::secondsPerBeat (model.getBpm(), ts);

        model.undo.beginNewTransaction ("Euclidean fill");
        clearLane (pad);

        const int padNote = pad[ids::note];
        const double firstSlot = std::floor (winStart / step);

        for (int i = 0; i < steps; ++i)
        {
            if (! pattern[(size_t) i]) continue;
            // Slot times come from the swung grid, so a generated part sits in
            // the same feel as anything drawn by hand.
            const double t = music::swungSlotTime (firstSlot + i, step, gridSwing);
            // Hits that land on a beat play as accents, the rest as normal -
            // a flat generated pattern reads as a machine, and fixing that
            // afterwards is exactly the tedium the generator is meant to save.
            const bool onBeat = beat > 0.0 && std::abs (std::remainder (t, beat)) < step * 0.25;
            model.addNote (source(), padNote, t, step * 0.9, onBeat ? 1.0f : 0.8f);
        }
    }

    ValueTree DrumGridEditor::padForVoice (music::DrumVoice voice) const
    {
        const auto map = ProjectModel::getDrumMap (track());
        int gmNote = -1;
        switch (voice)
        {
            case music::DrumVoice::kick:      gmNote = 36; break;
            case music::DrumVoice::snare:     gmNote = 38; break;
            case music::DrumVoice::closedHat: gmNote = 42; break;
            case music::DrumVoice::openHat:   gmNote = 46; break;
            case music::DrumVoice::lowTom:    gmNote = 45; break;
            case music::DrumVoice::highTom:   gmNote = 50; break;
            case music::DrumVoice::crash:     gmNote = 49; break;
        }
        if (auto exact = map.getChildWithProperty (ids::note, gmNote); exact.isValid())
            return exact;

        // Custom maps often move the MIDI notes but retain meaningful names.
        // Resolve those before giving up; writing to an arbitrary pad would be
        // much worse than simply omitting an unavailable voice.
        for (auto pad : map)
        {
            const auto name = pad[ids::name].toString().toLowerCase();
            bool match = false;
            switch (voice)
            {
                case music::DrumVoice::kick:      match = name.contains ("kick") || name.contains ("bass drum"); break;
                case music::DrumVoice::snare:     match = name.contains ("snare"); break;
                case music::DrumVoice::closedHat: match = name.contains ("closed") && name.contains ("hat"); break;
                case music::DrumVoice::openHat:   match = name.contains ("open") && name.contains ("hat"); break;
                case music::DrumVoice::lowTom:    match = name.contains ("low") && name.contains ("tom"); break;
                case music::DrumVoice::highTom:   match = name.contains ("high") && name.contains ("tom"); break;
                case music::DrumVoice::crash:     match = name.contains ("crash"); break;
            }
            if (match) return pad;
        }
        return {};
    }

    void DrumGridEditor::applyGeneratedHits (const std::vector<music::DrumHit>& hits,
                                              int startSlot, int clearSlotCount,
                                              const String& undoName)
    {
        const double step = gridStep();
        const double winStart = model.clipOffsetSeconds (clip);
        const double winLength = patternLengthSeconds();
        const int totalSlots = step > 0.0
            ? (int) std::floor (winLength / step + 1.0e-6) : 0;
        if (! clip.isValid() || step <= 0.0 || totalSlots <= 0)
            return;

        Array<ValueTree> corePads;
        for (const auto voice : { music::DrumVoice::kick, music::DrumVoice::snare,
                                  music::DrumVoice::closedHat, music::DrumVoice::openHat,
                                  music::DrumVoice::lowTom, music::DrumVoice::highTom,
                                  music::DrumVoice::crash })
            if (auto pad = padForVoice (voice); pad.isValid() && ! corePads.contains (pad))
                corePads.add (pad);
        if (corePads.isEmpty())
            return;

        startSlot = jlimit (0, totalSlots - 1, startSlot);
        clearSlotCount = jlimit (1, totalSlots - startSlot, clearSlotCount);
        const double firstSlot = std::floor (winStart / step);
        const double clearFrom = startSlot == 0 ? winStart
            : music::swungSlotTime (firstSlot + startSlot, step, gridSwing) - 1.0e-7;
        const double clearTo = startSlot + clearSlotCount >= totalSlots
            ? winStart + winLength + 1.0e-7
            : music::swungSlotTime (firstSlot + startSlot + clearSlotCount,
                                    step, gridSwing) - 1.0e-7;

        model.undo.beginNewTransaction (undoName);
        for (auto& pad : corePads)
            for (auto& note : laneNotes (pad))
            {
                const double t = model.noteStartSeconds (note);
                if (t >= clearFrom && t < clearTo)
                    model.removeNote (note);
            }

        for (const auto& hit : hits)
        {
            const int absoluteSlot = startSlot + hit.slot;
            if (absoluteSlot < startSlot || absoluteSlot >= startSlot + clearSlotCount
                || absoluteSlot >= totalSlots)
                continue;
            const auto pad = padForVoice (hit.voice);
            if (! pad.isValid())
                continue;
            const double t = music::swungSlotTime (firstSlot + absoluteSlot,
                                                   step, gridSwing);
            if (t < winStart - 1.0e-7 || t >= winStart + winLength)
                continue;
            model.addNote (source(), (int) pad[ids::note], t, step * 0.9,
                           jlimit (0.05f, 1.0f, hit.velocity));
        }
        repaint();
    }

    void DrumGridEditor::generateGroove (int style)
    {
        const double step = gridStep();
        const double bar = barLengthSeconds();
        const int stepsPerBar = step > 0.0 ? jmax (1, roundToInt (bar / step)) : 0;
        const int totalSlots = step > 0.0
            ? (int) std::floor (patternLengthSeconds() / step + 1.0e-6) : 0;
        if (stepsPerBar <= 0 || totalSlots <= 0) return;

        const int bars = (totalSlots + stepsPerBar - 1) / stepsPerBar;
        auto hits = music::drumGroove (style, stepsPerBar, bars);
        hits.erase (std::remove_if (hits.begin(), hits.end(), [totalSlots] (const music::DrumHit& h)
            { return h.slot >= totalSlots; }), hits.end());
        applyGeneratedHits (hits, 0, totalSlots, "Generate drum groove");
    }

    void DrumGridEditor::generateEuclideanKit (int density)
    {
        const double step = gridStep();
        const double bar = barLengthSeconds();
        const int stepsPerBar = step > 0.0 ? jmax (1, roundToInt (bar / step)) : 0;
        const int totalSlots = step > 0.0
            ? (int) std::floor (patternLengthSeconds() / step + 1.0e-6) : 0;
        if (stepsPerBar <= 0 || totalSlots <= 0) return;

        density = jlimit (0, 2, density);
        const int referencePulses[3][6] = {
            { 4, 2, 8, 1, 0, 0 },
            { 5, 3, 11, 2, 2, 0 },
            { 7, 4, 16, 3, 4, 1 }
        };
        const music::DrumVoice voices[] = {
            music::DrumVoice::kick, music::DrumVoice::snare,
            music::DrumVoice::closedHat, music::DrumVoice::openHat,
            music::DrumVoice::lowTom, music::DrumVoice::crash
        };
        const int rotations16[] = { 0, 4, 0, 14, 10, 0 };
        const int bars = (totalSlots + stepsPerBar - 1) / stepsPerBar;
        std::vector<music::DrumHit> hits;
        for (int b = 0; b < bars; ++b)
            for (int voice = 0; voice < 6; ++voice)
            {
                const int ref = referencePulses[density][voice];
                if (ref <= 0) continue;
                const int pulses = jlimit (1, stepsPerBar,
                    roundToInt ((double) ref * stepsPerBar / 16.0));
                const int rotation = roundToInt ((double) rotations16[voice]
                                                 * stepsPerBar / 16.0);
                const auto pattern = music::euclideanPattern (stepsPerBar, pulses, rotation);
                for (int s = 0; s < stepsPerBar; ++s)
                    if (pattern[(size_t) s] && b * stepsPerBar + s < totalSlots)
                        hits.push_back ({ voices[voice], b * stepsPerBar + s,
                                          (s == 0 || s * 4 % stepsPerBar == 0) ? 0.96f : 0.76f });
            }
        applyGeneratedHits (hits, 0, totalSlots, "Generate Euclidean kit");
    }

    void DrumGridEditor::generateFill (int style)
    {
        const double step = gridStep();
        const double bar = barLengthSeconds();
        const int stepsPerBar = step > 0.0 ? jmax (1, roundToInt (bar / step)) : 0;
        const int totalSlots = step > 0.0
            ? (int) std::floor (patternLengthSeconds() / step + 1.0e-6) : 0;
        if (stepsPerBar <= 0 || totalSlots <= 0) return;

        const int fillSlots = jmin (stepsPerBar, totalSlots);
        const int start = totalSlots - fillSlots;
        applyGeneratedHits (music::drumFill (style, fillSlots), start, fillSlots,
                            "Generate drum fill");
    }

    // Rotate the lane by one grid step, wrapping inside the clip window. The
    // fast way to try a pattern "somewhere else in the bar" without redrawing it.
    void DrumGridEditor::shiftLane (juce::ValueTree pad, int stepsRight)
    {
        if (! clip.isValid()) return;

        const double step = gridStep();
        const double winStart = model.clipOffsetSeconds (clip);
        const double winLen   = patternLengthSeconds();
        if (step <= 0.0 || winLen <= 0.0) return;

        auto lane = laneNotes (pad);
        if (lane.isEmpty()) return;

        model.undo.beginNewTransaction ("Shift lane");
        const int totalSlots = jmax (1, (int) std::llround (winLen / step));
        const double firstSlot = std::floor (winStart / step);
        for (auto& n : lane)
        {
            const double s = model.noteStartSeconds (n);
            const double snappedT = music::snapToSwungGrid (s, step, gridSwing);
            const double micro = s - snappedT;
            double slot = std::floor (snappedT / step);
            while (music::swungSlotTime (slot, step, gridSwing) > snappedT + 1.0e-7)
                slot -= 1.0;
            while (music::swungSlotTime (slot + 1.0, step, gridSwing) <= snappedT + 1.0e-7)
                slot += 1.0;
            const int localSlot = (int) std::llround (slot - firstSlot);
            const int shiftedLocal = ((localSlot + stepsRight) % totalSlots + totalSlots) % totalSlots;
            const double newT = music::swungSlotTime (firstSlot + (double) shiftedLocal, step, gridSwing) + micro;
            model.moveNote (n, (int) n[ids::note], jmax (winStart, newT));
        }
    }

    void DrumGridEditor::promptPadRename (juce::ValueTree pad)
    {
        auto win = std::make_shared<juce::AlertWindow> ("Rename pad", "Pad name:",
                                                        juce::MessageBoxIconType::NoIcon);
        win->addTextEditor ("name", pad[ids::name].toString());
        win->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        win->enterModalState (true, juce::ModalCallbackFunction::create (
            [this, win, pad] (int r) mutable
            {
                if (r != 1) return;
                model.undo.beginNewTransaction ("Rename pad");
                model.setPadName (pad, win->getTextEditorContents ("name"));
                repaint();
            }), false);
    }

    void DrumGridEditor::promptPadNote (juce::ValueTree pad)
    {
        auto win = std::make_shared<juce::AlertWindow> ("Pad MIDI note", "Note number (0-127):",
                                                        juce::MessageBoxIconType::NoIcon);
        win->addTextEditor ("note", pad[ids::note].toString());
        win->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        win->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        win->enterModalState (true, juce::ModalCallbackFunction::create (
            [this, win, pad] (int r) mutable
            {
                if (r != 1) return;
                model.undo.beginNewTransaction ("Pad MIDI note");
                model.setPadNote (pad, win->getTextEditorContents ("note").getIntValue());
                repaint();
            }), false);
    }

    void DrumGridEditor::mouseDrag (const MouseEvent& e)
    {
        // Dragging up/down on the step you just clicked sets its velocity
        // continuously — the click-cycle covers the three usual levels, this
        // covers everything in between.
        if (dragVelNote.isValid())
        {
            const float dy = (float) (e.getDistanceFromDragStartY());
            // Distance is measured from mouse-down, so velocity must be based on
            // that same fixed starting value. Reusing the value written by the
            // previous drag event compounded the delta and made a slow drag race
            // to the minimum or maximum.
            const float v  = jlimit (0.05f, 1.0f, dragStartVelocity - dy * 0.004f);
            model.setNoteVelocity (dragVelNote, v);
            repaint();
            return;
        }

        if (! draggingLength || ! clip.isValid())
            return;
        const double winStart = model.clipOffsetSeconds (clip);
        const double step = jmax (1.0e-3, gridStep());
        const double src  = jmax (0.0, viewStart + (double) (e.position.x - padNameWidth) / pxPerSecond);
        const double end  = std::round (src / step) * step;
        // The handle lives in the MIDI Source's even musical time domain. Using
        // arrangement seconds here made an identical drag encode a different
        // beat length when the clip sat after a tempo change. For a looping
        // drum clip the visible handle is the pattern end, so resize that loop
        // unit; changing the arrangement length would leave the handle where it
        // was while silently changing how many repetitions play.
        const double newLength = jmax (step, end - winStart);
        if (model.midiClipSourceLoopLengthSeconds (clip) > 0.0)
            model.setMidiClipSourceLoopLengthSeconds (clip, newLength);
        else
            model.setMidiClipSourceLengthSeconds (clip, newLength, &model.undo);
        repaint();
    }

    void DrumGridEditor::mouseUp (const MouseEvent&)
    {
        draggingLength = false;
        dragVelNote = {};
    }

    void DrumGridEditor::mouseMove (const MouseEvent& e)
    {
        const bool over = overLengthHandle (e.position);
        if (over != hoverLenHandle)
        {
            hoverLenHandle = over;
            setMouseCursor (over ? MouseCursor::LeftRightResizeCursor : MouseCursor::NormalCursor);
            repaint();
        }
    }

    void DrumGridEditor::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& wheel)
    {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            const double anchor = viewStart + (e.position.x - padNameWidth) / pxPerSecond;
            pxPerSecond = jlimit (40.0f, 800.0f, pxPerSecond * (1.0f + wheel.deltaY * 1.5f));
            viewStart = jmax (0.0, anchor - (double) (e.position.x - padNameWidth) / pxPerSecond);
        }
        else
        {
            const float d = wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY;
            viewStart = jmax (0.0, viewStart - (double) d * 400.0 / pxPerSecond);
        }
        repaint();
    }

    void DrumGridEditor::zoomTime (float factor)
    {
        const float half = (float) (getWidth() - padNameWidth) * 0.5f;
        const double anchor = viewStart + (double) half / pxPerSecond;
        pxPerSecond = jlimit (40.0f, 800.0f, pxPerSecond * factor);
        viewStart = jmax (0.0, anchor - (double) half / pxPerSecond);
        repaint();
    }

    void DrumGridEditor::paint (Graphics& g)
    {
        g.fillAll (c::bg);
        if (! clip.isValid() || ! source().isValid())
            return;

        auto map = ProjectModel::getDrumMap (track());
        if (! map.isValid())
        {
            g.setColour (c::faint);
            g.drawText ("this track has no drum map", getLocalBounds(), Justification::centred);
            return;
        }

        const double step = gridStep();
        const auto ts = model.timeSignatureMap().atQuarter (
            (double) clip.getProperty (ids::start, 0.0));
        const double beat = music::secondsPerBeat (model.getBpm(), ts);
        const double visibleEnd = viewStart + (double) (getWidth() - padNameWidth) / pxPerSecond;

        // Per-lane colour spine (the Aero handoff's drum palette): each lane
        // reads as its own colour, cycling the per-kind tints.
        auto laneTint = [] (int lane) -> Colour
        {
            const Colour cols[] = { c::tDrum, c::tVox, c::accent2, c::tSyn,
                                    c::green2, c::tKeys, c::tBass, c::rec };
            return cols[(lane < 0 ? 0 : lane) % 8];
        };

        // Lanes.
        for (int lane = 0; lane < map.getNumChildren(); ++lane)
        {
            auto pad = map.getChild (lane);
            const int y = topRulerH + lane * laneHeight;

            g.setColour (lane % 2 == 0 ? c::bg.brighter (0.02f) : c::bg.darker (0.12f));
            g.fillRect (padNameWidth, y, getWidth() - padNameWidth, laneHeight);

            g.setColour (c::surface2);
            g.fillRect (0, y, padNameWidth, laneHeight - 1);
            // Lane colour dot, then the name.
            g.setColour (laneTint (lane));
            g.fillEllipse (8.0f, (float) y + (float) laneHeight * 0.5f - 4.0f, 8.0f, 8.0f);
            const int nameW = (int) padMuteBounds (lane).getX() - 4 - 22;
            g.setColour (c::text);
            g.setFont (theme::type::ui (13.0f, true));
            g.drawText (pad[ids::name].toString(), 22, y + 5, nameW, 18,
                        Justification::centredLeft);
            // The MIDI note that fires this lane (e.g. 36) — so it's clear which
            // key on a controller / in the piano roll triggers each drum - and
            // the choke group, so a pad that cuts another says so.
            g.setColour (c::dim);
            g.setFont (theme::type::mono (10.5f));
            juce::String detail = "note " + pad[ids::note].toString();
            if (const int chokeGrp = ProjectModel::getPadChokeGroup (pad); chokeGrp != 0)
                detail << "  choke " << chokeGrp;
            g.drawText (detail, 22, y + 23, nameW, 14, Justification::centredLeft);

            // Per-pad M / S chips.
            const bool muted  = ProjectModel::getPadMuted (pad);
            const bool soloed = ProjectModel::getPadSoloed (pad);
            auto chip = [&] (juce::Rectangle<float> target, const char* label, bool on, Colour onCol)
            {
                // Drawn a little inside its press target, so neighbours read apart.
                const auto r = target.reduced (2.0f);
                g.setColour (on ? onCol : c::surface3);
                g.fillRoundedRectangle (r, theme::radius::sm);
                g.setColour (on ? c::accentInk : c::dim);
                g.setFont (theme::type::ui (13.0f, true));
                g.drawText (label, r.toNearestInt(), Justification::centred);
            };
            chip (padMuteBounds (lane), "M", muted,  c::rec);
            chip (padSoloBounds (lane), "S", soloed, c::good);

            // The pad's options: three dots, as on every other row in the app.
            {
                const auto options = padOptionsBounds (lane);
                g.setColour (c::dim);
                for (int dot = -1; dot <= 1; ++dot)
                    g.fillEllipse (options.getCentreX() + (float) dot * 5.0f - 1.5f,
                                   options.getCentreY() - 1.5f, 3.0f, 3.0f);
            }

            // A silenced lane dims its whole row, so you can see at a glance
            // why a step you can see is not sounding.
            if (! ProjectModel::isPadAudible (map, (int) pad[ids::note]))
            {
                g.setColour (c::bg.withAlpha (0.55f));
                g.fillRect (padNameWidth, y, getWidth() - padNameWidth, laneHeight);
            }
        }

        // Grid columns - drawn per SLOT, because a swung grid's columns are not
        // evenly spaced and a step has to be drawn where it will actually land.
        for (double slot = std::floor (viewStart / step) - 1.0; slot * step < visibleEnd; slot += 1.0)
        {
            const double t = music::swungSlotTime (slot, step, gridSwing);
            const float x = (float) padNameWidth + (float) ((t - viewStart) * pxPerSecond);
            if (x < (float) padNameWidth) continue;
            const bool isBeat = std::abs (std::remainder (slot * step, beat)) < step * 0.25;
            g.setColour (isBeat ? c::line : c::lineSoft);
            g.drawVerticalLine ((int) x, (float) topRulerH,
                                (float) (topRulerH + map.getNumChildren() * laneHeight));
        }

        // Steps (notes on mapped pads) + count of hidden (unmapped) notes.
        int hidden = 0;
        for (auto note : notes())
        {
            const int noteNum = note[ids::note];
            int lane = -1;
            for (int i = 0; i < map.getNumChildren(); ++i)
                if ((int) map.getChild (i)[ids::note] == noteNum) { lane = i; break; }

            if (lane < 0) { ++hidden; continue; }

            const double s = model.noteStartSeconds (note);
            const float x = (float) padNameWidth + (float) ((s - viewStart) * pxPerSecond);
            const float w = (float) (model.noteLengthSeconds (note) * pxPerSecond);
            if (x + w < (float) padNameWidth || x > (float) getWidth()) continue;

            const float vel = note[ids::velocity];
            const auto  lt  = laneTint (lane);
            Rectangle<float> cell (x + 1.0f, (float) (topRulerH + lane * laneHeight) + 3.0f,
                                   jmax (6.0f, w - 2.0f), (float) laneHeight - 6.0f);
            if (theme::chrome::glossy())
            {
                // Gel pad: lane-tint gradient (lifted top, dark bottom) + top
                // sheen. The tint darkens with velocity so a ghost note reads
                // as quiet here too, not only in the flat theme.
                const auto vt = lt.interpolatedWith (c::surface2, (1.0f - vel) * 0.55f);
                g.setColour (c::shadow);
                g.fillRoundedRectangle (cell.translated (0.0f, 1.0f), 4.0f);
                g.setGradientFill ({ vt.interpolatedWith (Colours::white, 0.18f), cell.getX(), cell.getY(),
                                     vt.interpolatedWith (Colours::black, 0.22f), cell.getX(), cell.getBottom(), false });
                g.fillRoundedRectangle (cell, 4.0f);
                g.setColour (Colours::white.withAlpha (0.32f));
                g.fillRoundedRectangle (cell.withHeight (jmax (2.0f, cell.getHeight() * 0.45f)).reduced (1.0f, 0.8f), 3.0f);
            }
            else
            {
                g.setColour (lt.withAlpha (0.45f + 0.55f * vel));
                g.fillRoundedRectangle (cell, 3.0f);
            }

            // A velocity bar along the bottom of the step. Brightness alone is
            // hard to read across two themes and a dozen lane tints; a bar has
            // a length you can compare between steps at a glance.
            {
                auto bar = cell.reduced (2.0f, 0.0f).removeFromBottom (3.0f).translated (0.0f, -1.5f);
                g.setColour (Colours::black.withAlpha (0.35f));
                g.fillRoundedRectangle (bar, 1.5f);
                g.setColour (Colours::white.withAlpha (0.75f));
                g.fillRoundedRectangle (bar.withWidth (jmax (1.5f, bar.getWidth() * vel)), 1.5f);
            }

            // Accents get a bright cap so the loudest hits stand out even when
            // the whole pattern is dense.
            if (vel >= 0.95f)
            {
                g.setColour (c::accent2);
                g.fillRoundedRectangle (cell.reduced (2.0f, 0.0f).withHeight (2.5f).translated (0.0f, 1.5f), 1.25f);
            }
        }

        if (hidden > 0)
        {
            g.setColour (c::faint);
            g.setFont (theme::type::caption());
            g.drawText (String (hidden) + " note(s) outside the drum map - preserved, edit in piano view",
                        getLocalBounds().removeFromBottom (16).reduced (8, 0),
                        Justification::centredRight);
        }

        // ── Clip-length ruler (top strip) ─────────────────────────────────────
        // Bar numbers + a highlighted span for the clip's length, ending in a
        // draggable handle: drag it to make the loop longer/shorter (snapped to
        // the selected grid).
        {
            const double winStart = model.clipOffsetSeconds (clip);
            const auto ts = model.timeSignatureMap().atQuarter (
                (double) clip.getProperty (ids::start, 0.0));
            const double bar = music::secondsPerBar (model.getBpm(), ts);

            g.setColour (c::surface);
            g.fillRect (0, 0, getWidth(), topRulerH);

            if (bar > 0.0)
            {
                g.setFont (theme::type::meta());
                for (double t = std::floor (viewStart / bar) * bar; t < visibleEnd; t += bar)
                {
                    const float x = xForTime (t);
                    if (x < (float) padNameWidth) continue;
                    g.setColour (c::lineSoft);
                    g.drawVerticalLine ((int) x, (float) topRulerH - 5.0f, (float) topRulerH);
                    g.setColour (c::dim);
                    g.drawText (String ((int) std::llround (t / bar) + 1),
                                (int) x + 3, 0, 32, topRulerH - 3, Justification::centredLeft);
                }
            }

            const float sx = jmax ((float) padNameWidth, xForTime (winStart));
            const float ex = clipEndX();
            if (ex > sx)
            {
                g.setColour (c::accent.withAlpha (0.30f));
                g.fillRect (sx, 1.0f, ex - sx, (float) topRulerH - 2.0f);
            }
            if (ex >= (float) padNameWidth && ex <= (float) getWidth())
            {
                const bool active = draggingLength || hoverLenHandle;
                g.setColour (active ? c::accent : c::accent2);
                g.fillRect (ex - 1.5f, 0.0f, 3.0f, (float) topRulerH);
                Path tab;
                tab.addTriangle (ex - 6.0f, 0.0f, ex + 6.0f, 0.0f, ex, 7.0f);
                g.fillPath (tab);
            }

            g.setColour (c::line);
            g.fillRect (0, topRulerH - 1, getWidth(), 1);
        }

        // Playhead: map song time into this clip's source window (like the piano
        // roll) and draw a line down the grid below the top ruler.
        if (playheadSong >= 0.0 && clip.isValid())
        {
            const double clipStart = model.clipStartSeconds (clip);
            const double clipLen   = model.clipLengthSeconds (clip);
            if (playheadSong >= clipStart && playheadSong <= clipStart + clipLen)
            {
                // A looping clip plays the pattern over and over, so the
                // playhead has to WRAP inside it - otherwise it walks off the
                // right-hand edge on the second repeat and the grid looks dead.
                const double pat = patternLengthSeconds();
                const double offset = model.clipOffsetSeconds (clip);
                double into = model.songSecondsToMidiSourceSeconds (clip, playheadSong) - offset;
                if (pat > 0.0) into = std::fmod (into, pat);
                const double srcT = offset + into;
                const float  px   = xForTime (srcT);
                if (px >= (float) padNameWidth)
                    theme::chrome::playhead (g, px, (float) topRulerH, (float) getHeight());
            }
        }
    }
}
