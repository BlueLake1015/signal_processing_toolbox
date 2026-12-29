// Rotation, blending and ICC profiles
#include "pictures.h"
#include "video/Color.h"

int main(int argc, char **argv)
{
    selectGroup(argc, argv);
    run("rotation", [] {
        for (const FormatFacts &f : allFormats()) {
            for (int degrees : {0, 90, 180, 270}) {
                for (int flip : {0, 1, 2, 3}) {
                    for (auto [w, h] : std::vector<std::pair<int, int>>{{1, 1}, {40, 26}, {131, 77}}) {
                        const bool turned = degrees % 180;
                        GuardedFrame a(w, h, f.id), b(turned ? h : w, turned ? w : h, f.id);
                        fillRandom(a, 21);
                        const bool packed = f.id == XVSIG_PIX_YUY2 || f.id == XVSIG_PIX_UYVY || f.id == XVSIG_PIX_V210;
                        const XvSigResult result = xvSigRotate(&a.frame, &b.frame, degrees, flip);
                        if (packed || (turned && f.subW != f.subH)) {
                            check(result == XVSIG_ERR_UNSUPPORTED, "%s should be refused", f.name);
                            continue;
                        }
                        check(result == XVSIG_OK && b.intact(), "%s %d: %s", f.name, degrees, xvSigLastError());
                        int wrong = 0;
                        for (int c = 0; c < components(a); ++c) {
                            const int cw = componentWidth(a, c), ch = componentHeight(a, c), dw = turned ? ch : cw, dh = turned ? cw : ch;
                            for (int y = 0; y < ch; ++y) {
                                for (int x = 0; x < cw; ++x) {
                                    int u = degrees == 90 ? ch - 1 - y : degrees == 180 ? cw - 1 - x : degrees == 270 ? y : x;
                                    int v = degrees == 90 ? x : degrees == 180 ? ch - 1 - y : degrees == 270 ? cw - 1 - x : y;
                                    u = flip & 1 ? dw - 1 - u : u, v = flip & 2 ? dh - 1 - v : v;
                                    wrong += get(a, c, x, y) != get(b, c, u, v);
                                }
                            }
                        }
                        check(wrong == 0, "%s %dx%d %d degrees flip %d: %d wrong", f.name, w, h, degrees, flip, wrong);
                    }
                }
            }
        }
    });

    run("blending", [] {
        for (int format : {XVSIG_PIX_RGBA, XVSIG_PIX_BGRA}) {
            for (bool premultiplied : {false, true}) {
                for (float opacity : {1.f, 0.4f}) {
                    for (auto [ox, oy] : std::vector<std::pair<int, int>>{{10, 5}, {-20, -10}, {80, 40}, {500, 0}, {INT32_MAX, INT32_MIN}}) {
                        GuardedFrame base(100, 60, format), before(100, 60, format), top(50, 30, format);
                        fillRandom(base, 31), fillRandom(before, 31), fillRandom(top, 32);
                        for (int y = 0; y < 30; ++y) {
                            for (int x = 0; x < 50; ++x) {
                                put(top, 3, x, y, x * 5);
                                for (int c = 0; c < 3 && premultiplied; ++c)
                                    put(top, c, x, y, std::floor(get(top, c, x, y) * x * 5 / 255));
                            }
                        }
                        xvsig::blend(base, top, ox, oy, opacity, premultiplied);
                        double worst = 0;
                        for (int y = 0; y < 60; ++y) {
                            for (int x = 0; x < 100; ++x) {
                                const long long u = (long long)x - ox, v = (long long)y - oy;
                                const bool inside = u >= 0 && u < 50 && v >= 0 && v < 30;
                                const double alpha = inside ? get(top, 3, int(u), int(v)) / 255 * opacity : 0;
                                for (int c = 0; c < 3; ++c) {
                                    const double colour = inside ? get(top, c, int(u), int(v)) * (premultiplied ? opacity : alpha) : 0;
                                    worst = std::max(worst, std::abs(get(base, c, x, y) - std::min(255.0, colour + get(before, c, x, y) * (1 - alpha))));
                                }
                            }
                        }
                        check(worst <= 1.6 && base.intact(), "format %d premultiplied %d opacity %g at %d,%d: off by %g", format, premultiplied, opacity, ox, oy, worst);
                    }
                }
            }
        }
    });

    run("ICC profiles", [] {
        GuardedFrame a(64, 64, XVSIG_PIX_BGRA), b(64, 64, XVSIG_PIX_RGBA16);
        fillRandom(a, 41);
        put(a, 3, 7, 7, 100);
        xvsig::Icc same({}, {}, XVSIG_PIX_BGRA, XVSIG_PIX_RGBA16);
        same.process(a, b);
        check(difference(a, b).highest < 0.004, "sRGB to sRGB: %g", difference(a, b).highest);
        near(get(b, 3, 7, 7), 100 * 257, 1, "alpha");

        // Display P3 to sRGB, compared with the matrix; colours that sRGB contains
        const std::vector<uint8_t> p3 = xvsig::Icc::makeProfile(XVSIG_PRIMARIES_DISPLAY_P3, XVSIG_TRANSFER_SRGB);
        xvsig::Icc icc(p3, {}, XVSIG_PIX_RGBAF32, XVSIG_PIX_RGBAF32, XVSIG_INTENT_RELATIVE);
        GuardedFrame c(64, 64, XVSIG_PIX_RGBAF32), d(64, 64, XVSIG_PIX_RGBAF32);
        fill(c, [](int k, double x, double y) { return 0.4 + 0.07 * std::sin(5 * x + 4 * y + 2 * k); });
        icc.process(c, d);
        const xvsig::Matrix3 m = xvsig::primariesMatrix(XVSIG_PRIMARIES_DISPLAY_P3, XVSIG_PRIMARIES_BT709);
        double worst = 0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                double in[3];
                for (int k = 0; k < 3; ++k) {
                    const double v = get(c, k, x, y);
                    in[k] = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
                }
                for (size_t k = 0; k < 3; ++k)
                    worst = std::max(worst, std::abs(get(d, int(k), x, y) - xvsig::encodeTransfer(XVSIG_TRANSFER_SRGB, m[k][0] * in[0] + m[k][1] * in[1] + m[k][2] * in[2])));
            }
        }
        check(worst < 0.004, "Display P3 to sRGB: off by %g", worst);

        XvSigIcc *bad = nullptr;
        const std::vector<uint8_t> garbage(200, 7);
        check(xvSigIccCreate(garbage.data(), garbage.size(), nullptr, 0, XVSIG_PIX_RGBA, XVSIG_PIX_RGBA, 0, &bad) != XVSIG_OK && !bad, "accepted garbage");
    });
    return finish();
}
