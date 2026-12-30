// FFmpeg: every operation is a filter graph of libavfilter, or libswscale and libswresample directly
#include <XvSignal/XvSigPlugin.hpp>

extern "C" {
#include <libavfilter/avfilter.h>
#include <libavfilter/buffersink.h>
#include <libavfilter/buffersrc.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace {

struct Format {
    int32_t ours;
    AVPixelFormat theirs;
};
const Format formats[] = {
    {XVSIG_PIX_I420, AV_PIX_FMT_YUV420P}, {XVSIG_PIX_I422, AV_PIX_FMT_YUV422P}, {XVSIG_PIX_I444, AV_PIX_FMT_YUV444P},
    {XVSIG_PIX_I420P10, AV_PIX_FMT_YUV420P10LE}, {XVSIG_PIX_I422P10, AV_PIX_FMT_YUV422P10LE}, {XVSIG_PIX_I444P10, AV_PIX_FMT_YUV444P10LE},
    {XVSIG_PIX_I420P12, AV_PIX_FMT_YUV420P12LE}, {XVSIG_PIX_I422P12, AV_PIX_FMT_YUV422P12LE}, {XVSIG_PIX_I444P12, AV_PIX_FMT_YUV444P12LE},
    {XVSIG_PIX_I420P16, AV_PIX_FMT_YUV420P16LE}, {XVSIG_PIX_I422P16, AV_PIX_FMT_YUV422P16LE}, {XVSIG_PIX_I444P16, AV_PIX_FMT_YUV444P16LE},
    {XVSIG_PIX_NV12, AV_PIX_FMT_NV12}, {XVSIG_PIX_NV21, AV_PIX_FMT_NV21}, {XVSIG_PIX_P010, AV_PIX_FMT_P010LE}, {XVSIG_PIX_P210, AV_PIX_FMT_P210LE},
    {XVSIG_PIX_YUY2, AV_PIX_FMT_YUYV422}, {XVSIG_PIX_UYVY, AV_PIX_FMT_UYVY422}, {XVSIG_PIX_GRAY8, AV_PIX_FMT_GRAY8}, {XVSIG_PIX_GRAY10, AV_PIX_FMT_GRAY10LE},
    {XVSIG_PIX_GRAY16, AV_PIX_FMT_GRAY16LE}, {XVSIG_PIX_RGB24, AV_PIX_FMT_RGB24}, {XVSIG_PIX_BGR24, AV_PIX_FMT_BGR24}, {XVSIG_PIX_RGBA, AV_PIX_FMT_RGBA},
    {XVSIG_PIX_BGRA, AV_PIX_FMT_BGRA}, {XVSIG_PIX_RGB10A2, AV_PIX_FMT_X2BGR10LE}, {XVSIG_PIX_RGBA16, AV_PIX_FMT_RGBA64LE},
    {XVSIG_PIX_RGBP, AV_PIX_FMT_GBRP}, {XVSIG_PIX_RGBP10, AV_PIX_FMT_GBRP10LE}, {XVSIG_PIX_RGBP12, AV_PIX_FMT_GBRP12LE}, {XVSIG_PIX_RGBP16, AV_PIX_FMT_GBRP16LE},
    {XVSIG_PIX_RGBPF32, AV_PIX_FMT_GBRPF32LE}};

std::vector<int32_t> ourFormats()
{
    std::vector<int32_t> list;
    for (const Format &f : formats)
        list.push_back(f.ours);
    return list;
}

AVPixelFormat theirFormat(int32_t format)
{
    for (const Format &f : formats) {
        if (f.ours == format)
            return f.theirs;
    }
    return AV_PIX_FMT_NONE;
}

// What FFmpeg would print explains errors better than its codes
thread_local std::string lastMessage;

void remember(void *, int level, const char *format, va_list args)
{
    if (level > AV_LOG_ERROR)
        return;
    char text[512];
    std::vsnprintf(text, sizeof(text), format, args);
    lastMessage = text;
    while (!lastMessage.empty() && (lastMessage.back() == '\n' || lastMessage.back() == '.'))
        lastMessage.pop_back();
}

void check(int result, const char *what)
{
    if (result >= 0)
        return;
    char text[AV_ERROR_MAX_STRING_SIZE] = "";
    av_strerror(result, text, sizeof(text));
    xvsig::fail(std::string(what) + ": " + (lastMessage.empty() ? text : lastMessage.c_str()));
}

// The planes of GBR formats have another order than ours
void pointTo(const XvSigFrame &frame, uint8_t **data, int *stride)
{
    const bool planarRgb = frame.format >= XVSIG_PIX_RGBP && frame.format <= XVSIG_PIX_RGBPF32;
    for (int p = 0; p < 3; ++p) {
        const int from = planarRgb ? (p + 1) % 3 : p;
        data[p] = static_cast<uint8_t *>(frame.data[from]);
        stride[p] = int(frame.stride[from]);
    }
}

struct FreeGraph {
    void operator()(AVFilterGraph *g) const { avfilter_graph_free(&g); }
};
struct FreeFrame {
    void operator()(AVFrame *f) const { av_frame_free(&f); }
};
using Frame = std::unique_ptr<AVFrame, FreeFrame>;

AVColorSpace spaceOf(const XvSigFrame &f)
{
    return f.format >= XVSIG_PIX_RGB24 ? AVCOL_SPC_RGB : f.color.matrix ? AVColorSpace(f.color.matrix) : AVCOL_SPC_UNSPECIFIED;
}

// ---- filter graphs ---------------------------------------------------------------------------

class GraphInstance : public xvsig::Instance {
public:
    // The filters for an operation, in the language of FFmpeg
    std::string description()
    {
        const std::string op = operation();
        const double strength = number("strength", 0.5);
        if (op == "graph")
            return text("graph");
        if (op == "effect")
            return text("name") + (has("args") ? "=" + text("args") : "");
        if (op == "sharpen")
            return choice<int>("method", "cas", {{"cas", 0}, {"unsharp", 1}}) ? "unsharp=5:5:" + std::to_string(strength * 3) : "cas=" + std::to_string(strength);
        if (op == "blur")
            return "gblur=sigma=" + std::to_string(0.3 + 5 * strength);
        if (op == "denoise" && task().operation->kind == XVSIG_KIND_VIDEO) {
            switch (choice<int>("method", "nlmeans", {{"nlmeans", 0}, {"bm3d", 1}, {"temporal", 3}, {"dct", 4}, {"fft", 5}})) {
            case 0: return "nlmeans=s=" + std::to_string(1 + strength * 14) + ":p=5:r=9";
            case 1: return "format=yuv444p|yuv444p10|gray,bm3d=sigma=" + std::to_string(strength * 40);
            case 3: {
                const std::string a = std::to_string(strength * 0.3), b = std::to_string(strength * 0.6);
                return "atadenoise=0a=" + a + ":0b=" + b + ":1a=" + a + ":1b=" + b + ":2a=" + a + ":2b=" + b + ":s=9";
            }
            case 4: return "dctdnoiz=s=" + std::to_string(strength * 30);
            default: return "fftdnoiz=sigma=" + std::to_string(strength * 20);
            }
        }
        if (op == "deband")
            return "deband=1thr=" + std::to_string(0.003 + strength * 0.06) + ":2thr=" + std::to_string(0.003 + strength * 0.06) + ":3thr=" + std::to_string(0.003 + strength * 0.06) + ":4thr=0.02";
        if (op == "deinterlace") {
            const bool doubled = number("double_rate", 0) != 0;
            const std::string parity = choice<std::string>("field", "auto", {{"auto", "auto"}, {"top", "tff"}, {"bottom", "bff"}});
            switch (choice<int>("method", "bwdif", {{"bwdif", 0}, {"yadif", 1}, {"estdif", 2}, {"w3fdif", 3}})) {
            case 0: return std::string("bwdif=") + (doubled ? "send_field" : "send_frame") + ":" + parity;
            case 1: return std::string("yadif=") + (doubled ? "send_field" : "send_frame") + ":" + parity;
            case 2: return std::string("estdif=") + (doubled ? "field" : "frame") + ":" + parity;
            default: return std::string("w3fdif=mode=") + (doubled ? "field" : "frame") + ":parity=" + parity;
            }
        }
        if (op == "stabilize")
            return "deshake=rx=" + std::to_string(16 + int(strength * 3) * 16) + ":ry=" + std::to_string(16 + int(strength * 3) * 16);
        if (op == "interpolate")
            return "minterpolate=fps=" + std::to_string(fps() * number("factor", 2)) + ":mi_mode=" + choice<std::string>("method", "motion", {{"motion", "mci"}, {"blend", "blend"}});
        if (op == "lut")
            return "lut3d=file='" + text("file") + "'";
        if (op == "tonemap")
            return "tonemap=" + choice<std::string>("curve", "mobius", {{"mobius", "mobius"}, {"hable", "hable"}, {"reinhard", "reinhard"}, {"clip", "clip"}, {"gamma", "gamma"}, {"linear", "linear"}}) + ":desat=0:peak=" + std::to_string(number("peak", 1000) / 203);
        if (op == "stretch") { // atempo takes steps between a half and double speed best
            std::string graph;
            double speed = number("speed", 1);
            for (; speed > 2; speed /= 2)
                graph += "atempo=2,";
            for (; speed < 0.5; speed *= 2)
                graph += "atempo=0.5,";
            return graph + "atempo=" + std::to_string(speed);
        }
        if (op == "denoise")
            return "afftdn=nr=" + std::to_string(number("noise_db", 20)) + ":nf=" + std::to_string(number("floor_db", -25));
        return "anull";
    }
    double fps() const { return number("fps", 25); }

    void build(bool video)
    {
        const std::string wanted = description();
        lastMessage.clear();
        if (wanted.empty())
            throw std::invalid_argument("graph= or name= is missing");
        m_frame.reset(av_frame_alloc());
        m_result.reset(av_frame_alloc());
        m_graph.reset(avfilter_graph_alloc());
        if (!m_frame || !m_result || !m_graph)
            throw std::bad_alloc();
        m_graph->nb_threads = int(number("threads", 0));
        std::unique_ptr<AVBufferSrcParameters, void (*)(void *)> p(av_buffersrc_parameters_alloc(), av_free);
        std::string end;
        if (video) {
            const XvSigFrame &src = task().src, &dst = task().dst;
            p->format = theirFormat(src.format);
            p->width = src.width, p->height = src.height;
            p->frame_rate = av_d2q(fps(), 100000);
            p->time_base = av_inv_q(p->frame_rate);
            p->sample_aspect_ratio = {1, 1};
            p->color_space = spaceOf(src);
            p->color_range = AVColorRange(src.color.range);
            // What the filters make of it is changed back to what we announced
            end = ",scale=" + std::to_string(dst.width) + ":" + std::to_string(dst.height) + ":flags=bicubic+accurate_rnd,format=pix_fmts=" + av_get_pix_fmt_name(theirFormat(dst.format));
        } else {
            p->format = AV_SAMPLE_FMT_FLTP;
            p->sample_rate = task().in.sample_rate;
            p->time_base = {1, task().in.sample_rate};
            av_channel_layout_default(&p->ch_layout, channels());
            char layout[64];
            av_channel_layout_describe(&p->ch_layout, layout, sizeof(layout));
            end = ",aformat=sample_fmts=fltp:sample_rates=" + std::to_string(task().out.sample_rate) + ":channel_layouts=" + layout;
        }
        m_source = avfilter_graph_alloc_filter(m_graph.get(), avfilter_get_by_name(video ? "buffer" : "abuffer"), "in");
        m_sink = avfilter_graph_alloc_filter(m_graph.get(), avfilter_get_by_name(video ? "buffersink" : "abuffersink"), "out");
        if (!m_source || !m_sink)
            throw std::bad_alloc();
        check(av_buffersrc_parameters_set(m_source, p.get()), "source");
        check(avfilter_init_str(m_source, nullptr), "source");
        check(avfilter_init_str(m_sink, nullptr), "sink");
        AVFilterInOut *inputs = avfilter_inout_alloc(), *outputs = avfilter_inout_alloc();
        outputs->name = av_strdup("in"), outputs->filter_ctx = m_source;
        inputs->name = av_strdup("out"), inputs->filter_ctx = m_sink;
        const int result = avfilter_graph_parse_ptr(m_graph.get(), (wanted + end).c_str(), &inputs, &outputs, nullptr);
        avfilter_inout_free(&inputs);
        avfilter_inout_free(&outputs);
        if (result < 0)
            throw std::invalid_argument("\"" + wanted + "\": " + lastMessage);
        check(avfilter_graph_config(m_graph.get(), nullptr), wanted.c_str());
    }

    void start() override { build(task().operation->kind == XVSIG_KIND_VIDEO); }

    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (src) {
            AVFrame &f = *m_frame;
            f.format = theirFormat(src->format);
            f.width = src->width, f.height = src->height;
            f.pts = m_count++;
            f.colorspace = spaceOf(*src);
            f.color_range = AVColorRange(src->color.range);
            f.color_trc = AVColorTransferCharacteristic(src->color.transfer);
            f.color_primaries = AVColorPrimaries(src->color.primaries);
            f.sample_aspect_ratio = {1, 1};
            if (operation() == "deinterlace")
                f.flags |= AV_FRAME_FLAG_INTERLACED | (text("field", "auto") == "bottom" ? 0 : AV_FRAME_FLAG_TOP_FIELD_FIRST);
            pointTo(*src, f.data, f.linesize);
            check(av_buffersrc_add_frame_flags(m_source, &f, AV_BUFFERSRC_FLAG_KEEP_REF), "filter"); // makes a copy
            for (int p = 0; p < 4; ++p)
                f.data[p] = nullptr;
        } else {
            check(av_buffersrc_add_frame_flags(m_source, nullptr, 0), "end");
        }
        for (;;) {
            const int result = av_buffersink_get_frame(m_sink, m_result.get());
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
                return;
            check(result, "filter");
            metadata();
            const XvSigFrame dst = begin();
            uint8_t *data[4] = {};
            int stride[4] = {};
            pointTo(dst, data, stride);
            av_image_copy(data, stride, const_cast<const uint8_t **>(m_result->data), m_result->linesize, AVPixelFormat(m_result->format), m_result->width, m_result->height);
            commit();
            av_frame_unref(m_result.get());
        }
    }

    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in) {
            AVFrame &f = *m_frame;
            f.format = AV_SAMPLE_FMT_FLTP;
            f.sample_rate = task().in.sample_rate;
            f.nb_samples = frames;
            f.pts = m_count;
            m_count += frames;
            av_channel_layout_default(&f.ch_layout, channels());
            for (int c = 0; c < channels(); ++c)
                f.data[c] = reinterpret_cast<uint8_t *>(const_cast<float *>(in[c]));
            f.extended_data = f.data;
            f.linesize[0] = frames * int(sizeof(float));
            check(av_buffersrc_add_frame_flags(m_source, &f, AV_BUFFERSRC_FLAG_KEEP_REF), "filter");
            for (int c = 0; c < channels(); ++c)
                f.data[c] = nullptr;
        } else {
            check(av_buffersrc_add_frame_flags(m_source, nullptr, 0), "end");
        }
        for (;;) {
            const int result = av_buffersink_get_frame(m_sink, m_result.get());
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
                return;
            check(result, "filter");
            metadata();
            samples(reinterpret_cast<const float *const *>(m_result->extended_data), m_result->nb_samples);
            av_frame_unref(m_result.get());
        }
    }

    // Filters such as astats, ebur128 and signalstats attach their measurements to the frames
    void metadata()
    {
        const AVDictionaryEntry *e = nullptr;
        while ((e = av_dict_iterate(m_result->metadata, e))) {
            char *end = nullptr;
            const double v = std::strtod(e->value, &end);
            if (end != e->value && !*end)
                value(e->key, v);
        }
    }

