// Tone mapping and colour volumes, compared with the formulas in double precision
#include "formulas.h"
#include "pictures.h"

static const double white = 203;

// A row of gray (or one colour) patches in PQ, HLG or SDR
static std::vector<double> convertGray(const XvSigFrame &like, const std::vector<double> &values, XvSigFrame target, const std::function<void(XvSigVideoOptions &)> &set)
{
    xvsig::Frame a(int(values.size()) * 8, 16, XVSIG_PIX_RGBPF32), b(a->width, 16, XVSIG_PIX_RGBPF32);
    a->color = like.color, a->max_cll = like.max_cll, a->max_luminance = like.max_luminance;
    b->color = target.color, b->max_luminance = target.max_luminance;
    for (int c = 0; c < 3; ++c) {
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < a->width; ++x)
                a.row<float>(c, y)[x] = float(values[size_t(x / 8)]);
        }
    }
    xvsig::Video video;
    set(video.options());
    video.process(a, b);
    std::vector<double> result;
    for (size_t i = 0; i < values.size(); ++i) {
        const double r = b.row<float>(0, 8)[i * 8 + 4], g = b.row<float>(1, 8)[i * 8 + 4], bl = b.row<float>(2, 8)[i * 8 + 4];
        check(std::abs(r - g) < 2e-3 && std::abs(r - bl) < 2e-3, "gray is not gray: %g %g %g", r, g, bl);
        result.push_back(g);
    }
    return result;
}

static XvSigFrame hdr(int transfer, float peak = 0)
{
    XvSigFrame f{};
    f.color = {0, transfer, XVSIG_PRIMARIES_BT2020, 0, 0};
    f.max_cll = peak;
    return f;
}

static XvSigFrame sdr(int transfer = XVSIG_TRANSFER_BT709)
{
    XvSigFrame f{};
    f.color = {0, transfer, XVSIG_PRIMARIES_BT709, 0, 0};
    return f;
}

