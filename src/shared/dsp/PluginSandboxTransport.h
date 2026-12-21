#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cstring>
#include <cstdint>
#include <memory>
#include <utility>

namespace dishsoap::dsp
{
    inline constexpr int sandboxSlotCount = 3;
    inline constexpr int sandboxMaxChannels = 32;
    inline constexpr int sandboxMaxSamples = 4096;
    inline constexpr int sandboxMaxMidiEvents = 512;
    inline constexpr int sandboxMaxMidiBytes = 65536;
    inline constexpr int sandboxMaxParameters = 4096;
    inline constexpr int sandboxParameterDirtyWords = sandboxMaxParameters / 64;
    inline constexpr std::uint32_t sandboxProtocolVersion = 10;
    inline constexpr int sandboxWorkerErrorBytes = 512;

    enum class SandboxWorkerStatus : std::uint32_t
    {
        dormant, starting, loading, ready, failed, stopped
    };

    enum class SandboxStateCommandStatus : std::uint32_t
    {
        idle, pending, applied, failed
    };

    enum class SandboxEditorStatus : std::uint32_t
    {
        unavailable, closed, opening, open, failed
    };

    enum SandboxPluginFlags : std::uint32_t
    {
        sandboxAcceptsMidi = 1u << 0,
        sandboxProducesMidi = 1u << 1,
        sandboxIsInstrument = 1u << 2,
        sandboxIsMidiEffect = 1u << 3,
        sandboxHasNativeEditor = 1u << 4
    };

    enum SandboxPlayheadFlags : std::uint32_t
    {
        sandboxHasTimeSamples = 1u << 0,
        sandboxHasTimeSeconds = 1u << 1,
        sandboxHasBpm = 1u << 2,
        sandboxHasTimeSignature = 1u << 3,
        sandboxHasPpqPosition = 1u << 4,
        sandboxHasLastBarPpq = 1u << 5,
        sandboxHasBarCount = 1u << 6,
        sandboxHasLoopPoints = 1u << 7,
        sandboxIsPlaying = 1u << 8,
        sandboxIsRecording = 1u << 9,
        sandboxIsLooping = 1u << 10
    };

    struct SandboxPlayheadData
    {
        std::uint32_t flags = 0;
        std::int32_t timeSignatureNumerator = 4;
        std::int32_t timeSignatureDenominator = 4;
        std::int64_t timeInSamples = 0;
        std::int64_t barCount = 0;
        double timeInSeconds = 0.0;
        double bpm = 120.0;
        double ppqPosition = 0.0;
        double lastBarPpq = 0.0;
        double loopStartPpq = 0.0;
        double loopEndPpq = 0.0;
    };

    struct SandboxPlayheadAtomic
    {
        std::atomic<std::uint32_t> flags { 0 };
        std::atomic<std::int32_t> timeSignatureNumerator { 4 };
        std::atomic<std::int32_t> timeSignatureDenominator { 4 };
        std::atomic<std::int64_t> timeInSamples { 0 };
        std::atomic<std::int64_t> barCount { 0 };
        std::atomic<double> timeInSeconds { 0.0 };
        std::atomic<double> bpm { 120.0 };
        std::atomic<double> ppqPosition { 0.0 };
        std::atomic<double> lastBarPpq { 0.0 };
        std::atomic<double> loopStartPpq { 0.0 };
        std::atomic<double> loopEndPpq { 0.0 };
    };

    struct SandboxMidiPacket
    {
        std::uint32_t dataOffset = 0;
        std::uint16_t size = 0;
        std::uint16_t sampleOffset = 0;
    };

    struct SandboxPayload
    {
        std::uint32_t channels = 0;
        std::uint32_t samples = 0;
        std::uint32_t midiEvents = 0;
        std::uint32_t midiBytes = 0;
        std::uint32_t midiOverflow = 0;
        std::array<std::array<float, sandboxMaxSamples>, sandboxMaxChannels> audio {};
        std::array<SandboxMidiPacket, sandboxMaxMidiEvents> packets {};
        std::array<std::uint8_t, sandboxMaxMidiBytes> bytes {};
    };

