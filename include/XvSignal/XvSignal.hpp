// XvSignal.hpp - XvSignal for C++17: the same functions as objects that clean up after themselves,
// with exceptions instead of result codes. Header only, so that it fits every compiler.
//
//     xvsig::Frame hdr(3840, 2160, XVSIG_PIX_P010), sdr(1920, 1080, XVSIG_PIX_BGRA);
//     hdr->color.transfer = XVSIG_TRANSFER_PQ;
//     xvsig::Video video;
//     video.options().sharpen = XVSIG_SHARPEN_CAS;
//     video.options().sharpen_amount = 0.5f;
//     video.process(hdr, sdr);
#pragma once

#include "XvSignal.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace xvsig {

class Error : public std::runtime_error {
public:
    explicit Error(XvSigResult code) : std::runtime_error(xvSigLastError()), m_code(code) { }
    XvSigResult code() const { return m_code; }

private:
    XvSigResult m_code;
};

inline void check(XvSigResult result)
{
    if (result != XVSIG_OK)
        throw Error(result);
}

template <auto destroy>
struct Deleter {
    template <class T>
    void operator()(T *object) const
    {
        destroy(object);
    }
};
template <class T, auto destroy>
using Handle = std::unique_ptr<T, Deleter<destroy>>;

// A picture with its own memory. For foreign memory fill an XvSigFrame directly.
class Frame {
public:
    Frame() = default;
    Frame(int width, int height, XvSigPixelFormat format)
    {
        m_frame.width = width;
        m_frame.height = height;
        m_frame.format = format;
        check(xvSigFrameAlloc(&m_frame));
    }
    ~Frame() { xvSigFrameFree(&m_frame); }
    Frame(Frame &&other) noexcept : m_frame(std::exchange(other.m_frame, XvSigFrame{})) { }
    Frame &operator=(Frame &&other) noexcept
    {
        std::swap(m_frame, other.m_frame);
        return *this;
    }

    XvSigFrame *operator->() { return &m_frame; }
    const XvSigFrame *operator->() const { return &m_frame; }
    operator const XvSigFrame &() const { return m_frame; }
    template <class T = uint8_t>
    T *row(int plane, int y) const
    {
        return reinterpret_cast<T *>(static_cast<uint8_t *>(m_frame.data[plane]) + y * m_frame.stride[plane]);
    }

private:
    XvSigFrame m_frame{};
};

class Lut3D {
public:
    Lut3D(int size, const float *rgb)
    {
        XvSigLut3D *lut = nullptr;
        check(xvSigLut3DCreate(size, rgb, &lut));
        m_lut.reset(lut);
    }
    static Lut3D parseCube(const std::string &text)
    {
        XvSigLut3D *lut = nullptr;
        check(xvSigLut3DParseCube(text.data(), text.size(), &lut));
        return Lut3D(lut);
    }
    const XvSigLut3D *get() const { return m_lut.get(); }

private:
    explicit Lut3D(XvSigLut3D *lut) : m_lut(lut) { }
    Handle<XvSigLut3D, xvSigLut3DDestroy> m_lut;
};

class Video {
public:
    explicit Video(int threads = 0)
    {
        xvSigVideoOptionsInit(&m_options);
        m_options.threads = threads;
        XvSigVideo *video = nullptr;
        check(xvSigVideoCreate(&m_options, &video));
        m_video.reset(video);
    }
    // Changes take effect with the next picture
    XvSigVideoOptions &options()
    {
        m_changed = true;
        return m_options;
    }
    void process(const XvSigFrame &src, const XvSigFrame &dst)
    {
        if (m_changed)
            check(xvSigVideoSetOptions(m_video.get(), &m_options));
        m_changed = false;
        check(xvSigVideoProcess(m_video.get(), &src, &dst));
    }
    std::string describe() const { return xvSigVideoDescribe(m_video.get()); }

private:
    XvSigVideoOptions m_options;
    bool m_changed = false;
    Handle<XvSigVideo, xvSigVideoDestroy> m_video;
};

inline XvSigQuality compare(const XvSigFrame &a, const XvSigFrame &b)
{
    XvSigQuality quality;
    check(xvSigCompare(&a, &b, &quality));
    return quality;
}

inline void rotate(const XvSigFrame &src, const XvSigFrame &dst, int degrees, int flip = XVSIG_FLIP_NONE)
{
    check(xvSigRotate(&src, &dst, degrees, flip));
}

inline void blend(const XvSigFrame &dst, const XvSigFrame &overlay, int x, int y, float opacity = 1, bool premultiplied = false)
{
    check(xvSigBlend(&dst, &overlay, x, y, opacity, premultiplied));
}

// An empty profile stands for sRGB
class Icc {
public:
    Icc(const std::vector<uint8_t> &from, const std::vector<uint8_t> &to, XvSigPixelFormat srcFormat, XvSigPixelFormat dstFormat,
        XvSigIntent intent = XVSIG_INTENT_PERCEPTUAL)
    {
        XvSigIcc *icc = nullptr;
        check(xvSigIccCreate(from.empty() ? nullptr : from.data(), from.size(), to.empty() ? nullptr : to.data(), to.size(), srcFormat,
                             dstFormat, intent, &icc));
        m_icc.reset(icc);
    }
    void process(const XvSigFrame &src, const XvSigFrame &dst) { check(xvSigIccProcess(m_icc.get(), &src, &dst)); }
    static std::vector<uint8_t> makeProfile(XvSigPrimaries primaries, XvSigTransfer transfer)
    {
        size_t size = 0;
        check(xvSigIccMakeProfile(primaries, transfer, nullptr, &size));
        std::vector<uint8_t> data(size);
        check(xvSigIccMakeProfile(primaries, transfer, data.data(), &size));
        return data;
    }

private:
    Handle<XvSigIcc, xvSigIccDestroy> m_icc;
};

