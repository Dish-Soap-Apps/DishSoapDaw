#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <cstdint>
#include <utility>

namespace dishsoap::dsp
{
    template <size_t Capacity>
    class MidiEventScheduler
    {
    public:
        bool schedule (const juce::MidiMessage& message, std::int64_t dueSample,
                       std::uint32_t token = 0) noexcept
        {
            for (auto& event : events)
                if (! event.active)
                {
                    event.message = message;
                    event.dueSample = dueSample;
                    event.token = token;
                    event.active = true;
                    return true;
                }
            overflowed = true;
            return false;
        }

        void cancelToken (std::uint32_t token) noexcept
        {
            if (token == 0) return;
            for (auto& event : events)
                if (event.active && event.token == token)
                    event.active = false;
        }

        template <typename Callback>
        void emitRange (std::int64_t blockStart, int firstOffset, int endOffset,
                        juce::MidiBuffer& output, Callback&& callback) noexcept
        {
            firstOffset = juce::jmax (0, firstOffset);
            endOffset = juce::jmax (firstOffset, endOffset);
            const auto firstSample = blockStart + firstOffset;
            const auto endSample = blockStart + endOffset;
            for (auto& event : events)
                if (event.active && event.dueSample >= firstSample && event.dueSample < endSample)
                {
                    const int offset = (int) juce::jlimit<std::int64_t> (
                        firstOffset, juce::jmax<std::int64_t> (firstOffset, endOffset - 1),
                        event.dueSample - blockStart);
                    output.addEvent (event.message, offset);
                    callback (event.message, event.token, offset);
                    event.active = false;
                }
        }

        template <typename Callback>
        void emitBlock (std::int64_t blockStart, int blockSamples,
                        juce::MidiBuffer& output, Callback&& callback) noexcept
        {
            emitRange (blockStart, 0, blockSamples, output,
                       std::forward<Callback> (callback));
        }

        void emitBlock (std::int64_t blockStart, int blockSamples,
                        juce::MidiBuffer& output) noexcept
        {
            emitBlock (blockStart, blockSamples, output,
                       [] (const juce::MidiMessage&, std::uint32_t, int) {});
        }

        void reset() noexcept
        {
            for (auto& event : events) event.active = false;
            overflowed = false;
        }

        bool takeOverflowed() noexcept
        {
            const bool result = overflowed;
            overflowed = false;
            return result;
        }

        int pending() const noexcept
        {
            int count = 0;
            for (const auto& event : events) count += event.active ? 1 : 0;
            return count;
        }

    private:
        struct Event
        {
            juce::MidiMessage message;
            std::int64_t dueSample = 0;
            std::uint32_t token = 0;
            bool active = false;
        };
        std::array<Event, Capacity> events {};
        bool overflowed = false;
    };
}
