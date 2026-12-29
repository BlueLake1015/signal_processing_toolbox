#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <samplerate.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace xvsig;

namespace {

struct SampleInfo {
    int bytes = 0;
    int bits = 0; // 0: float
    bool planar = false;
};

bool sampleInfo(int32_t format, SampleInfo &info)
{
    switch (format) {
    case XVSIG_SAMPLE_U8:
        info = {1, 8, false};
        return true;
    case XVSIG_SAMPLE_S16:
        info = {2, 16, false};
        return true;
    case XVSIG_SAMPLE_S24:
        info = {3, 24, false};
        return true;
    case XVSIG_SAMPLE_S32:
        info = {4, 32, false};
        return true;
    case XVSIG_SAMPLE_F32:
        info = {4, 0, false};
        return true;
    case XVSIG_SAMPLE_F64:
        info = {8, 0, false};
        return true;
    case XVSIG_SAMPLE_S16P:
        info = {2, 16, true};
        return true;
    case XVSIG_SAMPLE_S32P:
        info = {4, 32, true};
        return true;
    case XVSIG_SAMPLE_F32P:
        info = {4, 0, true};
        return true;
    case XVSIG_SAMPLE_F64P:
        info = {8, 0, true};
        return true;
    default:
        return false;
    }
}

double readSample(const uint8_t *p, const SampleInfo &s)
{
    switch (s.bytes) {
    case 1:
        return (p[0] - 128) / 128.0;
    case 2: {
        int16_t v;
        std::memcpy(&v, p, 2);
        return v / 32768.0;
    }
    case 3:
        return int32_t(uint32_t(p[0]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 24) / 2147483648.0;
    case 4:
        if (s.bits) {
            int32_t v;
            std::memcpy(&v, p, 4);
            return v / 2147483648.0;
        } else {
            float v;
            std::memcpy(&v, p, 4);
            return v;
        }
    default: {
        double v;
        std::memcpy(&v, p, 8);
        return v;
    }
    }
}

void writeInteger(uint8_t *p, int bytes, int64_t v)
{
    if (bytes == 1)
        v += 128;
    for (int i = 0; i < bytes; ++i)
        p[i] = uint8_t(uint64_t(v) >> (8 * i));
}

// Gains of ITU-R BS.775 for channels that the output does not have
enum Speaker { L, R, C, Lfe, Bl, Br, Bc, Sl, Sr, SpeakerCount };

const std::vector<Speaker> &speakers(int channels)
{
    static const std::vector<Speaker> layouts[] = {{},
                                                   {C},
                                                   {L, R},
                                                   {L, R, C},
                                                   {L, R, Bl, Br},
                                                   {L, R, C, Bl, Br},
                                                   {L, R, C, Lfe, Bl, Br},
                                                   {L, R, C, Lfe, Bc, Sl, Sr},
                                                   {L, R, C, Lfe, Bl, Br, Sl, Sr}};
    return layouts[channels];
}

std::vector<float> defaultMatrix(int in, int out)
{
    const std::vector<Speaker> &from = speakers(in), &to = speakers(out);
    std::vector<float> matrix(size_t(in * out), 0.f);
    const auto find = [&](Speaker s) {
        const auto it = std::find(to.begin(), to.end(), s);
        return it == to.end() ? -1 : int(it - to.begin());
    };
    const float half = 0.70710678f;
    for (int i = 0; i < in; ++i) {
        const Speaker s = from[size_t(i)];
        const auto add = [&](Speaker target, float gain) {
            const int o = find(target);
            if (o >= 0)
                matrix[size_t(o * in + i)] += gain;
            return o >= 0;
        };
        const auto pair = [&](Speaker a, Speaker b, float gain) {
            if (find(a) < 0 || find(b) < 0)
                return false;
            add(a, gain);
            return add(b, gain);
        };
        if (in == 1) { // mono: at full level on both sides
            if (!add(C, 1) || out == 1)
                add(L, 1), add(R, 1);
            continue;
        }
        if (add(s, 1))
            continue;
        const bool left = s == L || s == Bl || s == Sl;
        switch (s) {
        case L:
        case R:
            add(C, half);
            break;
        case C:
            pair(L, R, half);
            break;
        case Lfe:
            break; // not part of a mix
        case Bc:
            pair(Bl, Br, half) || pair(Sl, Sr, half) || pair(L, R, 0.5f) || add(C, 0.5f);
            break;
        default: // back and side stand for each other, else they go to the front
            add(left ? (s == Bl ? Sl : Bl) : (s == Br ? Sr : Br), 1) || add(left ? L : R, half) || add(C, 0.5f);
        }
    }
    // No output may become louder than full scale
    float highest = 1;
    for (int o = 0; o < out; ++o) {
        float sum = 0;
        for (int i = 0; i < in; ++i)
            sum += matrix[size_t(o * in + i)];
        highest = std::max(highest, sum);
    }
    for (float &gain : matrix)
        gain /= highest;
    return matrix;
}

} // namespace

struct XvSigAudioConverter {
    ~XvSigAudioConverter()
    {
        if (resampler)
            src_delete(resampler);
    }

