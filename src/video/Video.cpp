// The pipeline behind XvSigVideo:
//
//   source -> zimg -> [ Little CMS: tone and gamut mapping, adjustments, LUT -> plugin: noise reduction, sharpening ] -> zimg -> destination
//
// The part in brackets works on RGB and is left out, with the second zimg pass, when there is nothing
// for it to do. Pictures are divided into strips, each of which goes through everything at once while it
// is in the cache of the processor. Only plugins and error diffusion need the whole picture.
#include "../common/Error.h"
#include "../common/ThreadPool.h"
#include "Color.h"
#include "ColorMap.h"
#include "FastPath.h"
#include "Lut3D.h"
#include "XvSignal/XvSigFilter.h"
#include "ZimgPass.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

using namespace xvsig;

namespace {

struct Worker {
    ZimgScratch zimg;
    Planes strip;
};

struct DestroyFilter {
    void operator()(XvSigFilter *f) const { xvSigFilterDestroy(f); }
};
using Filter = std::unique_ptr<XvSigFilter, DestroyFilter>;

// The message is already stored
struct Failure {
    XvSigResult result;
};

// The parts of a frame that decide what has to be done
struct Shape {
    int32_t width, height, format;
    XvSigColor color;
    float maxCll, maxLuminance;

    static Shape of(const XvSigFrame &f) { return {f.width, f.height, f.format, f.color, f.max_cll, f.max_luminance}; }
    bool operator==(const Shape &o) const
    {
        return width == o.width && height == o.height && format == o.format && color.matrix == o.color.matrix
            && color.transfer == o.color.transfer && color.primaries == o.color.primaries && color.range == o.color.range
            && color.chroma_location == o.color.chroma_location && maxCll == o.maxCll && maxLuminance == o.maxLuminance;
    }
};

} // namespace

struct XvSigVideo {
    explicit XvSigVideo(int threads) : pool(threads), workers(size_t(pool.size())) { }

    void plan(const XvSigFrame &src, const XvSigFrame &dst);
    void run(const XvSigFrame &src, const XvSigFrame &dst);

    XvSigVideoOptions options;
    bool planned = false;
    std::string description;

private:
    bool planLight(const XvSigFrame &src, const XvSigFrame &dst, const XvSigColor &from, const XvSigColor &to, ToneMap::Settings &light);
    void planFilters();
    View cropped(const XvSigFrame &src) const;

    ThreadPool pool;
    std::vector<Worker> workers;
    Shape source{}, destination{};

    int cropX = 0, cropY = 0; // whole pixels, cut off before anything else
    int cropWidth = 0, cropHeight = 0;
    FastConversion fast;
    ZimgPass first, second;
    bool direct = true; // only the first pass
    bool alpha = false;
    int stripRows = 64;
    int32_t between = 0; // format of the pictures between the passes
    std::unique_ptr<ToneMap> exact; // instead of a table in `colors`
    XvSigColor betweenColor{};
    ColorMap colors;
    std::vector<Filter> filters;
    Planes whole[2];
};

void xvSigVideoOptionsInit(XvSigVideoOptions *o)
{
    std::memset(o, 0, sizeof(*o));
    o->struct_size = sizeof(*o);
    o->scale_filter = XVSIG_FILTER_BICUBIC;
    o->chroma_filter = XVSIG_FILTER_BILINEAR;
    o->filter_a = o->filter_b = NAN;
    o->dither = XVSIG_DITHER_ORDERED;
    o->sdr_white = 203;
    o->highlight_desaturation = 0.3f;
    o->contrast = o->saturation = o->gamma = 1;
    o->lut_strength = 1;
    o->sharpen_radius = 1;
}

