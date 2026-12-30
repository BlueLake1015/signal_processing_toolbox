// Tests every library that is present, in every operation it claims to know, on the same signals.
//   test_libraries [kind operation]     for example: test_libraries video resize
#include "pictures.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>

using Params = std::vector<std::pair<std::string, std::string>>;
static const double pi = 3.14159265358979323846;

// All choices that a library offers for a parameter such as method=a|b|c. The first is the default (empty).
static std::vector<Params> choices(const std::string &library, const char *kind, const std::string &operation, const std::vector<std::string> &names)
{
    std::vector<Params> all = {{}};
    const std::string catalog = xvSigCatalog();
    size_t at = catalog.find("\n" + library + " ");
    if (catalog.compare(0, library.size() + 1, library + " ") == 0)
        at = 0;
    const std::string title = std::string("  ") + kind + " " + operation + "\n";
    at = catalog.find(title, at);
    if (at == std::string::npos)
        return all;
    at += title.size();
    while (catalog.compare(at, 6, "      ") == 0) {
        const size_t end = catalog.find('\n', at);
        const std::string line = catalog.substr(at + 6, end - at - 6), name = line.substr(0, line.find('='));
        std::string values = line.substr(line.find('=') + 1);
        values = values.substr(0, values.find(' '));
        if (std::find(names.begin(), names.end(), name) != names.end() && values.find('|') != std::string::npos) {
            for (size_t from = 0; from <= values.size();) {
                const size_t to = std::min(values.find('|', from), values.size());
                all.push_back({{name, values.substr(from, to - from)}});
                from = to + 1;
            }
        }
        at = end + 1;
    }
    return all;
}

static std::string titleOf(const std::string &library, const Params &params)
{
    std::string text = library;
    for (const auto &p : params)
        text += " " + p.first + "=" + p.second;
    return text;
}

// ---- pictures --------------------------------------------------------------------------------

static double scene(int c, double x, double y)
{
    return 0.5 + 0.18 * std::sin(9 * x + 4 * y + c) + 0.12 * std::cos(14 * y - 5 * x * (c + 1));
}

// The same as YUV: only colours that exist in RGB
static double sceneIn(int format, int c, double x, double y)
{
    const FormatFacts &f = facts(format);
    return !f.rgb && c ? 0.5 + (scene(c, x, y) - 0.5) * 0.2 : scene(c, x, y);
}

static double noiseOf(const XvSigFrame &f, const XvSigFrame &clean)
{
    double sum = 0, n = 0;
    for (int c = 0; c < 3; ++c) {
        for (int y = 8; y < f.height - 8; ++y) {
            for (int x = 8; x < f.width - 8; ++x, ++n) {
                const double d = get(f, c, x, y) / peakOf(f) - get(clean, c, x, y) / peakOf(clean);
                sum += d * d;
            }
        }
    }
    return std::sqrt(sum / n);
}

static double contrastOf(const XvSigFrame &f) // of neighbours
{
    double sum = 0, n = 0;
    for (int y = 8; y < f.height - 8; ++y) {
        for (int x = 8; x < f.width - 9; ++x, ++n)
            sum += std::abs(get(f, 1, x, y) - get(f, 1, x + 1, y)) / peakOf(f);
    }
    return sum / n;
}

static void testResize(const std::string &library, const char *operation)
{
    for (auto [w, h] : std::vector<std::pair<int, int>>{{160, 90}, {500, 300}}) {
        for (int format : {XVSIG_PIX_RGBA, XVSIG_PIX_I420, XVSIG_PIX_RGBP16}) {
            GuardedFrame a(320, 180, format), b(w, h, format), wanted(w, h, format);
            const auto picture = [&](int c, double x, double y) { return sceneIn(format, c, x, y); };
            fill(a, picture), fill(wanted, picture);
            for (const Params &params : choices(library, "video", operation, {"filter", "method"})) {
                if (!params.empty() && format != XVSIG_PIX_RGBA)
                    continue;
                xvsig::Filter filter(operation, library, params);
                filter.process(a, b);
                const Difference d = difference(b, wanted);
                const bool coarse = !params.empty() && (params[0].second == "point" || params[0].second == "nearest" || params[0].second == "box" || params[0].second == "average" || params[0].second == "area");
                check(d.mean < (coarse ? 0.015 : 0.008) && d.highest < 0.09 && b.intact(), "%s to %dx%d in %s: mean %.4f highest %.4f", titleOf(library, params).c_str(), w, h, facts(format).name, d.mean, d.highest);
            }
        }
    }
}

static void testConvert(const std::string &library)
{
    // The same picture in other formats and colour spaces; zimg is tested on its own in test_video
    GuardedFrame rgb(320, 180, XVSIG_PIX_RGBA), yuv(320, 180, XVSIG_PIX_I420), back(320, 180, XVSIG_PIX_RGBA);
    rgb.frame.color = {0, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0};
    yuv.frame.color = {XVSIG_MATRIX_BT709, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0};
    back.frame.color = rgb.frame.color;
    fill(rgb, [](int c, double x, double y) { return 0.5 + (scene(c, x * 0.5, y * 0.5) - 0.5) * 0.7; });
    xvsig::Filter there("convert", library), here("convert", library == "webp" ? "zimg" : library);
    there.process(rgb, yuv);
    here.process(yuv, back);
    const Difference d = difference(rgb, back);
    check(d.mean < 0.006 && yuv.intact(), "%s: RGB to YUV and back: mean %.4f", library.c_str(), d.mean);
    check(std::abs(get(yuv, 0, 5, 5) - (16 + 219 * (0.2126 * get(rgb, 0, 5, 5) + 0.7152 * get(rgb, 1, 5, 5) + 0.0722 * get(rgb, 2, 5, 5)) / 255)) < 2.5, "%s: Y is %g", library.c_str(), get(yuv, 0, 5, 5));
}