    enum class SandboxSlotState : std::uint32_t
    {
        empty, hostWriting, requestReady, workerProcessing, responseReady
    };

    struct SandboxSlot
    {
        std::atomic<std::uint32_t> state { (std::uint32_t) SandboxSlotState::empty };
        std::uint64_t sequence = 0;
        SandboxPayload payload;
    };

    struct PluginSandboxShared
    {
        std::uint32_t protocol = sandboxProtocolVersion;
        std::uint32_t bytes = 0;
        std::atomic<std::uint32_t> workerStatus { (std::uint32_t) SandboxWorkerStatus::dormant };
        std::atomic<std::int32_t> workerErrorCode { 0 };
        std::atomic<std::int32_t> pluginLatencySamples { 0 };
        std::atomic<std::uint32_t> pluginFlags { 0 };
        std::atomic<std::uint32_t> clapHostChangeFlags { 0 };
        std::atomic<std::uint64_t> clapHostChangeSequence { 0 };
        std::atomic<std::uint64_t> loadedStateBytes { 0 };
        std::atomic<std::uint64_t> stateCommandSequence { 0 };
        std::atomic<std::uint64_t> workerStateCommandSequence { 0 };
        std::atomic<std::uint64_t> stateCommandBytes { 0 };
        std::atomic<std::uint32_t> stateCommandStatus {
            (std::uint32_t) SandboxStateCommandStatus::idle };
        std::atomic<std::uint64_t> resetCommandSequence { 0 };
        std::atomic<std::uint64_t> workerResetCommandSequence { 0 };
        std::atomic<std::uint64_t> editorCommandSequence { 0 };
        std::atomic<std::uint64_t> workerEditorCommandSequence { 0 };
        std::atomic<std::uint32_t> editorCommandOpen { 0 };
        std::atomic<std::uint32_t> editorStatus {
            (std::uint32_t) SandboxEditorStatus::unavailable };
        // Native window ids (X11 only for now; 0 = none). The host names the
        // window the worker's editor should stay above; the worker publishes
        // its open editor window so drags from the host can find it.
        std::atomic<std::uint64_t> editorOwnerWindow { 0 };
        std::atomic<std::uint64_t> workerEditorWindow { 0 };
        std::atomic<std::uint64_t> workerEditorStateSequence { 0 };
        std::atomic<std::uint64_t> hostEditorStateSequence { 0 };
        std::atomic<std::uint64_t> editorStateRequestSequence { 0 };
        std::atomic<std::uint64_t> workerEditorStateRequestSequence { 0 };
        std::atomic<std::uint64_t> editorStateBytes { 0 };
        std::atomic<std::uint32_t> editorStateStatus {
            (std::uint32_t) SandboxStateCommandStatus::idle };
        std::atomic<std::uint32_t> parameterCount { 0 };
        std::atomic<std::uint32_t> parameterCapacityExceeded { 0 };
        std::array<std::atomic<std::uint64_t>, sandboxMaxParameters> parameterCommands {};
        std::array<std::atomic<std::uint64_t>, sandboxMaxParameters> parameterValues {};
        std::array<std::atomic<std::uint64_t>, sandboxParameterDirtyWords> parameterDirty {};
        std::atomic<std::uint64_t> editorGestureSequence { 0 };
        std::array<std::atomic<std::uint64_t>, sandboxMaxParameters> editorGestureBegin {};
        std::array<std::atomic<std::uint64_t>, sandboxMaxParameters> editorGestureEnd {};
        std::atomic<std::uint64_t> playheadSequence { 0 };
        std::atomic<std::uint64_t> workerPlayheadSequence { 0 };
        SandboxPlayheadAtomic playhead;
        std::atomic<std::uint64_t> minimumAcceptedSequence { 1 };
        std::atomic<std::uint64_t> hostHeartbeat { 0 };
        std::atomic<std::uint64_t> workerHeartbeat { 0 };
        std::atomic<std::uint32_t> shutdown { 0 };
        std::array<char, sandboxWorkerErrorBytes> workerError {};
        std::array<SandboxSlot, sandboxSlotCount> slots;
    };

