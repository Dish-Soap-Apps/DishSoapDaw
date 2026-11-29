#include "dsp/IStretcher.h"

#include <cstring>
#include <signalsmith-stretch/signalsmith-stretch.h>

namespace dishsoap::dsp
{
    // Thin adapter from Signalsmith Stretch to our IStretcher. The heavy template
    // header is pulled in ONLY here (this .cpp), so the rest of the codebase
    // includes the light IStretcher.h interface and pays no compile cost.
    class SignalsmithStretcher final : public IStretcher
    {
    public:
        void reset (double sampleRate, int channels) override
        {
            channelCount = channels;
            // presetDefault picks good block/interval sizes for the sample rate.
            stretch.presetDefault (channels, (float) sampleRate);
            stretch.reset();
        }

        void setPitchScale (double factor) override
        {
            stretch.setTransposeFactor ((float) factor);
        }

        int inputLatency()  const override { return stretch.inputLatency(); }
        int outputLatency() const override { return stretch.outputLatency(); }

        void process (const float* const* in,  int inCount,
                      float* const* out, int outCount) override
        {
            stretch.process (in, inCount, out, outCount);
        }

    private:
        // mutable: Signalsmith's latency queries aren't const-qualified, but they
        // are logically const from our side.
        mutable signalsmith::stretch::SignalsmithStretch<float> stretch;
        int channelCount = 0;
    };

    std::unique_ptr<IStretcher> makeSignalsmithStretcher()
    {
        return std::make_unique<SignalsmithStretcher>();
    }
}
