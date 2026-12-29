#include "../common/AlignedBuffer.h"
#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <pffft/pffft.h>

#include <cstring>
#include <memory>

using namespace xvsig;

struct XvSigFft {
    ~XvSigFft()
    {
        if (setup)
            pffft_destroy_setup(setup);
    }
    size_t size = 0;
    PFFFT_Setup *setup = nullptr;
    AlignedBuffer<float> in, out, work;
};

XvSigResult xvSigFftCreate(int32_t size, XvSigFft **fft)
{
    if (!fft)
        return fail(XVSIG_ERR_INVALID, "fft is NULL");
    *fft = nullptr;
    int rest = size;
    for (int factor : {2, 3, 5}) {
        while (rest > 1 && rest % factor == 0)
            rest /= factor;
    }
    if (size < 32 || size % 32 || rest != 1)
        return fail(XVSIG_ERR_INVALID, "size %d: has to be a multiple of 32 without prime factors above 5", int(size));
    return guarded([&] {
        auto created = std::make_unique<XvSigFft>();
        created->size = size_t(size);
        created->setup = pffft_new_setup(size, PFFFT_REAL);
        if (!created->setup)
            return fail(XVSIG_ERR_UNSUPPORTED, "pffft does not support the size %d", int(size));
        created->in.reserve(created->size);
        created->out.reserve(created->size);
        created->work.reserve(created->size);
        *fft = created.release();
        return XVSIG_OK;
    });
}

void xvSigFftDestroy(XvSigFft *fft)
{
    delete fft;
}

void xvSigFftForward(XvSigFft *fft, const float *samples, float *spectrum)
{
    if (!fft || !samples || !spectrum)
        return;
    std::memcpy(fft->in.data(), samples, fft->size * sizeof(float));
    pffft_transform_ordered(fft->setup, fft->in.data(), fft->out.data(), fft->work.data(), PFFFT_FORWARD);
    // pffft puts the last value, which is real, in place of the imaginary part of the first
    std::memcpy(spectrum, fft->out.data(), fft->size * sizeof(float));
    spectrum[fft->size] = spectrum[1];
    spectrum[1] = spectrum[fft->size + 1] = 0;
}

void xvSigFftInverse(XvSigFft *fft, const float *spectrum, float *samples)
{
    if (!fft || !spectrum || !samples)
        return;
    float *in = fft->in.data();
    std::memcpy(in, spectrum, fft->size * sizeof(float));
    in[1] = spectrum[fft->size];
    pffft_transform_ordered(fft->setup, in, fft->out.data(), fft->work.data(), PFFFT_BACKWARD);
    const float scale = 1 / float(fft->size);
    for (size_t i = 0; i < fft->size; ++i)
        samples[i] = fft->out.data()[i] * scale;
}
