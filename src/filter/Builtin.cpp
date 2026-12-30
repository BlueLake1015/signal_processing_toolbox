// The libraries that are linked into XvSignal, behind the same interface as the plugins
#include "../common/AlignedBuffer.h"
#include "Registry.h"
#include "XvSignal/XvSigImage.h"
#include "XvSignal/XvSigPlugin.hpp"
#include "XvSignal/XvSignal.hpp"

#include <pffft/pffft.h>
#include <speex/speex_preprocess.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>

using namespace xvsig;

static std::string readFile(const std::string &name)
{
    std::ifstream file(name, std::ios::binary);
    if (!file)
        fail("cannot open " + name);
    std::stringstream content;
    content << file.rdbuf();
    return content.str();
}

// ---- zimg, libyuv and our own video code -----------------------------------------------------

namespace {

class VideoInstance : public Instance {
public:
    void start() override
    {
        m_video.emplace();
        XvSigVideoOptions &o = m_video->options();
        const std::string op = operation();
        o.scale_filter = choice<int>("filter", "bicubic", {{"point", XVSIG_FILTER_POINT}, {"bilinear", XVSIG_FILTER_BILINEAR}, {"bicubic", XVSIG_FILTER_BICUBIC}, {"spline16", XVSIG_FILTER_SPLINE16},
                                                      {"spline36", XVSIG_FILTER_SPLINE36}, {"spline64", XVSIG_FILTER_SPLINE64}, {"lanczos", XVSIG_FILTER_LANCZOS}});
        o.dither = choice<int>("dither", "ordered", {{"none", 0}, {"ordered", 1}, {"blue", 2}, {"diffusion", 3}});
        o.tone_map = choice<int>("curve", "bt2390", {{"bt2390", 0}, {"bt2446a", 1}, {"hable", 2}, {"reinhard", 3}, {"mobius", 4}, {"clip", 5}});
        o.sdr_white = float(number("sdr_white", 203));
        if (op == "sharpen") {
            o.sharpen = choice<int>("method", "cas", {{"cas", XVSIG_SHARPEN_CAS}, {"unsharp", XVSIG_SHARPEN_UNSHARP}});
            o.sharpen_amount = float(number("strength", 0.5));
            o.sharpen_radius = float(number("radius", 1));
        } else if (op == "blur") {
            o.sharpen = XVSIG_SHARPEN_UNSHARP;
            o.sharpen_amount = -1;
            o.sharpen_radius = float(0.3 + 4.7 * number("strength", 0.3));
        } else if (op == "denoise") {
            o.denoise = float(number("strength", 0.5));
        } else if (op == "lut") {
            m_lut.emplace(Lut3D::parseCube(readFile(text("file"))));
            o.lut = m_lut->get();
            o.lut_strength = float(number("strength", 1));
        }
        o.fast = fast;
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        m_video->process(*src, dst);
        commit();
    }
    int fast = 0;

private:
    std::optional<Video> m_video;
    std::optional<Lut3D> m_lut;
};

class FastInstance : public VideoInstance {
public:
    FastInstance() { fast = 1; }
};

class CompareInstance : public Instance {
    void video(const XvSigFrame *src, const XvSigFrame *reference) override
    {
        if (!src)
            return;
        const XvSigQuality q = compare(*src, *reference);
        value("psnr", q.psnr_all), value("psnr_y", q.psnr[0]);
        value("ssim", q.ssim[0]);
    }
};

class IccInstance : public Instance {
    void start() override
    {
        const auto profile = [&](const char *name) {
            const std::string file = text(name, "srgb");
            if (file == "srgb")
                return std::vector<uint8_t>();
            if (file == "p3")
                return Icc::makeProfile(XVSIG_PRIMARIES_DISPLAY_P3, XVSIG_TRANSFER_SRGB);
            if (file == "bt709")
                return Icc::makeProfile(XVSIG_PRIMARIES_BT709, XVSIG_TRANSFER_BT709);
            const std::string content = readFile(file);
            return std::vector<uint8_t>(content.begin(), content.end());
        };
        const auto intent = choice<XvSigIntent>("intent", "relative", {{"perceptual", XVSIG_INTENT_PERCEPTUAL}, {"relative", XVSIG_INTENT_RELATIVE}, {"saturation", XVSIG_INTENT_SATURATION}, {"absolute", XVSIG_INTENT_ABSOLUTE}});
        m_icc.emplace(profile("from"), profile("to"), XvSigPixelFormat(task().src.format), XvSigPixelFormat(task().dst.format), intent);
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        m_icc->process(*src, dst);
        commit();
    }
    std::optional<Icc> m_icc;
};

// ---- sound -----------------------------------------------------------------------------------

class ResampleInstance : public Instance {
    void start() override
    {
        XvSigAudioConverterOptions o;
        xvSigAudioConverterOptionsInit(&o);
        o.resample = choice<int>("quality", "medium", {{"best", XVSIG_RESAMPLE_BEST}, {"medium", XVSIG_RESAMPLE_MEDIUM}, {"fast", XVSIG_RESAMPLE_FAST}, {"linear", XVSIG_RESAMPLE_LINEAR}});
        m_converter.emplace(task().in, task().out, &o);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        const int most = m_converter->maxOutput(frames);
        std::vector<std::vector<float>> out = planes(most);
        void *pointers[XVSIG_MAX_CHANNELS];
        const void *none[XVSIG_MAX_CHANNELS] = {};
        for (size_t c = 0; c < out.size(); ++c)
            pointers[c] = out[c].data();
        samples(out, m_converter->process(in ? reinterpret_cast<const void *const *>(in) : none, frames, pointers, most, !in));
    }
    std::optional<AudioConverter> m_converter;
};

class StretchInstance : public Instance {
    void start() override
    {
        m_speed = number("speed", 1);
        if (!(m_speed >= 0.25 && m_speed <= 4))
            throw std::invalid_argument("speed has to be between 0.25 and 4");
        m_stretch.emplace(task().in.sample_rate, channels());
        m_stretch->setPitch(float(number("pitch", 0)));
        m_skip = m_stretch->latency();
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        const std::vector<float> data = in ? interleaved(in, frames) : std::vector<float>();
        if (!in)
            frames = int(m_stretch->latency() * m_speed); // silence that moves the rest out
        std::vector<float> input = in ? data : std::vector<float>(size_t(frames * channels()));
        m_total += frames;
        const int made = int(std::llround(m_total / m_speed) - m_made);
        std::vector<float> out(size_t(made * channels()));
        m_stretch->process(input.data(), frames, out.data(), made);
        m_made += made;
        const int skip = std::min(m_skip, made); // so that the result is not late
        m_skip -= skip;
        samplesInterleaved(out.data() + skip * channels(), made - skip);
    }
    std::optional<Stretch> m_stretch;
    double m_speed = 1;
    long long m_total = 0, m_made = 0;
    int m_skip = 0;
};

class VoiceInstance : public Instance {
    void start() override
    {
        XvSigVoiceOptions o;
        xvSigVoiceOptionsInit(&o, task().in.sample_rate);
        o.frame_size = task().in.sample_rate / 100;
        o.noise_reduction_db = float(number("noise_db", 15));
        o.agc_level = float(number("gain_level", 0));
        o.echo_tail_ms = operation() == "voice" ? float(number("echo_ms", 200)) : 0;
        m_echo = o.echo_tail_ms > 0;
        m_voice.emplace(task().in.sample_rate, &o);
    }
    void audio(const float *const *in, int frames, const float *const *reference) override
    {
        if (!in)
            return;
        const auto convert = [&](const float *from) {
            std::vector<int16_t> to(static_cast<size_t>(frames));
            for (size_t i = 0; i < to.size(); ++i)
                to[i] = int16_t(std::lround(std::min(std::max(from[i], -1.f), 1.f) * 32767));
            return to;
        };
        std::vector<int16_t> microphone = convert(in[0]), playback = convert(reference ? reference[0] : in[0]);
        m_voice->process(microphone.data(), reference && m_echo ? playback.data() : nullptr);
        std::vector<float> out;
        for (int16_t v : microphone)
            out.push_back(float(v) / 32767);
        const float *planes[1] = {out.data()};
        samples(planes, frames);
    }
    std::optional<Voice> m_voice;
    bool m_echo = false;
};

class LoudnessInstance : public Instance {
    void start() override { m_loudness.emplace(task().in.sample_rate, channels()); }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in)
            m_loudness->add(interleaved(in, frames).data(), frames);
        const XvSigLoudnessInfo info = m_loudness->get();
        value("loudness", info.integrated), value("loudness_momentary", info.momentary), value("loudness_short", info.short_term);
        value("loudness_range", info.range), value("true_peak", info.true_peak);
    }
    std::optional<Loudness> m_loudness;
};

