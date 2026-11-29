#pragma once

#include <algorithm>
#include <cmath>

namespace dishsoap::dsp
{
    // Follows whether a signal is present, for the noise a processor adds
    // itself (hiss, crackle, splice clicks): 1 while the input is above about
    // -80 dBFS, then falling 80 dB over the release once it stops, and exactly
    // 0 after that. Multiplying added noise by it keeps a silent track silent
    // and lets an export's automatic tail end, while the noise still rides on
    // the music the way tape or vinyl noise is heard under a recording.
    class SignalPresence
    {
    public:
        void prepare (double sampleRate, double releaseSeconds = 0.5) noexcept
        {
            release = (float) std::exp (std::log (1.0e-4)
                                        / (std::max (1.0, sampleRate) * std::max (0.001, releaseSeconds)));
            level = 0.0f;
        }

        void reset() noexcept { level = 0.0f; }

        // inputMagnitude: the largest absolute input sample across channels.
        float process (float inputMagnitude) noexcept
        {
            if (inputMagnitude > 1.0e-4f)
                level = 1.0f;
            else
                level = level > 1.0e-4f ? level * release : 0.0f;
            return level;
        }

    private:
        float release = 0.9997f;
        float level = 0.0f;
    };
}