protected:
    std::unique_ptr<AVFilterGraph, FreeGraph> m_graph;
    AVFilterContext *m_source = nullptr, *m_sink = nullptr;
    Frame m_frame, m_result;
    int64_t m_count = 0;
};


// ---- libswscale and libswresample ------------------------------------------------------------

class ScaleInstance : public xvsig::Instance {
public:
    ~ScaleInstance() override { sws_freeContext(m_context); }
    void start() override
    {
        const XvSigFrame &a = task().src, &b = task().dst;
        const int flags = choice<int>("filter", "bicubic", {{"point", SWS_POINT}, {"bilinear", SWS_BILINEAR}, {"bicubic", SWS_BICUBIC}, {"lanczos", SWS_LANCZOS}, {"spline", SWS_SPLINE}, {"area", SWS_AREA}, {"gauss", SWS_GAUSS}, {"sinc", SWS_SINC}});
        m_context = sws_alloc_context();
        if (!m_context)
            throw std::bad_alloc();
        av_opt_set_int(m_context, "srcw", a.width, 0), av_opt_set_int(m_context, "srch", a.height, 0), av_opt_set_int(m_context, "src_format", theirFormat(a.format), 0);
        av_opt_set_int(m_context, "dstw", b.width, 0), av_opt_set_int(m_context, "dsth", b.height, 0), av_opt_set_int(m_context, "dst_format", theirFormat(b.format), 0);
        av_opt_set_int(m_context, "sws_flags", flags | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT | SWS_FULL_CHR_H_INP | SWS_BITEXACT, 0);
        av_opt_set_int(m_context, "threads", int64_t(number("threads", 0)), 0);
        // Swscale changes only the matrix and the range, not the light
        const auto matrix = [](const XvSigFrame &f) { return sws_getCoefficients(f.color.matrix == XVSIG_MATRIX_BT709 ? SWS_CS_ITU709 : f.color.matrix == XVSIG_MATRIX_BT2020 ? SWS_CS_BT2020 : f.color.matrix == 0 ? SWS_CS_ITU709 : SWS_CS_ITU601); };
        sws_setColorspaceDetails(m_context, matrix(a.color.matrix ? a : b), a.color.range == XVSIG_RANGE_FULL, matrix(b.color.matrix ? b : a), b.color.range == XVSIG_RANGE_FULL, 0, 1 << 16, 1 << 16);
        check(sws_init_context(m_context, nullptr, nullptr), "swscale");
        sws_setColorspaceDetails(m_context, matrix(a.color.matrix ? a : b), a.color.range == XVSIG_RANGE_FULL, matrix(b.color.matrix ? b : a), b.color.range == XVSIG_RANGE_FULL, 0, 1 << 16, 1 << 16);
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        uint8_t *in[4] = {}, *out[4] = {};
        int inStride[4] = {}, outStride[4] = {};
        pointTo(*src, in, inStride);
        pointTo(dst, out, outStride);
        check(sws_scale(m_context, in, inStride, 0, src->height, out, outStride), "swscale");
        commit();
    }

private:
    SwsContext *m_context = nullptr;
};

