#include "AudioSettingsPanel.h"
#include "../engine/OutputRouting.h"
#include "theme/Tokens.h"

namespace dishsoap
{
    using namespace juce;
    namespace c = theme::colour;
    namespace s = theme::space;
    static constexpr int outputPairIdBase = 100;

    AudioSettingsPanel::AudioSettingsPanel (AudioDeviceManager& dm, PlaybackEngine& eng,
                                            AppSettings& st)
        : deviceManager (dm), engine (eng), settings (st),
          // args: min/max in, min/max out, SHOW MIDI INPUTS, show MIDI output,
          // stereo pairs, hide-advanced. MIDI inputs on so connected controllers
          // are listed with enable checkboxes.
          selector (dm, 0, PlaybackEngine::maxRecordInputChannels,
                    1, 16, true, false, true, false)
    {
        addAndMakeVisible (selector);
        selector.setItemHeight (rowHeight);   // its menus and channel lists are full-size targets too

        addAndMakeVisible (monitorHeader);
        monitorHeader.setText ("Monitor outputs", dontSendNotification);
        monitorHeader.setFont (theme::type::heading());
        monitorHeader.setColour (Label::textColourId, c::accent2);

        addAndMakeVisible (speakerOutputLabel);
        speakerOutputLabel.setText ("Speakers", dontSendNotification);
        speakerOutputLabel.setColour (Label::textColourId, c::dim);
        speakerOutputLabel.setFont (theme::type::ui (12.0f));

        addAndMakeVisible (speakerOutputBox);
        speakerOutputBox.setTooltip ("Physical stereo pair used by the SPK monitor button");
        speakerOutputBox.onChange = [this]
        {
            if (refreshingOutputs)
                return;
            const int firstChannel = speakerOutputBox.getSelectedId() - outputPairIdBase;
            if (firstChannel < 0 || currentDeviceName().isEmpty())
                return;

            settings.setMonitorSpeakerChannel (currentDeviceName(), firstChannel);
            if (settings.getMonitorHeadphoneChannel (currentDeviceName()) == firstChannel)
                settings.setMonitorHeadphoneChannel (currentDeviceName(), -1);
            enableOutputPair (firstChannel);
            refreshMonitorOutputs();
            refreshCueOutputs();
            if (onMonitorSettingsChanged) onMonitorSettingsChanged();
        };

        addAndMakeVisible (headphoneOutputLabel);
        headphoneOutputLabel.setText ("Headphones", dontSendNotification);
        headphoneOutputLabel.setColour (Label::textColourId, c::dim);
        headphoneOutputLabel.setFont (theme::type::ui (12.0f));

        addAndMakeVisible (headphoneOutputBox);
        headphoneOutputBox.setTooltip ("Alternate stereo pair used by the HP monitor button");
        headphoneOutputBox.onChange = [this]
        {
            if (refreshingOutputs)
                return;
            const int id = headphoneOutputBox.getSelectedId();
            const int firstChannel = id == 1 ? -1 : id - outputPairIdBase;
            if (currentDeviceName().isEmpty())
                return;

            settings.setMonitorHeadphoneChannel (currentDeviceName(), firstChannel);
            if (firstChannel >= 0)
                enableOutputPair (firstChannel);
            refreshMonitorOutputs();
            refreshCueOutputs();
            if (onMonitorSettingsChanged) onMonitorSettingsChanged();
        };

        addAndMakeVisible (referenceLevelLabel);
        referenceLevelLabel.setText ("Reference", dontSendNotification);
        referenceLevelLabel.setColour (Label::textColourId, c::dim);
        referenceLevelLabel.setFont (theme::type::ui (12.0f));

        addAndMakeVisible (referenceLevelSlider);
        referenceLevelSlider.setSliderStyle (Slider::LinearHorizontal);
        referenceLevelSlider.setTextBoxStyle (Slider::TextBoxRight, false, 64, 22);
        referenceLevelSlider.setRange (-60.0, 0.0, 0.1);
        referenceLevelSlider.setTextValueSuffix (" dB");
        referenceLevelSlider.setDoubleClickReturnValue (true, -20.0);
        referenceLevelSlider.setTooltip ("Fixed device-output attenuation used when REF is enabled");
        referenceLevelSlider.onValueChange = [this]
        {
            if (refreshingOutputs || currentDeviceName().isEmpty())
                return;
            settings.setMonitorReferenceDb (currentDeviceName(),
                                             (float) referenceLevelSlider.getValue());
            if (onMonitorSettingsChanged) onMonitorSettingsChanged();
        };

        addAndMakeVisible (monitorStatusLabel);

        addAndMakeVisible (cueHeader);
        cueHeader.setText ("PFL / Cue", dontSendNotification);
        cueHeader.setFont (theme::type::heading());
        cueHeader.setColour (Label::textColourId, c::accent2);

        addAndMakeVisible (cueOutputLabel);
        cueOutputLabel.setText ("Output", dontSendNotification);
        cueOutputLabel.setColour (Label::textColourId, c::dim);
        cueOutputLabel.setFont (theme::type::ui (12.0f));

        addAndMakeVisible (cueOutputBox);
        cueOutputBox.setTooltip ("Choose a separate hardware pair for PFL. If it is unavailable, "
                                 "PFL safely falls back to replacing the main output.");
        cueOutputBox.onChange = [this]
        {
            const int firstChannel = cueOutputBox.getSelectedId() - 2;
            settings.setCueOutputChannel (firstChannel);

            // Keep the user's current outputs and enable the requested pair.
            // The callback order is derived from the device's active-channel
            // mask, so the pair need not be physically adjacent to outputs 1/2.
            if (firstChannel >= 0)
            {
                auto setup = deviceManager.getAudioDeviceSetup();
                setup.useDefaultOutputChannels = false;
                setup.outputChannels.setBit (firstChannel);
                setup.outputChannels.setBit (firstChannel + 1);
                deviceManager.setAudioDeviceSetup (setup, true);
            }

            refreshCueOutputs();
            if (onCueSettingsChanged) onCueSettingsChanged();
        };

        addAndMakeVisible (cueLevelLabel);
        cueLevelLabel.setText ("Cue level", dontSendNotification);
        cueLevelLabel.setColour (Label::textColourId, c::dim);
        cueLevelLabel.setFont (theme::type::ui (12.0f));

        addAndMakeVisible (cueLevelSlider);
        cueLevelSlider.setSliderStyle (Slider::LinearHorizontal);
        cueLevelSlider.setTextBoxStyle (Slider::TextBoxRight, false, 64, 22);
        cueLevelSlider.setRange (-60.0, 12.0, 0.1);
        cueLevelSlider.setTextValueSuffix (" dB");
        cueLevelSlider.setDoubleClickReturnValue (true, 0.0);
        cueLevelSlider.setValue (settings.getCueGainDb(), dontSendNotification);
        cueLevelSlider.onValueChange = [this]
        {
            const auto dB = (float) cueLevelSlider.getValue();
            settings.setCueGainDb (dB);
            engine.setCueGainDb (dB);
            if (onCueSettingsChanged) onCueSettingsChanged();
        };

        addAndMakeVisible (cueStatusLabel);

        addAndMakeVisible (recordingHeader);
        recordingHeader.setText ("Recording", dontSendNotification);
        recordingHeader.setFont (theme::type::heading());
        recordingHeader.setColour (Label::textColourId, c::accent2);

        addAndMakeVisible (monitorToggle);
        monitorToggle.setToggleState (settings.getMonitorEnabled(), dontSendNotification);
        monitorToggle.onClick = [this]
        {
            settings.setMonitorEnabled (monitorToggle.getToggleState());
            if (onRecordingSettingsChanged) onRecordingSettingsChanged();
        };

        addAndMakeVisible (lowLatencyToggle);
        lowLatencyToggle.setToggleState (settings.getLowLatencyMonitoring(),
                                         dontSendNotification);
        lowLatencyToggle.setTooltip (
            "Sends armed hardware inputs straight to the monitor output, bypassing track, bus and master FX. "
            "The WAV recording remains the same raw input in either mode.");
        lowLatencyToggle.onClick = [this]
        {
            settings.setLowLatencyMonitoring (lowLatencyToggle.getToggleState());
            if (onRecordingSettingsChanged) onRecordingSettingsChanged();
        };

        addAndMakeVisible (autoInputToggle);
        autoInputToggle.setToggleState (settings.getAutoInput(), dontSendNotification);
        autoInputToggle.setTooltip ("With this on, an armed track plays back what is already "
                                    "recorded while the transport rolls, and switches to the live "
                                    "input the moment you record. Off = you always hear yourself.");
        autoInputToggle.onClick = [this]
        {
            settings.setAutoInput (autoInputToggle.getToggleState());
            if (onRecordingSettingsChanged) onRecordingSettingsChanged();
        };

        addAndMakeVisible (countInLabel);
        countInLabel.setText ("Count-in", dontSendNotification);
        countInLabel.setColour (Label::textColourId, c::dim);
        countInLabel.setFont (theme::type::ui (12.0f));

        addAndMakeVisible (countInBox);
        countInBox.addItem ("Off", 1);
        countInBox.addItem ("1 bar", 2);
        countInBox.addItem ("2 bars", 3);
        countInBox.addItem ("4 bars", 4);
        {
            const int bars = settings.getCountInBars();
            countInBox.setSelectedId (bars == 1 ? 2 : bars == 2 ? 3 : bars == 4 ? 4 : 1,
                                      dontSendNotification);
        }
        countInBox.onChange = [this]
        {
            const int id = countInBox.getSelectedId();
            const int bars = id == 2 ? 1 : id == 3 ? 2 : id == 4 ? 4 : 0;
            settings.setCountInBars (bars);
            engine.setCountInBars (bars);
            if (onRecordingSettingsChanged)
                onRecordingSettingsChanged();
        };

        addAndMakeVisible (bitDepthLabel);
        bitDepthLabel.setText ("Record format", dontSendNotification);
        bitDepthLabel.setColour (Label::textColourId, c::dim);
        bitDepthLabel.setFont (theme::type::ui (12.0f));

        // Sample rate follows the device, so bit depth is the only real choice
        // here. 24-bit is what interfaces actually deliver and stays the
        // default; 32-bit float cannot clip on the way to disk.
        addAndMakeVisible (bitDepthBox);
        bitDepthBox.setTooltip ("Bit depth for new recordings (sample rate follows the device)");
        bitDepthBox.addItem ("16-bit", 1);
        bitDepthBox.addItem ("24-bit", 2);
        bitDepthBox.addItem ("32-bit float", 3);
        {
            const int bits = settings.getRecordBitDepth();
            bitDepthBox.setSelectedId (bits == 16 ? 1 : bits == 32 ? 3 : 2, dontSendNotification);
        }
        bitDepthBox.onChange = [this]
        {
            const int id = bitDepthBox.getSelectedId();
            settings.setRecordBitDepth (id == 1 ? 16 : id == 3 ? 32 : 24);
        };

        addAndMakeVisible (offsetLabel);
        offsetLabel.setText ("Record offset", dontSendNotification);
        offsetLabel.setColour (Label::textColourId, c::dim);
        offsetLabel.setFont (theme::type::ui (12.0f));

        addAndMakeVisible (offsetSlider);
        offsetSlider.setSliderStyle (Slider::LinearHorizontal);
        offsetSlider.setTextBoxStyle (Slider::TextBoxRight, false, 64, 22);
        offsetSlider.setRange (-100.0, 100.0, 0.1);
        offsetSlider.setTextValueSuffix (" ms");
        offsetSlider.setDoubleClickReturnValue (true, 0.0);
        offsetSlider.setValue (settings.getRecordOffsetMs(), dontSendNotification);
        offsetSlider.onValueChange = [this]
        {
            settings.setRecordOffsetMs (offsetSlider.getValue());
        };

        addAndMakeVisible (calibrateButton);
        calibrateButton.onClick = [this] { startCalibration(); };

        addAndMakeVisible (latencyLabel);
        deviceManager.addChangeListener (this);
        engine.setCueGainDb (settings.getCueGainDb());
        refreshMonitorOutputs();
        refreshCueOutputs();
        updateLatencyLabel();
    }