    inline void initialisePluginSandboxShared (PluginSandboxShared& shared) noexcept
    {
        shared.protocol = sandboxProtocolVersion;
        shared.bytes = sizeof (PluginSandboxShared);
        shared.workerStatus.store ((std::uint32_t) SandboxWorkerStatus::dormant, std::memory_order_relaxed);
        shared.workerErrorCode.store (0, std::memory_order_relaxed);
        shared.pluginLatencySamples.store (0, std::memory_order_relaxed);
        shared.pluginFlags.store (0, std::memory_order_relaxed);
        shared.clapHostChangeFlags.store (0, std::memory_order_relaxed);
        shared.clapHostChangeSequence.store (0, std::memory_order_relaxed);
        shared.loadedStateBytes.store (0, std::memory_order_relaxed);
        shared.stateCommandSequence.store (0, std::memory_order_relaxed);
        shared.workerStateCommandSequence.store (0, std::memory_order_relaxed);
        shared.stateCommandBytes.store (0, std::memory_order_relaxed);
        shared.stateCommandStatus.store ((std::uint32_t) SandboxStateCommandStatus::idle,
                                         std::memory_order_relaxed);
        shared.resetCommandSequence.store (0, std::memory_order_relaxed);
        shared.workerResetCommandSequence.store (0, std::memory_order_relaxed);
        shared.editorCommandSequence.store (0, std::memory_order_relaxed);
        shared.workerEditorCommandSequence.store (0, std::memory_order_relaxed);
        shared.editorCommandOpen.store (0, std::memory_order_relaxed);
        shared.editorStatus.store ((std::uint32_t) SandboxEditorStatus::unavailable,
                                   std::memory_order_relaxed);
        shared.editorOwnerWindow.store (0, std::memory_order_relaxed);
        shared.workerEditorWindow.store (0, std::memory_order_relaxed);
        shared.workerEditorStateSequence.store (0, std::memory_order_relaxed);
        shared.hostEditorStateSequence.store (0, std::memory_order_relaxed);
        shared.editorStateRequestSequence.store (0, std::memory_order_relaxed);
        shared.workerEditorStateRequestSequence.store (0, std::memory_order_relaxed);
        shared.editorStateBytes.store (0, std::memory_order_relaxed);
        shared.editorStateStatus.store ((std::uint32_t) SandboxStateCommandStatus::idle,
                                        std::memory_order_relaxed);
        shared.parameterCount.store (0, std::memory_order_relaxed);
        shared.parameterCapacityExceeded.store (0, std::memory_order_relaxed);
        for (auto& value : shared.parameterCommands) value.store (0, std::memory_order_relaxed);
        for (auto& value : shared.parameterValues) value.store (0, std::memory_order_relaxed);
        for (auto& word : shared.parameterDirty) word.store (0, std::memory_order_relaxed);
        shared.editorGestureSequence.store (0, std::memory_order_relaxed);
        for (auto& value : shared.editorGestureBegin) value.store (0, std::memory_order_relaxed);
        for (auto& value : shared.editorGestureEnd) value.store (0, std::memory_order_relaxed);
        shared.playheadSequence.store (0, std::memory_order_relaxed);
        shared.workerPlayheadSequence.store (0, std::memory_order_relaxed);
        shared.playhead.flags.store (0, std::memory_order_relaxed);
        shared.playhead.timeSignatureNumerator.store (4, std::memory_order_relaxed);
        shared.playhead.timeSignatureDenominator.store (4, std::memory_order_relaxed);
        shared.playhead.timeInSamples.store (0, std::memory_order_relaxed);
        shared.playhead.barCount.store (0, std::memory_order_relaxed);
        shared.playhead.timeInSeconds.store (0.0, std::memory_order_relaxed);
        shared.playhead.bpm.store (120.0, std::memory_order_relaxed);
        shared.playhead.ppqPosition.store (0.0, std::memory_order_relaxed);
        shared.playhead.lastBarPpq.store (0.0, std::memory_order_relaxed);
        shared.playhead.loopStartPpq.store (0.0, std::memory_order_relaxed);
        shared.playhead.loopEndPpq.store (0.0, std::memory_order_relaxed);
        shared.minimumAcceptedSequence.store (1, std::memory_order_relaxed);
        shared.hostHeartbeat.store (0, std::memory_order_relaxed);
        shared.workerHeartbeat.store (0, std::memory_order_relaxed);
        shared.shutdown.store (0, std::memory_order_relaxed);
        shared.workerError.fill ('\0');
        for (auto& slot : shared.slots)
        {
            slot.sequence = 0;
            slot.state.store ((std::uint32_t) SandboxSlotState::empty, std::memory_order_relaxed);
        }
    }