    XvSigAudioFormat in{}, out{};
    SampleInfo inInfo, outInfo;
    bool mix = false;
    std::vector<float> matrix;
    int middle = 0; // channels while the rate changes: the smaller number
    bool mixFirst = true;
    SRC_STATE *resampler = nullptr;
    double ratio = 1;
    int dither = 0;
    uint32_t random = 0x12345678;
    std::vector<float> history; // errors of noise shaping, 2 for each channel
    std::vector<float> buffers[3];

    float noise() // -0.5..0.5
    {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return float(random) / 4294967296.f - 0.5f;
    }

    void read(const void *const *src, int frames, float *dst) const
    {
        const int channels = in.channels;
        if (in.sample_format == XVSIG_SAMPLE_F32) {
            std::memcpy(dst, src[0], size_t(frames) * size_t(channels) * sizeof(float));
            return;
        }
        for (int c = 0; c < channels; ++c) {
            const size_t step = size_t(inInfo.bytes) * size_t(inInfo.planar ? 1 : channels);
            const uint8_t *p = static_cast<const uint8_t *>(src[inInfo.planar ? c : 0]) + (inInfo.planar ? 0 : c * inInfo.bytes);
            for (int i = 0; i < frames; ++i)
                dst[i * channels + c] = float(readSample(p + size_t(i) * step, inInfo));
        }
    }

    void write(const float *src, int frames, void *const *dst)
    {
        const int channels = out.channels;
        if (out.sample_format == XVSIG_SAMPLE_F32) {
            std::memcpy(dst[0], src, size_t(frames) * size_t(channels) * sizeof(float));
            return;
        }
        const double scale = outInfo.bits ? std::ldexp(1.0, outInfo.bits - 1) : 1;
        for (int c = 0; c < channels; ++c) {
            const size_t step = size_t(outInfo.bytes) * size_t(outInfo.planar ? 1 : channels);
            uint8_t *p = static_cast<uint8_t *>(dst[outInfo.planar ? c : 0]) + (outInfo.planar ? 0 : c * outInfo.bytes);
            float *e = &history[size_t(c) * 2];
            for (int i = 0; i < frames; ++i, p += step) {
                const float v = src[i * channels + c];
                if (!outInfo.bits) {
                    const double d = v;
                    if (outInfo.bytes == 4)
                        std::memcpy(p, &v, 4);
                    else
                        std::memcpy(p, &d, 8);
                    continue;
                }
                double x = double(v) * scale;
                if (!(std::abs(x) < 1e12)) // also NAN
                    x = 0;
                double wanted = x;
                if (dither == XVSIG_AUDIO_DITHER_NOISE_SHAPED)
                    wanted -= 1.6 * double(e[0]) - 0.64 * double(e[1]); // (1 - 0.8 z^-1)^2
                const double noisy = dither ? wanted + double(noise()) + double(noise()) : wanted;
                const double limited = std::clamp(std::nearbyint(noisy), -scale, scale - 1);
                e[1] = e[0];
                e[0] = float(std::clamp(limited - wanted, -2.0, 2.0));
                writeInteger(p, outInfo.bytes, int64_t(limited));
            }
        }
    }