// The chain of shaders in hdr-toys.conf
static void testHdrToys()
{
    const std::string base = "hdr-toys/";
    std::string shaders;
    for (const char *name : {"utils/clip_both.glsl", "transfer-function/pq_inv.glsl", "tone-mapping/bt2446a.glsl", "gamut-mapping/bottosson.glsl", "transfer-function/bt1886.glsl"})
        shaders += (shaders.empty() ? "" : ";") + base + name;
    GuardedFrame hdr(320, 180, XVSIG_PIX_P010), sdr(320, 180, XVSIG_PIX_RGBA);
    hdr.frame.color = {XVSIG_MATRIX_BT2020, XVSIG_TRANSFER_PQ, XVSIG_PRIMARIES_BT2020, XVSIG_RANGE_LIMITED, 0};
    hdr.frame.max_cll = 1000;
    sdr.frame.color = {0, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0};
    fill(hdr, [](int c, double x, double) { return c ? 512 / 1023.0 : (64 + 876 * (0.02 + 0.73 * x)) / 1023; });
    xvsig::Filter filter("tonemap", "libplacebo", {{"shader", shaders}, {"shader_colors", "1"}});
    filter.process(hdr, sdr);
    const double dark = get(sdr, 1, 60, 90), middle = get(sdr, 1, 200, 90), high = get(sdr, 1, 316, 90);
    check(dark < 60 && middle > dark + 30 && high > 200 && std::abs(get(sdr, 0, 200, 90) - middle) < 5, "HDR Toys: %g %g %g", dark, middle, high);
}

static void testTonemap(const std::string &library)
{
    if (library == "libplacebo")
        testHdrToys();
    GuardedFrame hdr(320, 180, XVSIG_PIX_RGBA16), sdr(320, 180, XVSIG_PIX_RGBA);
    hdr.frame.color = {0, XVSIG_TRANSFER_PQ, XVSIG_PRIMARIES_BT2020, 0, 0};
    hdr.frame.max_cll = 1000;
    sdr.frame.color = {0, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0};
    fill(hdr, [](int, double x, double) { return 0.02 + 0.73 * x; }); // gray up to 1000 cd/m2
    for (const Params &params : choices(library, "video", "tonemap", {"curve"})) {
    const std::string title = titleOf(library, params);
    xvsig::Filter filter("tonemap", library, params);
    filter.process(hdr, sdr);
    double last = -1;
    for (int x = 4; x < 316; x += 12) {
        const double r = get(sdr, 0, x, 90), g = get(sdr, 1, x, 90), b = get(sdr, 2, x, 90);
        check(std::abs(r - g) <= 4 && std::abs(b - g) <= 4, "%s: gray became %g %g %g", title.c_str(), r, g, b);
        check(g >= last - 1.5, "%s: gets darker at %d: %g after %g", title.c_str(), x, g, last);
        last = g;
    }
    const double dark = get(sdr, 1, 60, 90), high = get(sdr, 1, 318, 90);
    const bool flat = title.find("durand") != std::string::npos; // brings everything close together
    check(dark < (flat ? 200 : 90) && high > 150 && high > dark + 30 && sdr.intact(), "%s: dark %g, bright %g", title.c_str(), dark, high);

    // A picture with colours is neither black nor white afterwards
    GuardedFrame colours(320, 180, XVSIG_PIX_RGBA16);
    colours.frame.color = hdr.frame.color;
    fill(colours, [](int c, double x, double y) { return 0.15 + 0.6 * scene(c, x, y); });
    xvsig::Filter other("tonemap", library, params);
    other.process(colours, sdr);
    double mean = 0;
    for (int y = 0; y < 180; ++y) {
        for (int x = 0; x < 320; ++x)
            mean += get(sdr, 1, x, y) / (320 * 180);
    }
    check(mean > 50 && mean < 225, "%s: mean of the picture %.1f", title.c_str(), mean);
    }
}

static void testFilter(const std::string &library, const std::string &operation)
{
    GuardedFrame clean(320, 180, XVSIG_PIX_RGBA), a(320, 180, XVSIG_PIX_RGBA), b(320, 180, XVSIG_PIX_RGBA), nv12(320, 180, XVSIG_PIX_NV12), out(320, 180, XVSIG_PIX_NV12);
    const auto detail = [](int c, double x, double y) { return scene(c, x, y) + (int(x * 40) + int(y * 22) & 1 ? 0.06 : -0.06); };
    fill(clean, operation == "denoise" ? std::function<double(int, double, double)>(scene) : detail);
    std::mt19937 random(3);
    std::normal_distribution<double> grain(0, 0.03);
    fill(a, [&](int c, double x, double y) { return operation == "denoise" ? scene(c, x, y) + grain(random) : detail(c, x, y); });
    for (const Params &params : choices(library, "video", operation, {"method"})) {
        const std::string title = titleOf(library, params);
        xvsig::Filter filter(operation, library, params);
        // Filters that look at several pictures get new noise in each of them
        const bool temporal = title.find("temporal") != std::string::npos;
        for (int i = 0; i < (temporal ? 16 : 1) || (i < 20 && filter.tryProcess(a, b) == XVSIG_AGAIN); ++i) {
            if (temporal)
                fill(a, [&](int c, double x, double y) { return scene(c, x, y) + grain(random); });
            filter.tryProcess(a, b);
        }
        check(b.intact(), "%s: wrote outside", title.c_str());
        if (operation == "denoise") {
            const double before = noiseOf(a, clean), after = noiseOf(b, clean);
            check(after < before * 0.85, "%s: noise %.4f after %.4f", title.c_str(), after, before);
        } else {
            const double before = contrastOf(a), after = contrastOf(b), change = difference(a, b).mean;
            if (operation == "sharpen")
                check(after > before * 1.03 && change < 0.1, "%s: contrast %.4f after %.4f, change %.3f", title.c_str(), after, before, change);
            else
                check(after < before * 0.95 && change < 0.1, "%s: contrast %.4f after %.4f, change %.3f", title.c_str(), after, before, change);
            // The picture as a whole stays where it is
            double sumA = 0, sumB = 0;
            for (int y = 0; y < 180; ++y) {
                for (int x = 0; x < 320; ++x)
                    sumA += get(a, 1, x, y), sumB += get(b, 1, x, y);
            }
            check(std::abs(sumA - sumB) / (320 * 180) < 2.5, "%s: brightness changed by %.2f", title.c_str(), (sumB - sumA) / (320 * 180));
        }
    }
    // The same with the format of a decoder
    fill(nv12, [](int c, double x, double y) { return c ? 0.5 : scene(0, x, y); });
    xvsig::Filter video(operation, library);
    video.tryProcess(nv12, out);
    check(out.intact(), "%s: wrote outside of NV12", library.c_str());
}