static XvSigResult checkOptions(const XvSigVideoOptions &o)
{
    const auto within = [](double v, double low, double high) { return v >= low && v <= high; }; // false for NAN
    const auto bad = [](const char *name) { return fail(XVSIG_ERR_INVALID, "the option %s is out of range", name); };
    if (!within(o.threads, 0, 1024))
        return bad("threads");
    if (!within(o.crop_x, -1, 65536) || !within(o.crop_y, -1, 65536) || !within(o.crop_width, 0, 65536) || !within(o.crop_height, 0, 65536)
        || (o.crop_width > 0) != (o.crop_height > 0))
        return bad("crop");
    if (!within(o.scale_filter, 0, XVSIG_FILTER_SPLINE64) || !within(o.chroma_filter, 0, XVSIG_FILTER_SPLINE64))
        return bad("scale_filter or chroma_filter");
    if (o.scale_filter == XVSIG_FILTER_LANCZOS && !std::isnan(o.filter_a) && !within(o.filter_a, 1, 16))
        return bad("filter_a");
    if (std::isinf(o.filter_a) || std::isinf(o.filter_b))
        return bad("filter_a or filter_b");
    if (!within(o.dither, 0, XVSIG_DITHER_ERROR_DIFFUSION))
        return bad("dither");
    if (!within(o.tone_map, 0, XVSIG_TONEMAP_CLIP))
        return bad("tone_map");
    if (!within(o.inverse_tone_map, 0, XVSIG_INVERSE_BT2446A))
        return bad("inverse_tone_map");
    if (!within(o.gamut_map, 0, XVSIG_GAMUT_CLIP))
        return bad("gamut_map");
    if (!within(o.sdr_white, 50, 1000))
        return bad("sdr_white");
    if (!within(o.highlight_desaturation, 0, 1))
        return bad("highlight_desaturation");
    if (!within(o.brightness, -1, 1) || !within(o.contrast, 0, 4) || !within(o.saturation, 0, 4) || !within(o.hue, -360, 360)
        || !within(o.gamma, 0.1, 10))
        return bad("brightness, contrast, saturation, hue or gamma");
    if (!within(o.lut_strength, 0, 1))
        return bad("lut_strength");
    if (!within(o.denoise, 0, 1))
        return bad("denoise");
    if (!within(o.sharpen, 0, XVSIG_SHARPEN_UNSHARP))
        return bad("sharpen");
    if (o.sharpen == XVSIG_SHARPEN_CAS && !within(o.sharpen_amount, 0, 1))
        return bad("sharpen_amount");
    if (o.sharpen == XVSIG_SHARPEN_UNSHARP && (!within(o.sharpen_amount, -1, 5) || !within(o.sharpen_radius, 0.3, 5)))
        return bad("sharpen_amount or sharpen_radius");
    return XVSIG_OK;
}

// ---- planning --------------------------------------------------------------------------------

// The brightest light in a source, or that a destination can show, in cd/m2
static double sourcePeak(const XvSigFrame &frame, int transfer, double sdrWhite)
{
    if (transfer == XVSIG_TRANSFER_HLG)
        return 1000;
    if (!isHdr(transfer) && transfer != XVSIG_TRANSFER_LINEAR)
        return sdrWhite;
    const float peak = frame.max_cll > 0 ? frame.max_cll : frame.max_luminance;
    if (peak > 0)
        return std::clamp(double(peak), transfer == XVSIG_TRANSFER_PQ ? 100.0 : sdrWhite, 10000.0);
    return transfer == XVSIG_TRANSFER_PQ ? 1000 : sdrWhite;
}

static double destinationPeak(const XvSigFrame &frame, int transfer, double sdrWhite, double source, bool expand)
{
    if (transfer == XVSIG_TRANSFER_HLG)
        return 1000;
    if (!isHdr(transfer) && transfer != XVSIG_TRANSFER_LINEAR)
        return sdrWhite;
    if (frame.max_luminance > 0)
        return std::clamp(double(frame.max_luminance), 50.0, 10000.0);
    return expand ? std::max(source, 1000.0) : source;
}

