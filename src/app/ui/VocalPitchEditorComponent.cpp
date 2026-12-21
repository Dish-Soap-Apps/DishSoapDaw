#include "VocalPitchEditorComponent.h"

#include "../model/ProjectModel.h"
#include "theme/Tokens.h"

#include <cmath>
#include <cstdlib>
#include <utility>

namespace dishsoap
{
    namespace
    {
        struct InspectorControl
        {
            const char* name;
            const char* help;
            double minimum, maximum, multiplier;
            std::optional<float> vocal_project::NoteControlPatch::* patch;
            vocal_editor_inspector::Field<float> vocal_editor_inspector::Inspector::* field;
        };

        const std::array<InspectorControl, 6> inspectorControls {{
            { "Center (%)", "Pitch correction strength, 0 to 100 percent. Requires a target pitch.",
              0, 100, 100, &vocal_project::NoteControlPatch::pitchCenter, &vocal_editor_inspector::Inspector::pitchCenter },
            { "Drift (%)", "Slow pitch movement: 0 removes drift, 100 preserves it, 200 exaggerates it.",
              0, 200, 100, &vocal_project::NoteControlPatch::drift, &vocal_editor_inspector::Inspector::drift },
            { "Modulation (%)", "Fast pitch movement: 0 flattens vibrato, 100 preserves it, 200 exaggerates it.",
              0, 200, 100, &vocal_project::NoteControlPatch::modulation, &vocal_editor_inspector::Inspector::modulation },
            { "Formant (st)", "Vocal resonance shift, -12 to 12 semitones; does not change the target note.",
              -12, 12, 1, &vocal_project::NoteControlPatch::formantSemitones, &vocal_editor_inspector::Inspector::formantSemitones },
            { "Gain (dB)", "Selected note gain, -60 to 24 dB.",
              -60, 24, 1, &vocal_project::NoteControlPatch::gainDb, &vocal_editor_inspector::Inspector::gainDb },
            { "Transition (%)", "Pitch transition shaping, 0 to 100 percent.",
              0, 100, 100, &vocal_project::NoteControlPatch::transition, &vocal_editor_inspector::Inspector::transition }
        }};

        template <typename Dispatch>
        juce::String errorFor (const Dispatch& dispatch)
        {
            if (! dispatch.transition.error.empty())
                return dispatch.transition.error;
            if (! dispatch.workflow.error.empty())
                return dispatch.workflow.error;
            return "The vocal edit could not be applied.";
        }

        vocal_editor_view::SelectionMode selectionModeFor (
            const juce::ModifierKeys& modifiers) noexcept
        {
            if (modifiers.isCommandDown() || modifiers.isCtrlDown())
                return vocal_editor_view::SelectionMode::toggle;
            if (modifiers.isShiftDown())
                return vocal_editor_view::SelectionMode::add;
            return vocal_editor_view::SelectionMode::replace;
        }
    }

    VocalPitchEditorComponent::VocalPitchEditorComponent (
        ProjectModel& model,
        juce::ValueTree source,
        juce::ValueTree clip,
        juce::AudioBuffer<float> decodedSource,
        double sampleRate,
        vocal_editor_lifecycle::Configuration configuration)
        : VocalPitchEditorComponent (model, source, clip,
              VocalEditorSession::PreparedSource::prepare (std::move (decodedSource), sampleRate,
                  source.getChildWithName (ids::VocalAnalysis)), std::move (configuration))
    {
    }

