// Every pixel format: reading, writing, odd sizes, unaligned and upside down memory
#include "pictures.h"

static const std::vector<std::pair<int, int>> sizes = {{1, 1}, {2, 2}, {7, 5}, {64, 48}, {131, 67}, {853, 130}, {1280, 200}};

static xvsig::Video exactVideo()
{
    xvsig::Video video(4);
    video.options().dither = XVSIG_DITHER_NONE;
    return video;
}

// Formats that contain the same values in another order
static const std::vector<std::vector<int>> families = {
    {XVSIG_PIX_I420, XVSIG_PIX_NV12, XVSIG_PIX_NV21},
    {XVSIG_PIX_I422, XVSIG_PIX_NV16, XVSIG_PIX_YUY2, XVSIG_PIX_UYVY},
    {XVSIG_PIX_I420P10, XVSIG_PIX_P010},
    {XVSIG_PIX_I420P12, XVSIG_PIX_P012},
    {XVSIG_PIX_I420P16, XVSIG_PIX_P016},
    {XVSIG_PIX_I422P10, XVSIG_PIX_P210, XVSIG_PIX_V210},
    {XVSIG_PIX_RGBP, XVSIG_PIX_RGB24, XVSIG_PIX_BGR24, XVSIG_PIX_RGBA, XVSIG_PIX_BGRA},
    {XVSIG_PIX_RGBP10, XVSIG_PIX_RGB10A2},
    {XVSIG_PIX_RGBP16, XVSIG_PIX_RGBA16},
    {XVSIG_PIX_RGBPF32, XVSIG_PIX_RGBAF32, XVSIG_PIX_RGBAF16},
};

int main(int argc, char **argv)
{
    selectGroup(argc, argv);
    run("a copy in the same format is exact", [] {
        xvsig::Video video = exactVideo();
        for (const FormatFacts &f : allFormats()) {
            for (auto [w, h] : sizes) {
                GuardedFrame a(w, h, f.id), b(w, h, f.id);
                fillRandom(a, 1);
                video.process(a, b);
                check(difference(a, b).highest == 0 && b.intact(), "%s %dx%d: highest %g, intact %d", f.name, w, h, difference(a, b).highest, b.intact());
            }
        }
    });

    run("formats with the same content", [] {
        xvsig::Video video = exactVideo();
        for (const std::vector<int> &family : families) {
            for (int from : family) {
                for (int to : family) {
                    for (auto [w, h] : sizes) {
                        GuardedFrame a(w, h, from), b(w, h, to);
                        fillRandom(a, 2);
                        video.process(a, b);
                        check(difference(a, b).highest == 0 && b.intact(), "%s -> %s %dx%d: %g", facts(from).name, facts(to).name, w, h, difference(a, b).highest);
                    }
                }
            }
        }
    });

    run("memory without alignment or upside down", [] {
        xvsig::Video video = exactVideo();
        for (const FormatFacts &f : allFormats()) {
            const size_t unit = f.id == XVSIG_PIX_V210 || f.id == XVSIG_PIX_RGB10A2 || f.id == XVSIG_PIX_RGBAF32 || f.id == XVSIG_PIX_RGBPF32 ? 4 : f.depth == 8 ? 1 : 2;
            GuardedFrame a(131, 67, f.id), wanted(200, 101, f.id);
            fill(a, [](int c, double x, double y) { return 0.5 + 0.4 * std::sin(9 * x + 5 * y + c); });
            video.process(a, wanted);
            for (bool flipped : {false, true}) {
                GuardedFrame odd(131, 67, f.id, unit, unit, flipped), result(200, 101, f.id, unit, 3 * unit, flipped);
                fill(odd, [](int c, double x, double y) { return 0.5 + 0.4 * std::sin(9 * x + 5 * y + c); });
                video.process(odd, result);
                check(difference(wanted, result).highest == 0 && result.intact(), "%s flipped %d: %g", f.name, flipped, difference(wanted, result).highest);
            }
        }
    });

    run("every format to every other one", [] {
        xvsig::Video video = exactVideo();
        for (const FormatFacts &from : allFormats()) {
            for (const FormatFacts &to : allFormats()) {
                GuardedFrame a(98, 70, from.id), b(98, 70, to.id), back(98, 70, from.id);
                // Gray, so that chroma and color formats can be compared
                const bool yuv = !from.rgb && !from.gray;
                a.frame.color.range = b.frame.color.range = back.frame.color.range = XVSIG_RANGE_FULL;
                const double middle = from.depth ? (1 << (from.depth - 1)) / double((1 << from.depth) - 1) : 0.5;
                fill(a, [&](int c, double x, double) { return yuv && c ? middle : 0.1 + 0.8 * x; });
                video.process(a, b);
                video.process(b, back);
                const int depth = std::min(from.depth ? from.depth : 16, to.depth ? to.depth : 11);
                const double highest = difference(a, back).highest;
                check(highest <= 1.6 / ((1 << depth) - 1) && b.intact(), "%s -> %s: %g", from.name, to.name, highest);
            }
        }
    });

    run("alpha", [] {
        xvsig::Video video = exactVideo();
        for (int from : {XVSIG_PIX_RGBA, XVSIG_PIX_BGRA, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF16, XVSIG_PIX_RGBAF32}) {
            GuardedFrame a(100, 40, from), b(100, 40, XVSIG_PIX_RGBA16), c(100, 40, XVSIG_PIX_BGRA), yuv(100, 40, XVSIG_PIX_I444);
            fill(a, [](int, double, double) { return 0.5; });
            for (int y = 0; y < 40; ++y) {
                for (int x = 0; x < 100; ++x)
                    put(a, 3, x, y, from == XVSIG_PIX_RGBA || from == XVSIG_PIX_BGRA ? 2 * x : from == XVSIG_PIX_RGBA16 ? 514 * x : 2 * x / 255.0);
            }
            video.process(a, b);
            double worst = 0;
            for (int x = 0; x < 100; ++x)
                worst = std::max(worst, std::abs(get(b, 3, x, 20) - 514 * x));
            check(worst <= 40, "%s: alpha is off by %g of 65535", facts(from).name, worst); // half precision
            // Through the filters
            video.options().saturation = 0.5f;
            video.process(a, b);
            video.options().saturation = 1;
            worst = 0;
            for (int x = 0; x < 100; ++x)
                worst = std::max(worst, std::abs(get(b, 3, x, 20) - 514 * x));
            check(worst <= 40, "%s: alpha is off by %g of 65535 after a filter", facts(from).name, worst);
            // A source without alpha makes an opaque picture
            video.process(a, yuv);
            video.process(yuv, c);
            check(get(c, 3, 5, 5) == 255 && get(c, 3, 99, 39) == 255, "not opaque");
        }
    });
    return finish();
}
