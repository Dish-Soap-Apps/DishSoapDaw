#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <limits>
#include <vector>

namespace dishsoap::agent
{
    // Offline measurements of a rendered stereo mix, for agents that want to
    // judge a mix without listening. GUI-free and deterministic.
    struct MixAnalysis
    {
        // ITU-R BS.1770-4 / EBU R128: K-weighting, 400 ms blocks with 75 %
        // overlap, -70 LUFS absolute and -10 LU relative gates. -infinity
        // when nothing passes the gates (silence or less than 400 ms).
        double integratedLufs = -std::numeric_limits<double>::infinity();
        double maxShortTermLufs = -std::numeric_limits<double>::infinity();   // 3 s window
        double truePeakDb = -100.0;
        double samplePeakDb = -100.0;
        double rmsDb = -100.0;

        juce::int64 samplesOverFullScale = 0;     // |x| > 1.0, counted per channel
        int overFullScaleRegions = 0;             // runs of over-full-scale frames (gaps under 2 ms join them)
        std::vector<double> overFullScaleAtSeconds;   // start of the first few runs

        struct Band
        {
            double centreHz = 0.0;
            double levelDb = -100.0;              // mean-square level in the band, dBFS
        };
        std::vector<Band> octaveBands;            // 31.5 Hz .. 16 kHz
        double spectralCentroidHz = 0.0;
        double lowShare = 0.0, midShare = 0.0, highShare = 0.0;   // <250 Hz, 250 Hz-4 kHz, >4 kHz

        // Stereo & dynamic diagnostics so agents can spot phase cancellation,
        // lopsided panning, stereo-muddy sub bass, or over-compression.
        bool   stereoValid = false;
        double stereoCorrelation = 1.0;           // -1..+1
        double lowEndCorrelation = 1.0;           // -1..+1 below 150 Hz
        double stereoWidth = 0.0;                 // 0 (mono) .. 1 (pure side)
        double balanceDb = 0.0;                   // R - L in dB (negative = louder left)
        double crestFactorDb = 0.0;               // samplePeakDb - rmsDb
    };

    // Integrated loudness only (also reports the loudest 3 s window).
    double integratedLoudness (const juce::AudioBuffer<float>&, double sampleRate,
                               double* maxShortTermLufs = nullptr);

    MixAnalysis analyseMix (const juce::AudioBuffer<float>&, double sampleRate);

    // `startSeconds` offsets reported positions back to song time.
    juce::var analysisToJson (const MixAnalysis&, double startSeconds, double lengthSeconds,
                              double sampleRate);
}
