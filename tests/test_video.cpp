// Colour matrices, scaling, cropping, dither and threads, compared with formulas and with zimg itself
#include "pictures.h"

#include <zimg.h>

static double clamp01(double v)
{
    return std::min(std::max(v, 0.0), 1.0);
}

struct Weights {
    XvSigMatrix matrix;
    double r, b;
};
static const Weights matrices[] = {{XVSIG_MATRIX_BT709, 0.2126, 0.0722}, {XVSIG_MATRIX_BT601, 0.299, 0.114}, {XVSIG_MATRIX_BT2020, 0.2627, 0.0593}};

int main(int argc, char **argv)
{
    selectGroup(argc, argv);
    const bool openCv = hasOpenCv();
    run("matrices", [] {
        for (bool fast : {false, true}) {
            for (const Weights &m : matrices) {
                for (int format : {XVSIG_PIX_I444, XVSIG_PIX_I444P10}) {
                    for (int range : {XVSIG_RANGE_LIMITED, XVSIG_RANGE_FULL}) {
                        GuardedFrame yuv(256, 64, format), rgb(256, 64, XVSIG_PIX_BGRA), back(256, 64, format);
                        yuv.frame.color = {m.matrix, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, range, 0};
                        rgb.frame.color = {0, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0};
                        back.frame.color = yuv.frame.color;
                        fill(yuv, [](int c, double x, double y) { return c == 0 ? 0.1 + 0.8 * x : c == 1 ? 0.3 + 0.4 * y : 0.35 + 0.3 * x * y; });
                        xvsig::Video video(2);
                        video.options().dither = XVSIG_DITHER_NONE;
                        video.options().fast = fast;
                        video.process(yuv, rgb);
                        check(!fast || format != XVSIG_PIX_I444 || video.describe() == "libyuv", "the fast path was not used: %s", video.describe().c_str());
                        const double scale = 1 << (facts(format).depth - 8), full = peakOf(yuv), half = 128 * scale;
                        double worst = 0;
                        for (int y = 0; y < 64; ++y) {
                            for (int x = 0; x < 256; ++x) {
                                double l = get(yuv, 0, x, y), u = get(yuv, 1, x, y), v = get(yuv, 2, x, y);
                                if (range == XVSIG_RANGE_LIMITED)
                                    l = (l / scale - 16) / 219, u = (u / scale - 128) / 224, v = (v / scale - 128) / 224;
                                else
                                    l /= full, u = (u - half) / full, v = (v - half) / full;
                                const double r = l + v * 2 * (1 - m.r), b = l + u * 2 * (1 - m.b), g = (l - m.r * r - m.b * b) / (1 - m.r - m.b);
                                const double wanted[3] = {r, g, b};
                                for (int c = 0; c < 3; ++c)
                                    worst = std::max(worst, std::abs(get(rgb, c, x, y) - 255 * clamp01(wanted[c])));
                            }
                        }
                        // libyuv calculates with 6 fractional bits; on x86 no factor can be larger than 2,
                        // but blue needs 2.11 in BT.709 and 2.14 in BT.2020 with limited range
                        const bool clipped = m.matrix != XVSIG_MATRIX_BT601 && range == XVSIG_RANGE_LIMITED;
                        check(worst <= (!fast ? 0.52 : clipped ? 8 : 2.6), "matrix %d %s range %d fast %d: off by %g", m.matrix, facts(format).name, range, fast, worst);
                    }
                }
            }
        }
    });

    run("RGB of the screen", [] {
        // Nothing is known about the RGB: only the matrix of BT.709 is applied, not a gamma
        GuardedFrame rgb(1920, 1080, XVSIG_PIX_BGRA), yuv(1920, 1080, XVSIG_PIX_NV12), back(1920, 1080, XVSIG_PIX_BGRA);
        yuv.frame.color = {XVSIG_MATRIX_BT709, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0};
        fill(rgb, [](int, double x, double) { return x; });
        xvsig::Video video;
        video.options().dither = XVSIG_DITHER_NONE;
        video.process(rgb, yuv);
        check(video.describe() == "zimg", "a conversion that is not needed: %s", video.describe().c_str());
        near(get(yuv, 0, 960, 500), 16 + 219 * 128 / 255.0, 0.6, "Y of gray");
        video.process(yuv, back);
        check(difference(rgb, back).highest < 1.1 / 255, "and back: %g", difference(rgb, back).highest * 255);
    });

    run("fast paths are similar to the exact ones", [] {
        for (int from : {XVSIG_PIX_I420, XVSIG_PIX_I422, XVSIG_PIX_NV12, XVSIG_PIX_NV21, XVSIG_PIX_I420P10, XVSIG_PIX_P010}) {
            for (int to : {XVSIG_PIX_BGRA, XVSIG_PIX_RGBA}) {
                GuardedFrame a(322, 178, from), exact(322, 178, to), quick(322, 178, to);
                fill(a, [](int c, double x, double y) { return 0.5 + (c ? 0.15 : 0.3) * std::sin(4 * x + 3 * y + 2 * c); });
                xvsig::Video video(4);
                video.process(a, exact);
                video.options().fast = 1;
                video.process(a, quick);
                const Difference d = difference(exact, quick);
                check(d.highest < 0.03 && d.mean < 0.006 && quick.intact(), "%s -> %s by %s: %g, mean %g", facts(from).name, facts(to).name, video.describe().c_str(), d.highest, d.mean);
            }
        }
        for (int format : {XVSIG_PIX_I420, XVSIG_PIX_NV12, XVSIG_PIX_BGRA}) {
            for (auto [w, h] : std::vector<std::pair<int, int>>{{160, 90}, {500, 300}, {641, 359}}) {
                GuardedFrame a(322, 178, format), exact(w, h, format), quick(w, h, format);
                fill(a, [](int c, double x, double y) { return 0.5 + 0.3 * std::sin(4 * x + 3 * y + 2 * c); });
                xvsig::Video video(4);
                video.process(a, exact);
                video.options().fast = 1;
                video.process(a, quick);
                const Difference d = difference(exact, quick);
                check(video.describe() == "libyuv" && d.highest < 0.03 && quick.intact(), "%s to %dx%d by %s: %g", facts(format).name, w, h, video.describe().c_str(), d.highest);
            }
        }
    });

    run("the same result with any number of threads", [&] {
        for (int dither : {XVSIG_DITHER_NONE, XVSIG_DITHER_ORDERED, XVSIG_DITHER_BLUE_NOISE, XVSIG_DITHER_ERROR_DIFFUSION}) {
            for (int sharpen : openCv ? std::vector<int>{XVSIG_SHARPEN_NONE, XVSIG_SHARPEN_CAS} : std::vector<int>{XVSIG_SHARPEN_NONE}) {
                GuardedFrame a(640, 500, XVSIG_PIX_P010), one(700, 610, XVSIG_PIX_NV12), many(700, 610, XVSIG_PIX_NV12);
                fillRandom(a, 3);
                for (GuardedFrame *out : {&one, &many}) {
                    xvsig::Video video(out == &one ? 1 : 7);
                    video.options().dither = dither;
                    video.options().sharpen = sharpen;
                    video.options().sharpen_amount = 0.5f;
                    video.process(a, *out);
                }
                check(difference(one, many).highest == 0, "dither %d sharpen %d", dither, sharpen);
            }
        }
    });

    // zimg on the whole picture at once is the reference for our division into strips
    run("strips have no seams", [] {
        struct Case {
            int from, to, w, h, w2, h2;
        };
        for (const Case &k : {Case{XVSIG_PIX_I420, XVSIG_PIX_I420, 320, 576, 320, 576}, Case{XVSIG_PIX_I420, XVSIG_PIX_I444, 320, 576, 320, 576},
                              Case{XVSIG_PIX_I444, XVSIG_PIX_I420, 320, 576, 320, 576}, Case{XVSIG_PIX_I420, XVSIG_PIX_RGBP, 320, 576, 320, 576},
                              Case{XVSIG_PIX_I420, XVSIG_PIX_I420, 320, 576, 200, 330}, Case{XVSIG_PIX_I420, XVSIG_PIX_I420, 320, 300, 480, 720},
                              Case{XVSIG_PIX_I422, XVSIG_PIX_I420, 320, 576, 400, 576}, Case{XVSIG_PIX_I420, XVSIG_PIX_RGBP, 320, 576, 256, 576},
                              Case{XVSIG_PIX_RGBP, XVSIG_PIX_RGBP, 320, 576, 320, 500}}) {
            GuardedFrame a(k.w, k.h, k.from), ours(k.w2, k.h2, k.to), theirs(k.w2, k.h2, k.to);
            fillRandom(a, 4);
            xvsig::Video video(5);
            video.options().dither = XVSIG_DITHER_NONE;
            a.frame.color = {facts(k.from).rgb ? 0 : 1, 1, 1, 0, XVSIG_CHROMA_LEFT};
            video.process(a, ours);

            zimg_image_format formats[2];
            for (int i = 0; i < 2; ++i) {
                const FormatFacts &f = facts(i ? k.to : k.from);
                zimg_image_format_default(&formats[i], ZIMG_API_VERSION);
                formats[i].width = unsigned(i ? k.w2 : k.w), formats[i].height = unsigned(i ? k.h2 : k.h);
                formats[i].pixel_type = ZIMG_PIXEL_BYTE;
                formats[i].subsample_w = unsigned(f.subW), formats[i].subsample_h = unsigned(f.subH);
                formats[i].color_family = f.rgb ? ZIMG_COLOR_RGB : ZIMG_COLOR_YUV;
                formats[i].matrix_coefficients = f.rgb ? ZIMG_MATRIX_RGB : ZIMG_MATRIX_BT709;
                formats[i].transfer_characteristics = ZIMG_TRANSFER_BT709;
                formats[i].color_primaries = ZIMG_PRIMARIES_BT709;
                formats[i].depth = 8;
                formats[i].pixel_range = f.rgb ? ZIMG_RANGE_FULL : ZIMG_RANGE_LIMITED;
            }
            zimg_graph_builder_params params;
            zimg_graph_builder_params_default(&params, ZIMG_API_VERSION);
            params.filter_param_a = 0, params.filter_param_b = 0.5;
            zimg_filter_graph *graph = zimg_filter_graph_build(&formats[0], &formats[1], &params);
            size_t size = 0;
            zimg_filter_graph_get_tmp_size(graph, &size);
            std::vector<uint8_t> memory(size + 64);
            zimg_image_buffer_const src = {ZIMG_API_VERSION, {}};
            zimg_image_buffer dst = {ZIMG_API_VERSION, {}};
            for (int p = 0; p < 3; ++p) {
                src.plane[p] = {a.frame.data[p], a.frame.stride[p], ZIMG_BUFFER_MAX};
                dst.plane[p] = {theirs.frame.data[p], theirs.frame.stride[p], ZIMG_BUFFER_MAX};
            }
            uint8_t *aligned = memory.data() + (64 - reinterpret_cast<uintptr_t>(memory.data()) % 64) % 64;
            zimg_filter_graph_process(graph, &src, &dst, aligned, nullptr, nullptr, nullptr, nullptr);
            zimg_filter_graph_free(graph);
            const Difference d = difference(ours, theirs);
            // Rounding at another place can change the last bit
            check(d.highest <= 1.01 / 255 && d.mean < 0.1 / 255, "%s %dx%d -> %s %dx%d: %.2f, mean %.3f", facts(k.from).name, k.w, k.h, facts(k.to).name, k.w2, k.h2, d.highest * 255, d.mean * 255);
        }
    });

    run("scaling keeps positions and flat areas", [] {
        for (int filter = XVSIG_FILTER_BILINEAR; filter <= XVSIG_FILTER_SPLINE64; ++filter) {
            for (auto [w, h] : std::vector<std::pair<int, int>>{{77, 45}, {320, 180}, {641, 359}, {1000, 901}}) {
                GuardedFrame a(320, 180, XVSIG_PIX_RGBPF32), b(w, h, XVSIG_PIX_RGBPF32);
                const auto picture = [](int c, double x, double y) { return c == 0 ? 0.2 + 0.6 * x : c == 1 ? 0.2 + 0.6 * y : 0.4; };
                fill(a, picture);
                xvsig::Video video;
                video.options().scale_filter = filter;
                video.process(a, b);
                double worst = 0;
                for (int c = 0; c < 3; ++c) {
                    for (int y = h / 10; y < h - h / 10; ++y) { // the slope ends at the border
                        for (int x = w / 10; x < w - w / 10; ++x)
                            worst = std::max(worst, std::abs(get(b, c, x, y) - picture(c, (x + 0.5) / w, (y + 0.5) / h)));
                    }
                }
                check(worst < 0.003, "filter %d to %dx%d: off by %g", filter, w, h, worst);
            }
        }
    });

    run("crop", [] {
        for (const FormatFacts &f : allFormats()) {
            GuardedFrame a(240, 130, f.id), part(120, 64, f.id), scaled(240, 128, f.id), wanted(240, 128, f.id), cut(120, 64, f.id);
            fillRandom(a, 5);
            for (int c = 0; c < components(a); ++c) {
                const int subW = f.rgb || !c ? 0 : f.subW, subH = f.rgb || !c ? 0 : f.subH;
                for (int y = 0; y < componentHeight(part, c); ++y) {
                    for (int x = 0; x < componentWidth(part, c); ++x)
                        put(part, c, x, y, get(a, c, x + (36 >> subW), y + (22 >> subH)));
                }
            }
            for (int y = 0; y < 64 && f.rgb && f.depth != 10 && xvSigFormatPlanes(f.id) == 1 && f.id != XVSIG_PIX_RGB24 && f.id != XVSIG_PIX_BGR24; ++y) {
                for (int x = 0; x < 120; ++x)
                    put(part, 3, x, y, peakOf(part));
            }
            xvsig::Video plain, video;
            video.options().crop_x = 36, video.options().crop_y = 22, video.options().crop_width = 120, video.options().crop_height = 64;
            video.process(a, cut);
            check(difference(cut, part).highest == 0 && cut.intact(), "%s: %g", f.name, difference(cut, part).highest);
            plain.process(part, wanted);
            video.process(a, scaled);
            check(difference(scaled, wanted).highest == 0, "%s scaled: %g", f.name, difference(scaled, wanted).highest);
        }
        // Fractions of pixels
        GuardedFrame a(320, 180, XVSIG_PIX_RGBPF32), b(100, 100, XVSIG_PIX_RGBPF32);
        fill(a, [](int c, double x, double y) { return c == 0 ? x : c == 1 ? y : 0.5; });
        xvsig::Video video;
        video.options().crop_x = 100.25, video.options().crop_y = 50.5, video.options().crop_width = 100, video.options().crop_height = 50;
        video.process(a, b);
        near(get(b, 0, 50, 50), (100.25 + 50.5) / 320, 1e-4, "x");
        near(get(b, 1, 50, 50), (50.5 + 25.25) / 180, 1e-4, "y");
    });

    run("dither keeps the average", [] {
        for (int dither : {XVSIG_DITHER_ORDERED, XVSIG_DITHER_BLUE_NOISE, XVSIG_DITHER_ERROR_DIFFUSION}) {
            for (int value : {400, 401, 402, 403, 510}) {
                GuardedFrame a(512, 512, XVSIG_PIX_I420P10), b(512, 512, XVSIG_PIX_I420);
                fill(a, [&](int, double, double) { return value / 1023.0; });
                xvsig::Video video;
                video.options().dither = dither;
                video.process(a, b);
                for (int c = 0; c < 3; ++c) {
                    double sum = 0, low = 255, high = 0;
                    for (int y = 0; y < componentHeight(b, c); ++y) {
                        for (int x = 0; x < componentWidth(b, c); ++x) {
                            const double v = get(b, c, x, y);
                            sum += v, low = std::min(low, v), high = std::max(high, v);
                        }
                    }
                    sum /= componentWidth(b, c) * componentHeight(b, c);
                    check(std::abs(sum - value / 4.0) < 0.02 && high - low <= 1, "dither %d value %d component %d: average %g, %g..%g", dither, value, c, sum, low, high);
                }
            }
        }
    });

    run("comparison", [] {
        GuardedFrame a(200, 100, XVSIG_PIX_NV12), b(200, 100, XVSIG_PIX_NV12);
        fillRandom(a, 6), fillRandom(b, 6);
        XvSigQuality q = xvsig::compare(a, b);
        check(q.psnr_all == 100 && std::abs(q.ssim[0] - 1) < 1e-9 && std::abs(q.ssim[2] - 1) < 1e-9, "identical pictures");
        fill(a, [](int, double, double) { return 100 / 255.0; });
        fill(b, [](int c, double, double) { return (c ? 100 : 110) / 255.0; });
        q = xvsig::compare(a, b);
        near(q.psnr[0], 10 * std::log10(255.0 * 255 / 100), 1e-6, "PSNR of Y");
        near(q.psnr_all, 10 * std::log10(255.0 * 255 / (100 * 2 / 3.0)), 1e-6, "PSNR of everything");
        check(q.psnr[1] == 100, "PSNR of U");
    });

    run("comparison with more than 8 bits", [] {
        // The same noise in several formats has to give the same values as with 8 bits
        const auto noisy = [](XvSigPixelFormat format, double strength) {
            GuardedFrame f(200, 100, format);
            std::mt19937 random(8);
            fill(f, [&](int c, double x, double y) {
                const double steps = std::round((0.5 + 0.3 * std::sin(12 * x + c) * std::cos(9 * y)) * 200 + strength * (random() % 21 - 10.0));
                return steps / 255;
            });
            return f;
        };
        const GuardedFrame a = noisy(XVSIG_PIX_I444, 0), b = noisy(XVSIG_PIX_I444, 1);
        const XvSigQuality bytes = xvsig::compare(a, b);
        check(bytes.psnr_all > 25 && bytes.psnr_all < 40 && bytes.ssim[0] > 0.3 && bytes.ssim[0] < 0.95, "8 bits: %g dB, %g", bytes.psnr_all, bytes.ssim[0]);
        for (XvSigPixelFormat format : {XVSIG_PIX_I444P16, XVSIG_PIX_RGBP16, XVSIG_PIX_RGBPF32, XVSIG_PIX_RGBA16}) {
            const GuardedFrame c = noisy(format, 0), d = noisy(format, 1);
            const XvSigQuality same = xvsig::compare(c, c), q = xvsig::compare(c, d);
            check(same.psnr_all == 100 && std::abs(same.ssim[1] - 1) < 1e-9, "%s: identical pictures", facts(format).name);
            for (int k = 0; k < 3; ++k) {
                near(q.psnr[k], bytes.psnr[k], 0.02, "PSNR with more bits");
                near(q.ssim[k], bytes.ssim[k], 0.01, "SSIM with more bits");
            }
        }
        // Other layouts, and chroma with fewer samples
        for (XvSigPixelFormat format : {XVSIG_PIX_P010, XVSIG_PIX_V210, XVSIG_PIX_I420P12, XVSIG_PIX_RGB10A2, XVSIG_PIX_GRAY16}) {
            GuardedFrame c(202, 101, format), d(202, 101, format);
            const double step = 4 / 255.0;
            fill(c, [](int, double, double) { return 0.5; });
            fill(d, [&](int k, double, double) { return k ? 0.5 : 0.5 + step; });
            near(xvsig::compare(c, d).psnr[0], -20 * std::log10(step), 0.6, facts(format).name);
        }
    }, openCv);
    return finish();
}
