// The pipeline behind XvSigVideo:
//
//   source -> zimg -> [ tone and gamut mapping, adjustments, LUT, noise reduction, sharpening ] -> zimg -> destination
//
// The part in brackets works on float RGB planes and is left out, with the second zimg pass, when
// there is nothing for it to do. Pictures are divided into strips, each of which goes through
// everything at once while it is in the cache of the processor.
#include "../common/Error.h"
#include "../common/ThreadPool.h"
#include "Color.h"
#include "FastPath.h"
#include "Kernels.h"
#include "Lut3D.h"
#include "ZimgPass.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

using namespace xvsig;

namespace {

// Rows of float RGB (and alpha), with space around for filters
class FloatPlanes {
public:
    static constexpr int border = 32; // values left and right of each row

    void reserve(int width, int height, int rows, bool alpha)
    {
        const size_t stride = (size_t(width) + 15) / 16 * 16 + 2 * border;
        const int planes = alpha ? 4 : 3;
        // Planes that start at the same place of a memory page would get into each other's way
        const size_t plane = stride * size_t(rows) + 64;
        float *memory = m_memory.reserve(plane * size_t(planes));
        m_view.format = formatInfo(XVSIG_PIX_RGBPF32);
        m_view.width = width;
        m_view.height = height;
        m_view.alpha = alpha;
        for (int p = 0; p < 4; ++p) {
            m_view.data[p] = p < planes ? reinterpret_cast<uint8_t *>(memory + plane * size_t(p) + border) : nullptr;
            m_view.stride[p] = p < planes ? ptrdiff_t(stride * sizeof(float)) : 0;
        }
    }
    void setRows(int from, int to)
    {
        m_view.top = from;
        m_view.rows = to - from;
    }
    const View &view() const { return m_view; }
    int from() const { return m_view.top; }
    int to() const { return m_view.top + m_view.rows; }

    float *row(int plane, int y) const { return reinterpret_cast<float *>(m_view.row(plane, y)); }
    // The nearest row that exists
    const float *nearest(int plane, int y) const { return row(plane, std::clamp(y, from(), to() - 1)); }

    // Repeats the first and last value of every row
    void extend(int radius)
    {
        const size_t w = size_t(m_view.width);
        for (int p = 0; p < 3; ++p) {
            for (int y = from(); y < to(); ++y) {
                float *v = row(p, y);
                std::fill(v - radius, v, v[0]);
                std::fill(v + w, v + w + size_t(radius), v[w - 1]);
            }
        }
    }

private:
    AlignedBuffer<float> m_memory;
    View m_view;
};

struct Worker {
    ZimgScratch zimg;
    FloatPlanes planes[2];
    AlignedBuffer<float> blur;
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
    bool planColor(const XvSigFrame &src, const XvSigFrame &dst, const XvSigColor &from, const XvSigColor &to);
    void planAdjustments(const XvSigColor &to);
    void filterStrip(int y0, int y1, Worker &worker, const FloatPlanes *&result);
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
    int filterRadius = 0; // rows that the filters need around a strip
    FloatPlanes whole; // for error diffusion, which cannot work in strips