// Decides if the light needs more than another transfer function and other primaries, which zimg can do
bool XvSigVideo::planLight(const XvSigFrame &src, const XvSigFrame &dst, const XvSigColor &from, const XvSigColor &to, ToneMap::Settings &light)
{
    const bool sdrSource = !isHdr(from.transfer) && from.transfer != XVSIG_TRANSFER_LINEAR;
    light.white = double(options.sdr_white);
    light.in = sourcePeak(src, from.transfer, light.white);
    const bool wanted = options.inverse_tone_map != XVSIG_INVERSE_NONE && isHdr(to.transfer) && sdrSource;
    light.out = destinationPeak(dst, to.transfer, light.white, light.in, wanted);
    const bool compress = light.in > light.out * 1.001, expand = wanted && light.out > light.in;
    light.from = from.primaries;
    light.to = to.primaries;
    light.toneMap = compress || expand;
    light.curve = options.tone_map;
    light.whiten = options.highlight_desaturation;
    light.gamut = from.primaries != to.primaries && isWideGamut(from.primaries) && to.primaries != XVSIG_PRIMARIES_BT2020;
    light.gamutMap = options.gamut_map;
    // Without a curve, zimg can cut off colours as well, except in float, which has no limits
    if (!light.toneMap && (!light.gamut || (light.gamutMap == XVSIG_GAMUT_CLIP && !formatInfo(dst.format)->isFloat())))
        return false;
    if (!light.toneMap)
        light.in = light.out = std::max(light.in, light.out);
    static const char *const names[] = {"BT.2390", "BT.2446 A", "Hable", "Reinhard", "Mobius", "clip"};
    char text[80] = " | colour";
    if (light.toneMap)
        std::snprintf(text, sizeof(text), " | %s %.0f -> %.0f cd/m2", compress ? names[options.tone_map] : "inverse BT.2446 A", light.in, light.out);
    description += text;
    return true;
}

// Noise reduction and sharpening are done by the OpenCV plugin
void XvSigVideo::planFilters()
{
    filters.clear();
    const auto add = [&](const char *operation, std::initializer_list<std::pair<const char *, std::string>> params) {
        XvSigFilter *created = nullptr;
        XvSigResult result = xvSigFilterCreate(operation, "opencv", nullptr, &created);
        filters.emplace_back(created);
        for (const auto &p : params) {
            if (result == XVSIG_OK)
                result = xvSigFilterSet(created, p.first, p.second.c_str());
        }
        if (result != XVSIG_OK)
            throw Failure{result};
    };
    if (options.denoise > 0) {
        add("denoise", {{"method", "bilateral"}, {"strength", std::to_string(options.denoise)}});
        description += " | OpenCV denoise";
    }
    if (options.sharpen == XVSIG_SHARPEN_CAS && options.sharpen_amount > 0) {
        add("sharpen", {{"method", "cas"}, {"strength", std::to_string(options.sharpen_amount)}});
        description += " | OpenCV CAS";
    } else if (options.sharpen == XVSIG_SHARPEN_UNSHARP && options.sharpen_amount != 0) {
        add("sharpen", {{"method", "unsharp"}, {"amount", std::to_string(options.sharpen_amount)}, {"radius", std::to_string(options.sharpen_radius)}});
        description += " | OpenCV unsharp mask";
    }
}

View XvSigVideo::cropped(const XvSigFrame &src) const
{
    View view = View::of(src);
    if (!cropX && !cropY && cropWidth == src.width && cropHeight == src.height)
        return view;
    const FormatInfo &f = *view.format;
    for (int p = 0; p < f.planes; ++p)
        view.data[p] += planeRowBytes(f, cropX, p) + ptrdiff_t(cropY >> view.chromaShift(p)) * view.stride[p];
    view.width = cropWidth;
    view.height = view.rows = cropHeight;
    return view;
}