static void testDeband(const std::string &library)
{
    // A soft slope that was rounded to a few steps
    GuardedFrame a(320, 180, XVSIG_PIX_RGBA), b(320, 180, XVSIG_PIX_RGBA16);
    fill(a, [](int, double x, double) { return std::floor((0.3 + 0.1 * x) * 64) / 64 * 1.0; });
    xvsig::Filter filter("deband", library, {{"strength", "1"}});
    filter.process(a, b);
    double before = 0, after = 0;
    for (int x = 20; x < 300; ++x) {
        const double wanted = 0.3 + 0.1 * (x + 0.5) / 320 - 1 / 128.0;
        double mean = 0;
        for (int y = 40; y < 140; ++y)
            mean += get(b, 1, x, y) / 65535 / 100;
        before += std::pow(get(a, 1, x, 90) / 255 - wanted, 2), after += std::pow(mean - wanted, 2);
    }
    check(after < before * 0.9, "%s: distance from the slope %.5f after %.5f", library.c_str(), std::sqrt(after / 280), std::sqrt(before / 280));
}

// Diagonal stripes with sharp edges, as a camera would see them: rows at a wrong place stand out
static double stripes(double x, double y)
{
    const double at = std::fmod(x * 320 + y * 180 * 0.6 + 1000, 40);
    return 0.2 + 0.6 * std::min(std::max(std::min(at, 40 - at) - 9.5, 0.0), 1.0);
}

static void testDeinterlace(const std::string &library)
{
    for (const Params &params : choices(library, "video", "deinterlace", {"method", "field"})) { // nothing moves
        GuardedFrame still(320, 180, XVSIG_PIX_I420), result(320, 180, XVSIG_PIX_I420);
        fill(still, [](int c, double x, double y) { return c ? 0.5 : stripes(x, y); });
        xvsig::Filter filter("deinterlace", library, params);
        for (int i = 0; i < 6; ++i)
            filter.tryProcess(still, result);
        check(difference(still, result).mean < 0.012, "%s: a still picture changed by %.4f", titleOf(library, params).c_str(), difference(still, result).mean);
    }
    // A bar that moves; every second row is from half a picture later
    const auto bar = [](double t) { return [t](int c, double x, double) { return c && false ? 0.5 : std::abs(x - 0.2 - t * 0.05) < 0.08 ? 0.9 : 0.2; }; };
    const auto woven = [&](const XvSigFrame &f, int i) {
        for (int c = 0; c < 3; ++c) {
            for (int y = 0; y < f.height; ++y) {
                for (int x = 0; x < f.width; ++x)
                    put(f, c, x, y, bar(i + (y % 2) * 0.5)(0, (x + 0.5) / f.width, 0) * 255);
            }
        }
    };
    const auto comb = [](const XvSigFrame &f) {
        double sum = 0;
        for (int y = 40; y < 140; ++y) {
            for (int x = 0; x < f.width; ++x)
                sum += std::abs(get(f, 1, x, y - 1) + get(f, 1, x, y + 1) - 2 * get(f, 1, x, y));
        }
        return sum / (100 * f.width);
    };
    for (Params params : choices(library, "video", "deinterlace", {"method"})) {
    const std::string title = titleOf(library, params);
    params.emplace_back("field", "top");
    xvsig::Filter filter("deinterlace", library, params);
    int count = 0;
    double before = 0, after = 0;
    GuardedFrame a(320, 180, XVSIG_PIX_RGB24), b(320, 180, XVSIG_PIX_RGB24);
    for (int i = 0; i < 8; ++i) {
        woven(a, i);
        before = comb(a);
        for (XvSigResult r = filter.tryProcess(a, b); r == XVSIG_OK; r = filter.next(b))
            after = comb(b), ++count;
    }
    filter.end();
    while (filter.next(b) == XVSIG_OK)
        ++count;
    check(count == 8, "%s: %d pictures instead of 8", title.c_str(), count);
    check(after < before * 0.25 && b.intact(), "%s: combing %.2f after %.2f", title.c_str(), after, before);
    }
}

