#pragma once

#include "core/PluginBase.h"
#include "dsp/ModeledGuitar.h"
#include "dsp/GuitarChords.h"
#include "dsp/GuitarTunings.h"
#include "dsp/GuitarCharacter.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace dishsoap
{
    class GuitarProcessor final : public PluginBase
    {
    public:
        GuitarProcessor();

        void prepareToPlay (double sampleRate, int maximumBlockSize) override;
        void releaseResources() override {}
        void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
        juce::AudioProcessorEditor* createEditor() override;

        std::array<std::atomic<float>, 6> uiStringEnergy {};
        std::array<std::atomic<int>, 6> uiFret { -1, -1, -1, -1, -1, -1 };
        std::array<std::atomic<float>, 2> uiOutputEnergy {};
        std::atomic<int> uiEffectiveArticulation { 0 };
        std::atomic<int> uiLegatoGesture { -1 };
        std::atomic<int> uiInputNoteCount { 0 };
        std::atomic<int> uiVoicedNoteCount { 0 };
        // The last stroke across the strings, as it was scheduled: the count
        // goes up once per stroke (written last), with its direction, how
        // many strings it plays, the first and last of them (0 = low E) and
        // the time from the first string to the last.
        std::atomic<std::uint32_t> uiStrokeCount { 0 };
        std::atomic<int> uiStrokeDown { 1 }, uiStrokeStrings { 0 };
        std::atomic<int> uiStrokeFirstString { 0 }, uiStrokeLastString { 5 };
        std::atomic<float> uiStrokeMilliseconds { 0.0f };

    private:
        enum class EventType : std::uint8_t
        {
            trigger, release, pitchWheel, controller, pressure, keyswitch
        };

        struct ScheduledEvent
        {
            int samplesRemaining = 0;
            EventType type = EventType::trigger;
            int bank = 0, string = 0, note = 60, value = 0;
            dsp::GuitarExcitation excitation;
            bool allowLegato = false;
            std::uint64_t noteGeneration = 0;
        };

        struct ActiveNote
        {
            int midiNote = -1;
            int string = -1;
            bool heldByPedal = false;
            dsp::GuitarArticulation articulation = dsp::GuitarArticulation::sustain;
        };

        struct NoteGroup
        {
            int sampleOffset = 0;
            // MIDI note number is the fixed index. Zero velocity means absent, which naturally
            // deduplicates doubled note-ons without allocation or input-order dependence.
            std::array<float, 128> velocities {};
            int count = 0;
        };

        static juce::AudioProcessorValueTreeState::ParameterLayout layout();
        void updateModelParameters();
        void updateMixTargets() noexcept;
        void scheduleGroup (const NoteGroup&);
        void addEvent (ScheduledEvent) noexcept;
        void executeEvent (const ScheduledEvent&) noexcept;
        bool isPendingNoteLive (const ScheduledEvent&) const noexcept;
        void renderUntil (juce::AudioBuffer<float>&, int& cursor, int end,
                          bool includeEnd) noexcept;
        void renderSegment (juce::AudioBuffer<float>&, int start, int count) noexcept;
        void releaseMidiNote (int midiNote) noexcept;
        // Releases a root together with any tones chord mode generated for it.
        void releaseChordOrNote (int midiNote) noexcept;
        void releasePedalNotes() noexcept;
        void allNotesOff() noexcept;
        void allSoundOff() noexcept;
        void updateActivePitch() noexcept;
        void updateActiveBrightness() noexcept;
        void applyTuning (int index) noexcept;
        int effectiveLegatoMode() const noexcept;
        dsp::GuitarArticulation effectiveArticulation() const noexcept;
        int findLegatoString (int bank, int midiNote,
                              dsp::GuitarArticulation articulation) const noexcept;
        int findHeldFallback (int string, int exceptNote) const noexcept;
        void performLegato (int bank, int string, int midiNote, float velocity,
                            dsp::GuitarArticulation articulation) noexcept;

        static constexpr int maxScheduledEvents = 256;
        std::array<ScheduledEvent, maxScheduledEvents> scheduled {};
        int scheduledCount = 0;

        std::array<dsp::ModeledGuitarBank, 2> banks;
        std::array<dsp::ModeledGuitarBody, 2> bodies;
        std::array<std::array<dsp::GuitarPickupColour, 2>, 2> pickupColours;
        std::array<std::array<ActiveNote, 6>, 2> activeNotes {};
        std::array<bool, 128> heldMidiNotes {};
        std::array<bool, 128> pedalMidiNotes {};
        std::array<std::uint16_t, 128> heldKeyCounts {};
        std::array<std::uint64_t, 128> heldNoteOrder {};
        dsp::GuitarFretboard fretboard;
        std::array<int, 6> previousFrets { -1, -1, -1, -1, -1, -1 };

        double hostRate = 48000.0;
        std::uint32_t seedCounter = 0x47554954u;
        float currentPitchWheel = 0.0f, modWheel = 0.0f, channelPressure = 0.0f;
        float brightness = 0.72f, outputGain = 0.7f, stereoWidth = 0.7f, doubleAmount = 0.0f;
        float humanize = 0.1f, strumMilliseconds = 45.0f;
        float doubleVariation = 0.0f;
        using GainRamp = juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear>;
        std::array<std::array<std::array<GainRamp, 2>, 6>, 2> panGains;
        GainRamp levelGain, doubleGain, vibratoDepthRamp;
        float vibratoAmount = 0.0f, vibratoPhase = 0.0f;
        float previousMixWidth = -1.0f, previousMixDouble = -1.0f;
        float slideMilliseconds = 72.0f, midiSlideMilliseconds = -1.0f;
        float releaseSeconds = 0.22f, bodySize = 0.55f, bodyMaterial = 0.55f, bodyAmount = 0.35f;
        dsp::GuitarExcitation baseExcitation;
        int performanceMode = 0, directionMode = 0, articulationMode = 0, tuningIndex = -1;
        int chordShape = 0;
        // Which chord shape each held root was triggered with, so its generated
        // tones are released by the SAME shape even if the parameter moves while
        // the note is still down. Without this a mid-note change would leave the
        // old tones ringing with nothing to stop them.
        std::array<std::uint8_t, 128> chordShapeForRoot {};
        int legatoMode = 1, keyswitchArticulation = -1, lastParameterArticulation = -1;
        int bendRange = 2;
        std::uint64_t heldOrderCounter = 0;
        bool sustainPedal = false, nextAutoDown = true;
        bool midiLegatoEnabled = false, midiForceSlide = false;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuitarProcessor)
    };
}
