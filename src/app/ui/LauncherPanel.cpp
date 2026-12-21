#include "LauncherPanel.h"
#include "LauncherModelSync.h"
#include "AccessibilityText.h"
#include "EmptyState.h"
#include "theme/Tokens.h"
#include "../io/AudioFileDrop.h"

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;

    static Colour dumpsterTint (const ValueTree& track)
    {
        if (track.hasProperty (ids::colour))
            return Colour ((juce::uint32) (int) track[ids::colour]);
        return theme::trackDefaultColour (track.getParent().indexOf (track));
    }

    static String launcherFollowName (LauncherFollowAction action)
    {
        switch (action)
        {
            case LauncherFollowAction::next:     return "Next clip";
            case LauncherFollowAction::previous: return "Previous clip";
            case LauncherFollowAction::random:   return "Random clip";
            case LauncherFollowAction::stop:     return "Stop";
            case LauncherFollowAction::target:   return "Jump";
            case LauncherFollowAction::none:     break;
        }
        return "Off";
    }

    static String launcherFollowSummary (const ProjectModel& model, const ValueTree& slot,
                                         bool compact)
    {
        const auto action = ProjectModel::getLauncherFollowAction (slot);
        if (action == LauncherFollowAction::none)
            return {};

        String actionName;
        switch (action)
        {
            case LauncherFollowAction::next:     actionName = compact ? "NEXT" : "next clip"; break;
            case LauncherFollowAction::previous: actionName = compact ? "PREV" : "previous clip"; break;
            case LauncherFollowAction::random:   actionName = compact ? "RND"  : "random clip"; break;
            case LauncherFollowAction::stop:     actionName = compact ? "STOP" : "stop"; break;
            case LauncherFollowAction::target:
            {
                const int scene = ProjectModel::getLauncherFollowTarget (slot);
                const auto target = model.launcherSlotAt (slot[ids::trackRef].toString(), scene);
                actionName = compact ? juce::String::fromUTF8 ("→") + String (scene + 1)
                                     : "jump to " + (target.isValid()
                                         ? target[ids::name].toString() + " (scene " + String (scene + 1) + ")"
                                         : "missing scene " + String (scene + 1));
                break;
            }
            case LauncherFollowAction::none: break;
        }

        const int loops = ProjectModel::getLauncherFollowLoops (slot);
        const int chance = roundToInt (ProjectModel::getLauncherFollowChance (slot) * 100.0);
        if (compact)
            return actionName + juce::String::fromUTF8 (" ×") + String (loops) + (chance < 100 ? " " + String (chance) + "%" : "");
        return actionName + " after " + String (loops) + (loops == 1 ? " loop" : " loops")
             + (chance < 100 ? " at " + String (chance) + "% chance" : "");
    }

    // ─────────────────────────────────────────────────────────────────────────
    LauncherPanel::LauncherPanel (ProjectModel& m) : model (m)
    {
        model.state.addListener (this);
        setWantsKeyboardFocus (true);
        setTitle ("Dumpster clip launcher");
        setDescription ("A keyboard-navigable grid of reusable clips. Arrow keys move, "
                        "Return launches or creates, and Delete removes the selected clip.");

        addAndMakeVisible (captureButton);
        captureButton.setClickingTogglesState (false);   // host owns the armed state
        captureButton.setTooltip ("Record your launches into the arrangement as clips");
        captureButton.onClick = [this] { if (onCaptureToggle) onCaptureToggle(); };

        addAndMakeVisible (stopAllButton);
        stopAllButton.setTooltip ("Stop every playing cell (on the next quantum)");
        stopAllButton.onClick = [this] { if (onStopAll) onStopAll(); };

        addAndMakeVisible (quantumBox);
        quantumBox.addItem ("Launch: bar",     1);
        quantumBox.addItem ("Launch: beat",    2);
        quantumBox.addItem ("Launch: instant", 3);
        quantumBox.setSelectedId (1, dontSendNotification);
        quantumBox.setTooltip ("When clicked cells actually start playing");
        quantumBox.onChange = [this]
        {
            if (onQuantumChanged) onQuantumChanged (quantumBox.getSelectedId() - 1);
        };

        addAndMakeVisible (newClipButton);
        newClipButton.setTooltip ("Make a new looping MIDI clip in the selected empty cell "
                                  "(double-clicking the cell does the same)");
        newClipButton.onClick = [this]
        {
            if (selCol >= 0 && selCol < (int) columns.size() && selRow >= 0 && onCreateMidiSlot)
                onCreateMidiSlot (columns[(size_t) selCol].trackId, selRow);
        };
        addAndMakeVisible (editCellButton);
        editCellButton.setTooltip ("Open the selected cell's notes in the MIDI editor "
                                   "(double-clicking the cell does the same)");
        editCellButton.onClick = [this]
        {
            if (auto slot = slotAt (selCol, selRow); slot.isValid() && onEditSlot)
                onEditSlot (slot);
        };
        addAndMakeVisible (cellMenuButton);
        cellMenuButton.setTitle ("More cell actions");
        cellMenuButton.setTooltip ("Everything else you can do with the selected cell "
                                   "(right-clicking the cell opens the same menu)");
        cellMenuButton.onClick = [this]
        {
            if (auto slot = slotAt (selCol, selRow); slot.isValid())
                showCellMenu (slot);
        };

        addAndMakeVisible (header);
        addAndMakeVisible (scenes);
        addAndMakeVisible (viewport);
        viewport.setViewedComponent (&grid, false);
        viewport.setScrollBarsShown (true, true);
        viewport.setScrollBarThickness (14);
        viewport.onScroll = [this]
        {
            header.repaint();   // frozen strips track the grid's scroll offset
            scenes.repaint();
        };

        rebuild();
    }

    LauncherPanel::~LauncherPanel()
    {
        model.state.removeListener (this);
    }

    void LauncherPanel::setCaptureArmed (bool on)
    {
        captureArmed = on;
        captureButton.setColour (TextButton::buttonColourId, on ? c::rec : c::surface3);
        captureButton.setColour (TextButton::textColourOffId, on ? Colours::white : c::text);
        captureButton.setButtonText (on ? "Capturing..." : "Capture");
        repaint();
    }

    void LauncherPanel::rebuild()
    {
        columns.clear();
        for (int i = 0; i < model.tracks().getNumChildren(); ++i)
        {
            auto track = model.tracks().getChild (i);
            const auto kind = track[ids::kind].toString();
            if (kind == "audio" || kind == "midi")
                columns.push_back ({ i, track[ids::id].toString(), kind });
        }

        int maxScene = -1;
        for (const auto slot : model.clipLauncher())
            maxScene = jmax (maxScene, (int) slot[ids::sceneIndex]);
        numRows = jmax ((int) kMinRows, maxScene + 2);

        playing.assign (columns.size(), -1);
        queued.assign  (columns.size(), -1);
        pos.assign     (columns.size(), 0.0f);

        if (columns.empty())
        {
            selCol = -1;
            selRow = -1;
        }
        else
        {
            if (selCol >= (int) columns.size()) selCol = (int) columns.size() - 1;
            if (selRow >= numRows)              selRow = numRows - 1;
        }

        grid.setSize ((int) columns.size() * kCellW, numRows * kRowH);
        header.repaint();
        scenes.repaint();
        repaint();
        refreshCellButtons();
    }

    void LauncherPanel::updateFromEngine (const int* playingScenes, const int* queuedScenes,
                                          const float* positions, int numTracks)
    {
        for (size_t colIdx = 0; colIdx < columns.size(); ++colIdx)
        {
            const int t = columns[colIdx].trackIndex;
            if (t < numTracks)
            {
                playing[colIdx] = playingScenes[t];
                queued[colIdx]  = queuedScenes[t];
                pos[colIdx]     = positions[t];
            }
        }
        pulse += 0.12f;
        if (pulse > MathConstants<float>::twoPi) pulse -= MathConstants<float>::twoPi;
        grid.repaint();
        header.repaint();
    }

    ValueTree LauncherPanel::slotAt (int col, int row) const
    {
        if (col < 0 || col >= (int) columns.size() || row < 0)
            return {};
        return model.launcherSlotAt (columns[(size_t) col].trackId, row);
    }

    void LauncherPanel::launchCell (int col, int row)
    {
        if (col >= 0 && col < (int) columns.size() && slotAt (col, row).isValid() && onLaunch)
            onLaunch (columns[(size_t) col].trackIndex, row);
    }

    bool LauncherPanel::cellForScreen (Point<int> screenPos, const String& sourceType,
                                       String& trackIdOut, int& sceneOut) const
    {
        if (! viewport.getLocalBounds().contains (viewport.getLocalPoint (nullptr, screenPos)))
            return false;
        const auto local = grid.getLocalPoint (nullptr, screenPos);
        if (local.getX() < 0 || local.getY() < 0)
            return false;
        const int col = local.getX() / kCellW;
        const int row = local.getY() / kRowH;
        if (col < 0 || col >= (int) columns.size() || row < 0 || row >= numRows)
            return false;
        if (columns[(size_t) col].kind != sourceType)
            return false;
        trackIdOut = columns[(size_t) col].trackId;
        sceneOut   = row;
        return true;
    }

    // ── Layout / panel chrome ────────────────────────────────────────────────
    void LauncherPanel::resized()
    {
        auto r = getLocalBounds();

        auto bar = r.removeFromTop (kToolbarH).reduced (s::sm, (kToolbarH - theme::metrics::control) / 2);
        captureButton.setBounds (bar.removeFromLeft (92));
        bar.removeFromLeft (s::sm);
        quantumBox.setBounds (bar.removeFromLeft (148));
        stopAllButton.setBounds (bar.removeFromRight (84));
        bar.removeFromLeft (s::md);
        // The selected cell's own actions. In a narrow dock the ones that do
        // not fit are left out rather than squeezed; the cell still answers a
        // double-click and a right-click.
        for (auto* button : { &newClipButton, &editCellButton, &cellMenuButton })
        {
            const int width = button == &newClipButton ? 92 : 68;
            const bool fits = bar.getWidth() >= width + s::sm;
            button->setVisible (fits);
            if (fits)
            {
                button->setBounds (bar.removeFromLeft (width));
                bar.removeFromLeft (s::xs);
            }
        }

        header.setBounds (r.getX() + kSceneW, r.getY(), r.getWidth() - kSceneW, kHeaderH);
        r.removeFromTop (kHeaderH);
        scenes.setBounds (r.removeFromLeft (kSceneW));
        viewport.setBounds (r);

        grid.setSize (jmax ((int) columns.size() * kCellW, 1), numRows * kRowH);
    }

    void LauncherPanel::paint (Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());
        theme::chrome::bar (g, getLocalBounds().removeFromTop (kToolbarH).toFloat(), c::surface2);
        g.setGradientFill ({ c::accent2.withAlpha (0.48f), 0.0f, (float) (kToolbarH - 1),
                             c::accent.withAlpha (0.16f), (float) getWidth(),
                             (float) (kToolbarH - 1), false });
        g.fillRect (0, kToolbarH - 1, getWidth(), 1);

        if (columns.empty())
            paintEmptyState (g, getLocalBounds().withTrimmedTop (kToolbarH).reduced (20),
                             EmptyStateIcon::clips, "Nothing in the Dumpster yet",
                             "Select an audio or MIDI clip, press More on the bar that appears, "
                             "then choose Add to Dumpster.");
    }

    bool LauncherPanel::keyPressed (const KeyPress& key)
    {
        if (columns.empty())
            return false;

        auto clampSel = [this]
        {
            selCol = jlimit (0, (int) columns.size() - 1, selCol < 0 ? 0 : selCol);
            selRow = jlimit (0, numRows - 1, selRow < 0 ? 0 : selRow);
        };

        if (key == KeyPress::leftKey)  { clampSel(); selCol = jmax (0, selCol - 1); revealAndAnnounceSelection(); return true; }
        if (key == KeyPress::rightKey) { clampSel(); selCol = jmin ((int) columns.size() - 1, selCol + 1); revealAndAnnounceSelection(); return true; }
        if (key == KeyPress::upKey)    { clampSel(); selRow = jmax (0, selRow - 1); revealAndAnnounceSelection(); return true; }
        if (key == KeyPress::downKey)  { clampSel(); selRow = jmin (numRows - 1, selRow + 1); revealAndAnnounceSelection(); return true; }

        if (key == KeyPress::returnKey && selCol >= 0 && selCol < (int) columns.size()
            && selRow >= 0 && selRow < numRows)
        {
            if (slotAt (selCol, selRow).isValid())
                launchCell (selCol, selRow);
            else if (columns[(size_t) selCol].kind == "midi" && onCreateMidiSlot)
                onCreateMidiSlot (columns[(size_t) selCol].trackId, selRow);
            return true;
        }
        if ((key == KeyPress::deleteKey || key == KeyPress::backspaceKey) && selCol >= 0)
        {
            if (auto slot = slotAt (selCol, selRow); slot.isValid())
            {
                const auto removedName = slot[ids::name].toString();
                model.undo.beginNewTransaction ("Remove Dumpster clip");
                model.removeLauncherSlot (slot);
                AccessibilityHandler::postAnnouncement (
                    "Removed " + (removedName.isNotEmpty() ? removedName : String ("clip")),
                    AccessibilityHandler::AnnouncementPriority::medium);
            }
            return true;
        }
        return false;
    }

    String LauncherPanel::selectedCellAccessibilityText() const
    {
        if (columns.empty())
            return "No audio or MIDI tracks";
        if (selCol < 0 || selRow < 0 || selCol >= (int) columns.size())
            return "No cell selected; use an arrow key to select the first cell";

        const auto& column = columns[(size_t) selCol];
        const auto track = model.tracks().getChild (column.trackIndex);
        const auto slot = slotAt (selCol, selRow);
        auto text = launcherCellAccessibilityText (
            track[ids::name].toString(), selRow,
            slot.isValid() ? slot[ids::name].toString() : String(),
            column.kind == "midi",
            selCol < (int) playing.size() && playing[(size_t) selCol] == selRow,
            selCol < (int) queued.size()  && queued [(size_t) selCol] == selRow);
        if (slot.isValid())
            if (const auto follow = launcherFollowSummary (model, slot, false); follow.isNotEmpty())
                text += "; follows: " + follow;
        return text;
    }

    void LauncherPanel::selectCellForAccessibility()
    {
        if (columns.empty()) return;
        selCol = jlimit (0, (int) columns.size() - 1, selCol < 0 ? 0 : selCol);
        selRow = jlimit (0, numRows - 1, selRow < 0 ? 0 : selRow);
        grabKeyboardFocus();
        revealAndAnnounceSelection();
    }

    void LauncherPanel::revealAndAnnounceSelection()
    {
        if (selCol < 0 || selRow < 0) return;
        const Rectangle<int> cell (selCol * kCellW, selRow * kRowH, kCellW, kRowH);
        auto view = viewport.getViewArea();
        int x = view.getX(), y = view.getY();
        if (cell.getX() < view.getX()) x = cell.getX();
        else if (cell.getRight() > view.getRight()) x = cell.getRight() - view.getWidth();
        if (cell.getY() < view.getY()) y = cell.getY();
        else if (cell.getBottom() > view.getBottom()) y = cell.getBottom() - view.getHeight();
        viewport.setViewPosition (jmax (0, x), jmax (0, y));
        grid.repaint();
        refreshCellButtons();
        AccessibilityHandler::postAnnouncement (
            selectedCellAccessibilityText(), AccessibilityHandler::AnnouncementPriority::medium);
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (AccessibilityEvent::valueChanged);
    }

    std::unique_ptr<AccessibilityHandler> LauncherPanel::createAccessibilityHandler()
    {
        struct Value final : AccessibilityTextValueInterface
        {
            explicit Value (LauncherPanel& p) : panel (p) {}
            bool isReadOnly() const override { return true; }
            String getCurrentValueAsString() const override
            {
                return panel.selectedCellAccessibilityText();
            }
            void setValueAsString (const String&) override {}
            LauncherPanel& panel;
        };

        AccessibilityActions actions;
        actions.addAction (AccessibilityActionType::focus,
                           [this] { selectCellForAccessibility(); });
        actions.addAction (AccessibilityActionType::press,
                           [this]
                           {
                               selectCellForAccessibility();
                               keyPressed (KeyPress (KeyPress::returnKey));
                           });
        actions.addAction (AccessibilityActionType::showMenu,
                           [this]
                           {
                               if (auto slot = slotAt (selCol, selRow); slot.isValid())
                                   showCellMenu (slot);
                           });
        return std::make_unique<AccessibilityHandler> (
            *this, AccessibilityRole::group, std::move (actions),
            AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
    }

    void LauncherPanel::refreshCellButtons()
    {
        const bool inGrid = selCol >= 0 && selCol < (int) columns.size()
                         && selRow >= 0 && selRow < numRows;
        const auto slot = inGrid ? slotAt (selCol, selRow) : ValueTree();
        const bool midiColumn = inGrid && columns[(size_t) selCol].kind == "midi";
        const auto source = slot.isValid() ? model.getSourceById (slot[ids::contentRef].toString())
                                           : ValueTree();
        newClipButton.setEnabled (inGrid && ! slot.isValid() && midiColumn);
        editCellButton.setEnabled (source.isValid() && source[ids::type].toString() == "midi");
        cellMenuButton.setEnabled (slot.isValid());
    }

    void LauncherPanel::showCellMenu (ValueTree slot)
    {
        auto source = model.getSourceById (slot[ids::contentRef].toString());
        const bool isMidi = source.isValid() && source[ids::type].toString() == "midi";

        PopupMenu menu;
        if (isMidi)
            menu.addItem (3, "Edit notes");
        menu.addItem (1, "Rename...");

        const auto currentAction = ProjectModel::getLauncherFollowAction (slot);
        const int currentLoops = ProjectModel::getLauncherFollowLoops (slot);
        const double currentChance = ProjectModel::getLauncherFollowChance (slot);
        const int currentTarget = ProjectModel::getLauncherFollowTarget (slot);

        PopupMenu followMenu;
        followMenu.addItem (100 + (int) LauncherFollowAction::none, "Off", true,
                            currentAction == LauncherFollowAction::none);
        followMenu.addSeparator();
        for (const auto action : { LauncherFollowAction::next, LauncherFollowAction::previous,
                                   LauncherFollowAction::random, LauncherFollowAction::stop })
            followMenu.addItem (100 + (int) action, launcherFollowName (action), true,
                                currentAction == action);

        PopupMenu targetMenu;
        for (const auto candidate : model.clipLauncher())
        {
            if (candidate[ids::trackRef].toString() != slot[ids::trackRef].toString()
                || candidate == slot)
                continue;
            const int scene = (int) candidate[ids::sceneIndex];
            targetMenu.addItem (1000 + scene,
                candidate[ids::name].toString() + juce::String::fromUTF8 (" · Scene ") + String (scene + 1), true,
                currentAction == LauncherFollowAction::target && currentTarget == scene);
        }
        if (targetMenu.getNumItems() == 0)
            targetMenu.addItem (999, "No other clips on this track", false, false);
        followMenu.addSubMenu ("Jump to clip", targetMenu);

        PopupMenu loopMenu;
        for (const int loops : { 1, 2, 4, 8, 16, 32 })
            loopMenu.addItem (200 + loops, String (loops) + (loops == 1 ? " loop" : " loops"),
                              true, currentLoops == loops);
        followMenu.addSubMenu ("After", loopMenu, currentAction != LauncherFollowAction::none);

        PopupMenu chanceMenu;
        for (const int chance : { 25, 50, 75, 100 })
            chanceMenu.addItem (300 + chance, String (chance) + "%", true,
                                roundToInt (currentChance * 100.0) == chance);
        followMenu.addSubMenu ("Chance", chanceMenu, currentAction != LauncherFollowAction::none);
        menu.addSubMenu (launcherFollowSummary (model, slot, false).isNotEmpty()
                           ? juce::String::fromUTF8 ("Follow · ") + launcherFollowSummary (model, slot, false)
                           : "Follow action", followMenu);
        menu.addSeparator();
        menu.addItem (2, "Remove from Dumpster");

        menu.showMenuAsync (PopupMenu::Options(),
            [safe = Component::SafePointer<LauncherPanel> (this), slot] (int r) mutable
            {
                if (safe == nullptr) return;
                if (r == 1)
                {
                    auto* win = new AlertWindow ("Rename clip", {}, MessageBoxIconType::NoIcon);
                    win->addTextEditor ("name", slot[ids::name].toString());
                    win->addButton ("Rename", 1, KeyPress (KeyPress::returnKey));
                    win->addButton ("Cancel", 0, KeyPress (KeyPress::escapeKey));
                    win->enterModalState (true, ModalCallbackFunction::create (
                        [safe, slot, win] (int result) mutable
                        {
                            if (result == 1 && safe != nullptr)
                            {
                                safe->model.undo.beginNewTransaction ("Rename Dumpster clip");
                                safe->model.setLauncherSlotName (slot,
                                    win->getTextEditorContents ("name").trim());
                            }
                        }), true);
                }
                else if (r == 2)
                {
                    safe->model.undo.beginNewTransaction ("Remove Dumpster clip");
                    safe->model.removeLauncherSlot (slot);
                }
                else if (r == 3 && safe->onEditSlot)
                {
                    safe->onEditSlot (slot);
                }
                else if (r >= 100 && r <= 100 + (int) LauncherFollowAction::target)
                {
                    safe->model.undo.beginNewTransaction ("Set clip follow action");
                    safe->model.setLauncherFollowAction (slot,
                        sanitiseLauncherFollowAction (r - 100),
                        ProjectModel::getLauncherFollowLoops (slot),
                        ProjectModel::getLauncherFollowChance (slot),
                        ProjectModel::getLauncherFollowTarget (slot));
                }
                else if (r >= 200 && r <= 264)
                {
                    safe->model.undo.beginNewTransaction ("Set follow loop count");
                    safe->model.setLauncherFollowAction (slot,
                        ProjectModel::getLauncherFollowAction (slot), r - 200,
                        ProjectModel::getLauncherFollowChance (slot),
                        ProjectModel::getLauncherFollowTarget (slot));
                }
                else if (r >= 300 && r <= 400)
                {
                    safe->model.undo.beginNewTransaction ("Set follow chance");
                    safe->model.setLauncherFollowAction (slot,
                        ProjectModel::getLauncherFollowAction (slot),
                        ProjectModel::getLauncherFollowLoops (slot), (r - 300) / 100.0,
                        ProjectModel::getLauncherFollowTarget (slot));
                }
                else if (r >= 1000 && r < 1512)
                {
                    safe->model.undo.beginNewTransaction ("Set follow target");
                    safe->model.setLauncherFollowAction (slot, LauncherFollowAction::target,
                        ProjectModel::getLauncherFollowLoops (slot),
                        ProjectModel::getLauncherFollowChance (slot), r - 1000);
                }
            });
    }

    // ── HeaderView (frozen track names + stop squares) ───────────────────────
    void LauncherPanel::HeaderView::paint (Graphics& g)
    {
        theme::chrome::bar (g, getLocalBounds().toFloat(), c::surface2);
        const int scrollX = owner.viewport.getViewPositionX();

        for (size_t colIdx = 0; colIdx < owner.columns.size(); ++colIdx)
        {
            auto track = owner.model.tracks().getChild (owner.columns[colIdx].trackIndex);
            auto head = Rectangle<float> ((float) ((int) colIdx * kCellW - scrollX), 0.0f,
                                          (float) kCellW, (float) getHeight()).reduced (2.0f, 3.0f);
            if (head.getRight() < 0.0f || head.getX() > (float) getWidth())
                continue;

            const auto tint = dumpsterTint (track);
            g.setGradientFill ({ tint.brighter (0.08f).withAlpha (0.34f), head.getX(), head.getY(),
                                 tint.darker (0.32f).withAlpha (0.18f), head.getX(),
                                 head.getBottom(), false });
            g.fillRoundedRectangle (head, 4.0f);
            g.setColour (tint.withAlpha (0.72f));
            g.fillRoundedRectangle (head.withWidth (2.0f), 1.0f);
            g.setColour (c::text);
            g.setFont (theme::type::caption());
            g.drawText (track[ids::name].toString(),
                        head.reduced (6.0f, 0.0f).withTrimmedRight (16.0f).toNearestInt(),
                        Justification::centredLeft, true);

            auto stopBox = head.removeFromRight (14.0f).withSizeKeepingCentre (9.0f, 9.0f);
            g.setColour (owner.playing[colIdx] >= 0 ? c::rec : c::dim.withAlpha (0.6f));
            g.fillRoundedRectangle (stopBox, 1.5f);
        }

        g.setColour (c::line);
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
    }

    void LauncherPanel::HeaderView::mouseDown (const MouseEvent& e)
    {
        const int scrollX = owner.viewport.getViewPositionX();
        const int col = ((int) e.position.x + scrollX) / kCellW;
        if (col >= 0 && col < (int) owner.columns.size() && owner.onStopTrack)
            owner.onStopTrack (owner.columns[(size_t) col].trackIndex);
    }

    // ── SceneStrip (frozen scene-launch buttons) ─────────────────────────────
    void LauncherPanel::SceneStrip::paint (Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());
        const int scrollY = owner.viewport.getViewPositionY();

        for (int row = 0; row < owner.numRows; ++row)
        {
            auto box = Rectangle<float> (0.0f, (float) (row * kRowH - scrollY),
                                         (float) kSceneW, (float) kRowH).reduced (6.0f, 5.0f);
            if (box.getBottom() < 0.0f || box.getY() > (float) getHeight())
                continue;

            g.setGradientFill ({ c::surface3.brighter (0.045f), box.getX(), box.getY(),
                                 c::surface2, box.getX(), box.getBottom(), false });
            g.fillRoundedRectangle (box, 4.0f);
            g.setColour (c::line);
            g.drawRoundedRectangle (box.reduced (0.5f), 4.0f, 1.0f);
            g.setColour (c::dim);
            Path tri;
            tri.addTriangle (box.getX() + 7.0f, box.getCentreY() - 4.0f,
                             box.getX() + 7.0f, box.getCentreY() + 4.0f,
                             box.getX() + 13.0f, box.getCentreY());
            g.fillPath (tri);
            g.setFont (theme::type::caption());
            g.drawText (String (row + 1), box.withTrimmedLeft (16.0f).toNearestInt(),
                        Justification::centredLeft, false);
        }

        g.setColour (c::line);
        g.fillRect (getWidth() - 1, 0, 1, getHeight());
    }

    void LauncherPanel::SceneStrip::mouseDown (const MouseEvent& e)
    {
        const int scrollY = owner.viewport.getViewPositionY();
        const int row = ((int) e.position.y + scrollY) / kRowH;
        if (row < 0 || row >= owner.numRows || ! owner.onLaunch)
            return;
        for (size_t colIdx = 0; colIdx < owner.columns.size(); ++colIdx)
            if (owner.slotAt ((int) colIdx, row).isValid())
                owner.onLaunch (owner.columns[colIdx].trackIndex, row);
    }

    // ── GridView (the cells) ─────────────────────────────────────────────────
    void LauncherPanel::GridView::paint (Graphics& g)
    {
        g.fillAll (c::bg);

        for (int row = 0; row < owner.numRows; ++row)
        {
            if ((row & 1) != 0)
            {
                g.setColour (c::surface2.withAlpha (0.20f));
                g.fillRect (0, row * kRowH, getWidth(), kRowH);
            }

            for (size_t colIdx = 0; colIdx < owner.columns.size(); ++colIdx)
            {
                auto cell = Rectangle<float> ((float) ((int) colIdx * kCellW),
                                              (float) (row * kRowH),
                                              (float) kCellW, (float) kRowH).reduced (2.0f);
                auto slot = owner.slotAt ((int) colIdx, row);
                auto track = owner.model.tracks().getChild (owner.columns[colIdx].trackIndex);
                const auto tint = dumpsterTint (track);
                const bool isSel   = owner.selCol == (int) colIdx && owner.selRow == row;
                const bool isHover = hoverCol == (int) colIdx && row >= hoverRow
                                  && row < hoverRow + jmax (1, hoverFileCount);
                const auto hoverColour = hoverValid ? c::good : c::rec;

                if (! slot.isValid())
                {
                    g.setColour (c::bg.brighter (isHover ? 0.06f : 0.02f));
                    g.fillRoundedRectangle (cell, theme::radius::sm);
                    g.setColour (isHover ? hoverColour.withAlpha (0.86f) : c::lineSoft);
                    g.drawRoundedRectangle (cell, theme::radius::sm, isHover ? 1.5f : 1.0f);

                    // MIDI columns hint at their create gesture.
                    if (owner.columns[colIdx].kind == "midi")
                    {
                        g.setColour (c::faint.withAlpha (0.5f));
                        g.setFont (theme::type::meta());
                        g.drawText ("+", cell.toNearestInt(), Justification::centred, false);
                    }
                    if (isSel)
                    {
                        g.setColour (c::focusRing);
                        g.drawRoundedRectangle (cell.expanded (1.0f), theme::radius::sm, 1.5f);
                    }
                    continue;
                }

                const bool isPlaying = owner.playing[colIdx] == row;
                const bool isQueued  = owner.queued[colIdx] == row;

                g.setGradientFill ({ tint.brighter (0.12f).withAlpha (isPlaying ? 1.0f : 0.58f),
                                     cell.getX(), cell.getY(),
                                     tint.darker (0.36f).withAlpha (isPlaying ? 0.88f : 0.34f),
                                     cell.getX(), cell.getBottom(), false });
                g.fillRoundedRectangle (cell, theme::radius::sm);

                if (isPlaying)
                {
                    auto prog = cell.reduced (2.0f);
                    prog = prog.withTop (prog.getBottom() - 3.0f)
                               .withWidth (prog.getWidth()
                                           * jlimit (0.0f, 1.0f, owner.pos[colIdx]));
                    g.setColour (Colours::white.withAlpha (0.85f));
                    g.fillRoundedRectangle (prog, 1.5f);
                }

                if (isQueued)
                {
                    g.setColour (c::accent.withAlpha (0.55f + 0.4f * std::sin (owner.pulse)));
                    g.drawRoundedRectangle (cell, theme::radius::sm, 2.0f);
                }
                else
                {
                    g.setColour (isPlaying ? Colours::white.withAlpha (0.8f)
                                           : tint.darker (0.4f));
                    g.drawRoundedRectangle (cell, theme::radius::sm, isPlaying ? 1.5f : 1.0f);
                }

                if (isSel)
                {
                    g.setColour (c::focusRing);
                    g.drawRoundedRectangle (cell.expanded (1.0f), theme::radius::sm, 1.5f);
                }

                if (isHover)
                {
                    g.setColour (hoverColour.withAlpha (0.92f));
                    g.drawRoundedRectangle (cell.expanded (1.0f), theme::radius::sm, 2.0f);
                }

                g.setColour (isPlaying ? Colours::black.withAlpha (0.75f) : c::text);
                g.setFont (theme::type::body());
                auto textArea = cell.reduced (7.0f, 0.0f);
                if (const auto follow = launcherFollowSummary (owner.model, slot, true);
                    follow.isNotEmpty())
                {
                    auto badge = textArea.removeFromRight (jmin (58.0f, textArea.getWidth() * 0.48f))
                                         .reduced (2.0f, 7.0f);
                    g.setColour ((isPlaying ? Colours::black : c::surface2).withAlpha (0.48f));
                    g.fillRoundedRectangle (badge, 3.0f);
                    g.setColour (isPlaying ? Colours::black.withAlpha (0.82f)
                                           : Colours::white.withAlpha (0.86f));
                    g.setFont (theme::type::meta());
                    g.drawText (follow, badge.toNearestInt(), Justification::centred, true);
                    g.setFont (theme::type::body());
                }
                g.drawText (slot[ids::name].toString(),
                            textArea.toNearestInt(),
                            Justification::centredLeft, true);
            }
        }
    }

    void LauncherPanel::GridView::mouseDown (const MouseEvent& e)
    {
        pressSlot = ValueTree();
        const int col = (int) e.position.x / kCellW;
        const int row = (int) e.position.y / kRowH;
        if (col < 0 || col >= (int) owner.columns.size() || row < 0 || row >= owner.numRows)
            return;

        owner.selCol = col;
        owner.selRow = row;
        owner.grabKeyboardFocus();
        owner.refreshCellButtons();

        auto slot = owner.slotAt (col, row);
        if (! slot.isValid())
        {
            repaint();
            return;
        }

        if (e.mods.isPopupMenu())
        {
            owner.showCellMenu (slot);
            return;
        }

        pressSlot = slot;
        owner.launchCell (col, row);
    }

    void LauncherPanel::GridView::mouseDoubleClick (const MouseEvent& e)
    {
        const int col = (int) e.position.x / kCellW;
        const int row = (int) e.position.y / kRowH;
        if (col < 0 || col >= (int) owner.columns.size() || row < 0 || row >= owner.numRows)
            return;

        auto slot = owner.slotAt (col, row);
        const auto& column = owner.columns[(size_t) col];

        if (! slot.isValid())
        {
            // Empty MIDI cell: create a fresh looping clip (host opens it).
            if (column.kind == "midi" && owner.onCreateMidiSlot)
                owner.onCreateMidiSlot (column.trackId, row);
            return;
        }

        // Loaded MIDI cell: edit its notes in the piano roll.
        auto source = owner.model.getSourceById (slot[ids::contentRef].toString());
        if (source.isValid() && source[ids::type].toString() == "midi" && owner.onEditSlot)
            owner.onEditSlot (slot);
    }

    void LauncherPanel::GridView::mouseDrag (const MouseEvent& e)
    {
        if (pressSlot.isValid() && e.getDistanceFromDragStart() > 8)
        {
            if (auto* dnd = DragAndDropContainer::findParentDragContainerFor (this))
            {
                dnd->startDragging ("lslot:" + pressSlot[ids::id].toString(), this);
                pressSlot = ValueTree();
            }
        }
    }

    // Browser audio files drop straight onto audio-column cells.
    bool LauncherPanel::GridView::isInterestedInDragSource (const SourceDetails& details)
    {
        return details.description.toString().startsWith ("file:");
    }

    void LauncherPanel::GridView::itemDragMove (const SourceDetails& details)
    {
        const auto p = details.localPosition;
        const int col = p.x / kCellW, row = p.y / kRowH;
        const bool ok = col >= 0 && col < (int) owner.columns.size()
                     && row >= 0 && row < owner.numRows
                     && owner.columns[(size_t) col].kind == "audio";
        const int newCol = col >= 0 && col < (int) owner.columns.size() ? col : -1;
        const int newRow = row >= 0 && row < owner.numRows ? row : -1;
        if (newCol != hoverCol || newRow != hoverRow || hoverValid != ok || hoverFileCount != 1)
        {
            hoverCol = newCol; hoverRow = newRow; hoverValid = ok; hoverFileCount = 1;
            repaint();
        }
    }

    void LauncherPanel::GridView::itemDragExit (const SourceDetails&)
    {
        hoverCol = hoverRow = -1; hoverFileCount = 0; hoverValid = false;
        repaint();
    }

    void LauncherPanel::GridView::itemDropped (const SourceDetails& details)
    {
        const auto desc = details.description.toString();
        const auto p = details.localPosition;
        const int col = p.x / kCellW, row = p.y / kRowH;
        hoverCol = hoverRow = -1; hoverFileCount = 0; hoverValid = false;
        repaint();

        if (! desc.startsWith ("file:") || col < 0 || col >= (int) owner.columns.size()
            || row < 0 || row >= owner.numRows)
            return;
        const auto& column = owner.columns[(size_t) col];
        if (column.kind != "audio")
            return;
        if (owner.onFileDroppedOnCell)
            owner.onFileDroppedOnCell (juce::File (desc.substring (5)), column.trackId, row);
    }

    bool LauncherPanel::GridView::isInterestedInFileDrag (const StringArray& files)
    {
        return ! audio_file_drop::acceptedFiles (files).isEmpty();
    }

    void LauncherPanel::GridView::fileDragEnter (const StringArray& files, int x, int y)
    {
        fileDragMove (files, x, y);
    }

    void LauncherPanel::GridView::fileDragMove (const StringArray& files, int x, int y)
    {
        const auto accepted = audio_file_drop::acceptedFiles (files);
        const int col = x / kCellW, row = y / kRowH;
        const bool inGrid = col >= 0 && col < (int) owner.columns.size()
                         && row >= 0 && row < owner.numRows;
        const bool valid = ! accepted.isEmpty() && inGrid
                         && owner.columns[(size_t) col].kind == "audio";
        const int newCol = inGrid ? col : -1, newRow = inGrid ? row : -1;
        if (newCol != hoverCol || newRow != hoverRow || hoverValid != valid
            || hoverFileCount != accepted.size())
        {
            hoverCol = newCol;
            hoverRow = newRow;
            hoverFileCount = accepted.size();
            hoverValid = valid;
            repaint();
        }
    }

    void LauncherPanel::GridView::fileDragExit (const StringArray&)
    {
        hoverCol = hoverRow = -1;
        hoverFileCount = 0;
        hoverValid = false;
        repaint();
    }

    void LauncherPanel::GridView::filesDropped (const StringArray& files, int x, int y)
    {
        fileDragMove (files, x, y);
        const auto accepted = audio_file_drop::acceptedFiles (files);
        if (hoverValid && ! accepted.isEmpty() && owner.onExternalFilesDroppedOnCells)
            owner.onExternalFilesDroppedOnCells (
                accepted, owner.columns[(size_t) hoverCol].trackId, hoverRow);
        fileDragExit (files);
    }

    // ── Model sync ───────────────────────────────────────────────────────────
    void LauncherPanel::valueTreeChildAdded (ValueTree& p, ValueTree& child)
    {
        if (launcher_model_sync::needsRebuild (p, child)) rebuild();
    }
    void LauncherPanel::valueTreeChildRemoved (ValueTree& p, ValueTree& child, int)
    {
        if (launcher_model_sync::needsRebuild (p, child)) rebuild();
    }
    void LauncherPanel::valueTreePropertyChanged (ValueTree& v, const Identifier& id)
    {
        if (v.hasType (ids::LauncherSlot) || (v.hasType (ids::Track) && id == ids::name))
        {
            grid.repaint();
            header.repaint();
            refreshCellButtons();
        }
    }
}