static void testStabilize(const std::string &library)
{
    std::mt19937 random(12);
    const auto texture = [](double x, double y) { return 0.5 + 0.2 * std::sin(x * 0.21) * std::cos(y * 0.17) + 0.15 * std::sin(x * 0.05 + y * 0.09) + 0.1 * ((int(x / 23) + int(y / 19)) & 1); };
    xvsig::Filter filter("stabilize", library, {{"strength", "0.3"}});
    GuardedFrame a(320, 240, XVSIG_PIX_I420), b(320, 240, XVSIG_PIX_I420), lastA(320, 240, XVSIG_PIX_I420), lastB(320, 240, XVSIG_PIX_I420);
    double shakeA = 0, shakeB = 0;
    int count = 0;
    for (int i = 0; i < 30; ++i) {
        const double dx = double(random() % 7) - 3, dy = double(random() % 7) - 3;
        fill(a, [&](int c, double x, double y) { return c ? 0.5 : texture(x * 320 + dx + 50, y * 240 + dy + 50); });
        if (filter.tryProcess(a, b) == XVSIG_OK && i > 12) {
            const auto middle = [](const XvSigFrame &f, const XvSigFrame &g) {
                double sum = 0;
                for (int y = 60; y < 180; ++y) {
                    for (int x = 80; x < 240; ++x)
                        sum += std::abs(get(f, 0, x, y) - get(g, 0, x, y));
                }
                return sum;
            };
            shakeA += middle(a, lastA), shakeB += middle(b, lastB), ++count;
        }
        std::swap(a, lastA), std::swap(b, lastB);
    }
    check(count > 10 && shakeB < shakeA * 0.75, "%s: movement %.0f after %.0f in %d pictures", library.c_str(), shakeB, shakeA, count);
}

static void testUpscale(const std::string &library)
{
    Params params;
    if (library == "onnxruntime")
        return; // needs a model of the user; test_libraries runs the same code with "denoise"
    GuardedFrame a(128, 80, XVSIG_PIX_RGB24), b(256, 160, XVSIG_PIX_RGB24), wanted(256, 160, XVSIG_PIX_RGB24);
    const auto picture = [](int c, double x, double y) { return 0.5 + (scene(0, x, y) - 0.5) * 0.8 + 0.1 * (scene(c, x, y) - 0.5); };
    fill(a, picture), fill(wanted, picture);
    xvsig::Filter filter("upscale", library, params);
    filter.process(a, b);
    const Difference d = difference(b, wanted);
    check(d.mean < 0.02 && b.intact(), "%s: mean %.4f", library.c_str(), d.mean);
    GuardedFrame small(160, 90, XVSIG_PIX_RGB24), large(320, 180, XVSIG_PIX_RGB24), original(320, 180, XVSIG_PIX_RGB24), simple(320, 180, XVSIG_PIX_RGB24);
    fill(original, [](int, double x, double y) { return stripes(x, y); });
    xvsig::Filter("resize", "zimg").process(original, small);
    xvsig::Filter("resize", "zimg").process(small, simple);
    xvsig::Filter edges("upscale", library, params);
    edges.process(small, large);
    check(difference(large, original).mean < difference(simple, original).mean * 1.1, "%s: edges are off by %.4f, bicubic by %.4f", library.c_str(), difference(large, original).mean, difference(simple, original).mean);
    if (library == "libplacebo") {
        for (const char *shader : {"Anime4K_Upscale_CNN_x2_M.glsl", "NVScaler.glsl"}) {
            xvsig::Filter other("upscale", library, {{"shader", shader}});
            other.process(a, b);
            check(difference(b, wanted).mean < 0.02, "%s: mean %.4f", shader, difference(b, wanted).mean);
        }
        GuardedFrame plain(256, 160, XVSIG_PIX_RGB24);
        xvsig::Filter("resize", library).process(a, plain);
        check(difference(b, plain).mean > 0.0002, "the shaders have no effect");
    }
}

static void testInterpolate(const std::string &library)
{
    // A soft spot that moves 16 pixels in each picture
    const auto spot = [](double at) { return [at](int, double x, double y) { return 0.15 + 0.7 * std::exp(-(std::pow(x * 320 - at, 2) + std::pow(y * 192 - 96, 2)) / 500); }; };
    const auto position = [](const XvSigFrame &f) {
        double sum = 0, weight = 0;
        for (int x = 0; x < f.width; ++x) {
            const double v = std::max(get(f, 1, x, 96) - 60, 0.0);
            sum += v * x, weight += v;
        }
        return sum / weight;
    };
    xvsig::Filter filter("interpolate", library);
    GuardedFrame a(320, 192, XVSIG_PIX_RGB24), b(320, 192, XVSIG_PIX_RGB24);
    std::vector<double> positions;
    for (int i = 0; i < 6; ++i) {
        fill(a, spot(80 + 16 * i));
        for (XvSigResult r = filter.tryProcess(a, b); r == XVSIG_OK; r = filter.next(b))
            positions.push_back(position(b));
    }
    filter.end();
    while (filter.next(b) == XVSIG_OK)
        positions.push_back(position(b));
    check(positions.size() >= 9 && positions.size() <= 12, "%s: %zu pictures from 6", library.c_str(), positions.size());
    double worst = 0; // steps of 8 pixels, one after the other
    for (size_t i = 2; i + 2 < positions.size(); ++i)
        worst = std::max(worst, std::abs(positions[i] - positions[i - 1] - 8));
    check(worst < 4, "%s: a step is wrong by %.1f pixels", library.c_str(), worst);
}

static void testLut(const std::string &library)
{
    const std::string file = "test_libraries.cube";
    std::ofstream cube(file);
    cube << "LUT_3D_SIZE 9\n"; // inverts red
    for (int i = 0; i < 9 * 9 * 9; ++i)
        cube << 1 - (i % 9) / 8.0 << " " << (i / 9 % 9) / 8.0 << " " << (i / 81) / 8.0 << "\n";
    cube.close();
    GuardedFrame a(100, 60, XVSIG_PIX_RGBA), b(100, 60, XVSIG_PIX_RGBA), wanted(100, 60, XVSIG_PIX_RGBA);
    fill(a, scene), fill(wanted, [](int c, double x, double y) { return c ? scene(c, x, y) : 1 - scene(c, x, y); });
    xvsig::Filter filter("lut", library, {{"file", file}});
    filter.process(a, b);
    check(difference(b, wanted).highest < 0.012 && b.intact(), "%s: %.4f", library.c_str(), difference(b, wanted).highest);
    std::remove(file.c_str());
}

