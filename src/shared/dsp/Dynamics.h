#pragma once

namespace dishsoap::dsp
{
    // The compressor gain computer: given a detected level (dB) and the
    // controls, return the gain change to apply (dB, ≤ 0 — i.e. reduction).
    // Pure and stateless, so it's trivially unit-testable; the plugin pairs it
    // with an EnvelopeFollower for the time behaviour.
    //
    // With a soft knee, gain reduction eases in quadratically over a `kneeDb`
    // window centred on the threshold instead of switching abruptly.
    inline float compressorGainDb (float levelDb, float thresholdDb,
                                   float ratio, float kneeDb = 0.0f) noexcept
    {
        const float slope = 1.0f / ratio - 1.0f;   // ≤ 0
        const float over  = levelDb - thresholdDb;

        if (kneeDb > 0.0f)
        {
            if (over <= -kneeDb * 0.5f) return 0.0f;
            if (over >=  kneeDb * 0.5f) return slope * over;
            const float x = over + kneeDb * 0.5f;   // 0..kneeDb
            return slope * (x * x) / (2.0f * kneeDb);
        }

        return over > 0.0f ? slope * over : 0.0f;
    }

    // The downward-expander / noise-gate gain computer: the mirror of the
    // compressor — it attenuates the signal BELOW the threshold instead of
    // above it. For every dB the level sits under the threshold the output
    // drops by `ratio` dB, so the gain reduction is (ratio-1)·(level-thresh)
    // (≤ 0). `rangeDb` floors the attenuation (how far down a closed gate goes;
    // e.g. -80). A soft `kneeDb` eases the reduction in quadratically across a
    // window centred on the threshold. Pure + stateless → unit-testable; the
    // plugin pairs it with an EnvelopeFollower for attack/release (open/close).
    inline float expanderGainDb (float levelDb, float thresholdDb, float ratio,
                                 float rangeDb = -80.0f, float kneeDb = 0.0f) noexcept
    {
        const float slope = ratio - 1.0f;          // ≥ 0
        const float over  = levelDb - thresholdDb; // < 0 below the threshold

        float gr;
        if (kneeDb > 0.0f)
        {
            if (over >=  kneeDb * 0.5f)      gr = 0.0f;
            else if (over <= -kneeDb * 0.5f) gr = slope * over;
            else
            {
                const float x = kneeDb * 0.5f - over;   // 0..kneeDb as we cross down
                gr = -slope * (x * x) / (2.0f * kneeDb);
            }
        }
        else
        {
            gr = over < 0.0f ? slope * over : 0.0f;
        }

        return gr < rangeDb ? rangeDb : gr;   // floor the attenuation
    }
}