    VocalPitchEditorComponent::VocalPitchEditorComponent (
        ProjectModel& model, juce::ValueTree source, juce::ValueTree clip,
        std::shared_ptr<const VocalEditorSession::PreparedSource> prepared,
        vocal_editor_lifecycle::Configuration configuration)
        : project (model),
          preparedSource (std::move (prepared)),
          boundClip (clip),
          coordinator (4),
          lifecycle (coordinator, std::move (configuration))
    {
        static_assert (vocal_editor_lifecycle::productionRegistrationEnabled);
        static_assert (vocal_editor_painter::productionRegistrationEnabled);

        setTitle ("Vocal pitch editor");
        setDescription (
            "Pitch and timing editor for the selected vocal clip. Tab selects notes; arrow keys edit them.");
        setHelpText (
            "Tab and Shift-Tab move through notes. Up and Down change pitch. "
            "Left and Right move in time; Alt-Left and Alt-Right resize. "
            "Delete resets selected notes, B toggles before and after, "
            "F fits selection, S splits, J joins, and F6 moves between the "
            "note canvas and correction controls. Home restores the full view. "
            "Scroll pans; Command/Control-scroll zooms time, Alt-scroll zooms pitch. "
            "Shift-arrows use fine steps (pitch requires Free snapping). "
            "Command-S (Control-S on Windows/Linux) saves the project.");
        setFocusContainerType (FocusContainerType::keyboardFocusContainer);
        setWantsKeyboardFocus (true);

        status.setColour (juce::Label::textColourId, theme::colour::text);
        status.setFont (theme::type::body());
        status.setJustificationType (juce::Justification::centredLeft);
        status.setMinimumHorizontalScale (0.72f);
        status.setTitle ("Vocal editor status");
        status.setDescription ("Analysis, correction, and editing status");
        addAndMakeVisible (status);

        int nextFocusOrder = 1;
        const auto add = [this, &nextFocusOrder] (
                                 juce::TextButton& button,
                                 juce::String tooltip,
                                 std::function<void()> action)
        {
            button.setTooltip (std::move (tooltip));
            button.setHelpText (button.getTooltip());
            button.setExplicitFocusOrder (nextFocusOrder++);
            button.addKeyListener (this);
            button.onClick = std::move (action);
            addAndMakeVisible (button);
        };
        add (conservative, "Apply the validated natural correction preset",
             [this] { applyAutomatic (
                 vocal_project::AutomaticCorrectionStrength::conservative); });
        add (strong, "Apply the validated stronger adaptive correction preset",
             [this] { applyAutomatic (
                 vocal_project::AutomaticCorrectionStrength::strong); });
        add (audition, "Preview automatic correction without changing the project",
             [this] { auditionAutomatic(); });
        add (playEdited, "Play this clip with its accepted corrections applied",
             [this] { startPlayback (true); });
        add (playOriginal, "Play the same audio with no corrections, to compare",
             [this] { startPlayback (false); });
        add (bypass, "Toggle corrected and original playback state",
             [this] { execute (vocal_editor_keyboard::Command::toggleBypass); });
        add (reset, "Remove corrections from the selected notes",
             [this] { execute (vocal_editor_keyboard::Command::resetSelection); });
        add (undoButton, "Undo the last vocal-editor change",
             [this] { undo (false); });
        add (redoButton, "Redo the last vocal-editor change",
             [this] { undo (true); });
        add (recoverButton,
             "Discard vocal edits that belong to replaced source audio",
             [this] { recover(); });

        pitchSnap.addItemList ({ "Free", "Chromatic", "Key / scale" }, 1);
        scaleRoot.addItemList ({ "C", "C# / Db", "D", "D# / Eb", "E", "F",
                                "F# / Gb", "G", "G# / Ab", "A", "A# / Bb", "B" }, 1);
        scaleMode.addItemList ({ "All notes", "Major", "Natural minor", "Dorian", "Phrygian",
                                "Lydian", "Mixolydian", "Major pentatonic" }, 1);
        std::array<juce::ComboBox*, 3> selectors { &pitchSnap, &scaleRoot, &scaleMode };
        const std::array<const char*, 3> names { "Pitch snap", "Key", "Scale" };
        for (std::size_t i = 0; i < selectors.size(); ++i)
        {
            auto& selector = *selectors[i];
            selector.setTitle (names[i]);
            selector.setComponentID (names[i]);
            selector.setTooltip ("Editor-local snapping for note gestures and automatic correction; existing notes are unchanged.");
            selector.setExplicitFocusOrder (nextFocusOrder++);
            selector.addKeyListener (this);
            selector.onChange = [this] { changePitchSnap(); };
            scaleLabels[i].setText (names[i], juce::dontSendNotification);
            scaleLabels[i].setFont (theme::type::body());
            addAndMakeVisible (scaleLabels[i]);
            addAndMakeVisible (selector);
        }
        addAndMakeVisible (selectMany);
        selectMany.setClickingTogglesState (true);
        selectMany.setColour (juce::TextButton::buttonOnColourId, theme::colour::accent);
        selectMany.setTooltip ("While on, pressing a note adds it to the selection or takes it out "
                               "(Ctrl / Cmd-press does this at any time; Shift-press only adds)");
        add (fitClip, "Show the full clip and complete pitch range (Home)",
             [this] { navigate (8); });
        add (fitSelection, "Fit the selected notes (F)",
             [this] { execute (vocal_editor_keyboard::Command::fitSelection); });
        const std::array<const char*, 8> navigationNames {
            "Time +", "Time -", "Pitch +", "Pitch -", "Earlier", "Later", "Higher", "Lower"
        };
        for (std::size_t i = 0; i < navigationButtons.size(); ++i)
        {
            navigationButtons[i].setButtonText (navigationNames[i]);
            add (navigationButtons[i], i < 4
                    ? "Zoom without editing audio. Command/Control-scroll zooms time; Alt-scroll zooms pitch."
                    : "Pan without editing audio. Scroll moves pitch; Shift-scroll moves time.",
                 [this, i] { navigate ((int) i); });
        }
        inspectorTitle.setFont (theme::type::body());
        inspectorTitle.setTitle ("Selected vocal notes");
        addAndMakeVisible (inspectorTitle);
        inspectorHelp.setText ("Click a value to edit.\nShift-arrows: fine steps in Free mode.", juce::dontSendNotification);
        inspectorHelp.setFont (theme::type::body());
        addAndMakeVisible (inspectorHelp);
        for (std::size_t i = 0; i < inspectorControls.size(); ++i)
        {
            const auto& spec = inspectorControls[i];
            auto& label = inspectorLabels[i];
            auto& value = inspectorValues[i];
            label.setText (spec.name, juce::dontSendNotification);
            label.setFont (theme::type::body());
            value.setTitle (spec.name);
            value.setComponentID (spec.name);
            value.setDescription (spec.help);
            value.setTooltip (juce::String (spec.help) + " Enter a number; Return commits once, Escape cancels. Mixed means selected notes differ.");
            value.setEditable (true, true, false);
            value.setJustificationType (juce::Justification::centredRight);
            value.setExplicitFocusOrder (nextFocusOrder++);
            value.addKeyListener (this);
            value.setColour (juce::Label::outlineColourId, theme::colour::line);
            value.onEditorShow = [this, i]
            {
                inspectorEditRevisions[i] = frame() != nullptr ? frame()->revision : 0;
                if (auto* editor = inspectorValues[i].getCurrentTextEditor())
                    editor->addKeyListener (this);
            };
            value.onTextChange = [this, i] { commitInspector (i); };
            addAndMakeVisible (label);
            addAndMakeVisible (value);
        }

        setSize (980, 620);
        refresh (lifecycle.openPrepared (
            std::move (source), std::move (clip), preparedSource));
        startTimerHz (24);
    }

    VocalPitchEditorComponent::~VocalPitchEditorComponent()
    {
        stopTimer();
        auditionPanel.reset();
        playbackPanel.reset();
        // A detached editor already stopped its preview when attachment was
        // lost. Closing it later must not stop the new project's preview.
        if (! attachmentLost && onStopAudition) onStopAudition();
        (void) lifecycle.close();
    }

    const vocal_editor_frame::Frame*
        VocalPitchEditorComponent::frame() const noexcept
    {
        const auto* runtime = lifecycle.runtime();
        if (runtime == nullptr || ! runtime->state().frame().ok()) return nullptr;
        return &runtime->state().frame();
    }

    juce::String VocalPitchEditorComponent::lifecycleStatus (
        const vocal_editor_lifecycle::Snapshot& snapshot) const
    {
        using State = vocal_editor_lifecycle::State;
        if (snapshot.state == State::analysing)
            return juce::String::fromUTF8 ("Analysing vocal… ")
                + juce::String ((int) std::lround (
                    snapshot.session.progress * 100.0f)) + "%";
        if (snapshot.state == State::recoveryRequired)
            return "The source audio changed. Discard its stale vocal edits to continue.";
        if (snapshot.state == State::cancelled)
            return "Vocal analysis was cancelled.";
        if (snapshot.state == State::failed)
            return snapshot.error.empty() ? "Vocal analysis failed."
                                          : juce::String (snapshot.error);
        if (snapshot.state != State::ready || snapshot.session.analysis == nullptr)
            return "Vocal editor is closed.";

        const auto& analysis = *snapshot.session.analysis;
        const auto notes = juce::String ((int) analysis.notes.size())
            + (analysis.notes.size() == 1 ? " detected note" : " detected notes");
        using Suitability = dsp::vocal::SuitabilityLevel;
        if (analysis.suitability.level == Suitability::suitable)
            return juce::String::fromUTF8 ("Ready · ") + notes
                + juce::String::fromUTF8 (" · automatic correction enabled");
        if (analysis.suitability.level == Suitability::review)
            return juce::String::fromUTF8 ("Review source · ") + notes
                + juce::String::fromUTF8 (" · automatic correction is blocked; manual editing remains available");
        return juce::String::fromUTF8 ("Unsuitable source · ") + notes
            + juce::String::fromUTF8 (" · automatic correction is blocked");
    }