static void testColor(const std::string &library)
{
    const Params params = library == "opencolorio" ? Params{{"from", "sRGB - Texture"}, {"to", "ACEScg"}} : Params{{"from", "srgb"}, {"to", "p3"}};
    const Params reverse = {{"from", params[1].second}, {"to", params[0].second}};
    GuardedFrame a(100, 60, XVSIG_PIX_RGBAF32), b(100, 60, XVSIG_PIX_RGBAF32), back(100, 60, XVSIG_PIX_RGBAF32);
    fill(a, scene);
    xvsig::Filter there("color", library, params), here("color", library, reverse);
    there.process(a, b);
    here.process(b, back);
    check(difference(a, b).highest > 0.01, "%s: nothing changed", library.c_str());
    check(difference(a, back).highest < 0.01, "%s: there and back: %.4f", library.c_str(), difference(a, back).highest);
}

static void testCompare(const std::string &library)
{
    GuardedFrame a(320, 192, XVSIG_PIX_I420), good(320, 192, XVSIG_PIX_I420), bad(320, 192, XVSIG_PIX_I420);
    fill(a, scene), fill(good, scene);
    std::mt19937 random(4);
    std::normal_distribution<double> grain(0, 0.08);
    fill(bad, [&](int c, double x, double y) { return scene(c, x, y) + grain(random); });
    const std::string name = library == "vmaf" || library == "ssimulacra2" ? library : "psnr_y";
    double values[2];
    for (int i = 0; i < 2; ++i) {
        xvsig::Filter filter("compare", library);
        for (int k = 0; k < 3; ++k)
            filter.compare(i ? bad : good, a);
        filter.end();
        values[i] = filter.value(name.c_str());
    }
    check(values[0] > 90 && values[1] < 82, "%s: %s of identical pictures %.1f, of bad ones %.1f", library.c_str(), name.c_str(), values[0], values[1]);
}

static void testEffect(const std::string &library)
{
    Params params;
    if (library == "ffmpeg")
        params = {{"name", "hue"}, {"args", "s=0"}};
    if (library == "libplacebo")
        params = {{"shader", "NVSharpen.glsl"}};
    if (library == "onnxruntime")
        return;
    GuardedFrame a(320, 180, XVSIG_PIX_RGBA), b(320, 180, XVSIG_PIX_RGBA);
    fill(a, [](int c, double x, double y) { return scene(c, x, y) + ((int(x * 40) + int(y * 22)) & 1 ? 0.06 : -0.06); });
    if (library == "leptonica") // a page with lines of text, 4 degrees askew
        fill(a, [](int, double x, double y) { return std::fmod(y * 180 + x * 320 * 0.07 + 400, 16) < 5 && std::fmod(x * 320, 11) < 8 ? 0.05 : 0.93 + 0.02 * std::sin(x * 900 + y * 700); });
    for (const Params &choice : choices(library, "video", "effect", {"name"})) {
        xvsig::Filter filter("effect", library, choice.empty() ? params : choice);
        filter.process(a, b);
        check(difference(a, b).mean > 0.0002 && b.intact(), "%s: changed by %.5f", titleOf(library, choice).c_str(), difference(a, b).mean);
    }
    if (library == "ffmpeg")
        check(std::abs(get(b, 0, 50, 50) - get(b, 2, 50, 50)) < 3, "without colour: %g %g", get(b, 0, 50, 50), get(b, 2, 50, 50));
}

static void testGraph(const std::string &library)
{
    // Mirrored: easy to check, and every library can do it
    const std::string graph = library == "gstreamer" ? "videoflip method=horizontal-flip" : "hflip";
    GuardedFrame a(320, 180, XVSIG_PIX_I420), b(320, 180, XVSIG_PIX_I420);
    xvsig::Filter filter("graph", library, {{"graph", graph}});
    int count = 0;
    for (int i = 0; i < 5; ++i) {
        fill(a, [&](int c, double x, double) { return c ? 0.5 : 0.2 + 0.5 * x + 0.02 * i; });
        for (XvSigResult r = filter.tryProcess(a, b); r == XVSIG_OK; r = filter.next(b), ++count)
            near(get(b, 0, 20, 90), 255 * (0.2 + 0.5 * (1 - 20.5 / 320) + 0.02 * count), 2.5, "mirrored");
    }
    filter.end();
    while (filter.next(b) == XVSIG_OK)
        ++count;
    check(count == 5, "%s: %d pictures instead of 5", library.c_str(), count);
}

// ---- files -----------------------------------------------------------------------------------

static void testDecode(const std::string &library)
{
    const std::string type = library == "ultrahdr" ? "ultrahdr" : library == "webp" ? "webp" : "png";
    GuardedFrame a(160, 90, library == "ultrahdr" ? XVSIG_PIX_RGB10A2 : XVSIG_PIX_RGBA);
    if (library == "ultrahdr")
        a.frame.color = {0, XVSIG_TRANSFER_PQ, XVSIG_PRIMARIES_BT2020, 0, 0};
    fill(a, [&](int c, double x, double y) { return library == "ultrahdr" ? 0.35 + (scene(0, x, y) - 0.5) * 0.7 + (scene(c, x, y) - 0.5) * 0.05 : scene(c, x, y); });
    const std::vector<uint8_t> file = xvsig::encode(a, type, library == "ultrahdr" ? "ultrahdr" : library == "webp" ? "webp" : "stb", library == "webp" ? Params{{"lossless", "1"}} : Params{});
    const xvsig::Frame b = xvsig::decode(file, library);
    check(b->width == 160 && b->height == 90, "%s: %dx%d", library.c_str(), b->width, b->height);
    const Difference d = difference(a, b);
    check(d.highest < (library == "ultrahdr" ? 0.12 : 0.001) && d.mean < 0.015, "%s: mean %.4f highest %.4f", library.c_str(), d.mean, d.highest);
    if (library == "ultrahdr")
        check(b->color.transfer == XVSIG_TRANSFER_PQ, "%s: transfer %d", library.c_str(), b->color.transfer);
    for (const std::vector<uint8_t> &bad : {std::vector<uint8_t>(100, 7), std::vector<uint8_t>(file.begin(), file.begin() + 40)}) {
        bool refused = false;
        try {
            xvsig::decode(bad, library);
        } catch (const xvsig::Error &) {
            refused = true;
        }
        check(refused, "%s accepted a damaged file", library.c_str());
    }
}