void XvSigVideo::plan(const XvSigFrame &src, const XvSigFrame &dst)
{
    const FormatInfo &in = *formatInfo(src.format), &out = *formatInfo(dst.format);
    const XvSigColor from = resolveSource(src, in, dst.color), to = resolveDestination(dst, out, from, in);

    // Whole pixels are cut off without a trace of what was next to them; the rest is up to the scaler
    double x = 0, y = 0, w = src.width, h = src.height;
    if (options.crop_width > 0)
        x = options.crop_x, y = options.crop_y, w = options.crop_width, h = options.crop_height;
    if (x + w > src.width + 1 + 1e-6 || y + h > src.height + 1 + 1e-6)
        throw std::invalid_argument("the crop rectangle is larger than the source");
    const auto isWhole = [](double v, int unit) { return v >= 0 && v == std::floor(v) && int(v) % unit == 0; };
    const int unitX = in.layout == Layout::V210 ? 6 : 1 << in.subW, unitY = 1 << in.subH;
    cropX = cropY = 0;
    cropWidth = src.width, cropHeight = src.height;
    if (isWhole(x, unitX) && isWhole(y, unitY) && isWhole(w, 1) && isWhole(h, 1) && x + w <= src.width && y + h <= src.height) {
        cropX = int(x), cropY = int(y), cropWidth = int(w), cropHeight = int(h);
        x = y = 0;
    }

    ZimgPass::Settings settings;
    settings.cropX = x, settings.cropY = y, settings.cropWidth = w, settings.cropHeight = h;
    settings.filter = options.fast ? int(XVSIG_FILTER_BILINEAR) : options.scale_filter;
    settings.chromaFilter = options.fast ? int(XVSIG_FILTER_BILINEAR) : options.chroma_filter;
    settings.filterA = options.fast ? NAN : options.filter_a;
    settings.filterB = options.fast ? NAN : options.filter_b;
    if (settings.filter == XVSIG_FILTER_BICUBIC) {
        settings.filterA = std::isnan(settings.filterA) ? 0 : settings.filterA;
        settings.filterB = std::isnan(settings.filterB) ? 0.5 : settings.filterB;
    }
    settings.dither = out.isFloat() ? int(XVSIG_DITHER_NONE) : options.dither;
    settings.sdrWhite = options.sdr_white;

    description = "zimg";
    colors.clear();
    exact.reset();
    ToneMap::Settings light;
    const bool table = planLight(src, dst, from, to, light);
    const bool adjust = options.brightness != 0 || options.contrast != 1 || options.saturation != 1 || options.hue != 0 || options.gamma != 1;
    const bool useLut = options.lut && options.lut_strength > 0;
    if (adjust)
        description += " | adjust";
    if (useLut)
        description += " | 3D LUT";
    planFilters();
    direct = !table && !adjust && !useLut && filters.empty();
    alpha = in.alpha && out.alpha;

    fast = {};
    if (options.fast && direct && x == 0 && y == 0) {
        View used = View::of(src);
        used.width = cropWidth, used.height = cropHeight;
        fast = findFastConversion(used, from, View::of(dst), to);
        if (fast) {
            description = "libyuv";
            return;
        }
    }

    // Dither patterns repeat after 16 or 64 rows, in the chroma after twice as many
    stripRows = options.dither == XVSIG_DITHER_BLUE_NOISE ? 128 : 64;
    const ZimgPass::Side start = {&in, from, cropWidth, cropHeight, alpha};
    const ZimgPass::Side target = {&out, to, dst.width, dst.height, alpha};
    if (direct) {
        first.configure(start, target, settings);
        return;
    }
    // Between the passes: RGB in the colours of the source, which the table changes to those of the
    // destination, or in those from the beginning. A table cannot follow the hard border of a gamut.
    // Graphics without HDR need that: there libplacebo looks at every pixel, in linear light.
    const bool more = adjust || useLut || !filters.empty();
    const bool pixels = table && !more && !light.toneMap && light.gamutMap != XVSIG_GAMUT_COMPRESS;
    betweenColor = {0, to.transfer, to.primaries, XVSIG_RANGE_FULL, XVSIG_CHROMA_LEFT};
    if (pixels)
        betweenColor.transfer = XVSIG_TRANSFER_LINEAR;
    else if (table && !more && to.transfer == XVSIG_TRANSFER_LINEAR)
        betweenColor.transfer = XVSIG_TRANSFER_PQ; // whose steps are even; the second pass does the rest
    XvSigColor before = betweenColor;
    if (table) {
        // The steps of a table have to be even for the eye, which those of linear light are not
        before.transfer = pixels ? int32_t(XVSIG_TRANSFER_LINEAR) : from.transfer == XVSIG_TRANSFER_LINEAR ? int32_t(XVSIG_TRANSFER_PQ) : from.transfer;
        before.primaries = from.primaries;
    }
    if (pixels) {
        exact = std::make_unique<ToneMap>(light, pool);
    } else if (table) {
        const double highest = before.transfer == XVSIG_TRANSFER_PQ ? double(pl_hdr_rescale(PL_HDR_NITS, PL_HDR_PQ, float(light.in))) : 1;
        colors.addLight(before, betweenColor, light, highest, pool);
    }
    if (adjust)
        colors.addAdjustments(options, to.primaries);
    if (useLut)
        colors.addLut(*options.lut, options.lut_strength);
    between = XVSIG_PIX_RGBPF32;
    if (!colors.empty()) {
        between = colors.finish(filters.empty() && !out.isFloat());
        description += std::string(" | ") + colors.library();
    }

    const FormatInfo *rgb = formatInfo(between);
    ZimgPass::Settings rest = settings;
    rest.cropX = rest.cropY = 0, rest.cropWidth = dst.width, rest.cropHeight = dst.height;
    second.configure({rgb, betweenColor, dst.width, dst.height, alpha}, target, rest);
    settings.dither = XVSIG_DITHER_NONE;
    first.configure(start, {rgb, before, dst.width, dst.height, alpha}, settings);
    description += " | zimg";
}