class PffftInstance : public Instance {
public:
    ~PffftInstance() override
    {
        if (m_setup)
            pffft_destroy_setup(m_setup);
    }
    void start() override
    {
        const int size = task().size;
        int rest = size;
        for (int factor : {2, 3, 5}) {
            while (rest > 1 && rest % factor == 0)
                rest /= factor;
        }
        if (size < 32 || size % 32 || rest != 1)
            throw std::invalid_argument("size " + std::to_string(size) + ": has to be a multiple of 32 without prime factors above 5");
        m_setup = pffft_new_setup(size, PFFFT_REAL);
        if (!m_setup)
            fail("this size is not supported");
        m_in.reserve(size_t(size)), m_out.reserve(size_t(size)), m_work.reserve(size_t(size));
    }
    void fft(const float *in, float *out, bool inverse) override
    {
        const size_t size = size_t(task().size);
        std::memcpy(m_in.data(), in, size * sizeof(float));
        // pffft keeps the last value, which is real, in place of the imaginary part of the first
        if (inverse)
            m_in.data()[1] = in[size];
        pffft_transform_ordered(m_setup, m_in.data(), m_out.data(), m_work.data(), inverse ? PFFFT_BACKWARD : PFFFT_FORWARD);
        std::memcpy(out, m_out.data(), size * sizeof(float));
        if (!inverse) {
            out[size] = out[1];
            out[1] = out[size + 1] = 0;
        }
    }

private:
    PFFFT_Setup *m_setup = nullptr;
    AlignedBuffer<float> m_in, m_out, m_work;
};

