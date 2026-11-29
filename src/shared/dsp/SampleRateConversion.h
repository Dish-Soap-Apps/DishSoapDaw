#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace dishsoap::dsp
{
    // The export-quality centred Blackman-windowed sinc, shared with clipboard
    // conversion and monitoring. Build tables OFF the audio thread. read() has
    // no allocation, lock, coefficient construction or ownership changes.
    class BandlimitedResampler
    {
    public:
        static bool validRate (double rate) noexcept
        {
            return std::isfinite (rate) && rate >= 8000.0 && rate <= 768000.0;
        }

        BandlimitedResampler (double fromRate, double toRate)
        {
            valid = validRate (fromRate) && validRate (toRate);
            if (! valid) return;
            unity = std::abs (fromRate - toRate) < 1.0e-6;
            step = unity ? 1.0 : fromRate / toRate;
            if (unity) return;
            const double cutoff = 0.94 * std::min (1.0, toRate / fromRate);
            radius = (int) std::ceil (48.0 / cutoff);
            taps = radius * 2;
            table.resize ((size_t) (phases + 1) * (size_t) taps);
            for (int phase = 0; phase <= phases; ++phase)
            {
                double sum = 0.0;
                auto* coefficients = table.data() + (size_t) phase * (size_t) taps;
                for (int tap = 0; tap < taps; ++tap)
                {
                    const double x = tap - radius + 1.0 - (double) phase / phases;
                    const double angle = juce::MathConstants<double>::pi * x / radius;
                    const double window = 0.42 + 0.5 * std::cos (angle) + 0.08 * std::cos (2.0 * angle);
                    const double argument = juce::MathConstants<double>::pi * cutoff * x;
                    const double sinc = std::abs (argument) < 1.0e-12 ? 1.0 : std::sin (argument) / argument;
                    coefficients[tap] = (float) (cutoff * sinc * window);
                    sum += cutoff * sinc * window;
                }
                for (int tap = 0; tap < taps; ++tap) coefficients[tap] /= (float) sum;
            }
        }

        bool isValid() const noexcept { return valid; }
        double ratio() const noexcept { return step; }

        // first/end define the audible range independently of looping. Filter
        // taps never read audio outside a selection; loops wrap taps and retain
        // the fractional overshoot, including one-sample and very short loops.
        float read (const float* data, double position, int first, int end, bool loop = false) const noexcept
        {
            if (! valid || data == nullptr || end <= first) return 0.0f;
            const auto centre = (juce::int64) std::floor (position);
            if (unity) return centre >= first && centre < end ? data[centre] : 0.0f;
            const double phasePosition = (position - (double) centre) * phases;
            const int phase = std::min (phases - 1, (int) phasePosition);
            const float fraction = (float) (phasePosition - phase);
            const auto* a = table.data() + (size_t) phase * (size_t) taps;
            const auto* b = a + taps;
            const auto base = centre - radius + 1;
            double sum = 0.0;
            if (loop)
            {
                const auto length = (juce::int64) end - first;
                for (int tap = 0; tap < taps; ++tap)
                {
                    auto offset = (base + tap - first) % length;
                    if (offset < 0) offset += length;
                    sum += data[first + offset] * (double) (a[tap] + (b[tap] - a[tap]) * fraction);
                }
            }
            else
            {
                const int beginTap = (int) std::max<juce::int64> (0, first - base);
                const int endTap = (int) std::min<juce::int64> (taps, end - base);
                for (int tap = beginTap; tap < endTap; ++tap)
                    sum += data[base + tap] * (double) (a[tap] + (b[tap] - a[tap]) * fraction);
            }
            return (float) sum;
        }

    private:
        static constexpr int phases = 256;
        bool valid = false, unity = false;
        double step = 1.0;
        int radius = 0, taps = 0;
        std::vector<float> table;
    };

    inline juce::AudioBuffer<float> convertSampleRate (const juce::AudioBuffer<float>& source,
                                                       double fromRate, double toRate)
    {
        if (! BandlimitedResampler::validRate (fromRate) || ! BandlimitedResampler::validRate (toRate))
            return {};
        if (std::abs (fromRate - toRate) < 1.0e-6) return source;
        const double length = std::ceil ((double) source.getNumSamples() / (fromRate / toRate));
        if (length > std::numeric_limits<int>::max()) return {};
        juce::AudioBuffer<float> out (source.getNumChannels(), (int) length);
        if (out.getNumSamples() == 0 || out.getNumChannels() == 0) return out;
        const BandlimitedResampler converter (fromRate, toRate);
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
            for (int i = 0; i < out.getNumSamples(); ++i)
                out.setSample (ch, i, converter.read (source.getReadPointer (ch),
                    (double) i * converter.ratio(), 0, source.getNumSamples()));
        return out;
    }
}
