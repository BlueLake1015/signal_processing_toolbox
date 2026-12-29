#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace xvsig;

// The gain that each sample needs is known 5 ms in advance. The lowest one within that time, averaged
// over the same time, goes down in a smooth curve that arrives exactly when the peak does.
struct XvSigLimiter {
    int channels = 0;
    size_t length = 0; // of the look ahead, in frames
    float ceiling = 1;
    double release = 0; // part of the way back to 1 in each frame
    double gain = 1, targetGain = 1, gainPace = 0;

    std::vector<float> delay; // the last `length` frames
    std::vector<double> window; // the gains that are averaged
    double sum = 0;
    double held = 1; // lowest gain with slow recovery
    // Lowest value of the last `length` gains: candidates in ascending order (monotonic queue)
    std::vector<double> lowest;
    std::vector<uint64_t> lowestAt;
    size_t head = 0, count = 0;
    uint64_t time = 0;
    size_t position = 0;

    void reset()
    {
        std::fill(delay.begin(), delay.end(), 0.f);
        std::fill(window.begin(), window.end(), 1.0);
        sum = double(length);
        held = 1;
        head = count = position = 0;
        time = 0;
        gain = targetGain;
    }

    double minimum(double value)
    {
        const size_t size = lowest.size();
        while (count && lowest[(head + count - 1) % size] >= value)
            --count;
        lowest[(head + count) % size] = value;
        lowestAt[(head + count) % size] = time;
        ++count;
        if (lowestAt[head] + length <= time) {
            head = (head + 1) % size;
            --count;
        }
        ++time;
        return lowest[head];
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
        auto l = std::make_unique<XvSigLimiter>();
        l->channels = channels;
        l->length = size_t(sample_rate / 200);
        l->ceiling = std::pow(10.f, ceiling_db / 20);
        l->release = 1 - std::exp(-1 / ((release_ms > 0 ? release_ms : 100) * 0.001 * sample_rate));
        l->gainPace = 1 - std::exp(-1 / (0.02 * sample_rate));
        l->delay.resize(l->length * size_t(channels));
        l->window.resize(l->length);
        l->lowest.resize(l->length + 1);
        l->lowestAt.resize(l->length + 1);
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
    const size_t channels = size_t(l->channels);
    for (int32_t i = 0; i < frames; ++i, samples += channels) {
        l->gain += (l->targetGain - l->gain) * l->gainPace;
        float peak = 0;
        for (size_t c = 0; c < channels; ++c) {
            samples[c] = float(samples[c] * l->gain);
            peak = std::max(peak, std::abs(samples[c]));
        }
        const double low = l->minimum(peak > l->ceiling ? double(l->ceiling) / peak : 1);
        l->held = std::min(low, l->held + (1 - l->held) * l->release);
        double &oldest = l->window[l->position];
        l->sum += l->held - oldest;
        oldest = l->held;
        const float gain = float(l->sum / double(l->length));
        float *delayed = &l->delay[l->position * channels];
        for (size_t c = 0; c < channels; ++c) {
            const float v = std::clamp(delayed[c] * gain, -l->ceiling, l->ceiling); // against rounding errors
            delayed[c] = samples[c];
            samples[c] = v;
        }
        if (++l->position == l->length) {
            l->position = 0;
            l->sum = 0; // so that rounding errors do not add up
            for (double g : l->window)
                l->sum += g;
        }
    }
}

int32_t xvSigLimiterLatency(const XvSigLimiter *limiter)
{
    return limiter ? int32_t(limiter->length) : 0;
}

void xvSigLimiterReset(XvSigLimiter *limiter)
{
    if (limiter)
        limiter->reset();
}