    void mixChannels(const float *src, int frames, float *dst) const
    {
        const int from = in.channels, to = out.channels;
        for (int i = 0; i < frames; ++i, src += from, dst += to) {
            for (int o = 0; o < to; ++o) {
                float sum = 0;
                for (int c = 0; c < from; ++c)
                    sum += matrix[size_t(o * from + c)] * src[c];
                dst[o] = sum;
            }
        }
    }

    int maxOutput(int frames) const
    {
        // What the filter still holds comes on top at the end of the stream
        return resampler ? int(std::ceil((frames + 1.0) * ratio)) + int(std::ceil(300 * std::max(ratio, 1.0))) + 16 : frames;
    }
};

void xvSigAudioConverterOptionsInit(XvSigAudioConverterOptions *options)
{
    std::memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->resample = XVSIG_RESAMPLE_MEDIUM;
    options->dither = XVSIG_AUDIO_DITHER_TPDF;
}

XvSigResult xvSigAudioConverterCreate(const XvSigAudioFormat *in, const XvSigAudioFormat *out, const XvSigAudioConverterOptions *options,
                                      XvSigAudioConverter **converter)
{
    if (!in || !out || !converter)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    *converter = nullptr;
    XvSigAudioConverterOptions o;
    if (!readOptions(o, options, xvSigAudioConverterOptionsInit))
        return fail(XVSIG_ERR_INVALID, "initialize the options with xvSigAudioConverterOptionsInit()");
    return guarded([&] {
        auto c = std::make_unique<XvSigAudioConverter>();
        c->in = *in;
        c->out = *out;
        if (!sampleInfo(in->sample_format, c->inInfo) || !sampleInfo(out->sample_format, c->outInfo))
            return fail(XVSIG_ERR_INVALID, "unknown sample format");
        for (const XvSigAudioFormat *f : {in, out}) {
            if (f->channels < 1 || f->channels > XVSIG_MAX_CHANNELS)
                return fail(XVSIG_ERR_INVALID, "%d channels: 1 to %d are possible", int(f->channels), XVSIG_MAX_CHANNELS);
            if (f->sample_rate < 1000 || f->sample_rate > 768000)
                return fail(XVSIG_ERR_INVALID, "bad sample rate %d", int(f->sample_rate));
        }
        if (o.resample < 0 || o.resample > XVSIG_RESAMPLE_LINEAR || o.resample == 3 || o.dither < 0 || o.dither > XVSIG_AUDIO_DITHER_NOISE_SHAPED)
            return fail(XVSIG_ERR_INVALID, "bad value for resample or dither");
        if (o.mix_matrix)
            c->matrix.assign(o.mix_matrix, o.mix_matrix + in->channels * out->channels);
        else if (in->channels != out->channels)
            c->matrix = defaultMatrix(in->channels, out->channels);
        c->mix = !c->matrix.empty();
        c->mixFirst = out->channels <= in->channels;
        c->middle = std::min(in->channels, out->channels);
        if (in->sample_rate != out->sample_rate) {
            c->ratio = double(out->sample_rate) / in->sample_rate;
            if (!src_is_valid_ratio(c->ratio))
                return fail(XVSIG_ERR_UNSUPPORTED, "the sample rates are too different");
            int error = 0;
            c->resampler = src_new(o.resample, c->middle, &error);
            if (!c->resampler)
                return fail(XVSIG_ERR_FAILED, "libsamplerate: %s", src_strerror(error));
        }
        // Only when precision gets lost: not from 16 to 24 bits, unless something was calculated
        const int inBits = c->inInfo.bits ? c->inInfo.bits : 25;
        const bool exact = !c->mix && !c->resampler && inBits <= c->outInfo.bits;
        c->dither = c->outInfo.bits && c->outInfo.bits <= 24 && !exact ? o.dither : 0;
        c->history.assign(size_t(out->channels) * 2, 0.f);
        *converter = c.release();
        return XVSIG_OK;
    });
}

void xvSigAudioConverterDestroy(XvSigAudioConverter *converter)
{
    delete converter;
}

int32_t xvSigAudioConverterMaxOutput(const XvSigAudioConverter *converter, int32_t in_frames)
{
    return converter && in_frames >= 0 ? converter->maxOutput(in_frames) : 0;
}

void xvSigAudioConverterReset(XvSigAudioConverter *converter)
{
    if (!converter)
        return;
    if (converter->resampler)
        src_reset(converter->resampler);
    std::fill(converter->history.begin(), converter->history.end(), 0.f);
}

XvSigResult xvSigAudioConverterProcess(XvSigAudioConverter *c, const void *const *in, int32_t in_frames, void *const *out, int32_t out_capacity,
                                       int32_t *out_frames, int32_t end)
{
    if (!c || !out_frames || in_frames < 0 || (in_frames > 0 && !in))
        return fail(XVSIG_ERR_INVALID, "bad argument");
    *out_frames = 0;
    if (in_frames > 10000000)
        return fail(XVSIG_ERR_INVALID, "convert the sound in smaller pieces");
    const int most = c->maxOutput(in_frames);
    if (out_capacity < most)
        return fail(XVSIG_ERR_INVALID, "out needs space for %d frames, see xvSigAudioConverterMaxOutput()", most);
    if (most == 0)
        return XVSIG_OK;
    if (!out)
        return fail(XVSIG_ERR_INVALID, "out is NULL");
    return guarded([&] {
        const auto buffer = [&](int i, int frames, int channels) {
            c->buffers[i].resize(std::max<size_t>(size_t(frames) * size_t(channels), 1));
            return c->buffers[i].data();
        };
        float *now = buffer(0, in_frames, c->in.channels);
        int frames = in_frames;
        c->read(in, frames, now);
        if (c->mix && c->mixFirst) {
            float *mixed = buffer(1, frames, c->out.channels);
            c->mixChannels(now, frames, mixed);
            now = mixed;
        }
        if (c->resampler) {
            float *converted = buffer(2, most, c->middle);
            SRC_DATA data{};
            data.data_in = now;
            data.input_frames = frames;
            data.data_out = converted;
            data.output_frames = most;
            data.src_ratio = c->ratio;
            data.end_of_input = end != 0;
            int made = 0;
            for (;;) {
                if (const int error = src_process(c->resampler, &data))
                    return fail(XVSIG_ERR_FAILED, "libsamplerate: %s", src_strerror(error));
                made += int(data.output_frames_gen);
                data.data_in += data.input_frames_used * c->middle;
                data.input_frames -= data.input_frames_used;
                data.data_out += data.output_frames_gen * c->middle;
                data.output_frames -= data.output_frames_gen;
                if ((data.input_frames == 0 && (!end || data.output_frames_gen == 0)) || data.output_frames == 0)
                    break;
                if (data.input_frames_used == 0 && data.output_frames_gen == 0)
                    break;
            }
            if (data.input_frames > 0)
                return fail(XVSIG_ERR_FAILED, "libsamplerate did not take all samples");
            now = converted;
            frames = made;
            if (end)
                src_reset(c->resampler);
        }
        if (c->mix && !c->mixFirst) {
            float *mixed = buffer(1, frames, c->out.channels);
            c->mixChannels(now, frames, mixed);
            now = mixed;
        }
        c->write(now, frames, out);
        *out_frames = frames;
        return XVSIG_OK;
    });
}