static void testEncode(const std::string &library)
{
    const std::map<std::string, std::vector<std::string>> types = {{"stb", {"png", "jpg", "bmp", "tga"}}, {"webp", {"webp"}}, {"vips", {"png", "jpg", "webp"}}, {"openimageio", {"png", "jpg", "tif", "exr", "webp"}},
                                                                 {"imagemagick", {"png", "jpg", "bmp", "tif", "webp", "tga"}}};
    if (library == "ultrahdr")
        return; // see testDecode()
    for (const std::string &type : types.at(library)) {
        GuardedFrame a(160, 90, XVSIG_PIX_RGB24);
        fill(a, [&](int c, double x, double y) { return scene(c, x, y); });
        const std::vector<uint8_t> file = xvsig::encode(a, type, library, {});
        const xvsig::Frame b = xvsig::decode(file, "", XVSIG_PIX_RGB24);
        const Difference d = difference(a, b);
        check(d.mean < 0.012, "%s %s: mean %.4f", library.c_str(), type.c_str(), d.mean);
    }
}

// ---- sound -----------------------------------------------------------------------------------

static const int rate = 48000;

static std::vector<float> apply(xvsig::Filter &filter, const std::vector<float> &in, int channels, int piece = 1000, const std::vector<float> *reference = nullptr, int inRate = rate, int outRate = rate)
{
    const XvSigAudioFormat format = {XVSIG_SAMPLE_F32, inRate, channels}, result = {XVSIG_SAMPLE_F32, outRate, channels};
    filter.setOutput(result);
    const int frames = int(in.size()) / channels;
    std::vector<float> out;
    for (int i = 0; i < frames; i += piece) {
        const int n = std::min(piece, frames - i);
        const void *data = in.data() + i * channels, *ref = reference ? reference->data() + i * channels : nullptr;
        filter.audio(format, &data, n, reference ? &ref : nullptr);
        const std::vector<float> part = filter.read(channels);
        out.insert(out.end(), part.begin(), part.end());
    }
    filter.end();
    const std::vector<float> part = filter.read(channels);
    out.insert(out.end(), part.begin(), part.end());
    return out;
}

static std::vector<float> sine(double frequency, int sampleRate, double seconds, int channels, double amplitude)
{
    std::vector<float> s;
    for (int i = 0; i < int(sampleRate * seconds); ++i)
        s.insert(s.end(), size_t(channels), float(amplitude * std::sin(2 * pi * frequency * i / sampleRate)));
    return s;
}

// Level of a frequency and of everything else in the middle of a signal, in dB
static std::pair<double, double> toneIn(const std::vector<float> &s, int channels, double frequency, double sampleRate)
{
    const size_t n = s.size() / size_t(channels), from = n / 4, to = n * 3 / 4;
    double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0, rest = 0;
    for (size_t i = from; i < to; ++i) {
        const double a = std::sin(2 * pi * frequency * double(i) / sampleRate), b = std::cos(2 * pi * frequency * double(i) / sampleRate), x = s[i * size_t(channels)];
        ss += a * a, cc += b * b, sc += a * b, xs += x * a, xc += x * b;
    }
    const double det = ss * cc - sc * sc, p = (xs * cc - xc * sc) / det, q = (xc * ss - xs * sc) / det;
    for (size_t i = from; i < to; ++i) {
        const double e = s[i * size_t(channels)] - p * std::sin(2 * pi * frequency * double(i) / sampleRate) - q * std::cos(2 * pi * frequency * double(i) / sampleRate);
        rest += e * e;
    }
    return {10 * std::log10(p * p + q * q + 1e-20), 10 * std::log10(2 * rest / double(to - from) + 1e-20)};
}

static double levelOf(const std::vector<float> &s, double from = 0.25, double to = 0.75)
{
    double sum = 0;
    const size_t a = size_t(double(s.size()) * from), b = size_t(double(s.size()) * to);
    for (size_t i = a; i < b; ++i)
        sum += double(s[i]) * s[i];
    return 10 * std::log10(2 * sum / double(b - a) + 1e-20);
}

static double pitchOf(const std::vector<float> &s, int channels, int sampleRate)
{
    const size_t n = s.size() / size_t(channels), from = n / 3, to = n * 2 / 3;
    double crossings = 0;
    for (size_t i = from + 1; i < to; ++i)
        crossings += (s[i * size_t(channels)] >= 0) != (s[(i - 1) * size_t(channels)] >= 0);
    return crossings / 2 / (double(to - from) / sampleRate);
}

static void testResample(const std::string &library)
{
    for (auto [from, to] : std::vector<std::pair<int, int>>{{44100, 48000}, {48000, 16000}, {16000, 48000}}) {
        for (const Params &params : choices(library, "audio", "resample", {"quality"})) {
        const std::string title = titleOf(library, params), quality = params.empty() ? "" : params[0].second;
        xvsig::Filter filter("resample", library, params);
        const std::vector<float> in = sine(1000, from, 1, 2, 0.5), out = apply(filter, in, 2, 777, nullptr, from, to);
        const auto [level, rest] = toneIn(out, 2, 1000, to);
        const double wanted = library == "miniaudio" || quality == "linear" || quality == "quick" || quality == "draft" || quality == "low" ? -28 : -70;
        check(std::abs(double(out.size()) / 2 - to) <= to * 0.004 + 4, "%s %d -> %d: %zu frames", title.c_str(), from, to, out.size() / 2);
        check(std::abs(level + 6.02) < (wanted > -40 ? 0.5 : 0.15) && rest < wanted, "%s %d -> %d: level %.2f dB, rest %.1f dB", title.c_str(), from, to, level, rest);
        }
    }
}