int main(int argc, char **argv)
{
    selectGroup(argc, argv);
    run("formulas against published values", [] {
        near(nitsToPq(100), 0.5081, 1e-4, "PQ of 100 cd/m2");
        near(nitsToPq(203), 0.5807, 1e-4, "PQ of 203 cd/m2");
        near(nitsToPq(1000), 0.7518, 1e-4, "PQ of 1000 cd/m2");
        near(pqToNits(1), 10000, 1e-6, "highest PQ value");
        near(encodeTransfer(XVSIG_TRANSFER_HLG, 1), 1, 1e-6, "HLG of 1");
        near(encodeTransfer(XVSIG_TRANSFER_HLG, 1 / 12.0), 0.5, 1e-9, "HLG of 1/12");
        // ITU-R BT.2407, BT.2020 to BT.709
        const Matrix3 m = primariesMatrix(XVSIG_PRIMARIES_BT2020, XVSIG_PRIMARIES_BT709);
        const double wanted[3][3] = {{1.6605, -0.5876, -0.0728}, {-0.1246, 1.1329, -0.0083}, {-0.0182, -0.1006, 1.1187}};
        for (size_t i = 0; i < 3; ++i) {
            for (size_t j = 0; j < 3; ++j)
                near(m[i][j], wanted[i][j], 1e-4, "BT.2020 to BT.709");
        }
        near(lumaWeights(XVSIG_PRIMARIES_BT2020)[0], 0.2627, 1e-4, "red of BT.2020");
    });

    run("tone curves", [] {
        for (int method = XVSIG_TONEMAP_BT2390; method <= XVSIG_TONEMAP_CLIP; ++method) {
            for (double in : {400.0, 1000.0, 4000.0, 10000.0}) {
                double last = -1;
                std::vector<double> values;
                for (int i = 0; i <= 100; ++i)
                    values.push_back(nitsToPq(in) * i / 100);
                const std::vector<double> out = convertGray(hdr(XVSIG_TRANSFER_PQ, float(in)), values, sdr(), [&](XvSigVideoOptions &o) { o.tone_map = method; });
                for (size_t i = 0; i < out.size(); ++i) {
                    const double wanted = encodeTransfer(XVSIG_TRANSFER_BT709, toneCurve(method, pqToNits(values[i]), in, white) / white);
                    // The table cuts the corner where the hard limit begins
                    check(std::abs(out[i] - wanted) < (method == XVSIG_TONEMAP_CLIP ? 0.012 : 0.0015), "method %d peak %g PQ %g: %g instead of %g", method, in, values[i], out[i], wanted);
                    check(out[i] >= last - 1e-4, "method %d peak %g gets darker at %g", method, in, values[i]);
                    last = out[i];
                }
                near(out.front(), 0, 1e-4, "black");
                near(out.back(), 1, 1e-3, "white");
            }
        }
        // Content that is brighter than its metadata
        const std::vector<double> out = convertGray(hdr(XVSIG_TRANSFER_PQ, 500), {nitsToPq(500), nitsToPq(3000), 1}, sdr(), [](XvSigVideoOptions &) {});
        check(out[0] > 0.99 && out[1] <= 1.0001 && out[1] > 0.99 && out[2] > 0.99, "too bright: %g %g %g", out[0], out[1], out[2]);
    });

    run("SDR to HDR and back", [] {
        std::vector<double> values;
        for (int i = 0; i <= 50; ++i)
            values.push_back(i / 50.0);
        for (int transfer : {XVSIG_TRANSFER_PQ, XVSIG_TRANSFER_HLG}) {
            // SDR white is 203 cd/m2: 58% PQ, 75% HLG (ITU-R BT.2408)
            const std::vector<double> up = convertGray(sdr(), values, hdr(transfer), [](XvSigVideoOptions &) {});
            near(up.back(), transfer == XVSIG_TRANSFER_PQ ? 0.5807 : 0.75, 2e-3, "SDR white in HDR");
            const std::vector<double> down = convertGray(hdr(transfer, 203), up, sdr(), [](XvSigVideoOptions &o) { o.tone_map = XVSIG_TONEMAP_CLIP; });
            for (size_t i = 0; i < values.size(); ++i)
                near(down[i], values[i], 2e-3, "SDR to HDR to SDR");
            // Expanded to the peak
            XvSigFrame target = hdr(transfer);
            target.max_luminance = 1000;
            const std::vector<double> bright = convertGray(sdr(), values, target, [](XvSigVideoOptions &o) { o.inverse_tone_map = XVSIG_INVERSE_BT2446A; });
            near(bright.back(), transfer == XVSIG_TRANSFER_PQ ? nitsToPq(1000) : 1, 2e-3, "expanded white");
            for (size_t i = 0; i < values.size(); ++i) {
                const double nits = bt2446aInverse(std::pow(values[i], 2.4) * white, white, 1000);
                near(bright[i], transfer == XVSIG_TRANSFER_PQ ? nitsToPq(nits) : encodeTransfer(transfer, std::pow(nits / 1000, 1 / 1.2)), 3e-3, "expanded with BT.2446 A");
            }
        }
    });

    run("PQ and HLG", [] {
        std::vector<double> nits = {0, 1, 10, 50, 100, 203, 400, 700, 999}, values;
        for (double n : nits)
            values.push_back(nitsToPq(n));
        const std::vector<double> hlg = convertGray(hdr(XVSIG_TRANSFER_PQ, 1000), values, hdr(XVSIG_TRANSFER_HLG), [](XvSigVideoOptions &) {});
        for (size_t i = 0; i < nits.size(); ++i) // the display gamma of HLG at 1000 cd/m2 is 1.2
            near(hlg[i], encodeTransfer(XVSIG_TRANSFER_HLG, std::pow(nits[i] / 1000, 1 / 1.2)), 2e-3, "PQ to HLG");
        const std::vector<double> pq = convertGray(hdr(XVSIG_TRANSFER_HLG), hlg, hdr(XVSIG_TRANSFER_PQ), [](XvSigVideoOptions &) {});
        for (size_t i = 0; i < nits.size(); ++i)
            near(pq[i], values[i], 3e-3, "PQ to HLG to PQ");
        // 4000 to 1000 needs a curve; our HLG table has to agree with zimg
        const std::vector<double> mapped = convertGray(hdr(XVSIG_TRANSFER_PQ, 4000), {nitsToPq(4000), nitsToPq(20)}, hdr(XVSIG_TRANSFER_HLG), [](XvSigVideoOptions &) {});
        near(mapped[0], 1, 2e-3, "4000 cd/m2 in HLG");
        near(mapped[1], encodeTransfer(XVSIG_TRANSFER_HLG, std::pow(20 / 1000.0, 1 / 1.2)), 2e-3, "20 cd/m2 in HLG");
    });

    run("gamut", [] {
        // Colours inside BT.709 stay exactly what they are; others keep the brightness that is seen
        const Matrix3 toWide = primariesMatrix(XVSIG_PRIMARIES_BT709, XVSIG_PRIMARIES_BT2020), toNarrow = primariesMatrix(XVSIG_PRIMARIES_BT2020, XVSIG_PRIMARIES_BT709);
        const auto seen = [](const double *linear, int primaries) { return intensity({linear[0] * white, linear[1] * white, linear[2] * white}, primaries); };
        const auto linear = [](double v) { return std::pow(std::max(v, 0.0), 2.4); };
        xvsig::Frame a(64, 64, XVSIG_PIX_RGBPF32), b(64, 64, XVSIG_PIX_RGBPF32);
        a->color = {0, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT2020, 0, 0};
        b->color = {0, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0};
        std::mt19937 random(7);
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                double c[3];
                for (double &v : c)
                    v = linear(random() / 4294967295.0);
                for (size_t i = 0; i < 3; ++i) {
                    const double v = y < 32 ? toWide[i][0] * c[0] + toWide[i][1] * c[1] + toWide[i][2] * c[2] : c[i];
                    a.row<float>(int(i), y)[x] = float(std::pow(std::max(v, 0.0), 1 / 2.4));
                }
            }
        }
        xvsig::Video video;
        video.options().gamut_map = XVSIG_GAMUT_DESATURATE;
        video.process(a, b);
        check(video.describe().find("colour") != std::string::npos, "no gamut mapping: %s", video.describe().c_str());
        int outside = 0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                double in[3], wanted[3], out[3];
                for (int i = 0; i < 3; ++i)
                    in[i] = linear(a.row<float>(i, y)[x]), out[i] = linear(b.row<float>(i, y)[x]);
                for (size_t i = 0; i < 3; ++i)
                    wanted[i] = toNarrow[i][0] * in[0] + toNarrow[i][1] * in[1] + toNarrow[i][2] * in[2];
                const double yIn = seen(in, XVSIG_PRIMARIES_BT2020), yOut = seen(out, XVSIG_PRIMARIES_BT709);
                if (y < 32) {
                    for (int i = 0; i < 3; ++i)
                        check(std::abs(out[i] - wanted[i]) < 2e-3, "a colour inside changed: %g to %g", wanted[i], out[i]);
                } else {
                    outside += std::min(std::min(wanted[0], wanted[1]), wanted[2]) < -0.001;
                    check(std::abs(yIn - yOut) < 3e-3, "brightness %g became %g", yIn, yOut);
                }
            }
        }
        check(outside > 100, "the test had only %d colours outside", outside);

        // The gradual version leaves moderate colours alone, too, and nearly keeps the brightness
        video.options().gamut_map = XVSIG_GAMUT_COMPRESS;
        video.process(a, b);
        double change = 0;
        int moderate = 0;
        for (int y = 0; y < 64; ++y) {
            for (int x = 0; x < 64; ++x) {
                double in[3], wanted[3], out[3];
                for (int i = 0; i < 3; ++i)
                    in[i] = linear(a.row<float>(i, y)[x]), out[i] = linear(b.row<float>(i, y)[x]);
                for (size_t i = 0; i < 3; ++i)
                    wanted[i] = toNarrow[i][0] * in[0] + toNarrow[i][1] * in[1] + toNarrow[i][2] * in[2];
                const double yIn = seen(in, XVSIG_PRIMARIES_BT2020), yOut = seen(out, XVSIG_PRIMARIES_BT709);
                const std::array<double, 3> luma = lumaWeights(XVSIG_PRIMARIES_BT709);
                const double gray = luma[0] * wanted[0] + luma[1] * wanted[1] + luma[2] * wanted[2];
                const double low = std::min({wanted[0], wanted[1], wanted[2]}), high = std::max({wanted[0], wanted[1], wanted[2]});
                check(std::abs(yIn - yOut) < 0.03, "brightness %g became %g", yIn, yOut);
                for (int i = 0; i < 3 && low > 0.4 * gray && high - gray < 0.6 * (1 - gray); ++i, ++moderate) {
                    change += std::abs(out[i] - wanted[i]);
                    check(std::abs(out[i] - wanted[i]) < 0.04, "a moderate colour changed: %g to %g", wanted[i], out[i]);
                }
            }
        }
        check(moderate > 100 && change / moderate < 3e-3, "%d moderate colours changed by %g on average", moderate, change / moderate);
    });

    run("no edges in saturated highlights", [] {
        // Hues across, 10 to 1000 cd/m2 down, close to the border of BT.2020
        const int w = 720, h = 720;
        xvsig::Frame a(w, h, XVSIG_PIX_RGBPF32), b(w, h, XVSIG_PIX_RGBPF32);
        a->color.transfer = XVSIG_TRANSFER_PQ;
        b->color.transfer = XVSIG_TRANSFER_BT709;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                for (int c = 0; c < 3; ++c) {
                    const double hue = 0.5 + 0.5 * std::cos(2 * 3.14159265358979 * (double(x) / w - c / 3.0));
                    a.row<float>(c, y)[x] = float(nitsToPq(std::pow(10, 3 - 2.0 * y / h) * (0.03 + 0.97 * hue)));
                }
            }
        }
        for (int method : {XVSIG_TONEMAP_BT2390, XVSIG_TONEMAP_BT2446A, XVSIG_TONEMAP_HABLE}) {
            xvsig::Video video;
            video.options().tone_map = method;
            double steps[2];
            for (int gamut : {XVSIG_GAMUT_COMPRESS, XVSIG_GAMUT_DESATURATE}) {
                video.options().gamut_map = gamut;
                video.process(a, b);
                double &step = steps[gamut] = 0;
                for (int c = 0; c < 3; ++c) {
                    for (int y = 1; y < h; ++y) {
                        for (int x = 0; x < w; ++x)
                            step = std::max(step, double(std::abs(b.row<float>(c, y)[x] - b.row<float>(c, y - 1)[x])));
                    }
                }
            }
            check(steps[0] < 0.025 && steps[0] < steps[1] / 2, "method %d: steps of %g, %g without compression", method, steps[0], steps[1]);
        }
    });

    run("linear light", [] {
        // The same picture in PQ and in linear light, where 1 is SDR white, has to give the same result
        for (int target : {XVSIG_TRANSFER_BT709, XVSIG_TRANSFER_HLG, XVSIG_TRANSFER_LINEAR}) {
            for (int primaries : {XVSIG_PRIMARIES_BT709, XVSIG_PRIMARIES_BT2020}) {
                std::vector<double> pq, linear;
                for (int i = 0; i <= 60; ++i) {
                    pq.push_back(nitsToPq(4000) * i / 60);
                    linear.push_back(pqToNits(pq.back()) / white);
                }
                XvSigFrame to = hdr(target);
                to.color.primaries = primaries;
                to.max_luminance = target == XVSIG_TRANSFER_LINEAR ? 600.f : 0.f;
                const std::vector<double> a = convertGray(hdr(XVSIG_TRANSFER_PQ, 4000), pq, to, [](XvSigVideoOptions &) {});
                const std::vector<double> b = convertGray(hdr(XVSIG_TRANSFER_LINEAR, 4000), linear, to, [](XvSigVideoOptions &) {});
                for (size_t i = 0; i < a.size(); ++i)
                    check(std::abs(a[i] - b[i]) < 2e-3 * std::max(1.0, a[i]), "to %d, %d: %g from PQ, %g from linear light", target, primaries, a[i], b[i]);
                near(a.back(), target == XVSIG_TRANSFER_LINEAR ? 600 / white : 1, 5e-3, "the brightest light");
            }
        }
    });

    run("colours of a decoder", [] {
        // P010 in PQ to BGRA without any other information
        xvsig::Frame a(640, 360, XVSIG_PIX_P010), b(320, 180, XVSIG_PIX_BGRA), c(640, 360, XVSIG_PIX_P010);
        a->color.transfer = XVSIG_TRANSFER_PQ;
        fill(a, [](int comp, double x, double) { return comp ? 512 / 1023.0 : (64 + 876 * x * 0.75) / 1023; });
        xvsig::Video video;
        video.process(a, b);
        check(video.describe().find("BT.2390 1000 -> 203") != std::string::npos, "description: %s", video.describe().c_str());
        for (int x : {0, 40, 160, 319}) {
            const double nits = pqToNits((x + 0.5) / 320 * 0.75);
            near(get(b, 1, x, 90), 255 * encodeTransfer(XVSIG_TRANSFER_BT709, toneCurve(0, nits, 1000, white) / white), 1.5, "gray in BGRA");
        }
        // And back
        c->color.transfer = XVSIG_TRANSFER_PQ;
        video.process(b, c);
        near(get(c, 0, 639, 100), 64 + 876 * nitsToPq(203), 4, "white in P010");
        near(get(c, 1, 300, 100), 512, 1.5, "neutral chroma");
    });
    return finish();
}
