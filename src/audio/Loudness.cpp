#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <ebur128.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace xvsig;

struct XvSigLoudness {
    ~XvSigLoudness()
    {
        if (state)
            ebur128_destroy(&state);
    }
    ebur128_state *state = nullptr;
    int channels = 0;
};

XvSigResult xvSigLoudnessCreate(int32_t sample_rate, int32_t channels, XvSigLoudness **loudness)
{
    if (!loudness)
        return fail(XVSIG_ERR_INVALID, "loudness is NULL");
    *loudness = nullptr;
    if (sample_rate < 1000 || sample_rate > 768000 || channels < 1 || channels > XVSIG_MAX_CHANNELS)
        return fail(XVSIG_ERR_INVALID, "bad sample rate or number of channels");
    return guarded([&] {
        auto created = std::make_unique<XvSigLoudness>();
        created->channels = channels;
        // The histogram keeps the memory constant, however long the measurement takes
        created->state = ebur128_init(unsigned(channels), unsigned(sample_rate),
                                      EBUR128_MODE_I | EBUR128_MODE_M | EBUR128_MODE_S | EBUR128_MODE_LRA | EBUR128_MODE_TRUE_PEAK | EBUR128_MODE_HISTOGRAM);
        if (!created->state)
            throw std::bad_alloc();
        static const int layouts[][8] = {
            {},
            {EBUR128_CENTER},
            {EBUR128_LEFT, EBUR128_RIGHT},
            {EBUR128_LEFT, EBUR128_RIGHT, EBUR128_CENTER},
            {EBUR128_LEFT, EBUR128_RIGHT, EBUR128_LEFT_SURROUND, EBUR128_RIGHT_SURROUND},
            {EBUR128_LEFT, EBUR128_RIGHT, EBUR128_CENTER, EBUR128_LEFT_SURROUND, EBUR128_RIGHT_SURROUND},
            {EBUR128_LEFT, EBUR128_RIGHT, EBUR128_CENTER, EBUR128_UNUSED, EBUR128_LEFT_SURROUND, EBUR128_RIGHT_SURROUND},
            {EBUR128_LEFT, EBUR128_RIGHT, EBUR128_CENTER, EBUR128_UNUSED, EBUR128_Mp180, EBUR128_LEFT_SURROUND, EBUR128_RIGHT_SURROUND},
            {EBUR128_LEFT, EBUR128_RIGHT, EBUR128_CENTER, EBUR128_UNUSED, EBUR128_Mp135, EBUR128_Mm135, EBUR128_Mp090, EBUR128_Mm090}};
        for (int c = 0; c < channels; ++c)
            ebur128_set_channel(created->state, unsigned(c), layouts[channels][c]);
        *loudness = created.release();
        return XVSIG_OK;
    });
}

void xvSigLoudnessDestroy(XvSigLoudness *loudness)
{
    delete loudness;
}

XvSigResult xvSigLoudnessAdd(XvSigLoudness *loudness, const float *samples, int32_t frames)
{
    if (!loudness || !samples || frames < 0)
        return fail(XVSIG_ERR_INVALID, "bad argument");
    if (ebur128_add_frames_float(loudness->state, samples, size_t(frames)))
        return fail(XVSIG_ERR_NOMEM, "libebur128 ran out of memory");
    return XVSIG_OK;
}

XvSigResult xvSigLoudnessGet(XvSigLoudness *loudness, XvSigLoudnessInfo *info)
{
    if (!loudness || !info)
        return fail(XVSIG_ERR_INVALID, "bad argument");
    ebur128_state *s = loudness->state;
    if (ebur128_loudness_global(s, &info->integrated) || ebur128_loudness_momentary(s, &info->momentary)
        || ebur128_loudness_shortterm(s, &info->short_term) || ebur128_loudness_range(s, &info->range))
        return fail(XVSIG_ERR_FAILED, "libebur128 failed");
    double peak = 0;
    for (int c = 0; c < loudness->channels; ++c) {
        double p = 0;
        if (ebur128_true_peak(s, unsigned(c), &p))
            return fail(XVSIG_ERR_FAILED, "libebur128 failed");
        peak = std::max(peak, p);
    }
    info->true_peak = 20 * std::log10(peak); // -HUGE_VAL for 0
    return XVSIG_OK;
}