    bool useColor = false, useAdjust = false;
    ColorStage color;
    AdjustStage adjust;
    LutStage lut;
    std::vector<float> blurWeights;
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

// Decides if the light itself changes, and fills the tables for it. zimg could do a part of this, but
// calculates the exact power functions for every pixel, which takes ten times as long.
bool XvSigVideo::planColor(const XvSigFrame &src, const XvSigFrame &dst, const XvSigColor &from, const XvSigColor &to)
{
    const double white = options.sdr_white;
    const bool sdrSource = !isHdr(from.transfer) && from.transfer != XVSIG_TRANSFER_LINEAR;
    const double in = sourcePeak(src, from.transfer, white);
    bool expand = options.inverse_tone_map != XVSIG_INVERSE_NONE && isHdr(to.transfer) && sdrSource;
    const double out = destinationPeak(dst, to.transfer, white, in, expand);
    const bool compress = in > out * 1.001;
    expand = expand && out > in;
    if (sameLight(from, to) && !compress)
        return false;

    static const char *const names[] = {"BT.2390", "BT.2446 A", "Hable", "Reinhard", "Mobius", "clip"};
    char text[80] = "colour";
    color.toneMap = compress || expand;
    color.inPeak = float(in / white);
    if (color.toneMap) {
        const auto curve = [&](double nits) {
            return compress ? toneCurve(options.tone_map, nits, in, out) : inverseToneCurve(options.inverse_tone_map, nits, in, out);
        };
        // Near black the ratio is that of the first step of the table
        color.gain.fill([&](double x) { return x < 1e-9 ? curve(1e-9 * in) / (1e-9 * in) : curve(x * in) / (x * in); });
        color.peakGain = float(curve(in) / in);
        const double start = nitsToPq(out / 2), end = nitsToPq(in);
        color.whiten.fill([&](double x) {
            const double t = compress ? std::clamp((nitsToPq(x * in) - start) / (end - start), 0.0, 1.0) : 0;
            return options.highlight_desaturation * t * t * (3 - 2 * t);
        });
        std::snprintf(text, sizeof(text), "%s %.0f -> %.0f cd/m2", compress ? names[options.tone_map] : "inverse BT.2446 A", in, out);
    }
    description += std::string(" | ") + text;

    const Matrix3 matrix = primariesMatrix(from.primaries, to.primaries);
    const std::array<double, 3> luma = lumaWeights(to.primaries);
    for (size_t i = 0; i < 3; ++i) {
        color.luma[i] = float(luma[i]);
        for (size_t j = 0; j < 3; ++j)
            color.matrix[i * 3 + j] = float(matrix[i][j]);
    }
    color.compress = options.gamut_map == XVSIG_GAMUT_COMPRESS;
    color.desaturate = options.gamut_map != XVSIG_GAMUT_CLIP && from.primaries != to.primaries && isWideGamut(from.primaries)
        && to.primaries != XVSIG_PRIMARIES_BT2020;

    color.decode = from.transfer != XVSIG_TRANSFER_LINEAR;
    color.ootf = from.transfer == XVSIG_TRANSFER_HLG;
    color.light.fill([&](double x) { return decodeTransfer(from.transfer, x) * (from.transfer == XVSIG_TRANSFER_PQ ? 10000 / white : 1); });
    if (color.ootf) {
        // Display light Y = scene light ^ 1.2 on a display with 1000 cd/m2
        color.ootfGain.fill([&](double x) { return std::pow(x, 1.2 - 1) * 1000 / white; });
        const std::array<double, 3> scene = lumaWeights(from.primaries);
        for (size_t i = 0; i < 3; ++i)
            color.sceneLuma[i] = float(scene[i]);
    }
    const bool linear = to.transfer == XVSIG_TRANSFER_LINEAR;
    const double top = linear ? 10000 / white : out / white;
    color.outPeak = float(top);
    color.encode = !linear;
    color.inverseOotf = to.transfer == XVSIG_TRANSFER_HLG;
    if (color.inverseOotf) {
        color.inverseOotfGain.fill([&](double x) { return std::pow(std::max(x, 1e-9), (1 - 1.2) / 1.2); });
    }
    if (to.transfer == XVSIG_TRANSFER_PQ)
        color.transfer.fill([&](double x) { return nitsToPq(x * out); });
    else
        color.transfer.fill([&](double x) { return encodeTransfer(to.transfer, x); });
    return true;
}

void XvSigVideo::planAdjustments(const XvSigColor &to)
{
    useAdjust = options.brightness != 0 || options.contrast != 1 || options.saturation != 1 || options.hue != 0 || options.gamma != 1;
    if (useAdjust) {
        // Rotates and scales the colour differences, as the controls of a television do
        const double r = lumaWeights(to.primaries)[0], b = lumaWeights(to.primaries)[2], g = 1 - r - b;
        const Matrix3 yuv = {{{r, g, b},
                              {-r / (2 - 2 * b), -g / (2 - 2 * b), 0.5},
                              {0.5, -g / (2 - 2 * r), -b / (2 - 2 * r)}}};
        const Matrix3 rgb = {{{1, 0, 2 - 2 * r}, {1, -(2 - 2 * b) * b / g, -(2 - 2 * r) * r / g}, {1, 2 - 2 * b, 0}}};
        const double angle = options.hue * 3.14159265358979323846 / 180, c = std::cos(angle) * options.saturation,
                     s = std::sin(angle) * options.saturation;
        const Matrix3 m = multiply(rgb, multiply({{{1, 0, 0}, {0, c, -s}, {0, s, c}}}, yuv));
        for (size_t i = 0; i < 9; ++i)
            adjust.matrix[i] = float(m[i / 3][i % 3]);
        adjust.scale = options.contrast;
        adjust.offset = 0.5f - 0.5f * options.contrast + options.brightness;
        adjust.power = 1 / options.gamma;
        description += " | adjust";
    }
    lut = {};
    if (options.lut && options.lut_strength > 0) {
        lut.size = options.lut->size;
        lut.data = options.lut->data.data();
        std::copy_n(options.lut->low, 3, lut.low);
        std::copy_n(options.lut->high, 3, lut.high);
        lut.strength = options.lut_strength;
        description += " | 3D LUT";
    }
    filterRadius = 0;
    if (options.denoise > 0) {
        filterRadius += denoiseRadius;
        description += " | denoise";
    }
    blurWeights.clear();
    if (options.sharpen == XVSIG_SHARPEN_CAS && options.sharpen_amount > 0) {
        filterRadius += 1;
        description += " | CAS";
    } else if (options.sharpen == XVSIG_SHARPEN_UNSHARP && options.sharpen_amount != 0) {
        const int radius = int(std::ceil(options.sharpen_radius * 3));
        double sum = 0;
        for (int i = 0; i <= radius; ++i) {
            const double w = std::exp(-0.5 * i * i / double(options.sharpen_radius) / options.sharpen_radius);
            blurWeights.push_back(float(w));
            sum += i ? 2 * w : w;
        }
        for (float &w : blurWeights)
            w = float(w / sum);
        filterRadius += radius;
        description += " | unsharp mask";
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
    settings.fast = options.fast != 0;

    description = "zimg";
    useColor = planColor(src, dst, from, to);
    planAdjustments(to);
    direct = !useColor && !useAdjust && !lut.size && !filterRadius;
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
    // Between the passes: RGB in the colours of the source, which our stage changes to those of the destination
    ZimgPass::Side middle = target;
    middle.format = formatInfo(XVSIG_PIX_RGBPF32);
    middle.color.matrix = 0;
    middle.color.range = XVSIG_RANGE_FULL;
    ZimgPass::Settings rest = settings;
    rest.cropX = rest.cropY = 0, rest.cropWidth = dst.width, rest.cropHeight = dst.height;
    second.configure(middle, target, rest);
    if (useColor) {
        middle.color.transfer = from.transfer;
        middle.color.primaries = from.primaries;
    }
    settings.dither = XVSIG_DITHER_NONE;
    first.configure(start, middle, settings);
    description += " | zimg";
}

// ---- processing ------------------------------------------------------------------------------

// Everything between the two passes. The rows of the result include those around the strip that the
// second pass needs.
void XvSigVideo::filterStrip(int y0, int y1, Worker &worker, const FloatPlanes *&result)
{
    const size_t n = size_t(destination.width);
    FloatPlanes *now = &worker.planes[0], *next = &worker.planes[1];
    for (int y = now->from(); y < now->to(); ++y) {
        float *r = now->row(0, y), *g = now->row(1, y), *b = now->row(2, y);
        if (useColor)
            colorRow(color, r, g, b, n);
        if (useAdjust)
            adjustRow(adjust, r, g, b, n);
        if (lut.size)
            lutRow(lut, r, g, b, n);
    }

    const auto advance = [&] {
        if (alpha) {
            for (int y = next->from(); y < next->to(); ++y)
                std::memcpy(next->row(3, y), now->row(3, y), n * sizeof(float));
        }
        std::swap(now, next);
    };
    int radius = filterRadius;
    const auto shrink = [&](int by) {
        radius -= by;
        next->setRows(std::max(y0 - radius, 0), std::min(y1 + radius, int(destination.height)));
        now->extend(by);
    };
    if (options.denoise > 0) {
        shrink(denoiseRadius);
        for (int y = next->from(); y < next->to(); ++y) {
            const float *rows[3][5];
            float *out[3];
            for (int p = 0; p < 3; ++p) {
                for (int k = 0; k < 5; ++k)
                    rows[p][k] = now->nearest(p, y + k - 2);
                out[p] = next->row(p, y);
            }
            denoiseRow(rows, out, n, options.denoise);
        }
        advance();
    }
    if (radius > 0 && blurWeights.empty()) {
        shrink(1);
        for (int p = 0; p < 3; ++p) {
            for (int y = next->from(); y < next->to(); ++y) {
                const float *rows[3] = {now->nearest(p, y - 1), now->nearest(p, y), now->nearest(p, y + 1)};
                casRow(rows, next->row(p, y), n, options.sharpen_amount);
            }
        }
        advance();
    } else if (radius > 0) {
        const int size = int(blurWeights.size()) - 1;
        shrink(size);
        const size_t border = FloatPlanes::border;
        float *blurred = worker.blur.reserve(2 * (n + 2 * border + 16)) + border, *smooth = blurred + (n + 2 * border + 15) / 16 * 16;
        const float *rows[31];
        for (int p = 0; p < 3; ++p) {
            for (int y = next->from(); y < next->to(); ++y) {
                for (int k = -size; k <= size; ++k)
                    rows[k + size] = now->nearest(p, y + k);
                blurColumns(rows, blurred, n, blurWeights.data(), size);
                std::fill(blurred - size, blurred, blurred[0]);
                std::fill(blurred + n, blurred + n + size, blurred[n - 1]);
                blurRow(blurred, smooth, n, blurWeights.data(), size);
                unsharpRow(now->row(p, y), smooth, next->row(p, y), n, options.sharpen_amount);
            }
        }
        advance();
    }
    result = now;
}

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

    // If the last step has to see the whole picture, everything before it still works in strips
    const bool collect = !second.canSplit();
    if (collect) {
        whole.reserve(dst.width, height, height, alpha);
        whole.setRows(0, height);
    }
    forStrips(first.canSplit(), [&](int y0, int y1, Worker &worker) {
        const int extra = collect ? 0 : second.margin();
        const int from = std::max(y0 - extra, 0), to = std::min(y1 + extra, height);
        const int top = std::max(from - filterRadius, 0), bottom = std::min(to + filterRadius, height);
        worker.planes[0].reserve(dst.width, height, bottom - top, alpha);
        worker.planes[0].setRows(top, bottom);
        if (filterRadius)
            worker.planes[1].reserve(dst.width, height, bottom - top, alpha);
        first.run(top, bottom, in, worker.planes[0].view(), worker.zimg);
        const FloatPlanes *result = nullptr;
        filterStrip(from, to, worker, result);
        if (!collect) {
            second.run(y0, y1, result->view(), out, worker.zimg);
            return;
        }
        for (int p = 0; p < (alpha ? 4 : 3); ++p) {
            for (int y = y0; y < y1; ++y)
                std::memcpy(whole.row(p, y), result->row(p, y), size_t(dst.width) * sizeof(float));
        }
    });
    if (collect)
        second.run(0, height, whole.view(), out, workers[0].zimg);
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