    void VocalPitchEditorComponent::refresh (
        vocal_editor_lifecycle::Snapshot snapshot)
    {
        const bool terminal = snapshot.state == vocal_editor_lifecycle::State::failed
            || snapshot.state == vocal_editor_lifecycle::State::cancelled
            || snapshot.state == vocal_editor_lifecycle::State::recoveryRequired;
        if (terminal || juce::Time::getMillisecondCounter() >= transientStatusUntil)
            status.setText (lifecycleStatus (snapshot), juce::dontSendNotification);
        status.setColour (juce::Label::textColourId,
            snapshot.state == vocal_editor_lifecycle::State::failed
                || snapshot.state == vocal_editor_lifecycle::State::recoveryRequired
                ? theme::colour::warning : theme::colour::text);
        refreshControls();
        updateAccessibilityFrame();
        if (terminal)
            postAccessibilityAnnouncement ({
                vocal_editor_accessibility::AnnouncementPriority::assertive,
                lifecycleStatus (snapshot).toStdString()
            });
        repaint();
    }

    juce::String VocalPitchEditorComponent::accessibilityValueText() const
    {
        juce::String result = status.getText();
        const auto* current = frame();
        if (current == nullptr) return result;
        const auto tree = vocal_editor_accessibility::makeTree (*current);
        if (! tree.ok()) return result;
        if (result.isNotEmpty()) result << ". ";
        result << tree.root.value << ". " << tree.root.description;
        if (current->focusedDescription.empty()) return result;
        result << ". Focused: " << current->focusedDescription;
        return result;
    }

    std::unique_ptr<juce::AccessibilityHandler>
        VocalPitchEditorComponent::createAccessibilityHandler()
    {
        struct Value final : juce::AccessibilityTextValueInterface
        {
            explicit Value (VocalPitchEditorComponent& componentToUse)
                : component (componentToUse) {}
            bool isReadOnly() const override { return true; }
            juce::String getCurrentValueAsString() const override
            {
                return component.accessibilityValueText();
            }
            void setValueAsString (const juce::String&) override {}
            VocalPitchEditorComponent& component;
        };

        juce::AccessibilityActions actions;
        actions.addAction (juce::AccessibilityActionType::focus,
                           [this] { grabKeyboardFocus(); });
        actions.addAction (juce::AccessibilityActionType::press,
                           [this] { grabKeyboardFocus(); });
        return std::make_unique<juce::AccessibilityHandler> (
            *this, juce::AccessibilityRole::group, std::move (actions),
            juce::AccessibilityHandler::Interfaces {
                std::make_unique<Value> (*this)
            });
    }

    void VocalPitchEditorComponent::updateAccessibilityFrame()
    {
        const auto* current = frame();
        if (current == nullptr) return;
        if (lastAccessibilityFrame.has_value()
            && lastAccessibilityFrame->revision == current->revision)
            return;

        const auto announcement = lastAccessibilityFrame.has_value()
            ? vocal_editor_accessibility::announceChange (
                *lastAccessibilityFrame, *current)
            : vocal_editor_accessibility::announceInitial (*current);
        lastAccessibilityFrame = *current;
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (
                juce::AccessibilityEvent::valueChanged);
        postAccessibilityAnnouncement (announcement);
    }

    void VocalPitchEditorComponent::postAccessibilityAnnouncement (
        const vocal_editor_accessibility::Announcement& announcement)
    {
        if (announcement.empty()) return;
        const auto text = juce::String (announcement.text);
        if (text == lastAccessibilityAnnouncement) return;
        lastAccessibilityAnnouncement = text;
        const auto priority = announcement.priority
                == vocal_editor_accessibility::AnnouncementPriority::assertive
            ? juce::AccessibilityHandler::AnnouncementPriority::high
            : announcement.priority
                == vocal_editor_accessibility::AnnouncementPriority::polite
            ? juce::AccessibilityHandler::AnnouncementPriority::medium
            : juce::AccessibilityHandler::AnnouncementPriority::low;
        juce::AccessibilityHandler::postAnnouncement (text, priority);
    }

    void VocalPitchEditorComponent::refreshControls()
    {
        const auto snapshot = lifecycle.snapshot();
        const bool dispatchable = snapshot.canDispatch();
        const bool automatic = dispatchable
            && snapshot.session.analysis != nullptr
            && snapshot.session.analysis->suitability.permitsAutomaticEditing();
        conservative.setEnabled (automatic);
        strong.setEnabled (automatic);
        const bool analysing = snapshot.state == vocal_editor_lifecycle::State::analysing;
        audition.setButtonText (analysing ? "Cancel analysis" : auditionPanel != nullptr ? "Cancel audition" : "Audition");
        audition.setEnabled (automatic || analysing || auditionPanel != nullptr);
        bypass.setEnabled (dispatchable);
        // Whichever button started playback becomes its Stop, so the transport
        // costs two slots rather than three.
        const bool rendering = playbackPanel != nullptr;
        playEdited.setButtonText (rendering && playbackEdited ? "Stop" : "Play edited");
        playOriginal.setButtonText (rendering && ! playbackEdited ? "Stop" : "Play original");
        playEdited.setEnabled (dispatchable && (! rendering || playbackEdited));
        playOriginal.setEnabled (dispatchable && (! rendering || ! playbackEdited));
        const bool recoveryVisibilityChanged = recoverButton.isVisible()
            != snapshot.canRecover();
        recoverButton.setVisible (snapshot.canRecover());
        recoverButton.setEnabled (snapshot.canRecover());
        undoButton.setEnabled (dispatchable && project.undo.canUndo());
        redoButton.setEnabled (dispatchable && project.undo.canRedo());
        const auto* current = frame();
        reset.setEnabled (dispatchable && current != nullptr
                          && current->actions.resetSelection.enabled);
        fitClip.setEnabled (dispatchable);
        fitSelection.setEnabled (dispatchable && current != nullptr
                                 && ! current->snapshot.inspector.noteIds.empty());
        for (auto& button : navigationButtons) button.setEnabled (dispatchable);
        pitchSnap.setEnabled (dispatchable);
        const auto* runtime = lifecycle.runtime();
        const auto& options = runtime != nullptr ? runtime->options().commands
            : lifecycle.options().workflowOptions.commands;
        pitchSnap.setSelectedId ((int) options.pitchSnap + 1, juce::dontSendNotification);
        scaleRoot.setSelectedId (options.scaleRoot + 1, juce::dontSendNotification);
        scaleMode.setSelectedId (options.scaleMode + 1, juce::dontSendNotification);
        const bool scale = dispatchable && pitchSnap.getSelectedId() == 3;
        scaleRoot.setEnabled (scale);
        scaleMode.setEnabled (scale);
        const bool selected = dispatchable && current != nullptr
            && ! current->snapshot.inspector.noteIds.empty();
        inspectorTitle.setText (selected
            ? juce::String ((int) current->snapshot.inspector.noteIds.size()) + " selected"
            : "Select notes to edit", juce::dontSendNotification);
        for (std::size_t i = 0; i < inspectorValues.size(); ++i)
        {
            auto& value = inspectorValues[i];
            value.setEnabled (selected);
            // A 24 Hz model refresh must never overwrite a number being typed.
            if (value.isBeingEdited()) continue;
            const auto field = selected ? current->snapshot.inspector.*(inspectorControls[i].field)
                                       : vocal_editor_inspector::Field<float> {};
            value.setText (! field.available ? "--" : field.mixed ? "Mixed"
                : juce::String (field.value * inspectorControls[i].multiplier, 2),
                juce::dontSendNotification);
        }
        if (recoveryVisibilityChanged)
            resized();
    }

