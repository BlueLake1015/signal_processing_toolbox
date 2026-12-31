// Sharpening, noise reduction, adjustments and LUTs
#include "pictures.h"

static const int W = 200, H = 150;

static double noise(const XvSigFrame &f, double mean, int c, int x0, int x1)
{
    double sum = 0;
    int n = 0;
    for (int y = 5; y < H - 5; ++y) {
        for (int x = x0; x < x1; ++x, ++n)
            sum += (get(f, c, x, y) - mean) * (get(f, c, x, y) - mean);
    }
    return std::sqrt(sum / n);
}

int main(int argc, char **argv)
{
    selectGroup(argc, argv);
    const bool openCv = hasOpenCv();
    run("flat pictures stay as they are", [] {
        for (int sharpen : {XVSIG_SHARPEN_CAS, XVSIG_SHARPEN_UNSHARP}) {
            GuardedFrame a(W, H, XVSIG_PIX_RGBAF32), b(W, H, XVSIG_PIX_RGBAF32);
            fill(a, [](int c, double, double) { return 0.2 + 0.3 * c; });
            xvsig::Video video;
            video.options().sharpen = sharpen;
            video.options().sharpen_amount = 1;
            video.options().denoise = 1;
            video.process(a, b);
            check(difference(a, b).highest < 1e-5 && b.intact(), "sharpen %d: %g", sharpen, difference(a, b).highest);
        }
    }, openCv);

    run("contrast adaptive sharpening", [] {
        GuardedFrame a(W, H, XVSIG_PIX_RGBPF32), b(W, H, XVSIG_PIX_RGBPF32);
        fill(a, [](int c, double x, double y) { return 0.5 + 0.2 * std::sin(150 * x + c) * std::cos(120 * y); });
        xvsig::Video video;
        video.options().sharpen = XVSIG_SHARPEN_CAS;
        double last = 0;
        for (float amount : {0.f, 0.3f, 0.6f, 1.f}) {
            video.options().sharpen_amount = amount;
            video.process(a, b);
            const double contrast = noise(b, 0.5, 1, 5, W - 5);
            check(contrast > last, "amount %g: contrast %g after %g", amount, contrast, last);
            last = contrast;
            // The formula of AMD's ffx_cas.h, in double precision
            double worst = 0;
            for (int y = 1; y < H - 1; ++y) {
                for (int x = 1; x < W - 1; ++x) {
                    const auto p = [&](int dx, int dy) { return get(a, 0, x + dx, y + dy); };
                    double low = std::min({p(0, -1), p(-1, 0), p(0, 0), p(1, 0), p(0, 1)}), high = std::max({p(0, -1), p(-1, 0), p(0, 0), p(1, 0), p(0, 1)});
                    low += std::min({low, p(-1, -1), p(1, -1), p(-1, 1), p(1, 1)}), high += std::max({high, p(-1, -1), p(1, -1), p(-1, 1), p(1, 1)});
                    const double w = std::sqrt(std::min(std::max(std::min(low, 2 - high) / high, 0.0), 1.0)) * -amount / 5;
                    const double wanted = std::min(std::max(((p(0, -1) + p(-1, 0) + p(1, 0) + p(0, 1)) * w + p(0, 0)) / (1 + 4 * w), 0.0), 1.0);
                    worst = std::max(worst, std::abs(get(b, 0, x, y) - wanted));
                }
            }
            check(worst < 1e-4, "amount %g: off by %g", amount, worst);
        }
    }, openCv);

    run("unsharp mask", [] {
        GuardedFrame a(W, H, XVSIG_PIX_RGBPF32), b(W, H, XVSIG_PIX_RGBPF32);
        fill(a, [](int, double x, double y) { return (int(x * 10) + int(y * 7)) % 2 ? 0.7 : 0.3; });
        for (float sigma : {0.5f, 1.f, 3.f, 5.f}) {
            const int r = int(std::ceil(sigma * 4)); // as far as OpenCV looks
            for (float amount : {-1.f, 0.5f}) { // -1: exactly the blurred picture
                xvsig::Video video;
                video.options().sharpen = XVSIG_SHARPEN_UNSHARP;
                video.options().sharpen_amount = amount;
                video.options().sharpen_radius = sigma;
                video.process(a, b);
                double worst = 0;
                for (int y = 0; y < H; y += 7) {
                    for (int x = 0; x < W; x += 5) {
                        double sum = 0, total = 0;
                        for (int dy = -r; dy <= r; ++dy) {
                            for (int dx = -r; dx <= r; ++dx) {
                                const double w = std::exp(-0.5 * (dx * dx + dy * dy) / double(sigma) / sigma);
                                sum += w * get(a, 0, std::min(std::max(x + dx, 0), W - 1), std::min(std::max(y + dy, 0), H - 1));
                                total += w;
                            }
                        }
                        const double v = get(a, 0, x, y), wanted = std::min(std::max(v + amount * (v - sum / total), 0.0), 1.0);
                        worst = std::max(worst, std::abs(get(b, 0, x, y) - wanted));
                    }
                }
                check(worst < 1e-4, "sigma %g amount %g: off by %g", sigma, amount, worst);
            }
        }
    }, openCv);

    run("noise reduction", [] {
        GuardedFrame a(W, H, XVSIG_PIX_RGBPF32), b(W, H, XVSIG_PIX_RGBPF32);
        std::mt19937 random(9);
        std::normal_distribution<double> grain(0, 0.02);
        fill(a, [&](int, double x, double) { return (x < 0.5 ? 0.3 : 0.7) + grain(random); });
        xvsig::Video video;
        double last = noise(a, 0.3, 0, 5, 95);
        for (float strength : {0.1f, 0.5f, 1.f}) {
            video.options().denoise = strength;
            video.process(a, b);
            const double left = noise(b, 0.3, 0, 5, 95);
            check(left < last, "strength %g: noise %g after %g", strength, left, last);
            last = left;
            check(get(b, 0, 98, 70) < 0.4 && get(b, 0, 101, 70) > 0.6, "strength %g blurs edges", strength);
        }
        check(last < 0.007, "too much noise is left: %g", last);
    }, openCv);

    run("adjustments", [] {
        GuardedFrame a(W, H, XVSIG_PIX_RGBPF32), b(W, H, XVSIG_PIX_RGBPF32);
        a.frame.color.primaries = XVSIG_PRIMARIES_BT709;
        fill(a, [](int c, double x, double y) { return c == 0 ? x : c == 1 ? y : 1 - x; });
        const auto worst = [&](const std::function<void(XvSigVideoOptions &)> &set, const std::function<double(const double *, int)> &wanted) {
            xvsig::Video video;
            set(video.options());
            video.process(a, b);
            double result = 0;
            for (int y = 0; y < H; y += 3) {
                for (int x = 0; x < W; x += 3) {
                    const double in[3] = {get(a, 0, x, y), get(a, 1, x, y), get(a, 2, x, y)};
                    for (int c = 0; c < 3; ++c)
                        result = std::max(result, std::abs(get(b, c, x, y) - std::min(std::max(wanted(in, c), 0.0), 1.0)));
                }
            }
            return result;
        };
        const auto luma = [](const double *v) { return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]; };
        near(worst([](XvSigVideoOptions &o) { o.brightness = 0.1f; }, [](const double *v, int c) { return v[c] + 0.1; }), 0, 1e-4, "brightness");
        near(worst([](XvSigVideoOptions &o) { o.contrast = 1.5f; }, [](const double *v, int c) { return (v[c] - 0.5) * 1.5 + 0.5; }), 0, 1e-4, "contrast");
        near(worst([](XvSigVideoOptions &o) { o.gamma = 2; }, [](const double *v, int c) { return std::sqrt(v[c]); }), 0, 1e-3, "gamma");
        near(worst([](XvSigVideoOptions &o) { o.saturation = 0; }, [&](const double *v, int) { return luma(v); }), 0, 2e-4, "saturation 0");
        near(worst([](XvSigVideoOptions &o) { o.saturation = 1.5f; }, [&](const double *v, int c) { return luma(v) + 1.5 * (v[c] - luma(v)); }), 0, 2e-4, "saturation 1.5");
        near(worst([](XvSigVideoOptions &o) { o.hue = 360, o.brightness = 0; }, [](const double *v, int c) { return v[c]; }), 0, 1e-4, "a full turn of the hue");
    });

    run("3D LUT", [] {
        GuardedFrame a(W, H, XVSIG_PIX_RGBPF32), b(W, H, XVSIG_PIX_RGBPF32);
        fillRandom(a, 11);
        for (int size : {2, 17, 33, 65}) {
            // A linear function is reproduced exactly: exchanges red and green, inverts blue
            std::vector<float> data;
            for (int blue = 0; blue < size; ++blue) {
                for (int green = 0; green < size; ++green) {
                    for (int red = 0; red < size; ++red)
                        data.insert(data.end(), {float(green) / float(size - 1), float(red) / float(size - 1), 1 - float(blue) / float(size - 1)});
                }
            }
            const xvsig::Lut3D lut(size, data.data());
            for (float strength : {1.f, 0.25f}) {
                xvsig::Video video;
                video.options().lut = lut.get();
                video.options().lut_strength = strength;
                video.process(a, b);
                double worst = 0;
                for (int y = 0; y < H; ++y) {
                    for (int x = 0; x < W; ++x) {
                        const double in[3] = {get(a, 0, x, y), get(a, 1, x, y), get(a, 2, x, y)}, wanted[3] = {in[1], in[0], 1 - in[2]};
                        for (int c = 0; c < 3; ++c)
                            worst = std::max(worst, std::abs(get(b, c, x, y) - (in[c] + (wanted[c] - in[c]) * strength)));
                    }
                }
                check(worst < 1e-5, "size %d strength %g: off by %g", size, strength, worst);
            }
        }
    });

    run("cube files", [] {
        const std::string good = "TITLE \"test\"\r\n# comment\nLUT_3D_SIZE 2\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n\n"
                                 "0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1.0 1.0 1.0\n";
        const xvsig::Lut3D lut = xvsig::Lut3D::parseCube(good);
        GuardedFrame a(W, H, XVSIG_PIX_RGBPF32), b(W, H, XVSIG_PIX_RGBPF32);
        fillRandom(a, 12);
        xvsig::Video video;
        video.options().lut = lut.get();
        video.process(a, b);
        check(difference(a, b).highest < 1e-6, "the identity changes the picture by %g", difference(a, b).highest);
        for (const std::string &bad : {std::string(""), std::string("LUT_3D_SIZE 2\n0 0 0\n"), std::string("LUT_3D_SIZE 1000\n"), std::string("LUT_1D_SIZE 4\n"),
                                       std::string("LUT_3D_SIZE 2\n0 0\n"), good + "1 1 1\n", std::string("LUT_3D_SIZE 2\nDOMAIN_MAX 0 0 0\n") + good.substr(good.find("0 0 0\n1"))}) {
            XvSigLut3D *result = nullptr;
            check(xvSigLut3DParseCube(bad.data(), bad.size(), &result) != XVSIG_OK && !result, "accepted: %s", bad.substr(0, 30).c_str());
        }
    });

    run("everything together on real formats", [] {
        for (int format : {XVSIG_PIX_NV12, XVSIG_PIX_I420, XVSIG_PIX_P010, XVSIG_PIX_BGRA, XVSIG_PIX_YUY2, XVSIG_PIX_V210}) {
            for (auto [w, h] : std::vector<std::pair<int, int>>{{1, 1}, {3, 2}, {101, 67}, {640, 360}}) {
                GuardedFrame a(333, 217, format), b(w, h, format);
                fill(a, [](int c, double x, double y) { return 0.5 + 0.2 * std::sin(20 * x + 9 * y + c); });
                xvsig::Video video(3);
                video.options().sharpen = XVSIG_SHARPEN_UNSHARP;
                video.options().sharpen_amount = 0.4f;
                video.options().sharpen_radius = 2;
                video.options().denoise = 0.3f;
                video.options().contrast = 1.1f;
                video.process(a, b);
                check(b.intact(), "%s %dx%d: wrote outside", facts(format).name, w, h);
            }
        }
    }, openCv);
    return finish();
}