    inline std::uint32_t sandboxFloatBits (float value) noexcept
    {
        std::uint32_t bits = 0;
        std::memcpy (&bits, &value, sizeof (bits));
        return bits;
    }

    inline float sandboxBitsFloat (std::uint32_t bits) noexcept
    {
        float value = 0.0f;
        std::memcpy (&value, &bits, sizeof (value));
        return value;
    }

    inline std::uint64_t sandboxParameterWord (std::uint32_t revision, float value) noexcept
    {
        return ((std::uint64_t) revision << 32) | sandboxFloatBits (value);
    }

    inline bool publishSandboxParameterCommand (PluginSandboxShared& shared, int index,
                                                float normalisedValue) noexcept
    {
        const auto count = shared.parameterCount.load (std::memory_order_acquire);
        if (index < 0 || index >= (int) count || index >= sandboxMaxParameters) return false;
        auto& command = shared.parameterCommands[(size_t) index];
        auto current = command.load (std::memory_order_relaxed);
        for (;;)
        {
            const auto revision = (std::uint32_t) (current >> 32) + 1u;
            const auto desired = sandboxParameterWord (revision == 0 ? 1u : revision,
                                                       juce::jlimit (0.0f, 1.0f, normalisedValue));
            if (command.compare_exchange_weak (current, desired, std::memory_order_release,
                                               std::memory_order_relaxed))
                break;
        }
        shared.parameterDirty[(size_t) index / 64].fetch_or (
            (std::uint64_t) 1 << ((unsigned) index % 64), std::memory_order_release);
        return true;
    }

    inline void publishSandboxParameterValue (PluginSandboxShared& shared, int index,
                                              float normalisedValue) noexcept
    {
        if (index < 0 || index >= sandboxMaxParameters) return;
        auto& value = shared.parameterValues[(size_t) index];
        auto current = value.load (std::memory_order_relaxed);
        for (;;)
        {
            const auto revision = (std::uint32_t) (current >> 32) + 1u;
            const auto desired = sandboxParameterWord (revision == 0 ? 1u : revision,
                                                       juce::jlimit (0.0f, 1.0f, normalisedValue));
            if (value.compare_exchange_weak (current, desired, std::memory_order_release,
                                             std::memory_order_relaxed))
                return;
        }
    }

    inline void publishSandboxEditorGesture (PluginSandboxShared& shared, int index,
                                             bool starting) noexcept
    {
        if (index < 0 || index >= sandboxMaxParameters) return;
        auto sequence = shared.editorGestureSequence.fetch_add (
            1, std::memory_order_acq_rel) + 1;
        if (sequence == 0)
        {
            shared.editorGestureSequence.store (1, std::memory_order_relaxed);
            sequence = 1;
        }
        (starting ? shared.editorGestureBegin[(size_t) index]
                  : shared.editorGestureEnd[(size_t) index])
            .store (sequence, std::memory_order_release);
    }