    void VocalPitchEditorComponent::timerCallback()
    {
        if (! ensureAttached()) return;
        auto snapshot = lifecycle.snapshot();
        if (snapshot.state == vocal_editor_lifecycle::State::analysing)
            snapshot = lifecycle.poll();
        else if (snapshot.state == vocal_editor_lifecycle::State::ready
                 || snapshot.state
                    == vocal_editor_lifecycle::State::recoveryRequired)
            snapshot = lifecycle.revalidate();
        if (auditionPanel != nullptr && (! snapshot.canDispatch()
            || lifecycle.session().clipRevision() != auditionClipRevision
            || ! boundClip.isAChildOf (project.state)))
        {
            cancelAudition();
            publishStatus ("The vocal edit changed; its pending audition was cancelled.");
        }
        if (playbackPanel != nullptr && (! snapshot.canDispatch()
            || lifecycle.session().clipRevision() != playbackClipRevision
            || ! boundClip.isAChildOf (project.state)))
        {
            cancelPlayback();
            publishStatus ("The vocal edit changed; its pending playback was cancelled.");
        }
        refresh (std::move (snapshot));
    }

    void VocalPitchEditorComponent::paint (juce::Graphics& graphics)
    {
        theme::chrome::studioBed (graphics, getLocalBounds().toFloat());
        graphics.setColour (theme::colour::line);
        graphics.drawRect (canvas);
        for (const auto& label : inspectorValues)
        {
            graphics.setColour (theme::colour::line.withAlpha (0.25f));
            graphics.fillRect (label.getBounds());
        }
        const auto* current = frame();
        if (current == nullptr || canvas.isEmpty()) return;

        const auto result = vocal_editor_painter::paint (
            graphics, *current, canvas.toFloat(),
            theme::paletteFor (theme::activeTheme),
            { theme::colourSafe, true });
        if (! result.ok()) return;
        if (overlay.has_value() && overlay->ok())
            (void) vocal_editor_painter::paintOverlay (
                graphics, *current, *overlay, canvas.toFloat(),
                theme::paletteFor (theme::activeTheme),
                { theme::colourSafe, true });
    }

    void VocalPitchEditorComponent::resized()
    {
        std::vector<juce::TextButton*> buttons {
            &conservative, &strong, &audition,
            &playEdited, &playOriginal, &bypass,
            &reset, &undoButton, &redoButton
        };
        if (recoverButton.isVisible())
            buttons.push_back (&recoverButton);
        else
            recoverButton.setBounds ({});

        const auto layout = vocal_pitch_component_layout::makeLayout (
            getWidth(), getHeight(), buttons.size(), true);
        if (! layout.ok())
        {
            status.setBounds (getLocalBounds().reduced (12).removeFromTop (28));
            for (auto* button : buttons) button->setBounds ({});
            for (auto* child : getChildren())
                if (child != &status) child->setBounds ({});
            canvas = {};
            return;
        }
        status.setBounds (layout.status.x, layout.status.y,
                          layout.status.width, layout.status.height);
        canvas.setBounds (layout.canvas.x, layout.canvas.y,
                          layout.canvas.width, layout.canvas.height);
        for (std::size_t index = 0; index < buttons.size(); ++index)
        {
            const auto& bounds = layout.buttons[index];
            buttons[index]->setBounds (
                bounds.x, bounds.y, bounds.width, bounds.height);
        }
        auto navigation = juce::Rectangle<int> (layout.navigation.x, layout.navigation.y,
                                                layout.navigation.width, layout.navigation.height);
        auto top = navigation.removeFromTop (36);
        std::array<juce::ComboBox*, 3> selectors { &pitchSnap, &scaleRoot, &scaleMode };
        for (std::size_t i = 0; i < selectors.size(); ++i)
        {
            scaleLabels[i].setBounds (top.removeFromLeft (i == 0 ? 68 : 40));
            selectors[i]->setBounds (top.removeFromLeft (i == 2 ? 142 : 114));
            top.removeFromLeft (6);
        }
        selectMany.setBounds (top.removeFromRight (juce::jmin (120, top.getWidth())));
        navigation.removeFromTop (6);
        const int cellWidth = (navigation.getWidth() - 9 * 4) / 10;
        for (auto& button : navigationButtons)
        {
            button.setBounds (navigation.removeFromLeft (cellWidth));
            navigation.removeFromLeft (4);
        }
        fitSelection.setBounds (navigation.removeFromLeft (cellWidth));
        navigation.removeFromLeft (4);
        fitClip.setBounds (navigation);
        auto inspector = juce::Rectangle<int> (layout.inspector.x, layout.inspector.y,
                                               layout.inspector.width, layout.inspector.height);
        inspectorTitle.setBounds (inspector.removeFromTop (24));
        for (std::size_t i = 0; i < inspectorValues.size(); ++i)
        {
            inspector.removeFromTop (3);
            auto row = inspector.removeFromTop (25);
            inspectorLabels[i].setBounds (row.removeFromLeft (116));
            inspectorValues[i].setBounds (row);
        }
        // The help text takes what the rows left; a short editor shows less of it
        // rather than letting it run under the buttons below.
        inspectorHelp.setBounds (inspector.removeFromTop (juce::jmin (40, inspector.getHeight())));
        const auto panelBounds = canvas.withSizeKeepingCentre (
            juce::jmin (480, canvas.getWidth()), juce::jmin (150, canvas.getHeight()));
        if (auditionPanel != nullptr)
            auditionPanel->setBounds (panelBounds);
        if (playbackPanel != nullptr)
            playbackPanel->setBounds (panelBounds);
    }

