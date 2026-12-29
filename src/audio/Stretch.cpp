#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include <signalsmith-stretch/signalsmith-stretch.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <memory>
#include <vector>

using namespace xvsig;

struct XvSigStretch {
    signalsmith::stretch::SignalsmithStretch<float> engine{12345}; // the same result every time
    int channels = 0;
    std::vector<std::vector<float>> in, out;
};

XvSigResult xvSigStretchCreate(int32_t sample_rate, int32_t channels, XvSigStretch **stretch)
{
    if (!stretch)
        return fail(XVSIG_ERR_INVALID, "stretch is NULL");
    *stretch = nullptr;
    if (sample_rate < 8000 || sample_rate > 192000 || channels < 1 || channels > XVSIG_MAX_CHANNELS)
        return fail(XVSIG_ERR_INVALID, "bad sample rate or number of channels");
    return guarded([&] {
        auto created = std::make_unique<XvSigStretch>();
        created->channels = channels;
        created->engine.presetDefault(channels, float(sample_rate));
        created->in.resize(size_t(channels));
        created->out.resize(size_t(channels));
        *stretch = created.release();
        return XVSIG_OK;
    });
}

void xvSigStretchDestroy(XvSigStretch *stretch)
{
    delete stretch;
}

void xvSigStretchSetPitch(XvSigStretch *stretch, float semitones)
{
    if (stretch && semitones >= -48 && semitones <= 48)
        stretch->engine.setTransposeSemitones(semitones);
}

XvSigResult xvSigStretchProcess(XvSigStretch *stretch, const float *in, int32_t in_frames, float *out, int32_t out_frames)
{
    if (!stretch || in_frames < 0 || out_frames < 0 || (in_frames && !in) || (out_frames && !out))
        return fail(XVSIG_ERR_INVALID, "bad argument");
    return guarded([&] {
        const size_t channels = size_t(stretch->channels);
        for (size_t c = 0; c < channels; ++c) {
            stretch->in[c].resize(size_t(in_frames));
            stretch->out[c].resize(size_t(out_frames));
            for (size_t i = 0; i < size_t(in_frames); ++i)
                stretch->in[c][i] = in[i * channels + c];
        }
        stretch->engine.process(stretch->in, in_frames, stretch->out, out_frames);
        for (size_t c = 0; c < channels; ++c) {
            for (size_t i = 0; i < size_t(out_frames); ++i)
                out[i * channels + c] = stretch->out[c][i];
        }
        return XVSIG_OK;
    });
}

int32_t xvSigStretchLatency(const XvSigStretch *stretch)
{
    return stretch ? int32_t(stretch->engine.inputLatency() + stretch->engine.outputLatency()) : 0;
}

void xvSigStretchReset(XvSigStretch *stretch)
{
    if (stretch)
        stretch->engine.reset();
}
