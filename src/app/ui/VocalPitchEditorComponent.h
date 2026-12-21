#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "../io/VocalEditorLifecycle.h"
#include "../model/VocalPitchEditorAccessibility.h"
#include "VocalPitchEditorComponentLayout.h"
#include "VocalPitchEditorPainter.h"
#include "VocalWorkPanel.h"
#include "../io/VocalAudition.h"
#include "../io/VocalPlayback.h"

#include <functional>
#include <array>
#include <optional>

namespace dishsoap
{
    class ProjectModel;

    // The production JUCE adapter for the validated toolkit-neutral vocal editor.
    // Analysis, edits and recovery remain owned by VocalEditorLifecycle; this
    // component only translates JUCE input/paint/audition events.
    class VocalPitchEditorComponent final : public juce::Component,
                                            private juce::Timer,
                                            private juce::KeyListener
    {
    public:
        VocalPitchEditorComponent (
            ProjectModel& model,
            juce::ValueTree source,
            juce::ValueTree clip,
            juce::AudioBuffer<float> decodedSource,
            double sampleRate,
            vocal_editor_lifecycle::Configuration configuration);
        ~VocalPitchEditorComponent() override;
        VocalPitchEditorComponent (
            ProjectModel& model, juce::ValueTree source, juce::ValueTree clip,
            std::shared_ptr<const VocalEditorSession::PreparedSource> prepared,
            vocal_editor_lifecycle::Configuration configuration);

        std::function<void (juce::AudioBuffer<float>, double)> onAudition;
        std::function<void()> onStopAudition;
        std::function<void (const juce::String&)> onStatus;
        std::function<void()> onProjectChanged;
        std::function<void()> onSave;
        std::function<bool()> sourceStillCurrent;

        void paint (juce::Graphics&) override;
        void resized() override;
        bool keyPressed (const juce::KeyPress&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        std::unique_ptr<juce::AccessibilityHandler>
            createAccessibilityHandler() override;

    private:
        bool handleWindowShortcut (const juce::KeyPress&);
        bool ensureAttached();
        bool keyPressed (const juce::KeyPress&, juce::Component*) override;
        void timerCallback() override;
        void refresh (vocal_editor_lifecycle::Snapshot);
        void refreshControls();
        void applyAutomatic (vocal_project::AutomaticCorrectionStrength);
        void auditionAutomatic();
        void startPlayback (bool edited);
        void cancelPlayback();
        void cancelAudition();
        void execute (vocal_editor_keyboard::Command, bool fine = false);
        void commitInspector (std::size_t);
        void changePitchSnap();
        void navigate (int action);
        void finishNavigation (const vocal_editor_runtime::ViewportInputDispatch&);
        vocal_project::AutomaticCorrectionOptions correctionOptions() const;
        void recover();
        void undo (bool redo);
        void publishStatus (juce::String, bool projectChanged = false);
        void updateHover (const juce::MouseEvent&);
        std::optional<juce::Point<double>> editorPoint (
            juce::Point<float>, bool clampToCanvas = false) const;
        const vocal_editor_frame::Frame* frame() const noexcept;
        juce::String lifecycleStatus (
            const vocal_editor_lifecycle::Snapshot&) const;
        juce::String accessibilityValueText() const;
        void updateAccessibilityFrame();
        void postAccessibilityAnnouncement (
            const vocal_editor_accessibility::Announcement&);

        ProjectModel& project;
        std::shared_ptr<const VocalEditorSession::PreparedSource> preparedSource;
        juce::ValueTree boundClip;
        std::unique_ptr<VocalWorkPanel<vocal_audition::Result>> auditionPanel;
        std::unique_ptr<VocalWorkPanel<vocal_playback_preview::Result>> playbackPanel;
        uint64_t playbackClipRevision = 0;
        uint64_t auditionClipRevision = 0;
        bool attachmentLost = false;
        VocalAnalysisCoordinator coordinator;
        vocal_editor_lifecycle::Lifecycle lifecycle;
        vocal_editor_pointer::Gesture pointerGesture;
        std::optional<vocal_editor_overlay::Overlay> overlay;

        juce::Label status;
        juce::TextButton conservative { "Conservative" };
        juce::TextButton strong { "Strong" };
        juce::TextButton audition { "Audition" };
        // A transport for the ACCEPTED edits, kept visibly separate from the
        // Audition button above, which previews a suggestion the project has
        // not taken. Original is the same window with nothing applied, so the
        // pair is a direct A/B.
        juce::TextButton playEdited { "Play edited" };
        juce::TextButton playOriginal { "Play original" };
        // Which mode is rendering, so the button that started it becomes Stop
        // rather than spending a third slot on a separate one.
        bool playbackEdited = true;
        juce::TextButton bypass { "Before / After" };
        juce::TextButton reset { "Reset selected" };
        juce::TextButton undoButton { "Undo" };
        juce::TextButton redoButton { "Redo" };
        juce::TextButton recoverButton { "Discard stale edits" };
        juce::ComboBox pitchSnap, scaleRoot, scaleMode;
        std::array<juce::Label, 3> scaleLabels;
        juce::TextButton fitClip { "Full view" }, fitSelection { "Fit selected" };
        // While on, a press adds a note to the selection or takes it out, as
        // Ctrl / Cmd-press does.
        juce::TextButton selectMany { "Select many" };
        std::array<juce::TextButton, 8> navigationButtons;
        juce::Label inspectorTitle;
        juce::Label inspectorHelp;
        std::array<juce::Label, 6> inspectorLabels, inspectorValues;
        std::array<uint64_t, 6> inspectorEditRevisions {};
        juce::Rectangle<int> canvas;
        std::optional<vocal_editor_frame::Frame> lastAccessibilityFrame;
        juce::String lastAccessibilityAnnouncement;
        juce::uint32 transientStatusUntil = 0;
        bool pointerProjectChanged = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalPitchEditorComponent)
    };
}