// ---- processing ------------------------------------------------------------------------------

void XvSigVideo::run(const XvSigFrame &src, const XvSigFrame &dst)
{
    const Shape a = Shape::of(src), b = Shape::of(dst);
    if (!planned || !(a == source) || !(b == destination)) {
        planned = false;
        plan(src, dst);
        source = a;
        destination = b;
        planned = true;
    }
    const View in = cropped(src), out = View::of(dst);
    if (fast) {
        if (!fast(in, out, pool))
            throw std::runtime_error("libyuv could not convert the picture");
        return;
    }

    const int height = dst.height;
    std::mutex mutex;
    std::exception_ptr error;
    std::atomic<bool> failed{false};
    const auto forStrips = [&](bool split, const std::function<void(int y0, int y1, Worker &worker)> &strip) {
        const int rows = split ? stripRows : height;
        pool.run((height + rows - 1) / rows, [&](int i, int worker) {
            if (failed)
                return;
            try {
                strip(i * rows, std::min((i + 1) * rows, height), workers[size_t(worker)]);
            } catch (...) {
                std::lock_guard<std::mutex> lock(mutex);
                error = std::current_exception();
                failed = true;
            }
        });
        if (error)
            std::rethrow_exception(error);
    };

    if (direct) {
        forStrips(first.canSplit(), [&](int y0, int y1, Worker &worker) { first.run(y0, y1, in, out, worker.zimg); });
        return;
    }
    if (filters.empty() && second.canSplit()) {
        forStrips(first.canSplit(), [&](int y0, int y1, Worker &worker) {
            const int from = std::max(y0 - second.margin(), 0), to = std::min(y1 + second.margin(), height);
            worker.strip.reserve(between, dst.width, height, from, to, alpha);
            const View &rows = worker.strip.view();
            first.run(from, to, in, rows, worker.zimg);
            for (int y = from; exact && y < to; ++y)
                exact->run(reinterpret_cast<float *>(rows.row(0, y)), reinterpret_cast<float *>(rows.row(1, y)), reinterpret_cast<float *>(rows.row(2, y)), size_t(dst.width));
            if (!colors.empty())
                colors.run(rows);
            second.run(y0, y1, rows, out, worker.zimg);
        });
        return;
    }

    whole[0].reserve(between, dst.width, height, 0, height, alpha);
    if (!filters.empty())
        whole[1].reserve(between, dst.width, height, 0, height, alpha);
    forStrips(first.canSplit(), [&](int y0, int y1, Worker &worker) {
        View rows = whole[0].view();
        first.run(y0, y1, in, rows, worker.zimg);
        for (int y = y0; exact && y < y1; ++y)
            exact->run(reinterpret_cast<float *>(rows.row(0, y)), reinterpret_cast<float *>(rows.row(1, y)), reinterpret_cast<float *>(rows.row(2, y)), size_t(dst.width));
        if (colors.empty())
            return;
        for (int p = 0; p < 4; ++p)
            rows.data[p] = rows.data[p] ? rows.row(p, y0) : nullptr;
        rows.rows = y1 - y0;
        colors.run(rows);
    });
    int now = 0;
    for (const Filter &filter : filters) {
        XvSigFrame frames[2] = {};
        for (int i = 0; i < 2; ++i) {
            const View &v = whole[i].view();
            frames[i].width = v.width, frames[i].height = v.height, frames[i].format = between, frames[i].color = betweenColor;
            for (int p = 0; p < 3; ++p)
                frames[i].data[p] = v.data[p], frames[i].stride[p] = v.stride[p];
        }
        const XvSigResult result = xvSigFilterVideo(filter.get(), &frames[now], nullptr, &frames[1 - now]);
        if (result != XVSIG_OK)
            throw Failure{result};
        now = 1 - now;
    }
    View result = whole[now].view();
    result.data[3] = whole[0].view().data[3]; // filters leave alpha alone
    forStrips(second.canSplit(), [&](int y0, int y1, Worker &worker) { second.run(y0, y1, result, out, worker.zimg); });
}