    inline void publishSandboxPlayhead (PluginSandboxShared& shared,
                                        const juce::AudioPlayHead::PositionInfo& info) noexcept
    {
        auto sequence = shared.playheadSequence.load (std::memory_order_relaxed);
        if ((sequence & 1u) != 0) ++sequence;
        shared.playheadSequence.store (sequence + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);

        SandboxPlayheadData data;
        if (const auto value = info.getTimeInSamples())
        {
            data.flags |= sandboxHasTimeSamples;
            data.timeInSamples = *value;
        }
        if (const auto value = info.getTimeInSeconds())
        {
            data.flags |= sandboxHasTimeSeconds;
            data.timeInSeconds = *value;
        }
        if (const auto value = info.getBpm())
        {
            data.flags |= sandboxHasBpm;
            data.bpm = *value;
        }
        if (const auto value = info.getTimeSignature())
        {
            data.flags |= sandboxHasTimeSignature;
            data.timeSignatureNumerator = value->numerator;
            data.timeSignatureDenominator = value->denominator;
        }
        if (const auto value = info.getPpqPosition())
        {
            data.flags |= sandboxHasPpqPosition;
            data.ppqPosition = *value;
        }
        if (const auto value = info.getPpqPositionOfLastBarStart())
        {
            data.flags |= sandboxHasLastBarPpq;
            data.lastBarPpq = *value;
        }
        if (const auto value = info.getBarCount())
        {
            data.flags |= sandboxHasBarCount;
            data.barCount = *value;
        }
        if (const auto value = info.getLoopPoints())
        {
            data.flags |= sandboxHasLoopPoints;
            data.loopStartPpq = value->ppqStart;
            data.loopEndPpq = value->ppqEnd;
        }
        if (info.getIsPlaying()) data.flags |= sandboxIsPlaying;
        if (info.getIsRecording()) data.flags |= sandboxIsRecording;
        if (info.getIsLooping()) data.flags |= sandboxIsLooping;
        shared.playhead.flags.store (data.flags, std::memory_order_relaxed);
        shared.playhead.timeSignatureNumerator.store (data.timeSignatureNumerator,
                                                      std::memory_order_relaxed);
        shared.playhead.timeSignatureDenominator.store (data.timeSignatureDenominator,
                                                        std::memory_order_relaxed);
        shared.playhead.timeInSamples.store (data.timeInSamples, std::memory_order_relaxed);
        shared.playhead.barCount.store (data.barCount, std::memory_order_relaxed);
        shared.playhead.timeInSeconds.store (data.timeInSeconds, std::memory_order_relaxed);
        shared.playhead.bpm.store (data.bpm, std::memory_order_relaxed);
        shared.playhead.ppqPosition.store (data.ppqPosition, std::memory_order_relaxed);
        shared.playhead.lastBarPpq.store (data.lastBarPpq, std::memory_order_relaxed);
        shared.playhead.loopStartPpq.store (data.loopStartPpq, std::memory_order_relaxed);
        shared.playhead.loopEndPpq.store (data.loopEndPpq, std::memory_order_relaxed);
        shared.playheadSequence.store (sequence + 2, std::memory_order_release);
    }