    AudioSettingsPanel::~AudioSettingsPanel()
    {
        deviceManager.removeChangeListener (this);
        // Never leave the engine beeping if the dialog closes mid-measurement.
        if (calibrationRunning)
            engine.stopCalibration();
    }

    void AudioSettingsPanel::lookAndFeelChanged()
    {
        monitorHeader.setColour (Label::textColourId, c::accent2);
        cueHeader.setColour (Label::textColourId, c::accent2);
        recordingHeader.setColour (Label::textColourId, c::accent2);
        for (auto* label : { &speakerOutputLabel, &headphoneOutputLabel,
                             &referenceLevelLabel, &cueOutputLabel, &cueLevelLabel,
                             &countInLabel, &bitDepthLabel, &offsetLabel })
            label->setColour (Label::textColourId, c::dim);
        repaint();
    }

    String AudioSettingsPanel::currentDeviceName() const
    {
        if (auto* device = deviceManager.getCurrentAudioDevice())
            return device->getName();
        return {};
    }

    void AudioSettingsPanel::changeListenerCallback (ChangeBroadcaster* source)
    {
        if (source != &deviceManager)
            return;
        refreshMonitorOutputs();
        refreshCueOutputs();
        updateLatencyLabel();
        if (onMonitorSettingsChanged) onMonitorSettingsChanged();
        if (onCueSettingsChanged) onCueSettingsChanged();
    }

