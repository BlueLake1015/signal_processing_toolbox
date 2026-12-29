#include "Format.h"

#include "../common/AlignedBuffer.h"
#include "../common/Error.h"

#include <cstdlib>

namespace xvsig {

using L = Layout;
using F = Family;
using S = Sample;

static const FormatInfo formats[] = {
    //                                                         depth shift subW subH planes comp alpha swapped
    {XVSIG_PIX_I420, "I420", L::Planar, F::Yuv, S::U8, 8, 0, 1, 1, 3, 1, false, false},
    {XVSIG_PIX_I422, "I422", L::Planar, F::Yuv, S::U8, 8, 0, 1, 0, 3, 1, false, false},
    {XVSIG_PIX_I444, "I444", L::Planar, F::Yuv, S::U8, 8, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_I420P10, "I420P10", L::Planar, F::Yuv, S::U16, 10, 0, 1, 1, 3, 1, false, false},
    {XVSIG_PIX_I422P10, "I422P10", L::Planar, F::Yuv, S::U16, 10, 0, 1, 0, 3, 1, false, false},
    {XVSIG_PIX_I444P10, "I444P10", L::Planar, F::Yuv, S::U16, 10, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_I420P12, "I420P12", L::Planar, F::Yuv, S::U16, 12, 0, 1, 1, 3, 1, false, false},
    {XVSIG_PIX_I422P12, "I422P12", L::Planar, F::Yuv, S::U16, 12, 0, 1, 0, 3, 1, false, false},
    {XVSIG_PIX_I444P12, "I444P12", L::Planar, F::Yuv, S::U16, 12, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_I420P16, "I420P16", L::Planar, F::Yuv, S::U16, 16, 0, 1, 1, 3, 1, false, false},
    {XVSIG_PIX_I422P16, "I422P16", L::Planar, F::Yuv, S::U16, 16, 0, 1, 0, 3, 1, false, false},
    {XVSIG_PIX_I444P16, "I444P16", L::Planar, F::Yuv, S::U16, 16, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_NV12, "NV12", L::SemiPlanar, F::Yuv, S::U8, 8, 0, 1, 1, 2, 2, false, false},
    {XVSIG_PIX_NV21, "NV21", L::SemiPlanar, F::Yuv, S::U8, 8, 0, 1, 1, 2, 2, false, true},
    {XVSIG_PIX_NV16, "NV16", L::SemiPlanar, F::Yuv, S::U8, 8, 0, 1, 0, 2, 2, false, false},
    {XVSIG_PIX_P010, "P010", L::SemiPlanar, F::Yuv, S::U16, 10, 6, 1, 1, 2, 2, false, false},
    {XVSIG_PIX_P012, "P012", L::SemiPlanar, F::Yuv, S::U16, 12, 4, 1, 1, 2, 2, false, false},
    {XVSIG_PIX_P016, "P016", L::SemiPlanar, F::Yuv, S::U16, 16, 0, 1, 1, 2, 2, false, false},
    {XVSIG_PIX_P210, "P210", L::SemiPlanar, F::Yuv, S::U16, 10, 6, 1, 0, 2, 2, false, false},
    {XVSIG_PIX_YUY2, "YUY2", L::PackedYuv, F::Yuv, S::U8, 8, 0, 1, 0, 1, 2, false, false},
    {XVSIG_PIX_UYVY, "UYVY", L::PackedYuv, F::Yuv, S::U8, 8, 0, 1, 0, 1, 2, false, true},
    {XVSIG_PIX_V210, "V210", L::V210, F::Yuv, S::U16, 10, 0, 1, 0, 1, 2, false, false},
    {XVSIG_PIX_GRAY8, "GRAY8", L::Planar, F::Gray, S::U8, 8, 0, 0, 0, 1, 1, false, false},
    {XVSIG_PIX_GRAY10, "GRAY10", L::Planar, F::Gray, S::U16, 10, 0, 0, 0, 1, 1, false, false},
    {XVSIG_PIX_GRAY12, "GRAY12", L::Planar, F::Gray, S::U16, 12, 0, 0, 0, 1, 1, false, false},
    {XVSIG_PIX_GRAY16, "GRAY16", L::Planar, F::Gray, S::U16, 16, 0, 0, 0, 1, 1, false, false},
    {XVSIG_PIX_RGB24, "RGB24", L::PackedRgb, F::Rgb, S::U8, 8, 0, 0, 0, 1, 3, false, false},
    {XVSIG_PIX_BGR24, "BGR24", L::PackedRgb, F::Rgb, S::U8, 8, 0, 0, 0, 1, 3, false, true},
    {XVSIG_PIX_RGBA, "RGBA", L::PackedRgb, F::Rgb, S::U8, 8, 0, 0, 0, 1, 4, true, false},
    {XVSIG_PIX_BGRA, "BGRA", L::PackedRgb, F::Rgb, S::U8, 8, 0, 0, 0, 1, 4, true, true},
    {XVSIG_PIX_RGB10A2, "RGB10A2", L::Rgb10A2, F::Rgb, S::U16, 10, 0, 0, 0, 1, 1, false, false},
    {XVSIG_PIX_RGBA16, "RGBA16", L::PackedRgb, F::Rgb, S::U16, 16, 0, 0, 0, 1, 4, true, false},
    {XVSIG_PIX_RGBAF16, "RGBAF16", L::PackedRgb, F::Rgb, S::F16, 16, 0, 0, 0, 1, 4, true, false},
    {XVSIG_PIX_RGBAF32, "RGBAF32", L::PackedRgb, F::Rgb, S::F32, 32, 0, 0, 0, 1, 4, true, false},
    {XVSIG_PIX_RGBP, "RGBP", L::Planar, F::Rgb, S::U8, 8, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_RGBP10, "RGBP10", L::Planar, F::Rgb, S::U16, 10, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_RGBP12, "RGBP12", L::Planar, F::Rgb, S::U16, 12, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_RGBP16, "RGBP16", L::Planar, F::Rgb, S::U16, 16, 0, 0, 0, 3, 1, false, false},
    {XVSIG_PIX_RGBPF32, "RGBPF32", L::Planar, F::Rgb, S::F32, 32, 0, 0, 0, 3, 1, false, false},
};

const FormatInfo *formatInfo(int32_t format)
{
    for (const FormatInfo &info : formats) {
        if (info.id == format)
            return &info;
    }
    return nullptr;
}

size_t planeRowBytes(const FormatInfo &format, int width, int plane)
{
    const size_t w = size_t(width);
    const size_t chroma = (w + (size_t(1) << format.subW) - 1) >> format.subW;
    switch (format.layout) {
    case Layout::Planar:
        return (plane == 0 ? w : chroma) * size_t(format.sampleBytes());
    case Layout::SemiPlanar:
        return (plane == 0 ? w : chroma * 2) * size_t(format.sampleBytes());
    case Layout::PackedYuv:
        return chroma * 4;
    case Layout::V210:
        return (w + 5) / 6 * 16;
    case Layout::PackedRgb:
        return w * size_t(format.components * format.sampleBytes());
    case Layout::Rgb10A2:
        return w * 4;
    }
    return 0;
}

int planeRows(const FormatInfo &format, int height, int plane)
{
    return plane == 0 ? height : (height + (1 << format.subH) - 1) >> format.subH;
}

XvSigResult checkFrame(const XvSigFrame *frame, const char *name)
{
    if (!frame)
        return fail(XVSIG_ERR_INVALID, "%s is NULL", name);
    const FormatInfo *format = formatInfo(frame->format);
    if (!format)
        return fail(XVSIG_ERR_INVALID, "%s: unknown pixel format %d", name, int(frame->format));
    if (frame->width < 1 || frame->height < 1 || frame->width > 65536 || frame->height > 65536)
        return fail(XVSIG_ERR_INVALID, "%s: bad size %dx%d", name, int(frame->width), int(frame->height));
    for (int p = 0; p < format->planes; ++p) {
        if (!frame->data[p])
            return fail(XVSIG_ERR_INVALID, "%s: plane %d of %s is missing", name, p, format->name);
        if (frame->height > 1 && size_t(std::abs(frame->stride[p])) < planeRowBytes(*format, frame->width, p))
            return fail(XVSIG_ERR_INVALID, "%s: the stride of plane %d is too small", name, p);
        const size_t unit = format->layout == Layout::Rgb10A2 || format->layout == Layout::V210 ? 4 : size_t(format->sampleBytes());
        if (reinterpret_cast<uintptr_t>(frame->data[p]) % unit || size_t(std::abs(frame->stride[p])) % unit)
            return fail(XVSIG_ERR_INVALID, "%s: plane %d is not aligned to its samples", name, p);
    }
    return XVSIG_OK;
}

} // namespace xvsig