class ResampleInstance : public xvsig::Instance {
public:
    ~ResampleInstance() override { swr_free(&m_context); }
    void start() override
    {
        AVChannelLayout layout;
        av_channel_layout_default(&layout, channels());
        check(swr_alloc_set_opts2(&m_context, &layout, AV_SAMPLE_FMT_FLTP, task().out.sample_rate, &layout, AV_SAMPLE_FMT_FLTP, task().in.sample_rate, 0, nullptr), "swresample");
        const int size = choice<int>("quality", "high", {{"low", 16}, {"medium", 32}, {"high", 64}, {"best", 128}});
        av_opt_set_int(m_context, "filter_size", size, 0);
        av_opt_set_int(m_context, "phase_shift", 10, 0);
        av_opt_set_double(m_context, "cutoff", 0.97, 0);
        check(swr_init(m_context), "swresample");
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        const int size = swr_get_out_samples(m_context, frames) + 64;
        std::vector<std::vector<float>> out = planes(size);
        uint8_t *pointers[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < out.size(); ++c)
            pointers[c] = reinterpret_cast<uint8_t *>(out[c].data());
        const int made = swr_convert(m_context, pointers, size, reinterpret_cast<const uint8_t *const *>(in), frames);
        check(made, "swresample");
        samples(out, made);
    }

private:
    SwrContext *m_context = nullptr;
};