    void AudioSettingsPanel::enableOutputPair (int firstChannel)
    {
        if (firstChannel < 0)
            return;

        auto setup = deviceManager.getAudioDeviceSetup();
        setup.useDefaultOutputChannels = false;
        setup.outputChannels.setBit (firstChannel);
        setup.outputChannels.setBit (firstChannel + 1);
        deviceManager.setAudioDeviceSetup (setup, true);
    }

    void AudioSettingsPanel::refreshMonitorOutputs()
    {
        const ScopedValueSetter<bool> guard (refreshingOutputs, true);
        speakerOutputBox.clear (dontSendNotification);
        headphoneOutputBox.clear (dontSendNotification);
        headphoneOutputBox.addItem ("Not configured", 1);

        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr)
        {
            speakerOutputBox.setEnabled (false);
            headphoneOutputBox.setEnabled (false);
            referenceLevelSlider.setEnabled (false);
            monitorStatusLabel.setStatus ("No audio device; monitor profiles are unavailable.",
                                          StatusBanner::Tone::error);
            return;
        }

        speakerOutputBox.setEnabled (true);
        headphoneOutputBox.setEnabled (true);
        referenceLevelSlider.setEnabled (true);

        const auto name = device->getName();
        const auto names = device->getOutputChannelNames();
        const auto active = device->getActiveOutputChannels();
        const int speaker = settings.getMonitorSpeakerChannel (name, 0);
        const int headphones = settings.getMonitorHeadphoneChannel (name);

