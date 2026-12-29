#include "../common/Error.h"
#include "../video/Format.h"
#include "XvSignal/XvSigImage.h"

#include <libyuv.h>

#include <algorithm>
#include <cstring>

using namespace xvsig;

namespace {

struct Pixel6 {
    uint8_t bytes[6];
};
struct Pixel8 {
    uint8_t bytes[8];
};
struct Pixel16 {
    uint8_t bytes[16];
};
struct Pixel3 {
    uint8_t bytes[3];
};

template <class T>
void rotateAny(const uint8_t *src, ptrdiff_t ss, uint8_t *dst, ptrdiff_t ds, int w, int h, int degrees)
{
    const int dw = degrees % 180 ? h : w, dh = degrees % 180 ? w : h;
    // In blocks, because a column of the source would otherwise need a new cache line for every pixel
    for (int by = 0; by < dh; by += 32) {
        for (int y = by; y < std::min(by + 32, dh); ++y) {
            T *out = reinterpret_cast<T *>(dst + y * ds);
            for (int x = 0; x < dw; ++x) {
                const int sx = degrees == 90 ? y : degrees == 180 ? w - 1 - x : degrees == 270 ? w - 1 - y : x;
                const int sy = degrees == 90 ? h - 1 - x : degrees == 180 ? h - 1 - y : degrees == 270 ? x : y;
                out[x] = reinterpret_cast<const T *>(src + sy * ss)[sx];
            }
        }
    }
}

// One plane of w * h elements that are `bytes` large; what they contain does not matter
void rotatePlane(const uint8_t *src, ptrdiff_t ss, uint8_t *dst, ptrdiff_t ds, int w, int h, int bytes, int degrees)
{
    const auto mode = libyuv::RotationMode(degrees);
    switch (bytes) {
    case 1:
        libyuv::RotatePlane(src, int(ss), dst, int(ds), w, h, mode);
        break;
    case 2:
        libyuv::RotatePlane_16(reinterpret_cast<const uint16_t *>(src), int(ss / 2), reinterpret_cast<uint16_t *>(dst), int(ds / 2), w, h, mode);
        break;
    case 3:
        rotateAny<Pixel3>(src, ss, dst, ds, w, h, degrees);
        break;
    case 4:
        libyuv::ARGBRotate(src, int(ss), dst, int(ds), w, h, mode);
        break;
    case 6:
        rotateAny<Pixel6>(src, ss, dst, ds, w, h, degrees);
        break;
    case 8:
        rotateAny<Pixel8>(src, ss, dst, ds, w, h, degrees);
        break;
    default:
        rotateAny<Pixel16>(src, ss, dst, ds, w, h, degrees);
    }
}

template <class T>
void mirrorRow(uint8_t *row, int w)
{
    T *pixels = reinterpret_cast<T *>(row);
    std::reverse(pixels, pixels + w);
}

void mirror(uint8_t *data, ptrdiff_t stride, int w, int h, int bytes)
{
    for (int y = 0; y < h; ++y) {
        uint8_t *row = data + y * stride;
        switch (bytes) {
        case 1:
            mirrorRow<uint8_t>(row, w);
            break;
        case 2:
            mirrorRow<uint16_t>(row, w);
            break;
        case 3:
            mirrorRow<Pixel3>(row, w);
            break;
        case 4:
            mirrorRow<uint32_t>(row, w);
            break;
        case 6:
            mirrorRow<Pixel6>(row, w);
            break;
        case 8:
            mirrorRow<Pixel8>(row, w);
            break;
        default:
            mirrorRow<Pixel16>(row, w);
        }
    }
}

} // namespace

XvSigResult xvSigRotate(const XvSigFrame *src, const XvSigFrame *dst, int32_t degrees, int32_t flip)
{
    if (const XvSigResult result = checkFrame(src, "src"))
        return result;
    if (const XvSigResult result = checkFrame(dst, "dst"))
        return result;
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270)
        return fail(XVSIG_ERR_INVALID, "%d degrees: only multiples of 90 are possible", int(degrees));
    if (flip < 0 || flip > 3)
        return fail(XVSIG_ERR_INVALID, "bad value for flip");
    const FormatInfo &f = *formatInfo(src->format);
    const bool turned = degrees % 180 != 0;
    if (dst->format != src->format || dst->width != (turned ? src->height : src->width) || dst->height != (turned ? src->width : src->height))
        return fail(XVSIG_ERR_INVALID, "dst has the wrong size or format");
    if (f.layout == Layout::PackedYuv || f.layout == Layout::V210 || (turned && f.subW != f.subH))
        return fail(XVSIG_ERR_UNSUPPORTED, "%s cannot be rotated by %d degrees", f.name, int(degrees));
    for (int p = 0; p < f.planes; ++p) {
        const bool chroma = f.family == Family::Yuv && p > 0;
        const int w = chroma ? (src->width + f.subW) >> f.subW : src->width, h = planeRows(f, src->height, chroma ? 1 : 0);
        const int bytes = f.layout == Layout::Rgb10A2 ? 4 : f.sampleBytes() * (f.layout == Layout::SemiPlanar && p == 0 ? 1 : f.components);
        const auto *in = static_cast<const uint8_t *>(src->data[p]);
        auto *out = static_cast<uint8_t *>(dst->data[p]);
        ptrdiff_t stride = dst->stride[p];
        const int dw = turned ? h : w, dh = turned ? w : h;
        if (flip & XVSIG_FLIP_VERTICAL) { // write from the bottom to the top
            out += (dh - 1) * stride;
            stride = -stride;
        }
        rotatePlane(in, src->stride[p], out, stride, w, h, bytes, degrees);
        if (flip & XVSIG_FLIP_HORIZONTAL)
            mirror(out, stride, dw, dh, bytes);
    }
    return XVSIG_OK;
}
