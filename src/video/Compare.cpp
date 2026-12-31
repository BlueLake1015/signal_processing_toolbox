#include "../common/Error.h"
#include "RowAccess.h"
#include "XvSignal/XvSigFilter.h"

#include <libyuv.h>

#include <algorithm>
#include <memory>
#include <string>

using namespace xvsig;

// 8 bits: libyuv
static void compareBytes(const XvSigFrame &a, const XvSigFrame &b, const FormatInfo &f, XvSigQuality &quality)
{
    // Both pictures as separate planes
    RowAccess rows[2];
    const XvSigFrame *frames[2] = {&a, &b};
    const int w = (a.width + 1) & ~1, h = (a.height + 1) & ~1;
    for (int i = 0; i < 2; ++i) {
        int lines = 1;
        while (lines < h)
            lines *= 2;
        rows[i].prepare(View::of(*frames[i]), w, h, lines, false);
        for (int y = 0; y < a.height; y += 1 << f.subH)
            rows[i].read(y, unsigned(y), 0, unsigned(w));
    }
    uint64_t squares = 0, samples = 0;
    for (int c = 0; c < 3; ++c) {
        quality.psnr[c] = 100;
        quality.ssim[c] = 1;
        if (c && f.family == Family::Gray)
            continue;
        const bool chroma = f.family == Family::Yuv && c > 0;
        const int cw = chroma ? (a.width + f.subW) >> f.subW : a.width, ch = chroma ? (a.height + f.subH) >> f.subH : a.height;
        const uint8_t *u = rows[0].plane(c), *v = rows[1].plane(c);
        const int us = int(rows[0].stride(c)), vs = int(rows[1].stride(c));
        const uint64_t error = libyuv::ComputeSumSquareErrorPlane(u, us, v, vs, cw, ch);
        quality.psnr[c] = std::min(libyuv::SumSquareErrorToPsnr(error, uint64_t(cw) * uint64_t(ch)), 100.0);
        if (cw > 8 && ch > 8) // it looks at blocks of 8x8
            quality.ssim[c] = libyuv::CalcFrameSsim(u, us, v, vs, cw, ch);
        squares += error;
        samples += uint64_t(cw) * uint64_t(ch);
    }
    quality.psnr_all = std::min(libyuv::SumSquareErrorToPsnr(squares, samples), 100.0);
}

// More than 8 bits: the OpenCV plugin
static XvSigResult compareWords(const XvSigFrame &a, const XvSigFrame &b, XvSigQuality &quality)
{
    XvSigFilter *created = nullptr;
    XvSigResult result = xvSigFilterCreate("compare", "opencv", nullptr, &created);
    const std::unique_ptr<XvSigFilter, void (*)(XvSigFilter *)> filter(created, xvSigFilterDestroy);
    if (result == XVSIG_OK)
        result = xvSigFilterVideo(created, &a, &b, nullptr);
    if (result != XVSIG_OK)
        return result;
    const auto value = [&](const std::string &name, double &to, double otherwise) {
        if (xvSigFilterValue(created, name.c_str(), &to) != XVSIG_OK)
            to = otherwise;
    };
    for (int c = 0; c < 3; ++c) {
        value("psnr_" + std::to_string(c), quality.psnr[c], 100);
        value("ssim_" + std::to_string(c), quality.ssim[c], 1);
    }
    value("psnr", quality.psnr_all, 100);
    return XVSIG_OK;
}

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
        if (f.sample != Sample::U8)
            return compareWords(*a, *b, *quality);
        compareBytes(*a, *b, f, *quality);
        return XVSIG_OK;
    });
}
