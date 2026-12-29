#include "FastPath.h"

#include <libyuv.h>

#include <algorithm>
#include <atomic>

namespace xvsig {

// The constants convert to BGRA (ARGB in the language of libyuv). With U and V exchanged and the
// constants made for that, the result is RGBA.
static const libyuv::YuvConstants *constants(const XvSigColor &color, bool swapped)
{
    const bool full = color.range == XVSIG_RANGE_FULL;
    switch (color.matrix) {
    case XVSIG_MATRIX_BT709:
        return full ? (swapped ? &libyuv::kYvuF709Constants : &libyuv::kYuvF709Constants)
                    : (swapped ? &libyuv::kYvuH709Constants : &libyuv::kYuvH709Constants);
    case XVSIG_MATRIX_BT470BG:
    case XVSIG_MATRIX_BT601:
        return full ? (swapped ? &libyuv::kYvuJPEGConstants : &libyuv::kYuvJPEGConstants)
                    : (swapped ? &libyuv::kYvuI601Constants : &libyuv::kYuvI601Constants);
    case XVSIG_MATRIX_BT2020:
        return full ? (swapped ? &libyuv::kYvuV2020Constants : &libyuv::kYuvV2020Constants)
                    : (swapped ? &libyuv::kYvu2020Constants : &libyuv::kYuv2020Constants);
    default:
        return nullptr;
    }
}

// Calls function(y0, rows) for strips of the picture
static bool strips(ThreadPool &pool, int height, const std::function<int(int y, int rows)> &function)
{
    const int rows = 64;
    std::atomic<bool> ok{true};
    pool.run((height + rows - 1) / rows, [&](int i, int) {
        if (function(i * rows, std::min(rows, height - i * rows)))
            ok = false;
    });
    return ok;
}

static FastConversion yuvToRgb(const View &s, const XvSigColor &color, const View &d)
{
    const bool rgba = d.format->id == XVSIG_PIX_RGBA;
    if (!rgba && d.format->id != XVSIG_PIX_BGRA)
        return {};
    const libyuv::YuvConstants *matrix = constants(color, rgba);
    if (!matrix)
        return {};
    const int format = s.format->id;
    const auto known = {XVSIG_PIX_I420, XVSIG_PIX_I422, XVSIG_PIX_I444, XVSIG_PIX_I420P10, XVSIG_PIX_NV12, XVSIG_PIX_NV21, XVSIG_PIX_P010};
    if (std::find(known.begin(), known.end(), format) == known.end())
        return {};
    return [=](const View &src, const View &dst, ThreadPool &pool) {
        const int u = rgba ? 2 : 1, v = rgba ? 1 : 2; // exchanged for RGBA
        return strips(pool, src.height, [&](int y, int rows) {
            const int cy = y >> src.format->subH, w = src.width;
            const uint8_t *p[3] = {src.row(0, y), src.data[1] ? src.row(1, cy) : nullptr, src.data[2] ? src.row(2, cy) : nullptr};
            int st[3];
            for (int i = 0; i < 3; ++i)
                st[i] = int(src.stride[i]);
            uint8_t *out = dst.row(0, y);
            const int outStride = int(dst.stride[0]);
            switch (format) {
            case XVSIG_PIX_I420:
                return libyuv::I420ToARGBMatrix(p[0], st[0], p[u], st[u], p[v], st[v], out, outStride, matrix, w, rows);
            case XVSIG_PIX_I422:
                return libyuv::I422ToARGBMatrix(p[0], st[0], p[u], st[u], p[v], st[v], out, outStride, matrix, w, rows);
            case XVSIG_PIX_I444:
                return libyuv::I444ToARGBMatrix(p[0], st[0], p[u], st[u], p[v], st[v], out, outStride, matrix, w, rows);
            case XVSIG_PIX_NV12:
            case XVSIG_PIX_NV21: {
                // Interleaved planes cannot be exchanged, but the order can be read the other way round
                const bool vu = (format == XVSIG_PIX_NV21) != rgba;
                return vu ? libyuv::NV21ToARGBMatrix(p[0], st[0], p[1], st[1], out, outStride, matrix, w, rows)
                          : libyuv::NV12ToARGBMatrix(p[0], st[0], p[1], st[1], out, outStride, matrix, w, rows);
            }
            default: {
                const auto *y16 = reinterpret_cast<const uint16_t *>(p[0]);
                const auto *a = reinterpret_cast<const uint16_t *>(p[1]);
                if (format == XVSIG_PIX_P010) // only for BGRA, see below
                    return libyuv::P010ToARGBMatrix(y16, st[0] / 2, a, st[1] / 2, out, outStride, matrix, w, rows);
                const auto *u16 = reinterpret_cast<const uint16_t *>(p[u]), *v16 = reinterpret_cast<const uint16_t *>(p[v]);
                return libyuv::I010ToARGBMatrix(y16, st[0] / 2, u16, st[u] / 2, v16, st[v] / 2, out, outStride, matrix, w, rows);
            }
            }
        });
    };
}

static FastConversion scale(const View &s, const View &d)
{
    if (s.format != d.format)
        return {};
    const int format = s.format->id;
    if (format != XVSIG_PIX_I420 && format != XVSIG_PIX_NV12 && format != XVSIG_PIX_NV21 && format != XVSIG_PIX_BGRA && format != XVSIG_PIX_RGBA)
        return {};
    return [format](const View &src, const View &dst, ThreadPool &pool) {
        const libyuv::FilterMode filter = dst.width < src.width ? libyuv::kFilterBox : libyuv::kFilterBilinear;
        const int cw = (src.width + 1) / 2, ch = (src.height + 1) / 2, dcw = (dst.width + 1) / 2, dch = (dst.height + 1) / 2;
        std::atomic<bool> ok{true};
        pool.run(src.format->planes, [&](int p, int) {
            const uint8_t *in = src.data[p];
            uint8_t *out = dst.data[p];
            const int is = int(src.stride[p]), os = int(dst.stride[p]);
            int result;
            if (src.format->family == Family::Rgb)
                result = libyuv::ARGBScale(in, is, src.width, src.height, out, os, dst.width, dst.height, filter);
            else if (p == 0)
                result = libyuv::ScalePlane(in, is, src.width, src.height, out, os, dst.width, dst.height, filter);
            else if (format == XVSIG_PIX_I420)
                result = libyuv::ScalePlane(in, is, cw, ch, out, os, dcw, dch, filter);
            else
                result = libyuv::UVScale(in, is, cw, ch, out, os, dcw, dch, filter);
            if (result)
                ok = false;
        });
        return ok.load();
    };
}

FastConversion findFastConversion(const View &src, const XvSigColor &sc, const View &dst, const XvSigColor &dc)
{
    if (!sameLight(sc, dc))
        return {};
    const bool sameSize = src.width == dst.width && src.height == dst.height;
    if (sameSize && src.format->family == Family::Yuv && dst.format->family == Family::Rgb && dc.range == XVSIG_RANGE_FULL) {
        if (src.format->id == XVSIG_PIX_P010 && dst.format->id != XVSIG_PIX_BGRA)
            return {}; // there is no version with V before U
        return yuvToRgb(src, sc, dst);
    }
    if (!sameSize && sc.matrix == dc.matrix && sc.range == dc.range && sc.chroma_location == dc.chroma_location)
        return scale(src, dst);
    return {};
}

} // namespace xvsig
