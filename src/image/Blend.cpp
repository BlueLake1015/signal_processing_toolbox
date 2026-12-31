#include "../common/AlignedBuffer.h"
#include "../common/Error.h"
#include "../video/Format.h"
#include "XvSignal/XvSigImage.h"

#include <libyuv.h>

#include <algorithm>
#include <cmath>

using namespace xvsig;

XvSigResult xvSigBlend(const XvSigFrame *dst, const XvSigFrame *overlay, int32_t x, int32_t y, float opacity, int32_t premultiplied)
{
    if (const XvSigResult result = checkFrame(dst, "dst"))
        return result;
    if (const XvSigResult result = checkFrame(overlay, "overlay"))
        return result;
    if (dst->format != overlay->format || (dst->format != XVSIG_PIX_RGBA && dst->format != XVSIG_PIX_BGRA))
        return fail(XVSIG_ERR_UNSUPPORTED, "both pictures have to be RGBA or both BGRA");
    if (!(opacity >= 0 && opacity <= 1))
        return fail(XVSIG_ERR_INVALID, "opacity has to be between 0 and 1");
    const int left = std::max(x, 0), top = std::max(y, 0);
    const int right = int(std::min(int64_t(x) + overlay->width, int64_t(dst->width)));
    const int bottom = int(std::min(int64_t(y) + overlay->height, int64_t(dst->height)));
    if (left >= right || top >= bottom)
        return XVSIG_OK;
    return guarded([&] {
        const int w = right - left, h = bottom - top;
        const uint8_t *in = static_cast<const uint8_t *>(overlay->data[0]) + ptrdiff_t(top - y) * overlay->stride[0] + ptrdiff_t(left - x) * 4;
        uint8_t *out = static_cast<uint8_t *>(dst->data[0]) + ptrdiff_t(top) * dst->stride[0] + ptrdiff_t(left) * 4;
        int inStride = int(overlay->stride[0]);
        const int outStride = int(dst->stride[0]);
        AlignedBuffer<uint8_t> memory;
        const int stride = (w + 63) / 64 * 64;
        uint8_t *colors = memory.reserve(size_t(stride) * size_t(h) * 6 + size_t(stride) * 4), *alpha = colors + ptrdiff_t(stride) * h * 4;
        uint8_t *below = alpha + ptrdiff_t(stride) * h, *constant = below + ptrdiff_t(stride) * h; // one row
        int result = 0;
        if (!premultiplied) {
            result |= libyuv::ARGBAttenuate(in, inStride, colors, stride * 4, w, h);
            in = colors, inStride = stride * 4;
        }
        if (const unsigned level = unsigned(std::lround(opacity * 255)); level < 255) {
            std::fill(constant, constant + stride * 4, uint8_t(level));
            result |= libyuv::ARGBMultiply(in, inStride, constant, 0, colors, stride * 4, w, h);
            in = colors, inStride = stride * 4;
        }
        // result = overlay + dst * (1 - alpha). The library makes the picture opaque, so that its alpha
        // is calculated in the same way as a separate plane.
        result |= libyuv::ARGBExtractAlpha(in, inStride, alpha, stride, w, h);
        result |= libyuv::ARGBExtractAlpha(out, outStride, below, stride, w, h);
        std::fill(constant, constant + stride, uint8_t(255));
        result |= libyuv::BlendPlane(constant, 0, below, stride, alpha, stride, below, stride, w, h);
        result |= libyuv::ARGBBlend(in, inStride, out, outStride, out, outStride, w, h);
        result |= libyuv::ARGBCopyYToAlpha(below, stride, out, outStride, w, h);
        if (result)
            return fail(XVSIG_ERR_FAILED, "libyuv could not blend the pictures");
        return XVSIG_OK;
    });
}