    inline bool readSandboxPlayhead (const PluginSandboxShared& shared,
                                     SandboxPlayheadData& destination,
                                     std::uint64_t* copiedSequence = nullptr) noexcept
    {
        for (int attempt = 0; attempt < 4; ++attempt)
        {
            const auto before = shared.playheadSequence.load (std::memory_order_acquire);
            if ((before & 1u) != 0) continue;
            SandboxPlayheadData copy;
            copy.flags = shared.playhead.flags.load (std::memory_order_relaxed);
            copy.timeSignatureNumerator = shared.playhead.timeSignatureNumerator.load (
                std::memory_order_relaxed);
            copy.timeSignatureDenominator = shared.playhead.timeSignatureDenominator.load (
                std::memory_order_relaxed);
            copy.timeInSamples = shared.playhead.timeInSamples.load (std::memory_order_relaxed);
            copy.barCount = shared.playhead.barCount.load (std::memory_order_relaxed);
            copy.timeInSeconds = shared.playhead.timeInSeconds.load (std::memory_order_relaxed);
            copy.bpm = shared.playhead.bpm.load (std::memory_order_relaxed);
            copy.ppqPosition = shared.playhead.ppqPosition.load (std::memory_order_relaxed);
            copy.lastBarPpq = shared.playhead.lastBarPpq.load (std::memory_order_relaxed);
            copy.loopStartPpq = shared.playhead.loopStartPpq.load (std::memory_order_relaxed);
            copy.loopEndPpq = shared.playhead.loopEndPpq.load (std::memory_order_relaxed);
            std::atomic_thread_fence (std::memory_order_acquire);
            const auto after = shared.playheadSequence.load (std::memory_order_relaxed);
            if (before == after && (after & 1u) == 0)
            {
                destination = copy;
                if (copiedSequence != nullptr) *copiedSequence = after;
                return after != 0;
            }
        }
        return false;
    }

    inline void publishSandboxWorkerFailure (PluginSandboxShared& shared, std::int32_t code,
                                             const juce::String& message) noexcept
    {
        shared.workerError.fill ('\0');
        const auto utf8 = message.toRawUTF8();
        const auto bytes = juce::jmin ((size_t) sandboxWorkerErrorBytes - 1,
                                      (size_t) message.getNumBytesAsUTF8());
        std::memcpy (shared.workerError.data(), utf8, bytes);
        shared.workerErrorCode.store (code, std::memory_order_relaxed);
        shared.workerStatus.store ((std::uint32_t) SandboxWorkerStatus::failed,
                                   std::memory_order_release);
    }

    inline juce::String readSandboxWorkerError (const PluginSandboxShared& shared)
    {
        return juce::String::fromUTF8 (shared.workerError.data(), sandboxWorkerErrorBytes);
    }

    inline bool encodeSandboxMidi (SandboxPayload& destination, const juce::MidiBuffer& midi,
                                   int numSamples) noexcept
    {
        destination.midiEvents = 0;
        destination.midiBytes = 0;
        destination.midiOverflow = 0;
        const int samples = juce::jlimit (0, sandboxMaxSamples, numSamples);
        for (const auto metadata : midi)
        {
            const auto& message = metadata.getMessage();
            const int size = message.getRawDataSize();
            if (size <= 0) continue;
            if (size > 65535 || destination.midiEvents >= sandboxMaxMidiEvents
                || destination.midiBytes + (std::uint32_t) size > sandboxMaxMidiBytes)
            {
                destination.midiOverflow = 1;
                continue;
            }
            auto& packet = destination.packets[(size_t) destination.midiEvents++];
            packet.dataOffset = destination.midiBytes;
            packet.size = (std::uint16_t) juce::jmin (size, 65535);
            packet.sampleOffset = (std::uint16_t) juce::jlimit (0, juce::jmax (0, samples - 1),
                                                                metadata.samplePosition);
            std::memcpy (destination.bytes.data() + destination.midiBytes,
                         message.getRawData(), packet.size);
            destination.midiBytes += packet.size;
        }
        return destination.midiOverflow == 0;
    }

    inline void decodeSandboxMidi (const SandboxPayload& source, juce::MidiBuffer& midi,
                                   int numSamples) noexcept
    {
        midi.clear();
        for (std::uint32_t i = 0; i < source.midiEvents && i < sandboxMaxMidiEvents; ++i)
        {
            const auto& packet = source.packets[(size_t) i];
            if (packet.size == 0 || packet.dataOffset + packet.size > source.midiBytes
                || packet.dataOffset + packet.size > sandboxMaxMidiBytes)
                continue;
            midi.addEvent (source.bytes.data() + packet.dataOffset, packet.size,
                           juce::jlimit (0, juce::jmax (0, numSamples - 1),
                                         (int) packet.sampleOffset));
        }
    }