static void testStretch(const std::string &library)
{
    for (double speed : {0.8, 1.5}) {
        for (double pitch : {0.0, 4.0}) {
            if (library == "ffmpeg" && pitch != 0)
                continue; // changes only the speed
            Params params = {{"speed", std::to_string(speed)}};
            if (pitch != 0)
                params.emplace_back("pitch", std::to_string(pitch));
            xvsig::Filter filter("stretch", library, params);
            const std::vector<float> out = apply(filter, sine(440, rate, 3, 2, 0.5), 2);
            check(std::abs(double(out.size()) / 2 - rate * 3 / speed) < rate * 0.06, "%s speed %g: %zu frames", library.c_str(), speed, out.size() / 2);
            near(pitchOf(out, 2, rate), 440 * std::pow(2, pitch / 12), 7, (library + ": pitch").c_str());
            near(levelOf(out), -6, 2, (library + ": level").c_str());
        }
    }
}

// Something like a voice: harmonics with changing pitch and loudness, and pauses
static std::vector<float> voice(double seconds)
{
    std::vector<float> s;
    double phase = 0;
    for (int i = 0; i < int(rate * seconds); ++i) {
        const double t = double(i) / rate, syllable = std::max(0.0, std::sin(2 * pi * 2.7 * t)) * (std::fmod(t, 1.6) < 1.2);
        phase += 2 * pi * (130 + 25 * std::sin(2 * pi * 0.7 * t)) / rate;
        double v = 0;
        for (int k = 1; k < 24; ++k)
            v += std::sin(k * phase) * std::exp(-std::pow((k * 130 - (500 + 300 * std::sin(2 * pi * 1.1 * t))) / 500, 2)) + 0.3 * std::sin(k * phase) * std::exp(-std::pow((k * 130 - 1800) / 500.0, 2));
        s.push_back(float(0.12 * v * syllable));
    }
    return s;
}

static void testAudioDenoise(const std::string &library)
{
    std::mt19937 random(6);
    std::normal_distribution<float> hiss(0, 0.012f);
    std::vector<float> noise;
    for (int i = 0; i < rate * 5; ++i)
        noise.push_back(hiss(random));
    xvsig::Filter filter("denoise", library);
    const std::vector<float> quiet = apply(filter, noise, 1);
    check(levelOf(quiet, 0.5, 0.95) < levelOf(noise, 0.5, 0.95) - 5, "%s: noise %.1f dB after %.1f dB", library.c_str(), levelOf(quiet, 0.5, 0.95), levelOf(noise, 0.5, 0.95));
    // The voice has to survive
    std::vector<float> speech = voice(5), mixed = speech;
    for (size_t i = 0; i < mixed.size(); ++i)
        mixed[i] += noise[i] * 0.3f;
    xvsig::Filter again("denoise", library);
    const std::vector<float> cleaned = apply(again, mixed, 1);
    check(levelOf(cleaned, 0.4, 0.95) > levelOf(speech, 0.4, 0.95) - 9, "%s: voice %.1f dB after %.1f dB", library.c_str(), levelOf(cleaned, 0.4, 0.95), levelOf(speech, 0.4, 0.95));
}

static void testVoice(const std::string &library)
{
    // The microphone hears only the loudspeaker, 5 ms later
    const std::vector<float> far = voice(6);
    std::vector<float> microphone(far.size());
    for (size_t i = 240; i < far.size(); ++i)
        microphone[i] = far[i - 240] * 0.5f;
    xvsig::Filter filter("voice", library);
    const std::vector<float> out = apply(filter, microphone, 1, 480, &far);
    check(levelOf(out, 0.6, 0.98) < levelOf(microphone, 0.6, 0.98) - 12, "%s: echo %.1f dB after %.1f dB", library.c_str(), levelOf(out, 0.6, 0.98), levelOf(microphone, 0.6, 0.98));
}

static void testAudioEffect(const std::string &library)
{
    Params params;
    if (library == "ffmpeg")
        params = {{"name", "highpass"}, {"args", "f=3000"}};
    if (library == "miniaudio")
        params = {{"name", "highpass"}, {"frequency", "3000"}};
    const std::vector<float> in = sine(300, rate, 2, 2, 0.5);
    for (const Params &choice : choices(library, "audio", "effect", {"name"})) {
        if (choice.empty() || choice[0].second == "pitch")
            continue; // no change in pitch without another parameter
        xvsig::Filter one("effect", library, choice);
        const std::vector<float> made = apply(one, in, 2);
        double moved = 0;
        for (size_t i = 0; i < std::min(in.size(), made.size()); ++i)
            moved += std::abs(in[i] - made[i]) / double(in.size());
        check(made.size() == in.size() && (moved > 0.0003 || choice[0].second == "gate") && moved < 1, "%s: %zu samples, changed by %.5f", titleOf(library, choice).c_str(), made.size(), moved);
    }
    xvsig::Filter filter("effect", library, params);
    const std::vector<float> out = apply(filter, in, 2);
    check(std::abs(double(out.size()) - double(in.size())) < rate * 0.05, "%s: %zu samples", library.c_str(), out.size());
    double change = 0;
    for (size_t i = 0; i < std::min(in.size(), out.size()); ++i)
        change += std::abs(in[i] - out[i]) / double(in.size());
    check(change > 0.005 && change < 1, "%s: changed by %.4f", library.c_str(), change);
    if (!params.empty())
        check(levelOf(out) < -25, "%s: 300 Hz passes a high pass at 3000 Hz with %.1f dB", library.c_str(), levelOf(out));
}