const char scaling[] = "filter=point|bilinear|bicubic|spline16|spline36|spline64|lanczos (bicubic)\n"
                       "dither=none|ordered|blue|diffusion (ordered)\nsdr_white=50..1000 (203) cd/m2 of SDR white in HDR";
const int all = XVSIG_OP_RESIZES | XVSIG_OP_COLORS;

XVSIG_PLUGIN_TABLE(zimgTable, "zimg", "3.0.6", "WTFPL", "Scaling, colour spaces and dither",
                   {videoOp<VideoInstance>("convert", 60, scaling, {}, all), videoOp<VideoInstance>("resize", 60, scaling, {}, all)})
XVSIG_PLUGIN_TABLE(yuvTable, "libyuv", "2026-12", "BSD-3-Clause", "Very fast scaling and conversion of 8 bit video",
                   {videoOp<FastInstance>("convert", 20, "", {}, all), videoOp<FastInstance>("resize", 20, "", {}, all)})
XVSIG_PLUGIN_TABLE(ownTable, "xvsignal", XVSIG_VERSION, "MIT", "The filters that are part of XvSignal itself",
                   {videoOp<VideoInstance>("tonemap", 10, "curve=bt2390|bt2446a|hable|reinhard|mobius|clip (bt2390)\nsdr_white=50..1000 (203)", {}, all),
                    videoOp<VideoInstance>("sharpen", 10, "strength=0..1 (0.5)\nmethod=cas|unsharp (cas)\nradius=0.3..5 (1) for unsharp", {}, all),
                    videoOp<VideoInstance>("blur", 10, "strength=0..1 (0.3)", {}, all),
                    videoOp<VideoInstance>("denoise", 10, "strength=0..1 (0.5)", {}, all),
                    videoOp<VideoInstance>("lut", 10, "file= a .cube file\nstrength=0..1 (1)", {}, all),
                    videoOp<CompareInstance>("compare", 10, "", {}, XVSIG_OP_REFERENCE | XVSIG_OP_NO_OUTPUT)})
XVSIG_PLUGIN_TABLE(lcmsTable, "lcms2", "2.20", "MIT", "Little CMS: colour management with ICC profiles",
                   {videoOp<IccInstance>("color", 40, "from=srgb|p3|bt709| or an .icc file (srgb)\nto=srgb|p3|bt709| or an .icc file (srgb)\nintent=perceptual|relative|saturation|absolute (relative)",
                                         {XVSIG_PIX_RGBA, XVSIG_PIX_BGRA, XVSIG_PIX_RGB24, XVSIG_PIX_BGR24, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32})})
XVSIG_PLUGIN_TABLE(srcTable, "libsamplerate", "0.2.2", "BSD-2-Clause", "Sample rate conversion",
                   {audioOp<ResampleInstance>("resample", 60, "quality=best|medium|fast|linear (medium)", XVSIG_OP_RESAMPLES)})
XVSIG_PLUGIN_TABLE(stretchTable, "signalsmith", "1.4.0", "MIT", "Signalsmith Stretch: speed and pitch",
                   {audioOp<StretchInstance>("stretch", 60, "speed=0.25..4 (1)\npitch=-24..24 (0) semitones")})
XVSIG_PLUGIN_TABLE(speexTable, "speexdsp", "1.2.1", "BSD-3-Clause", "Noise, gain and echo of voices",
                   {audioOp<VoiceInstance>("denoise", 20, "noise_db=0..60 (15)", XVSIG_OP_MONO, 0, -1),
                    audioOp<VoiceInstance>("voice", 20, "echo_ms=0..1000 (200) longest echo\nnoise_db=0..60 (15)\ngain_level=0..1 (0) automatic gain, 0: off", XVSIG_OP_MONO, 0, -1)})
XVSIG_PLUGIN_TABLE(eburTable, "libebur128", "1.2.6", "MIT", "Loudness after EBU R 128", {audioOp<LoudnessInstance>("analyze", 60, "", XVSIG_OP_NO_OUTPUT)})
XVSIG_PLUGIN_TABLE(pffftTable, "pffft", "1.3.2", "BSD-3-Clause", "Pretty fast Fourier transform", {fftOp<PffftInstance>(60)})

} // namespace

std::vector<const XvSigPlugin *> xvsig::builtinPlugins()
{
    return {zimgTable(), yuvTable(), ownTable(), lcmsTable(), srcTable(), stretchTable(), speexTable(), eburTable(), pffftTable()};
}
