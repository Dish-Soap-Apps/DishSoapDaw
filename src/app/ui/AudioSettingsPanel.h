#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "../engine/PlaybackEngine.h"
#include "../settings/AppSettings.h"
#include "StatusBanner.h"

namespace dishsoap
{
    // The Audio Settings dialog content: JUCE's device selector on top, plus a
    // Recording section —
    //   • Monitor input while armed (on/off)
    //   • Record offset: a manual trim (ms) added to whatever latency value is
    //     in use, for interfaces whose drivers fib
    //   • Calibrate: loopback round-trip measurement. Connect an output to an
    //     input with a cable (or let the mic hear the speakers), press the
    //     button; the engine plays a tone burst and we find it in the captured
    //     input. The measured value is stored per device and beats the
    //     driver-reported number from then on.
    class AudioSettingsPanel : public juce::Component,
                               private juce::Timer,
                               private juce::ChangeListener
    {
    public:
        AudioSettingsPanel (juce::AudioDeviceManager&, PlaybackEngine&, AppSettings&);
        ~AudioSettingsPanel() override;

        void resized() override;
        void paint (juce::Graphics&) override;
        void lookAndFeelChanged() override;

        // The height everything needs at the current width. JUCE's device
        // selector sizes itself to its content, which grows with a device's
        // channels, so this is only known after a layout.
        int getIdealHeight() const;

        std::function<void()> onRecordingSettingsChanged;   // monitor toggle etc.
        std::function<void()> onCueSettingsChanged;
        std::function<void()> onMonitorSettingsChanged;

    private:
        void startCalibration();
        void finishCalibration();
        void timerCallback() override;          // drains capture during calibration
        void updateLatencyLabel();
        void refreshMonitorOutputs();
        void refreshCueOutputs();
        void enableOutputPair (int physicalFirstChannel);
        void changeListenerCallback (juce::ChangeBroadcaster*) override;
        juce::String currentDeviceName() const;
        void childBoundsChanged (juce::Component*) override;

        // Every row that holds a control is a full-size press target tall.
        static constexpr int rowHeight = 36;
        static constexpr int lowerSectionHeight = 612;   // monitor, cue and recording sections
        int  separatorY = 0;
        bool layingOut = false;

        juce::AudioDeviceManager& deviceManager;
        PlaybackEngine& engine;
        AppSettings&    settings;

        juce::AudioDeviceSelectorComponent selector;

        juce::Label        monitorHeader;
        juce::Label        speakerOutputLabel;
        juce::ComboBox     speakerOutputBox;
        juce::Label        headphoneOutputLabel;
        juce::ComboBox     headphoneOutputBox;
        juce::Label        referenceLevelLabel;
        juce::Slider       referenceLevelSlider;
        StatusBanner       monitorStatusLabel;
        juce::Label        cueHeader;
        juce::Label        cueOutputLabel;
        juce::ComboBox     cueOutputBox;
        juce::Label        cueLevelLabel;
        juce::Slider       cueLevelSlider;
        StatusBanner       cueStatusLabel;
        juce::Label        recordingHeader;
        juce::ToggleButton monitorToggle { "Monitor input while armed" };
        juce::ToggleButton lowLatencyToggle { "Low latency: bypass mixer FX while monitoring" };
        juce::ToggleButton autoInputToggle { "Auto-input: hear tape while playing, input while recording" };
        juce::Label        countInLabel;
        juce::ComboBox     countInBox;     // pre-roll bars before recording
        juce::Label        bitDepthLabel;
        juce::ComboBox     bitDepthBox;    // 16 / 24 / 32-float for new takes
        juce::Label        offsetLabel;
        juce::Slider       offsetSlider;
        juce::TextButton   calibrateButton { "Calibrate (loopback)..." };
        StatusBanner       latencyLabel;

        // Calibration capture state (message thread).
        juce::AudioBuffer<float> capture;
        juce::AudioBuffer<float> popChunk { 2, 16384 };
        int captured = 0;
        bool calibrationRunning = false;
        bool refreshingOutputs = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioSettingsPanel)
    };
}
