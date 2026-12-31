#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <signalsmith-dsp/delay.h>
#include <signalsmith-dsp/envelopes.h>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace xvsig;

// The limiter that the author of Signalsmith DSP describes, out of its parts. The gain that each sample
// needs is known 5 ms in advance. The lowest one within that time, averaged over the same time, goes
// down in a smooth curve that arrives exactly when the peak does.
struct XvSigLimiter {
    XvSigLimiter(int channelCount, int frames) : channels(channelCount), length(frames), lowest(frames), average(frames), delay(channelCount, frames + 1) { }

    const int channels, length; // of the look ahead, in frames
    float ceiling = 1;
    double release = 0; // part of the way back to 1 in each frame
    double gain = 1, targetGain = 1, gainPace = 0;
    double held = 1; // lowest gain with slow recovery
    signalsmith::envelopes::PeakHold<double> lowest; // of negative gains, because it finds the highest
    signalsmith::envelopes::BoxFilter<double> average;
    signalsmith::delay::MultiBuffer<float> delay;

    void reset()
    {
        lowest.reset(-1);
        average.reset(1);
        delay.reset();
        held = 1;
        gain = targetGain;
    }
};

XvSigResult xvSigLimiterCreate(int32_t sample_rate, int32_t channels, float ceiling_db, float release_ms, XvSigLimiter **limiter)
{
    if (!limiter)
        return fail(XVSIG_ERR_INVALID, "limiter is NULL");
    *limiter = nullptr;
    if (sample_rate < 1000 || sample_rate > 768000 || channels < 1 || channels > XVSIG_MAX_CHANNELS)
        return fail(XVSIG_ERR_INVALID, "bad sample rate or number of channels");
    if (!(ceiling_db >= -60 && ceiling_db <= 0) || !(release_ms >= 0 && release_ms <= 10000))
        return fail(XVSIG_ERR_INVALID, "bad ceiling or release time");
    return guarded([&] {
        auto l = std::make_unique<XvSigLimiter>(channels, sample_rate / 200);
        l->ceiling = std::pow(10.f, ceiling_db / 20);
        l->release = 1 - std::exp(-1 / ((release_ms > 0 ? release_ms : 100) * 0.001 * sample_rate));
        l->gainPace = 1 - std::exp(-1 / (0.02 * sample_rate));
        l->reset();
        *limiter = l.release();
        return XVSIG_OK;
    });
}

void xvSigLimiterDestroy(XvSigLimiter *limiter)
{
    delete limiter;
}

void xvSigLimiterSetGain(XvSigLimiter *limiter, float gain_db)
{
    if (limiter && gain_db >= -120 && gain_db <= 60)
        limiter->targetGain = std::pow(10.0, gain_db / 20.0);
}

void xvSigLimiterProcess(XvSigLimiter *l, float *samples, int32_t frames)
{
    if (!l || !samples)
        return;
    const int channels = l->channels;
    for (int32_t i = 0; i < frames; ++i, samples += channels, ++l->delay) {
        l->gain += (l->targetGain - l->gain) * l->gainPace;
        float peak = 0;
        for (int c = 0; c < channels; ++c) {
            samples[c] = float(samples[c] * l->gain);
            peak = std::max(peak, std::abs(samples[c]));
        }
        const double low = -l->lowest(peak > l->ceiling ? -double(l->ceiling) / peak : -1);
        l->held = std::min(low, l->held + (1 - l->held) * l->release);
        const float gain = float(l->average(l->held));
        for (int c = 0; c < channels; ++c) {
            auto channel = l->delay[c];
            channel[0] = samples[c];
            samples[c] = std::clamp(channel[-l->length] * gain, -l->ceiling, l->ceiling); // against rounding errors
        }
    }
}

int32_t xvSigLimiterLatency(const XvSigLimiter *limiter)
{
    return limiter ? limiter->length : 0;
}

void xvSigLimiterReset(XvSigLimiter *limiter)
{
    if (limiter)
        limiter->reset();
}