class AudioConverter {
public:
    AudioConverter(const XvSigAudioFormat &in, const XvSigAudioFormat &out, const XvSigAudioConverterOptions *options = nullptr)
    {
        XvSigAudioConverter *converter = nullptr;
        check(xvSigAudioConverterCreate(&in, &out, options, &converter));
        m_converter.reset(converter);
    }
    int maxOutput(int inFrames) const { return xvSigAudioConverterMaxOutput(m_converter.get(), inFrames); }
    int process(const void *const *in, int inFrames, void *const *out, int capacity, bool end = false)
    {
        int32_t made = 0;
        check(xvSigAudioConverterProcess(m_converter.get(), in, inFrames, out, capacity, &made, end));
        return made;
    }
    void reset() { xvSigAudioConverterReset(m_converter.get()); }

private:
    Handle<XvSigAudioConverter, xvSigAudioConverterDestroy> m_converter;
};

class Equalizer {
public:
    Equalizer(int sampleRate, int channels)
    {
        XvSigEq *eq = nullptr;
        check(xvSigEqCreate(sampleRate, channels, &eq));
        m_eq.reset(eq);
    }
    void setBands(const std::vector<XvSigEqBand> &bands) { check(xvSigEqSetBands(m_eq.get(), bands.data(), int32_t(bands.size()))); }
    void process(float *samples, int frames) { xvSigEqProcess(m_eq.get(), samples, frames); }
    double response(double frequency) const { return xvSigEqResponse(m_eq.get(), frequency); }
    void reset() { xvSigEqReset(m_eq.get()); }

private:
    Handle<XvSigEq, xvSigEqDestroy> m_eq;
};

class Loudness {
public:
    Loudness(int sampleRate, int channels)
    {
        XvSigLoudness *loudness = nullptr;
        check(xvSigLoudnessCreate(sampleRate, channels, &loudness));
        m_loudness.reset(loudness);
    }
    void add(const float *samples, int frames) { check(xvSigLoudnessAdd(m_loudness.get(), samples, frames)); }
    XvSigLoudnessInfo get() const
    {
        XvSigLoudnessInfo info;
        check(xvSigLoudnessGet(m_loudness.get(), &info));
        return info;
    }

private:
    Handle<XvSigLoudness, xvSigLoudnessDestroy> m_loudness;
};

class Limiter {
public:
    Limiter(int sampleRate, int channels, float ceilingDb = -1, float releaseMs = 0)
    {
        XvSigLimiter *limiter = nullptr;
        check(xvSigLimiterCreate(sampleRate, channels, ceilingDb, releaseMs, &limiter));
        m_limiter.reset(limiter);
    }
    void setGain(float db) { xvSigLimiterSetGain(m_limiter.get(), db); }
    void process(float *samples, int frames) { xvSigLimiterProcess(m_limiter.get(), samples, frames); }
    int latency() const { return xvSigLimiterLatency(m_limiter.get()); }
    void reset() { xvSigLimiterReset(m_limiter.get()); }

private:
    Handle<XvSigLimiter, xvSigLimiterDestroy> m_limiter;
};

class Stretch {
public:
    Stretch(int sampleRate, int channels)
    {
        XvSigStretch *stretch = nullptr;
        check(xvSigStretchCreate(sampleRate, channels, &stretch));
        m_stretch.reset(stretch);
    }
    void setPitch(float semitones) { xvSigStretchSetPitch(m_stretch.get(), semitones); }
    void process(const float *in, int inFrames, float *out, int outFrames)
    {
        check(xvSigStretchProcess(m_stretch.get(), in, inFrames, out, outFrames));
    }
    int latency() const { return xvSigStretchLatency(m_stretch.get()); }
    void reset() { xvSigStretchReset(m_stretch.get()); }

private:
    Handle<XvSigStretch, xvSigStretchDestroy> m_stretch;
};

class Voice {
public:
    explicit Voice(int sampleRate, const XvSigVoiceOptions *options = nullptr)
    {
        XvSigVoice *voice = nullptr;
        check(xvSigVoiceCreate(sampleRate, options, &voice));
        m_voice.reset(voice);
    }
    void process(int16_t *samples, const int16_t *playback = nullptr) { check(xvSigVoiceProcess(m_voice.get(), samples, playback)); }

private:
    Handle<XvSigVoice, xvSigVoiceDestroy> m_voice;
};

class Fft {
public:
    explicit Fft(int size)
    {
        XvSigFft *fft = nullptr;
        check(xvSigFftCreate(size, &fft));
        m_fft.reset(fft);
    }
    void forward(const float *samples, float *spectrum) { xvSigFftForward(m_fft.get(), samples, spectrum); }
    void inverse(const float *spectrum, float *samples) { xvSigFftInverse(m_fft.get(), spectrum, samples); }

private:
    Handle<XvSigFft, xvSigFftDestroy> m_fft;
};

} // namespace xvsig