using namespace xvsig;

int32_t xvSigFormatPlanes(int32_t format)
{
    const FormatInfo *info = formatInfo(format);
    return info ? info->planes : 0;
}

XvSigResult xvSigFormatPlaneSize(int32_t format, int32_t width, int32_t height, int32_t plane, size_t *row_bytes, int32_t *rows)
{
    const FormatInfo *info = formatInfo(format);
    if (!info || width < 1 || height < 1 || plane < 0 || plane >= info->planes)
        return fail(XVSIG_ERR_INVALID, "bad format, size or plane");
    if (row_bytes)
        *row_bytes = planeRowBytes(*info, width, plane);
    if (rows)
        *rows = planeRows(*info, height, plane);
    return XVSIG_OK;
}

XvSigResult xvSigFrameLayout(XvSigFrame *frame, void *buffer, size_t align, size_t *size)
{
    const FormatInfo *info = frame ? formatInfo(frame->format) : nullptr;
    if (!info || frame->width < 1 || frame->height < 1 || frame->width > 65536 || frame->height > 65536)
        return fail(XVSIG_ERR_INVALID, "the frame needs a format and a size");
    if (align == 0 || (align & (align - 1)))
        return fail(XVSIG_ERR_INVALID, "align has to be a power of 2");
    size_t total = 0;
    for (int p = 0; p < 4; ++p) {
        frame->data[p] = nullptr;
        frame->stride[p] = 0;
        if (p >= info->planes)
            continue;
        const size_t stride = (planeRowBytes(*info, frame->width, p) + align - 1) / align * align;
        frame->stride[p] = ptrdiff_t(stride);
        if (buffer)
            frame->data[p] = static_cast<uint8_t *>(buffer) + total;
        total += stride * size_t(planeRows(*info, frame->height, p));
    }
    if (size)
        *size = total;
    return XVSIG_OK;
}

XvSigResult xvSigFrameAlloc(XvSigFrame *frame)
{
    size_t size = 0;
    if (const XvSigResult result = xvSigFrameLayout(frame, nullptr, 64, &size))
        return result;
    // Aligned to 128 bytes, with room behind the end for vector code that reads whole registers
    hwy::AlignedFreeUniquePtr<uint8_t[]> memory = hwy::AllocateAligned<uint8_t>(size + 64);
    if (!memory)
        return fail(XVSIG_ERR_NOMEM, "out of memory");
    return xvSigFrameLayout(frame, memory.release(), 64, nullptr);
}

void xvSigFrameFree(XvSigFrame *frame)
{
    if (!frame || !frame->data[0])
        return;
    hwy::FreeAlignedBytes(frame->data[0], nullptr, nullptr);
    for (int p = 0; p < 4; ++p) {
        frame->data[p] = nullptr;
        frame->stride[p] = 0;
    }
}
