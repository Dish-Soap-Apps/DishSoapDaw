#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace dishsoap::dsp
{
    struct WarpAnchor
    {
        double sourceSeconds = 0.0;   // position in the input buffer
        double outputSeconds = 0.0;   // where that position must land in the render
    };

    enum class StretchMode
    {
        poly = 0,     // balanced full-band material (the original default)
        beats,        // short analysis: drums and rhythmic transients
        texture,      // long analysis: pads, ambience and extreme ratios
        tape          // varispeed: duration and pitch move together
    };

    const char* stretchModeName (StretchMode mode) noexcept;
    StretchMode stretchModeFromIndex (int index) noexcept;

    // Offline time-stretch of a whole buffer. Poly/Beats/Texture preserve pitch
    // through Signalsmith with different real analysis configurations; Tape is
    // high-quality windowed-sinc varispeed and intentionally changes pitch.
    //   timeRatio       — output / input length: 2.0 = twice as long (slower),
    //                     0.5 = half (faster). Spectral modes keep pitch; Tape
    //                     moves it inversely with speed.
    //   pitchSemitones  — independent spectral-mode pitch shift (0 = none).
    // Returns a fresh buffer of round(in.getNumSamples() * timeRatio) frames,
    // cleanly primed/flushed (no edge ramp). Runs OFF the audio thread — used to
    // "bake" a tempo-following clip once the tempo settles.
    juce::AudioBuffer<float> renderStretch (const juce::AudioBuffer<float>& in,
                                            double sampleRate,
                                            double timeRatio,
                                            double pitchSemitones = 0.0,
                                            StretchMode mode = StretchMode::poly,
                                            bool preserveFormants = false);

    // Piecewise elastic render. Anchors must be monotonic and include the input
    // and output endpoints. Spectral modes stay in one continuously primed
    // stream while changing rate at anchors; Tape renders exact segments. Thus
    // transients pinned by a marker remain at their requested output time while
    // a tempo ramp can continuously change speed inside one clip. Invalid or
    // duplicate anchors are ignored; the returned length is determined by the
    // last valid output anchor.
    juce::AudioBuffer<float> renderTimeMap (const juce::AudioBuffer<float>& in,
                                            double sampleRate,
                                            const std::vector<WarpAnchor>& anchors,
                                            StretchMode mode = StretchMode::poly);

    // Length-preserving offline pitch shift. With preserveFormants=true the
    // source spectral envelope stays in place (the vocal/instrument-safe path);
    // false lets formants move naturally with pitch for creative effects.
    juce::AudioBuffer<float> renderPitchShift (const juce::AudioBuffer<float>& in,
                                               double sampleRate,
                                               double pitchSemitones,
                                               bool preserveFormants = true,
                                               StretchMode mode = StretchMode::poly);
}