        for (int first = 0; first + 1 < names.size(); first += 2)
        {
            const auto text = "Outputs " + String (first + 1) + "-" + String (first + 2)
                            + " (" + names[first] + " / " + names[first + 1] + ")";
            speakerOutputBox.addItem (text, outputPairIdBase + first);
            if (first != speaker)
                headphoneOutputBox.addItem (text, outputPairIdBase + first);
        }

        const int speakerId = outputPairIdBase + speaker;
        speakerOutputBox.setSelectedId (
            speakerOutputBox.indexOfItemId (speakerId) >= 0 ? speakerId
                                                            : outputPairIdBase,
            dontSendNotification);
        const int headphoneId = outputPairIdBase + headphones;
        headphoneOutputBox.setSelectedId (
            headphones >= 0 && headphoneOutputBox.indexOfItemId (headphoneId) >= 0
                ? headphoneId : 1,
            dontSendNotification);
        referenceLevelSlider.setValue (settings.getMonitorReferenceDb (name),
                                       dontSendNotification);

        const int speakerOffset = outputrouting::compactPairOffset (active, speaker);
        const int headphoneOffset = outputrouting::compactPairOffset (active, headphones);
        if (speakerOffset < 0)
            monitorStatusLabel.setStatus (
                "Speaker pair is unavailable; monitoring uses the first active stereo pair.",
                StatusBanner::Tone::warning);
        else if (headphones < 0)
            monitorStatusLabel.setStatus (
                "Speaker profile active; choose a second pair to enable HP switching.",
                StatusBanner::Tone::info);
        else if (headphoneOffset < 0)
            monitorStatusLabel.setStatus (
                "Headphone pair is unavailable; HP safely falls back to speakers.",
                StatusBanner::Tone::warning);
        else
            monitorStatusLabel.setStatus (
                "SPK / HP switching is ready; REF uses this device's fixed level.",
                StatusBanner::Tone::success);
    }

    void AudioSettingsPanel::refreshCueOutputs()
    {
        const int wanted = settings.getCueOutputChannel();
        cueOutputBox.clear (dontSendNotification);
        cueOutputBox.addItem ("Main output (replace mix)", 1);

        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr)
        {
            cueOutputBox.setSelectedId (1, dontSendNotification);
            cueStatusLabel.setStatus ("No audio device; PFL will use the main-output fallback.",
                                      StatusBanner::Tone::error);
            return;
        }

        const auto names = device->getOutputChannelNames();
        const auto active = device->getActiveOutputChannels();
        for (int first = 0; first + 1 < names.size(); first += 2)
        {
            cueOutputBox.addItem ("Outputs " + String (first + 1) + "-" + String (first + 2)
                                   + " (" + names[first] + " / " + names[first + 1] + ")",
                                  first + 2);
        }

        const int wantedId = wanted + 2;
        const bool listed = wanted >= 0 && cueOutputBox.indexOfItemId (wantedId) >= 0;
        cueOutputBox.setSelectedId (listed ? wantedId : 1, dontSendNotification);

        const int speaker = settings.getMonitorSpeakerChannel (device->getName(), 0);
        const int headphones = settings.getMonitorHeadphoneChannel (device->getName());
        const int speakerOffset = outputrouting::compactPairOffset (active, speaker);
        const int headphoneOffset = outputrouting::compactPairOffset (active, headphones);
        const int monitorOffset =
            settings.getMonitorUseHeadphones() && headphoneOffset >= 0
                ? headphoneOffset : juce::jmax (0, speakerOffset);
        const int cueCandidate = outputrouting::compactPairOffset (active, wanted);
        const int cuePosition =
            cueCandidate >= 0 && ! outputrouting::pairsOverlap (monitorOffset, cueCandidate)
                ? cueCandidate : -1;
        const bool collidesWithMonitor =
            cueCandidate >= 0 && outputrouting::pairsOverlap (monitorOffset, cueCandidate);

        if (cuePosition >= 0)
            cueStatusLabel.setStatus ("Dedicated cue is active; the main mix stays on its own pair.",
                                      StatusBanner::Tone::success);
        else if (collidesWithMonitor)
            cueStatusLabel.setStatus (
                "Selected pair is the current monitor output; PFL is using replace-mix fallback.",
                StatusBanner::Tone::warning);
        else if (wanted >= 0)
            cueStatusLabel.setStatus ("Selected pair is unavailable; PFL is using the main-output fallback.",
                                      StatusBanner::Tone::warning);
        else
            cueStatusLabel.setStatus ("PFL replaces the main mix until a dedicated pair is selected.",
                                      StatusBanner::Tone::info);
    }

    void AudioSettingsPanel::updateLatencyLabel()
    {
        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr)
        {
            latencyLabel.setStatus ("No audio device.", StatusBanner::Tone::error);
            return;
        }

        const double reported = 1000.0
            * (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples())
            / device->getCurrentSampleRate();
        const double measured = settings.getMeasuredLatencyMs (currentDeviceName());

        String text = "reported: " + String (reported, 1) + " ms";
        if (measured >= 0.0)
            text << "   measured: " << String (measured, 1) << " ms (in use)";
        else
            text << "   not yet measured";
        latencyLabel.setStatus (text, measured >= 0.0 ? StatusBanner::Tone::success
                                                     : StatusBanner::Tone::info);
    }

    // ── Calibration ─────────────────────────────────────────────────────────────
    void AudioSettingsPanel::startCalibration()
    {
        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr || calibrationRunning)
            return;

        const double rate = device->getCurrentSampleRate();
        capture.setSize (2, (int) rate);   // 1 second is plenty (burst at 0.25 s)
        captured = 0;

        // Flush anything stale out of the shared ring, then go.
        while (engine.popRecorded (popChunk) > 0) {}

        calibrationRunning = true;
        calibrateButton.setButtonText ("Listening...");
        calibrateButton.setEnabled (false);
        latencyLabel.setStatus (juce::String::fromUTF8 ("Listening for the loopback burst…"), StatusBanner::Tone::busy);
        engine.startCalibration();
        startTimerHz (30);
    }

    void AudioSettingsPanel::timerCallback()
    {
        if (! calibrationRunning)
            return;

        while (captured < capture.getNumSamples())
        {
            const int n = engine.popRecorded (popChunk);
            if (n <= 0)
                break;

            const int toCopy = jmin (n, capture.getNumSamples() - captured);
            for (int ch = 0; ch < 2; ++ch)
                capture.copyFrom (ch, captured, popChunk, ch, 0, toCopy);
            captured += toCopy;
        }

        if (captured >= capture.getNumSamples())
            finishCalibration();
    }

    void AudioSettingsPanel::finishCalibration()
    {
        stopTimer();
        engine.stopCalibration();
        calibrationRunning = false;
        calibrateButton.setEnabled (true);
        calibrateButton.setButtonText ("Calibrate (loopback)...");

        auto* device = deviceManager.getCurrentAudioDevice();
        if (device == nullptr)
            return;
        const double rate = device->getCurrentSampleRate();

        // The burst went out at this sample on the calibration clock; whatever
        // position it shows up at in the captured input is later by exactly
        // the round-trip latency.
        const int sentAt = engine.getCalibrationImpulseSample();
        const auto* in = capture.getReadPointer (0);

        float maxAbs = 0.0f;
        for (int i = 0; i < capture.getNumSamples(); ++i)
            maxAbs = jmax (maxAbs, std::abs (in[i]));

        if (maxAbs < 0.05f)
        {
            latencyLabel.setStatus (juce::String::fromUTF8 ("No signal found — connect output to input and try again."),
                                    StatusBanner::Tone::error);
            return;
        }

        // Onset = first sample after the send point that clears a fraction of
        // the peak. (More robust than the peak itself, which can sit a few
        // cycles into the burst or on a room reflection.)
        const float threshold = 0.35f * maxAbs;
        int onset = -1;
        for (int i = sentAt; i < capture.getNumSamples(); ++i)
            if (std::abs (in[i]) > threshold) { onset = i; break; }

        if (onset < 0)
        {
            latencyLabel.setStatus (juce::String::fromUTF8 ("Signal found, but not after the burst — try again."),
                                    StatusBanner::Tone::warning);
            return;
        }

        const double measuredMs = 1000.0 * (onset - sentAt) / rate;
        settings.setMeasuredLatencyMs (currentDeviceName(), measuredMs);
        updateLatencyLabel();
    }

    // ── Layout ──────────────────────────────────────────────────────────────────
    void AudioSettingsPanel::paint (Graphics& g)
    {
        theme::chrome::studioBed (g, getLocalBounds().toFloat());
        const int sep = separatorY;
        g.setGradientFill ({ c::accent2.withAlpha (0.46f), (float) s::md, (float) sep,
                             c::accent.withAlpha (0.12f), (float) (getWidth() - s::md),
                             (float) sep, false });
        g.fillRect (s::md, sep, getWidth() - 2 * s::md, 1);
    }

    int AudioSettingsPanel::getIdealHeight() const
    {
        return s::md + selector.getHeight() + lowerSectionHeight + s::md;
    }

    // JUCE's selector sets its own height to fit its content when laid out.
    // The sections below start where it actually ends; they used to sit at a
    // fixed distance from the bottom, and a selector with several channel
    // pairs and MIDI inputs ran under "Monitor outputs".
    void AudioSettingsPanel::childBoundsChanged (juce::Component* child)
    {
        if (child != &selector || layingOut)
            return;
        if (getHeight() < getIdealHeight())
            setSize (getWidth(), getIdealHeight());   // the Settings page scrolls
        else
            resized();
    }

    void AudioSettingsPanel::resized()
    {
        const juce::ScopedValueSetter<bool> laying (layingOut, true);
        auto r = getLocalBounds().reduced (s::md);
        selector.setBounds (r.withHeight (juce::jmax (1, selector.getHeight())));
        r.removeFromTop (selector.getHeight());
        auto lower = r.removeFromTop (lowerSectionHeight);
        separatorY = lower.getY() + s::md - 10;

        lower.removeFromTop (s::sm);
        monitorHeader.setBounds (lower.removeFromTop (22));
        auto speakerRow = lower.removeFromTop (rowHeight);
        speakerOutputLabel.setBounds (speakerRow.removeFromLeft (90));
        speakerOutputBox.setBounds (speakerRow);
        lower.removeFromTop (s::xs);

        auto headphoneRow = lower.removeFromTop (rowHeight);
        headphoneOutputLabel.setBounds (headphoneRow.removeFromLeft (90));
        headphoneOutputBox.setBounds (headphoneRow);
        lower.removeFromTop (s::xs);

        auto referenceRow = lower.removeFromTop (rowHeight);
        referenceLevelLabel.setBounds (referenceRow.removeFromLeft (90));
        referenceLevelSlider.setBounds (referenceRow);
        monitorStatusLabel.setBounds (lower.removeFromTop (28));
        lower.removeFromTop (s::sm);

        cueHeader.setBounds (lower.removeFromTop (22));
        auto cueOutRow = lower.removeFromTop (rowHeight);
        cueOutputLabel.setBounds (cueOutRow.removeFromLeft (90));
        cueOutputBox.setBounds (cueOutRow);
        lower.removeFromTop (s::xs);

        auto cueLevelRow = lower.removeFromTop (rowHeight);
        cueLevelLabel.setBounds (cueLevelRow.removeFromLeft (90));
        cueLevelSlider.setBounds (cueLevelRow);
        cueStatusLabel.setBounds (lower.removeFromTop (28));
        lower.removeFromTop (s::sm);

        auto recording = lower;
        recordingHeader.setBounds (recording.removeFromTop (22));
        monitorToggle.setBounds (recording.removeFromTop (rowHeight));
        lowLatencyToggle.setBounds (recording.removeFromTop (rowHeight));
        autoInputToggle.setBounds (recording.removeFromTop (rowHeight));
        recording.removeFromTop (s::xs);

        auto countInRow = recording.removeFromTop (rowHeight);
        countInLabel.setBounds (countInRow.removeFromLeft (90));
        countInBox.setBounds (countInRow.removeFromLeft (120));
        recording.removeFromTop (s::xs);

        auto bitRow = recording.removeFromTop (rowHeight);
        bitDepthLabel.setBounds (bitRow.removeFromLeft (90));
        bitDepthBox.setBounds (bitRow.removeFromLeft (120));
        recording.removeFromTop (s::xs);

        auto offsetRow = recording.removeFromTop (rowHeight);
        offsetLabel.setBounds (offsetRow.removeFromLeft (90));
        offsetSlider.setBounds (offsetRow);
        recording.removeFromTop (s::xs);

        auto calRow = recording.removeFromTop (rowHeight);
        calibrateButton.setBounds (calRow.removeFromLeft (170));
        calRow.removeFromLeft (s::sm);
        latencyLabel.setBounds (calRow);
    }
}