// ---- interface -------------------------------------------------------------------------------

XvSigResult xvSigVideoCreate(const XvSigVideoOptions *options, XvSigVideo **video)
{
    if (!video)
        return fail(XVSIG_ERR_INVALID, "video is NULL");
    *video = nullptr;
    return guarded([&] {
        XvSigVideoOptions o;
        if (!readOptions(o, options, xvSigVideoOptionsInit))
            return fail(XVSIG_ERR_INVALID, "initialize the options with xvSigVideoOptionsInit()");
        if (const XvSigResult result = checkOptions(o))
            return result;
        auto created = std::make_unique<XvSigVideo>(o.threads);
        created->options = o;
        *video = created.release();
        return XVSIG_OK;
    });
}

void xvSigVideoDestroy(XvSigVideo *video)
{
    delete video;
}

XvSigResult xvSigVideoSetOptions(XvSigVideo *video, const XvSigVideoOptions *options)
{
    XvSigVideoOptions o;
    if (!video || !options || !readOptions(o, options, xvSigVideoOptionsInit))
        return fail(XVSIG_ERR_INVALID, "initialize the options with xvSigVideoOptionsInit()");
    if (const XvSigResult result = checkOptions(o))
        return result;
    video->options = o;
    video->planned = false;
    return XVSIG_OK;
}

XvSigResult xvSigVideoProcess(XvSigVideo *video, const XvSigFrame *src, const XvSigFrame *dst)
{
    if (!video)
        return fail(XVSIG_ERR_INVALID, "video is NULL");
    if (const XvSigResult result = checkFrame(src, "src"))
        return result;
    if (const XvSigResult result = checkFrame(dst, "dst"))
        return result;
    try {
        video->run(*src, *dst);
        return XVSIG_OK;
    } catch (const Failure &e) {
        return e.result;
    } catch (const std::bad_alloc &) {
        return fail(XVSIG_ERR_NOMEM, "out of memory");
    } catch (const std::invalid_argument &e) {
        return fail(XVSIG_ERR_INVALID, "%s", e.what());
    } catch (const std::exception &e) {
        return fail(XVSIG_ERR_FAILED, "%s", e.what());
    }
}

const char *xvSigVideoDescribe(const XvSigVideo *video)
{
    return video && video->planned ? video->description.c_str() : "";
}