    void VocalPitchEditorComponent::publishStatus (
        juce::String message, bool projectChanged)
    {
        status.setText (message, juce::dontSendNotification);
        transientStatusUntil = juce::Time::getMillisecondCounter() + 2500;
        if (auto* handler = getAccessibilityHandler())
            handler->notifyAccessibilityEvent (
                juce::AccessibilityEvent::valueChanged);
        postAccessibilityAnnouncement ({
            vocal_editor_accessibility::AnnouncementPriority::polite,
            message.toStdString()
        });
        if (onStatus) onStatus (message);
        if (projectChanged)
        {
            cancelAudition();
            if (onProjectChanged) onProjectChanged();
        }
        refreshControls();
        repaint();
    }

    void VocalPitchEditorComponent::commitInspector (std::size_t index)
    {
        if (! ensureAttached()) return;
        const auto text = inspectorValues[index].getText().trim();
        const auto& spec = inspectorControls[index];
        const auto utf8 = text.toStdString();
        char* end = nullptr;
        const double value = std::strtod (utf8.c_str(), &end);
        (void) lifecycle.revalidate();
        const auto* current = frame();
        if (utf8.empty() || end != utf8.c_str() + utf8.size() || ! std::isfinite (value)
            || value < spec.minimum || value > spec.maximum)
        {
            publishStatus (juce::String (spec.name) + ": enter a number from "
                + juce::String (spec.minimum) + " to " + juce::String (spec.maximum) + ".");
            return;
        }
        if (current == nullptr || inspectorEditRevisions[index] == 0
            || inspectorEditRevisions[index] != current->revision)
        {
            publishStatus ("The vocal selection or edit changed while typing. Enter the value again.");
            return;
        }
        vocal_project::NoteControlPatch patch;
        patch.*(spec.patch) = (float) (value / spec.multiplier);
        const auto result = lifecycle.executeInspectorControls (patch, &project.undo);
        inspectorEditRevisions[index] = 0;
        if (! result.ok() || ! result.dispatch.workflow.accepted)
        {
            publishStatus (errorFor (result.dispatch));
            return;
        }
        publishStatus (juce::String (spec.name) + " updated for selected notes.",
                       result.dispatch.workflow.changed);
    }

    vocal_project::AutomaticCorrectionOptions
        VocalPitchEditorComponent::correctionOptions() const
    {
        vocal_project::AutomaticCorrectionOptions options;
        if (const auto* runtime = lifecycle.runtime())
        {
            const auto& commands = runtime->options().commands;
            options.snap = commands.pitchSnap;
            options.scaleRoot = commands.scaleRoot;
            options.scaleMode = commands.scaleMode;
        }
        return options;
    }

    void VocalPitchEditorComponent::changePitchSnap()
    {
        if (! ensureAttached()) return;
        cancelAudition();
        const auto result = lifecycle.setPitchSnap (
            (vocal_project::PitchSnapMode) (pitchSnap.getSelectedId() - 1),
            scaleRoot.getSelectedId() - 1, scaleMode.getSelectedId() - 1);
        overlay.reset();
        publishStatus (result.ok() && result.accepted
            ? "Editor snapping updated; existing notes are unchanged."
            : juce::String (result.error));
    }

    void VocalPitchEditorComponent::finishNavigation (
        const vocal_editor_runtime::ViewportInputDispatch& result)
    {
        overlay.reset();
        if (! result.ok() || ! result.dispatch.viewport.accepted)
            publishStatus (! result.dispatch.transition.error.empty()
                ? juce::String (result.dispatch.transition.error)
                : juce::String (result.dispatch.viewport.error));
        else
        {
            refreshControls();
            updateAccessibilityFrame();
            repaint (canvas);
        }
    }

    void VocalPitchEditorComponent::navigate (int action)
    {
        if (! ensureAttached()) return;
        const auto* current = frame();
        const auto* runtime = lifecycle.runtime();
        if (current == nullptr || runtime == nullptr) return;
        const auto viewport = current->scene.viewport;
        if (action == 8)
        {
            auto full = viewport;
            const auto& limits = runtime->options().viewport;
            full.startSeconds = limits.startSeconds;
            full.endSeconds = limits.endSeconds;
            full.lowestMidi = limits.lowestMidi;
            full.highestMidi = limits.highestMidi;
            const auto result = lifecycle.retargetWindow (
                runtime->state().sourceStartSeconds(), runtime->state().sourceLengthSeconds(), full);
            overlay.reset();
            publishStatus (result.ok() ? "Full vocal view restored."
                                      : juce::String (result.transition.error));
        }
        else if (action < 2)
            finishNavigation (lifecycle.zoomViewportTime (viewport.widthPixels * .5,
                                                          action == 0 ? 1.5 : 1.0 / 1.5));
        else if (action < 4)
            finishNavigation (lifecycle.zoomViewportPitch (viewport.heightPixels * .5,
                                                           action == 2 ? 1.5 : 1.0 / 1.5));
        else
            finishNavigation (lifecycle.panViewport (
                action == 4 ? -viewport.widthPixels * .2 : action == 5 ? viewport.widthPixels * .2 : 0,
                action == 6 ? -viewport.heightPixels * .2 : action == 7 ? viewport.heightPixels * .2 : 0));
    }

