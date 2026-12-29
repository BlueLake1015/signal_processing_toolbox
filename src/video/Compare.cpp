#include "../common/Error.h"
#include "RowAccess.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace xvsig;

namespace {

struct Sums {
    double squares = 0; // of the differences
    double samples = 0;
    double ssim = 0;
    double windows = 0;
};

// SSIM of 8x8 windows, 4 samples apart, with the constants of the original paper
template <class T>
double ssimWindow(const T *const a[8], const T *const b[8], int x, double peak)
{
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
    for (int y = 0; y < 8; ++y) {
        for (int i = 0; i < 8; ++i) {
            const double u = double(a[y][x + i]), v = double(b[y][x + i]);
            sa += u, sb += v, saa += u * u, sbb += v * v, sab += u * v;
        }
    }
    const double n = 64, c1 = 0.0001 * peak * peak, c2 = 0.0009 * peak * peak;
    const double ma = sa / n, mb = sb / n, va = saa / n - ma * ma, vb = sbb / n - mb * mb, cov = sab / n - ma * mb;
    return (2 * ma * mb + c1) * (2 * cov + c2) / ((ma * ma + mb * mb + c1) * (va + vb + c2));
}

template <class T>
void compare(RowAccess &a, RowAccess &b, const FormatInfo &f, int width, int height, Sums (&sums)[3])
{
    const double peak = f.isFloat() ? 1 : double((1 << f.depth) - 1);
    const int components = f.family == Family::Gray ? 1 : 3;
    for (int c = 0; c < components; ++c) {
        const bool chroma = f.family == Family::Yuv && c > 0;
        const int w = chroma ? (width + f.subW) >> f.subW : width, h = chroma ? (height + f.subH) >> f.subH : height;
        const auto rowOf = [&](RowAccess &r, int y) { return reinterpret_cast<const T *>(r.plane(c) + y * r.stride(c)); };
        for (int y = 0; y < h; ++y) {
            const T *u = rowOf(a, y), *v = rowOf(b, y);
            double sum = 0;
            for (int x = 0; x < w; ++x) {
                const double d = double(u[x]) - double(v[x]);
                sum += d * d;
            }
            sums[c].squares += sum;
        }
        sums[c].samples += double(w) * h;
        for (int y = 0; y + 8 <= h; y += 4) {
            const T *u[8], *v[8];
            for (int k = 0; k < 8; ++k)
                u[k] = rowOf(a, y + k), v[k] = rowOf(b, y + k);
            for (int x = 0; x + 8 <= w; x += 4) {
                sums[c].ssim += ssimWindow(u, v, x, peak);
                sums[c].windows += 1;
            }
        }
    }
}

double psnr(double squares, double samples, double peak)
{
    return squares == 0 ? 100 : std::min(100.0, 10 * std::log10(peak * peak * samples / squares));
}

} // namespace

XvSigResult xvSigCompare(const XvSigFrame *a, const XvSigFrame *b, XvSigQuality *quality)
{
    if (!quality)
        return fail(XVSIG_ERR_INVALID, "quality is NULL");
    if (const XvSigResult result = checkFrame(a, "a"))
        return result;
    if (const XvSigResult result = checkFrame(b, "b"))
        return result;
    if (a->format != b->format || a->width != b->width || a->height != b->height)
        return fail(XVSIG_ERR_INVALID, "the pictures have different sizes or formats");
    const FormatInfo &f = *formatInfo(a->format);
    if (f.sample == Sample::F16)
        return fail(XVSIG_ERR_UNSUPPORTED, "RGBAF16 cannot be compared");
    return guarded([&] {
        // Both pictures as separate planes
        RowAccess rows[2];
        const XvSigFrame *frames[2] = {a, b};
        const int w = (a->width + 1) & ~1, h = (a->height + 1) & ~1;
        for (int i = 0; i < 2; ++i) {
            int lines = 1;
            while (lines < h)
                lines *= 2;
            rows[i].prepare(View::of(*frames[i]), w, h, lines, false);
            for (int y = 0; y < a->height; y += 1 << f.subH)
                rows[i].read(y, unsigned(y), 0, unsigned(w));
        }
        Sums sums[3];
        if (f.sample == Sample::U8)
            compare<uint8_t>(rows[0], rows[1], f, a->width, a->height, sums);
        else if (f.sample == Sample::U16)
            compare<uint16_t>(rows[0], rows[1], f, a->width, a->height, sums);
        else
            compare<float>(rows[0], rows[1], f, a->width, a->height, sums);
        const double peak = f.isFloat() ? 1 : double((1 << f.depth) - 1);
        double squares = 0, samples = 0;
        for (int c = 0; c < 3; ++c) {
            quality->psnr[c] = sums[c].samples > 0 ? psnr(sums[c].squares, sums[c].samples, peak) : 100;
            quality->ssim[c] = sums[c].windows > 0 ? sums[c].ssim / sums[c].windows : 1;
            squares += sums[c].squares;
            samples += sums[c].samples;
        }
        quality->psnr_all = psnr(squares, samples, peak);
        return XVSIG_OK;
    });
}