    inline bool encodeSandboxPayload (SandboxPayload& destination,
                                      const juce::AudioBuffer<float>& audio,
                                      const juce::MidiBuffer& midi) noexcept
    {
        const int channels = juce::jlimit (0, sandboxMaxChannels, audio.getNumChannels());
        const int samples = juce::jlimit (0, sandboxMaxSamples, audio.getNumSamples());
        destination.channels = (std::uint32_t) channels;
        destination.samples = (std::uint32_t) samples;
        for (int channel = 0; channel < channels; ++channel)
            juce::FloatVectorOperations::copy (destination.audio[(size_t) channel].data(),
                                               audio.getReadPointer (channel), samples);

        const bool midiFits = encodeSandboxMidi (destination, midi, samples);
        return audio.getNumChannels() <= sandboxMaxChannels && audio.getNumSamples() <= sandboxMaxSamples
            && midiFits;
    }

    inline void decodeSandboxPayload (const SandboxPayload& source,
                                      juce::AudioBuffer<float>& audio,
                                      juce::MidiBuffer& midi) noexcept
    {
        const int channels = juce::jmin (audio.getNumChannels(), (int) source.channels);
        const int samples = juce::jmin (audio.getNumSamples(), (int) source.samples);
        for (int channel = 0; channel < channels; ++channel)
            juce::FloatVectorOperations::copy (audio.getWritePointer (channel),
                                               source.audio[(size_t) channel].data(), samples);
        for (int channel = channels; channel < audio.getNumChannels(); ++channel) audio.clear (channel, 0, audio.getNumSamples());
        if (samples < audio.getNumSamples())
            for (int channel = 0; channel < channels; ++channel)
                audio.clear (channel, samples, audio.getNumSamples() - samples);

        decodeSandboxMidi (source, midi, audio.getNumSamples());
    }

    class PluginSandboxTransport
    {
    public:
        explicit PluginSandboxTransport (PluginSandboxShared& memory) : shared (memory) {}

        bool submit (const SandboxPayload& payload, std::uint64_t sequence) noexcept
        {
            auto& slot = shared.slots[(size_t) (sequence % sandboxSlotCount)];
            auto expected = (std::uint32_t) SandboxSlotState::empty;
            if (! slot.state.compare_exchange_strong (expected,
                    (std::uint32_t) SandboxSlotState::hostWriting,
                    std::memory_order_acquire, std::memory_order_relaxed))
                return false;
            slot.sequence = sequence;
            slot.payload = payload;
            shared.hostHeartbeat.store (sequence, std::memory_order_relaxed);
            slot.state.store ((std::uint32_t) SandboxSlotState::requestReady,
                              std::memory_order_release);
            return true;
        }

        SandboxSlot* claimNext() noexcept
        {
            SandboxSlot* candidate = nullptr;
            for (auto& slot : shared.slots)
                if (slot.state.load (std::memory_order_acquire)
                        == (std::uint32_t) SandboxSlotState::requestReady
                    && (candidate == nullptr || slot.sequence < candidate->sequence))
                    candidate = &slot;
            if (candidate == nullptr) return nullptr;
            auto expected = (std::uint32_t) SandboxSlotState::requestReady;
            return candidate->state.compare_exchange_strong (expected,
                       (std::uint32_t) SandboxSlotState::workerProcessing,
                       std::memory_order_acq_rel, std::memory_order_relaxed)
                       ? candidate : nullptr;
        }

        void complete (SandboxSlot& slot) noexcept
        {
            const auto seq = slot.sequence;
            shared.workerHeartbeat.store (seq, std::memory_order_relaxed);
            if (seq < shared.minimumAcceptedSequence.load (std::memory_order_acquire))
            {
                slot.state.store ((std::uint32_t) SandboxSlotState::empty,
                                  std::memory_order_release);
                return;
            }
            // Publish responseReady with seq_cst before re-checking minimumAcceptedSequence
            // so either a concurrent abandon() sees responseReady and frees the slot, or we
            // observe abandon()'s updated minimumAcceptedSequence and free it ourselves.
            slot.state.store ((std::uint32_t) SandboxSlotState::responseReady,
                              std::memory_order_seq_cst);
            if (seq < shared.minimumAcceptedSequence.load (std::memory_order_seq_cst))
            {
                auto expected = (std::uint32_t) SandboxSlotState::responseReady;
                slot.state.compare_exchange_strong (expected,
                    (std::uint32_t) SandboxSlotState::empty,
                    std::memory_order_acq_rel, std::memory_order_relaxed);
            }
        }

