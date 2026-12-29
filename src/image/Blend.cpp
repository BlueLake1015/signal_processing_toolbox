#include "../common/AlignedBuffer.h"
#include "../common/Error.h"
#include "../video/Format.h"
#include "XvSignal/XvSigImage.h"

#include <libyuv.h>

#include <algorithm>
#include <cmath>

using namespace xvsig;

static uint8_t div255(unsigned v)
{
    v += 128;
    return uint8_t((v + (v >> 8)) >> 8);
}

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
        const int w = right - left;
        const unsigned level = unsigned(std::lround(opacity * 255));
        AlignedBuffer<uint8_t> memory;
        uint8_t *row = memory.reserve(size_t(w) * 4 + 64);
        for (int line = top; line < bottom; ++line) {
            const uint8_t *in = static_cast<const uint8_t *>(overlay->data[0]) + ptrdiff_t(line - y) * overlay->stride[0] + ptrdiff_t(left - x) * 4;
            uint8_t *out = static_cast<uint8_t *>(dst->data[0]) + ptrdiff_t(line) * dst->stride[0] + ptrdiff_t(left) * 4;
            if (!premultiplied) {
                libyuv::ARGBAttenuate(in, w * 4, row, w * 4, w, 1);
                in = row;
            }
            // result = overlay + dst * (1 - alpha), also for the alpha of dst
            for (int i = 0; i < w * 4; i += 4) {
                const unsigned alpha = level == 255 ? in[i + 3] : div255(in[i + 3] * level);
                for (int k = 0; k < 4; ++k) {
                    const unsigned colour = level == 255 ? in[i + k] : div255(in[i + k] * level);
                    out[i + k] = uint8_t(std::min(colour + div255(out[i + k] * (255 - alpha)), 255u));
                }
            }
        }
        return XVSIG_OK;
    });
}