int32_t available()
{
    av_log_set_callback(remember);
    return 1;
}

using xvsig::audioOp;
using xvsig::videoOp;

} // namespace

XVSIG_PLUGIN("ffmpeg", av_version_info(), "LGPL-2.1-or-later", "libavfilter, libswscale and libswresample",
             {videoOp<ScaleInstance>("resize", 50, "filter=point|bilinear|bicubic|lanczos|spline|area|gauss|sinc (bicubic)\nthreads=0..64 (0)", ourFormats(), XVSIG_OP_RESIZES),
              videoOp<GraphInstance>("sharpen", 40, "strength=0..1 (0.5)\nmethod=cas|unsharp (cas)\nthreads=0..64 (0)", ourFormats()),
              videoOp<GraphInstance>("blur", 40, "strength=0..1 (0.5)\nthreads=0..64 (0)", ourFormats()),
              videoOp<GraphInstance>("denoise", 40, "strength=0..1 (0.5)\nmethod=nlmeans|bm3d|temporal|dct|fft (nlmeans)\nthreads=0..64 (0)", ourFormats()),
              videoOp<GraphInstance>("deband", 40, "strength=0..1 (0.5)\nthreads=0..64 (0)", ourFormats()),
              videoOp<GraphInstance>("deinterlace", 60, "method=bwdif|yadif|estdif|w3fdif (bwdif)\nfield=auto|top|bottom (auto) the first one\ndouble_rate=0|1 (0) a picture for each field\nthreads=0..64 (0)", ourFormats()),
              videoOp<GraphInstance>("stabilize", 30, "strength=0..1 (0.5)\nthreads=0..64 (0)", {XVSIG_PIX_I420, XVSIG_PIX_I444}),
              videoOp<GraphInstance>("interpolate", 40, "factor=1..8 (2)\nmethod=motion|blend (motion)\nfps= of the source (25)\nthreads=0..64 (0)", ourFormats()),
              videoOp<GraphInstance>("lut", 40, "file= .cube, .3dl, .dat, .m3d or .csp\nthreads=0..64 (0)", ourFormats()),
              videoOp<GraphInstance>("tonemap", 30, "curve=mobius|hable|reinhard|clip|gamma|linear (mobius)\npeak= cd/m2 (1000)\nthreads=0..64 (0)", {XVSIG_PIX_RGBPF32}, XVSIG_OP_LINEAR),
              videoOp<GraphInstance>("effect", 60, "name= any filter of ffmpeg -filters\nargs= its arguments, such as sigma=2:steps=1\nfps= of the source (25)\nthreads=0..64 (0)", ourFormats(), XVSIG_OP_RESIZES),
              videoOp<GraphInstance>("graph", 60, "graph= as for ffmpeg -vf: hue=s=0,vignette\nfps= of the source (25)\nthreads=0..64 (0)", ourFormats(), XVSIG_OP_RESIZES),
              audioOp<ResampleInstance>("resample", 55, "quality=low|medium|high|best (high)", XVSIG_OP_RESAMPLES),
              audioOp<GraphInstance>("stretch", 10, "speed=0.1..10 (1)"),
              audioOp<GraphInstance>("denoise", 30, "noise_db=0.01..97 (20) how much less\nfloor_db=-80..-20 (-25) level of the loudest noise"),
              audioOp<GraphInstance>("effect", 60, "name= any audio filter of ffmpeg -filters\nargs= its arguments"),
              audioOp<GraphInstance>("graph", 60, "graph= as for ffmpeg -af: highpass=f=80,acompressor")},
             available)