        bool consume (SandboxPayload& destination, std::uint64_t sequence) noexcept
        {
            auto& slot = shared.slots[(size_t) (sequence % sandboxSlotCount)];
            if (slot.state.load (std::memory_order_acquire)
                    != (std::uint32_t) SandboxSlotState::responseReady
                || slot.sequence != sequence)
                return false;
            destination = slot.payload;
            slot.state.store ((std::uint32_t) SandboxSlotState::empty, std::memory_order_release);
            return true;
        }

        void abandon (std::uint64_t sequence) noexcept
        {
            auto minimum = shared.minimumAcceptedSequence.load (std::memory_order_seq_cst);
            while (minimum <= sequence
                   && ! shared.minimumAcceptedSequence.compare_exchange_weak (
                       minimum, sequence + 1, std::memory_order_seq_cst, std::memory_order_seq_cst)) {}
            auto& slot = shared.slots[(size_t) (sequence % sandboxSlotCount)];
            auto state = slot.state.load (std::memory_order_seq_cst);
            if (slot.sequence == sequence
                && (state == (std::uint32_t) SandboxSlotState::requestReady
                    || state == (std::uint32_t) SandboxSlotState::responseReady))
                slot.state.compare_exchange_strong (state, (std::uint32_t) SandboxSlotState::empty,
                                                     std::memory_order_acq_rel, std::memory_order_relaxed);
        }

    private:
        PluginSandboxShared& shared;
    };

    // Host-side one-block pipeline. It never waits for a worker. When response
    // N misses its callback boundary, delayed dry input N is emitted instead.
    class PluginSandboxPipeline
    {
    public:
        explicit PluginSandboxPipeline (PluginSandboxShared& shared)
            : transport (shared), previousDry (std::make_unique<SandboxPayload>()),
              currentDry (std::make_unique<SandboxPayload>()), wet (std::make_unique<SandboxPayload>())
        {}

        void reset() noexcept
        {
            sequence = 1;
            havePrevious = false;
            fallbackCount.store (0, std::memory_order_relaxed);
        }

        void syncSequence (std::uint64_t nextSequence) noexcept
        {
            sequence = nextSequence > 0 ? nextSequence : 1;
            havePrevious = false;
        }

        bool process (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) noexcept
        {
            encodeSandboxPayload (*currentDry, audio, midi);
            const bool submitted = transport.submit (*currentDry, sequence);
            bool wetReady = false;
            if (sequence > 1)
                wetReady = transport.consume (*wet, sequence - 1);

            if (wetReady)
                decodeSandboxPayload (*wet, audio, midi);
            else if (havePrevious)
            {
                decodeSandboxPayload (*previousDry, audio, midi);
                transport.abandon (sequence - 1);
                fallbackCount.fetch_add (1, std::memory_order_relaxed);
            }
            else
            {
                audio.clear();
                midi.clear();
            }

            std::swap (previousDry, currentDry);
            havePrevious = true;
            ++sequence;
            return submitted && wetReady;
        }

        std::uint64_t getSequence() const noexcept { return sequence; }
        std::uint64_t getFallbackCount() const noexcept { return fallbackCount.load(); }

    private:
        PluginSandboxTransport transport;
        std::unique_ptr<SandboxPayload> previousDry, currentDry, wet;
        std::uint64_t sequence = 1;
        bool havePrevious = false;
        std::atomic<std::uint64_t> fallbackCount { 0 };
    };
}