    void VocalPitchEditorComponent::mouseWheelMove (
        const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
    {
        if (! ensureAttached()) return;
        const auto point = editorPoint (event.position);
        const auto* current = frame();
        if (! point.has_value() || current == nullptr || pointerGesture.active()) return;
        const auto viewport = current->scene.viewport;
        if (event.mods.isCommandDown() || event.mods.isCtrlDown())
            finishNavigation (lifecycle.zoomViewportTime (point->x,
                std::exp (juce::jlimit (-1.0, 1.0, (double) wheel.deltaY) * 2.0)));
        else if (event.mods.isAltDown())
            finishNavigation (lifecycle.zoomViewportPitch (point->y,
                std::exp (juce::jlimit (-1.0, 1.0, (double) wheel.deltaY) * 2.0)));
        else
            finishNavigation (lifecycle.panViewport (
                -(wheel.deltaX + (event.mods.isShiftDown() ? wheel.deltaY : 0.0)) * viewport.widthPixels * .25,
                event.mods.isShiftDown() ? 0.0 : -wheel.deltaY * viewport.heightPixels * .25));
    }

    void VocalPitchEditorComponent::applyAutomatic (
        vocal_project::AutomaticCorrectionStrength strength)
    {
        if (! ensureAttached()) return;
        auto options = correctionOptions();
        options.strength = strength;
        const auto result = lifecycle.executeAutomaticApply (
            options, &project.undo);
        if (! result.ok() || ! result.dispatch.workflow.accepted)
        {
            const auto error = ! result.dispatch.transition.error.empty()
                ? result.dispatch.transition.error
                : ! result.dispatch.workflow.error.empty()
                    ? result.dispatch.workflow.error
                    : ! result.request.disabledReason.empty()
                        ? result.request.disabledReason : result.request.error;
            publishStatus (error.empty()
                ? "Automatic vocal correction was rejected."
                : juce::String (error));
            return;
        }
        publishStatus (
            (strength == vocal_project::AutomaticCorrectionStrength::strong
                ? "Strong" : "Conservative")
                + juce::String (" correction applied to ")
                + juce::String ((int) result.dispatch.workflow.correction.changedNotes)
                + " notes.", true);
    }

    void VocalPitchEditorComponent::auditionAutomatic()
    {
        if (! ensureAttached()) return;
        if (lifecycle.snapshot().state == vocal_editor_lifecycle::State::analysing)
        {
            refresh (lifecycle.cancelAnalysis());
            return;
        }
        if (auditionPanel != nullptr)
        {
            cancelAudition();
            publishStatus ("Vocal audition cancelled.");
            return;
        }
        const auto snapshot = lifecycle.revalidate();
        const auto* runtime = lifecycle.runtime();
        if (! snapshot.canDispatch() || runtime == nullptr || preparedSource == nullptr
            || ! boundClip.isAChildOf (project.state)
            || (sourceStillCurrent && ! sourceStillCurrent()))
        {
            publishStatus ("The vocal source changed or is not ready for audition. Reopen the editor.");
            return;
        }
        if (onStopAudition) onStopAudition();
        vocal_audition::Request request { preparedSource, snapshot.session.analysis,
            boundClip.createCopy(), snapshot.session.fingerprint,
            runtime->state().sourceStartSeconds(), runtime->state().sourceLengthSeconds(), correctionOptions() };
        auditionClipRevision = lifecycle.session().clipRevision();
        auditionPanel = std::make_unique<VocalWorkPanel<vocal_audition::Result>> (
            "Rendering vocal audition...", [request] (vocal_background::Context& context)
            { return vocal_audition::render (request, context); });
        auditionPanel->onComplete = [safe = juce::Component::SafePointer<VocalPitchEditorComponent> (this),
                                    revision = auditionClipRevision] (auto result, juce::String error)
        {
            if (safe == nullptr) return;
            safe->auditionPanel.reset();
            const auto ready = safe->lifecycle.revalidate();
            if (! ready.canDispatch() || safe->lifecycle.session().clipRevision() != revision
                || ! safe->boundClip.isAChildOf (safe->project.state)
                || (safe->sourceStillCurrent && ! safe->sourceStillCurrent()))
                safe->publishStatus ("The vocal edit or source changed; its audition was discarded.");
            else if (error.isNotEmpty() || result == nullptr || result->error.isNotEmpty()
                     || result->audio.getNumSamples() <= 0)
                safe->publishStatus (error.isNotEmpty() ? error : result != nullptr && result->error.isNotEmpty()
                    ? result->error : "Vocal audition cancelled.");
            else
            {
                if (safe->onAudition) safe->onAudition (std::move (result->audio), result->sampleRate);
                if (safe != nullptr) safe->publishStatus ("Auditioning the conservative correction preview.");
            }
        };
        addAndMakeVisible (*auditionPanel);
        resized();
        publishStatus ("Rendering vocal audition in the background...");
    }

    void VocalPitchEditorComponent::startPlayback (bool edited)
    {
        if (! ensureAttached()) return;

        // A second click on the button that is playing means stop.
        if (playbackPanel != nullptr && playbackEdited == edited)
        {
            cancelPlayback();
            publishStatus ("Vocal playback stopped.");
            refreshControls();
            return;
        }

        const auto snapshot = lifecycle.revalidate();
        const auto* runtime = lifecycle.runtime();
        if (! snapshot.canDispatch() || runtime == nullptr || preparedSource == nullptr
            || ! boundClip.isAChildOf (project.state)
            || (sourceStillCurrent && ! sourceStillCurrent()))
        {
            publishStatus ("The vocal source changed or is not ready to play. Reopen the editor.");
            return;
        }

        // One preview voice at a time: a stale render must never overlap the one
        // the user just asked for. Same rule as above - stop the host once.
        playbackPanel.reset();
        auditionPanel.reset();
        if (onStopAudition) onStopAudition();

        const auto window = lifecycle.session().resolveWindow (
            runtime->state().sourceStartSeconds(), runtime->state().sourceLengthSeconds());

        vocal_playback_preview::Request request {
            preparedSource, snapshot.session.analysis, boundClip.createCopy(),
            snapshot.session.fingerprint,
            runtime->state().sourceStartSeconds(), runtime->state().sourceLengthSeconds(),
            edited,
            edited && window.ok() && ! window.edits.empty() };

        playbackEdited = edited;
        playbackClipRevision = lifecycle.session().clipRevision();
        playbackPanel = std::make_unique<VocalWorkPanel<vocal_playback_preview::Result>> (
            edited ? "Rendering the edited vocal..." : "Preparing the original vocal...",
            [request] (vocal_background::Context& context)
            { return vocal_playback_preview::render (request, context); });
        playbackPanel->onComplete =
            [safe = juce::Component::SafePointer<VocalPitchEditorComponent> (this),
             revision = playbackClipRevision] (auto result, juce::String error)
        {
            if (safe == nullptr) return;
            safe->playbackPanel.reset();
            const auto ready = safe->lifecycle.revalidate();
            // The edits may have moved while this rendered. Playing the old
            // render would be playing a version that no longer exists.
            if (! ready.canDispatch() || safe->lifecycle.session().clipRevision() != revision
                || ! safe->boundClip.isAChildOf (safe->project.state)
                || (safe->sourceStillCurrent && ! safe->sourceStillCurrent()))
                safe->publishStatus ("The vocal edit or source changed; that playback was discarded.");
            else if (error.isNotEmpty() || result == nullptr || result->error.isNotEmpty()
                     || result->audio.getNumSamples() <= 0)
                safe->publishStatus (error.isNotEmpty() ? error
                    : result != nullptr && result->error.isNotEmpty() ? result->error
                    : "Vocal playback cancelled.");
            else
            {
                const bool wasEdited = result->edited;
                if (safe->onAudition) safe->onAudition (std::move (result->audio), result->sampleRate);
                if (safe != nullptr)
                    safe->publishStatus (wasEdited
                        ? "Playing this clip with its corrections applied."
                        : "Playing the original, uncorrected audio.");
            }
        };
        addAndMakeVisible (*playbackPanel);
        resized();
        publishStatus (edited ? "Rendering the edited vocal in the background..."
                              : "Preparing the original vocal in the background...");
    }

    void VocalPitchEditorComponent::cancelPlayback()
    {
        playbackPanel.reset();
        if (onStopAudition) onStopAudition();
    }

    void VocalPitchEditorComponent::cancelAudition()
    {
        auditionPanel.reset();
        if (onStopAudition) onStopAudition();
    }

    void VocalPitchEditorComponent::execute (
        vocal_editor_keyboard::Command command, bool fine)
    {
        if (! ensureAttached()) return;
        double pitchStep = fine ? .01 : 1.0;
        const auto* current = frame();
        const auto* runtime = lifecycle.runtime();
        using Command = vocal_editor_keyboard::Command;
        if (! fine && current != nullptr && runtime != nullptr
            && (command == Command::pitchUp || command == Command::pitchDown)
            && runtime->options().commands.pitchSnap == vocal_project::PitchSnapMode::projectScale)
        {
            // A semitone followed by nearest-scale snapping can land back on
            // the same note. Discrete arrows move the anchor to the next scale
            // degree; pointer drags retain ordinary nearest-note snapping.
            double anchor = current->snapshot.inspector.effectiveTargetMidi.value;
            for (const auto& note : current->snapshot.layout.notes)
                if (note.noteId == current->focusedNoteId) anchor = note.displayedMidi;
            const auto& options = runtime->options().commands;
            double distance = 128.0;
            for (int midi = 0; midi <= 127; ++midi)
            {
                const auto step = command == Command::pitchUp ? midi - anchor : anchor - midi;
                if (step > 1.0e-4 && step < distance
                    && music::isInScale (midi, options.scaleRoot, options.scaleMode))
                    distance = step;
            }
            if (distance < 128.0) pitchStep = distance;
        }
        const auto result = lifecycle.executeCommand (
            command, &project.undo, pitchStep, fine ? .001 : .01);
        if (! result.ok() || ! result.dispatch.workflow.accepted)
        {
            const auto error = ! result.dispatch.transition.error.empty()
                ? result.dispatch.transition.error
                : ! result.dispatch.workflow.error.empty()
                    ? result.dispatch.workflow.error
                    : ! result.request.disabledReason.empty()
                        ? result.request.disabledReason : result.request.error;
            publishStatus (error.empty() ? "Vocal command is unavailable."
                                         : juce::String (error));
            return;
        }
        overlay.reset();
        publishStatus (juce::String (result.request.label) + ".",
                       result.dispatch.workflow.changed);
    }

    void VocalPitchEditorComponent::recover()
    {
        if (! ensureAttached()) return;
        const auto result = lifecycle.recover (&project.undo);
        if (! result.ok() || ! result.workflow.accepted)
        {
            publishStatus (! result.transition.error.empty()
                ? juce::String (result.transition.error)
                : ! result.workflow.error.empty()
                    ? juce::String (result.workflow.error)
                    : "Stale vocal edits could not be discarded.");
            return;
        }
        overlay.reset();
        publishStatus ("Stale vocal edits discarded.", true);
    }

    void VocalPitchEditorComponent::undo (bool redo)
    {
        if (! ensureAttached()) return;
        const auto result = redo ? lifecycle.redo (project.undo)
                                 : lifecycle.undo (project.undo);
        if (! result.ok())
        {
            publishStatus (redo ? "Nothing compatible to redo."
                                : "Nothing compatible to undo.");
            return;
        }
        overlay.reset();
        publishStatus (redo ? "Vocal edit redone." : "Vocal edit undone.", true);
    }

    bool VocalPitchEditorComponent::ensureAttached()
    {
        if (attachmentLost) return false;
        if (boundClip.isAChildOf (project.state)) return true;
        // An old ValueTree can remain attached to an old Project after Open/New.
        // Never add edits to that tree using the new project's UndoManager.
        attachmentLost = true;
        stopTimer();
        // Both panels go, but the host is told to stop exactly once: two stops
        // for one detach is a duplicate the host should not have to absorb.
        auditionPanel.reset();
        playbackPanel.reset();
        if (onStopAudition) onStopAudition();
        (void) lifecycle.close();
        pointerGesture.cancel();
        overlay.reset();
        refreshControls();
        for (auto* child : getChildren()) child->setEnabled (false);
        status.setText ("This clip is no longer in the current project. Close and reopen its vocal editor.",
                        juce::dontSendNotification);
        repaint();
        return false;
    }

    bool VocalPitchEditorComponent::handleWindowShortcut (const juce::KeyPress& key)
    {
        // The Audition button or canvas may keep focus while the overlay is
        // visible. Cancel must work without first clicking into that overlay.
        if (key == juce::KeyPress::escapeKey && auditionPanel != nullptr)
        {
            cancelAudition();
            publishStatus ("Vocal audition cancelled.");
            return true;
        }
        if (key == juce::KeyPress::escapeKey && playbackPanel != nullptr)
        {
            cancelPlayback();
            publishStatus ("Vocal playback cancelled.");
            return true;
        }
        const auto modifiers = key.getModifiers();
        if (modifiers.isCommandDown() && ! modifiers.isAltDown()
            && (key.getKeyCode() == 's' || key.getKeyCode() == 'S'))
        {
            // This editor is a separate window: returning false cannot route
            // Save to the main window. Never turn a modified S into Split.
            if (pointerGesture.active())
                publishStatus ("Finish the note drag before saving.");
            else if (onSave)
            {
                for (auto& value : inspectorValues)
                    if (value.isBeingEdited()) value.hideEditor (false);
                onSave();
            }
            return true;
        }
        return false;
    }

    bool VocalPitchEditorComponent::keyPressed (const juce::KeyPress& key)
    {
        if (handleWindowShortcut (key)) return true;
        const int code = key.getKeyCode();
        const auto modifiers = key.getModifiers();
        if (code == juce::KeyPress::F6Key)
        {
            if (hasKeyboardFocus (false))
                conservative.grabKeyboardFocus();
            else
                grabKeyboardFocus();
            return true;
        }
        if (modifiers.isCommandDown() && (code == 'z' || code == 'Z'))
        {
            undo (modifiers.isShiftDown());
            return true;
        }
        if (modifiers.isCommandDown() || modifiers.isCtrlDown()) return false;
        if (code == juce::KeyPress::homeKey)
        {
            navigate (8);
            return true;
        }
        if (code == '\t')
        {
            execute (modifiers.isShiftDown()
                ? vocal_editor_keyboard::Command::navigatePrevious
                : vocal_editor_keyboard::Command::navigateNext);
            return true;
        }
        if (key == juce::KeyPress::deleteKey
            || key == juce::KeyPress::backspaceKey)
        {
            execute (vocal_editor_keyboard::Command::resetSelection);
            return true;
        }
        if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
        {
            execute (code == juce::KeyPress::upKey
                ? vocal_editor_keyboard::Command::pitchUp
                : vocal_editor_keyboard::Command::pitchDown, modifiers.isShiftDown());
            return true;
        }
        if (code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey)
        {
            const bool left = code == juce::KeyPress::leftKey;
            execute (modifiers.isAltDown()
                ? left ? vocal_editor_keyboard::Command::resizeEarlier
                       : vocal_editor_keyboard::Command::resizeLater
                : left ? vocal_editor_keyboard::Command::timeEarlier
                       : vocal_editor_keyboard::Command::timeLater, modifiers.isShiftDown());
            return true;
        }
        if (modifiers.isAltDown()) return false;
        if (code == 'b' || code == 'B')
        {
            execute (vocal_editor_keyboard::Command::toggleBypass);
            return true;
        }
        if (code == 'f' || code == 'F')
        {
            execute (vocal_editor_keyboard::Command::fitSelection);
            return true;
        }
        if (code == 's' || code == 'S')
        {
            execute (vocal_editor_keyboard::Command::splitNote);
            return true;
        }
        if (code == 'j' || code == 'J')
        {
            execute (vocal_editor_keyboard::Command::joinNotes);
            return true;
        }
        return false;
    }

    bool VocalPitchEditorComponent::keyPressed (
        const juce::KeyPress& key, juce::Component*)
    {
        // Child buttons retain normal Space/Return activation and Tab
        // traversal; Save must also work while one of these controls has focus.
        if (handleWindowShortcut (key)) return true;
        if (key.getKeyCode() != juce::KeyPress::F6Key) return false;
        for (auto& value : inspectorValues)
            if (value.isBeingEdited()) value.hideEditor (false);
        grabKeyboardFocus();
        return true;
    }

    std::optional<juce::Point<double>>
        VocalPitchEditorComponent::editorPoint (juce::Point<float> point, bool clampToCanvas) const
    {
        const auto* current = frame();
        if (current == nullptr || canvas.isEmpty())
            return std::nullopt;
        if (clampToCanvas)
        {
            point.x = juce::jlimit ((float) canvas.getX(), (float) canvas.getRight(), point.x);
            point.y = juce::jlimit ((float) canvas.getY(), (float) canvas.getBottom(), point.y);
        }
        else if (! canvas.toFloat().contains (point))
        {
            return std::nullopt;
        }
        const auto& viewport = current->scene.viewport;
        return juce::Point<double> {
            ((double) point.x - canvas.getX()) * viewport.widthPixels
                / canvas.getWidth(),
            ((double) point.y - canvas.getY()) * viewport.heightPixels
                / canvas.getHeight()
        };
    }

    void VocalPitchEditorComponent::mouseDown (const juce::MouseEvent& event)
    {
        if (! ensureAttached()) return;
        grabKeyboardFocus();
        pointerProjectChanged = false;
        const auto point = editorPoint (event.position);
        const auto* current = frame();
        if (! point.has_value() || current == nullptr) return;
        auto begin = pointerGesture.begin (
            *current, point->x, point->y,
            selectMany.getToggleState() && ! event.mods.isShiftDown()
                ? vocal_editor_view::SelectionMode::toggle : selectionModeFor (event.mods));
        overlay = begin.overlay;
        const auto result = lifecycle.dispatchPointerBegin (begin);
        if (! result.ok())
        {
            pointerGesture.cancel();
            overlay.reset();
            publishStatus (errorFor (result));
        }
        else
            repaint (canvas);
    }

    void VocalPitchEditorComponent::mouseDrag (const juce::MouseEvent& event)
    {
        if (! ensureAttached()) return;
        const auto point = editorPoint (event.position, true);
        const auto* current = frame();
        if (! point.has_value() || current == nullptr || ! pointerGesture.active()) return;
        auto update = pointerGesture.update (
            *current, point->x, point->y, event.mods.isShiftDown() ? .01 : 1.0,
            current->snapshot.grid.timeSnapSeconds,
            event.mods.isAltDown());
        overlay = update.overlay;
        const auto result = lifecycle.dispatchPointerUpdate (
            update, &project.undo);
        if (! result.ok())
        {
            (void) lifecycle.abortPointer();
            pointerGesture.cancel();
            overlay.reset();
            pointerProjectChanged = false;
            publishStatus (errorFor (result));
            return;
        }
        if (result.workflow.changed)
        {
            pointerProjectChanged = true;
            if (onStatus) onStatus ("Vocal note drag applied.");
        }
        repaint (canvas);
    }

    void VocalPitchEditorComponent::mouseUp (const juce::MouseEvent& event)
    {
        if (! ensureAttached()) return;
        if (! pointerGesture.active()) return;
        const auto point = editorPoint (event.position, true);
        const auto* current = frame();
        if (! point.has_value() || current == nullptr)
        {
            (void) lifecycle.abortPointer();
            pointerGesture.cancel();
            overlay.reset();
            pointerProjectChanged = false;
            return;
        }
        const auto finish = pointerGesture.finish (
            *current, point->x, point->y);
        const auto result = lifecycle.dispatchPointerFinish (
            finish, &project.undo);
        overlay.reset();
        if (! result.ok())
            publishStatus (errorFor (result));
        else
            publishStatus ("Vocal selection updated.",
                           pointerProjectChanged || result.workflow.changed);
        pointerProjectChanged = false;
    }

    void VocalPitchEditorComponent::updateHover (
        const juce::MouseEvent& event)
    {
        if (pointerGesture.active()) return;
        const auto point = editorPoint (event.position);
        const auto* current = frame();
        if (! point.has_value() || current == nullptr)
        {
            overlay.reset();
            repaint (canvas);
            return;
        }
        vocal_editor_overlay::Input input;
        input.hover = vocal_editor_interaction::targetAt (
            current->snapshot.layout, point->x, point->y);
        auto next = vocal_editor_overlay::makeOverlay (*current, input);
        overlay = next.ok()
            ? std::optional<vocal_editor_overlay::Overlay> (std::move (next))
            : std::nullopt;
        repaint (canvas);
    }

    void VocalPitchEditorComponent::mouseMove (const juce::MouseEvent& event)
    {
        updateHover (event);
    }

    void VocalPitchEditorComponent::mouseExit (const juce::MouseEvent&)
    {
        if (! pointerGesture.active())
        {
            overlay.reset();
            repaint (canvas);
        }
    }
}