static void testAudioGraph(const std::string &library)
{
    xvsig::Filter filter("graph", library, {{"graph", library == "gstreamer" ? "volume volume=0.5" : library == "faust" ? "import(\"stdfaust.lib\"); process = *(0.5), *(0.5) : _, _;" : "volume=0.5"}});
    const std::vector<float> out = apply(filter, sine(440, rate, 2, 2, 0.5), 2);
    near(levelOf(out), -12.04, 0.1, (library + ": half the volume").c_str());
    check(std::abs(double(out.size()) / 2 - rate * 2) < 10, "%s: %zu frames", library.c_str(), out.size() / 2);
}

static void testAnalyze(const std::string &library)
{
    xvsig::Filter filter("analyze", library);
    if (library == "libebur128") {
        apply(filter, sine(1000, rate, 5, 2, std::pow(10, -23 / 20.0)), 2);
        near(filter.value("loudness"), -23, 0.1, "loudness");
        return;
    }
    apply(filter, sine(220, rate, 3, 1, 0.5), 1);
    near(filter.value("pitch"), 220, 3, (library + ": pitch").c_str());
    if (library != "aubio")
        return;
    std::vector<float> beats; // 120 in a minute
    for (int i = 0; i < rate * 12; ++i)
        beats.push_back(float(std::exp(-(i % (rate / 2)) / 1500.0) * std::sin(2 * pi * 90 * (i % (rate / 2)) / rate)));
    xvsig::Filter tempo("analyze", library);
    apply(tempo, beats, 1);
    near(tempo.value("tempo"), 120, 4, "tempo");
}

static void testFft(const std::string &library)
{
    std::mt19937 random(8);
    for (int n : {64, 480, 1024}) {
        std::vector<float> s, spectrum(size_t(n) + 2), wanted(size_t(n) + 2), back(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
            s.push_back(float(random() / 2147483648.0 - 1));
        for (int k = 0; k <= n / 2; ++k) {
            double re = 0, im = 0;
            for (int i = 0; i < n; ++i)
                re += s[size_t(i)] * std::cos(2 * pi * double(i) * k / n), im -= s[size_t(i)] * std::sin(2 * pi * double(i) * k / n);
            wanted[size_t(k) * 2] = float(re), wanted[size_t(k) * 2 + 1] = float(im);
        }
        xvsig::Fft fft(n, library);
        fft.forward(s.data(), spectrum.data());
        fft.inverse(spectrum.data(), back.data());
        double worst = 0, there = 0;
        for (size_t i = 0; i < spectrum.size(); ++i)
            worst = std::max(worst, double(std::abs(spectrum[i] - wanted[i])));
        for (size_t i = 0; i < s.size(); ++i)
            there = std::max(there, double(std::abs(s[i] - back[i])));
        check(worst < 1e-3 && there < 1e-5, "%s size %d: %g, and back %g", library.c_str(), n, worst, there);
    }
}

// ---- all of them -----------------------------------------------------------------------------

int main(int argc, char **argv)
{
    const std::string onlyKind = argc > 2 ? argv[1] : "", onlyOperation = argc > 2 ? argv[2] : "";
    const std::map<std::string, std::map<std::string, std::function<void(const std::string &)>>> tests = {
        {"video", {{"convert", testConvert}, {"resize", [](const std::string &l) { testResize(l, "resize"); }}, {"tonemap", testTonemap},
                   {"sharpen", [](const std::string &l) { testFilter(l, "sharpen"); }}, {"blur", [](const std::string &l) { testFilter(l, "blur"); }}, {"denoise", [](const std::string &l) { testFilter(l, "denoise"); }},
                   {"deband", testDeband}, {"deinterlace", testDeinterlace}, {"stabilize", testStabilize}, {"upscale", testUpscale}, {"interpolate", testInterpolate},
                   {"lut", testLut}, {"color", testColor}, {"compare", testCompare}, {"effect", testEffect}, {"graph", testGraph}}},
        {"image", {{"decode", testDecode}, {"encode", testEncode}}},
        {"audio", {{"resample", testResample}, {"stretch", testStretch}, {"denoise", testAudioDenoise}, {"voice", testVoice}, {"effect", testAudioEffect}, {"graph", testAudioGraph}, {"analyze", testAnalyze}, {"fft", testFft}}}};
    for (const auto &kind : tests) {
        for (const auto &operation : kind.second) {
            if (!onlyKind.empty() && (kind.first != onlyKind || operation.first != onlyOperation))
                continue;
            const std::string names = xvSigLibrariesFor(kind.first.c_str(), operation.first.c_str());
            for (size_t from = 0; from < names.size();) {
                const size_t to = std::min(names.find(',', from), names.size());
                const std::string library = names.substr(from, to - from);
                const auto start = std::chrono::steady_clock::now();
                const std::string title = kind.first + " " + operation.first + " by " + library;
                run(title.c_str(), [&] { operation.second(library); });
                const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
                if (seconds > 5)
                    std::printf("       took %.1f s\n", seconds);
                from = to + 1;
            }
        }
    }
    // Everything in the catalog has a test
    for (int i = 0; onlyKind.empty() && i < xvSigLibraryCount(); ++i) {
        XvSigLibrary library;
        xvSigLibraryGet(i, &library);
        const std::string operations = library.operations;
        for (size_t from = 0; from < operations.size();) {
            const size_t to = std::min(operations.find(',', from), operations.size());
            const std::string operation = operations.substr(from, to - from);
            bool known = false;
            for (const auto &kind : tests)
                known = known || kind.second.count(operation);
            check(known, "%s %s has no test", library.name, operation.c_str());
            from = to + 1;
        }
    }
    if (!checks) {
        std::printf("no library is present for %s %s\n", onlyKind.c_str(), onlyOperation.c_str());
        return 77; // skipped
    }
    return finish();
}
