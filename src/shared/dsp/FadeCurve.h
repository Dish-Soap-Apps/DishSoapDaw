#pragma once

#include <cmath>
#include <algorithm>

namespace dishsoap::dsp
{
    // Clip fade shapes. Stored on the model as the int value; the engine and the
    // timeline both read it through fadeGain().
    enum class FadeCurve { linear = 0, equalPower = 1, sCurve = 2 };

    // Gain for a fade-IN ramp at progress x (0 → 1). For a fade-out, pass the
    // reversed progress (1 - x), so the same curve runs backwards.
    //   linear      — straight line (crossfades dip ~3 dB in the middle)
    //   equalPower   — sin quarter-wave; two clips crossfade at constant loudness
    //   sCurve       — smoothstep; gentle ease in and out
    inline float fadeGain (float x, int curve) noexcept
    {
        x = std::clamp (x, 0.0f, 1.0f);
        switch (curve)
        {
            case (int) FadeCurve::linear:  return x;
            case (int) FadeCurve::sCurve:  return x * x * (3.0f - 2.0f * x);
            case (int) FadeCurve::equalPower:
            default:                       return std::sin (x * 1.57079632679489662f);
        }
    }
}
