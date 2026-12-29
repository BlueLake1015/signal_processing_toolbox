#include "RowAccess.h"

#include "Kernels.h"

#include <algorithm>
#include <cstring>
#include <type_traits>

namespace xvsig {

View View::of(const XvSigFrame &frame)
{
    View view;
    view.format = formatInfo(frame.format);
    view.width = frame.width;
    view.height = frame.height;
    view.rows = frame.height;
    for (int p = 0; p < view.format->planes; ++p) {
        view.data[p] = static_cast<uint8_t *>(frame.data[p]);
        view.stride[p] = frame.stride[p];
    }
    return view;
}

void RowAccess::prepare(const View &view, int width, int height, int lines, bool alpha)
{
    m_view = view;
    m_width = width;
    m_height = height;
    m_alpha = alpha;
    const FormatInfo &f = *view.format;
    const size_t bytes = size_t(f.sampleBytes());
    const int planes = f.family == Family::Gray ? 1 : 3;
    // Whole registers are written, up to 64 bytes behind the last value
    const size_t stride = (size_t(width) * bytes + 64 + 63) / 64 * 64;
    size_t offsets[4] = {}, total = 0;
    for (int p = 0; p < 4; ++p) {
        m_planes[p] = nullptr;
        m_strides[p] = 0;
        if (p >= planes && !(p == 3 && alpha))
            continue;
        const bool chroma = f.family == Family::Yuv && (p == 1 || p == 2);
        const int rows = std::max(lines >> (chroma ? f.subH : 0), 1);
        m_masks[p] = unsigned(rows - 1);
        m_strides[p] = ptrdiff_t(stride);
        offsets[p] = total;
        total += stride * size_t(rows);
    }
    uint8_t *memory = m_memory.reserve(total);
    for (int p = 0; p < 4; ++p) {
        if (m_strides[p])
            m_planes[p] = memory + offsets[p];
    }
    if (f.layout == Layout::PackedYuv)
        m_row.reserve(size_t(width) * bytes * 2 + 128);
    if (f.alpha && !alpha && f.layout == Layout::PackedRgb) {
        uint8_t *opaque = m_opaque.reserve(stride);
        for (size_t i = 0; i < stride / bytes; ++i) {
            if (f.sample == Sample::U8)
                opaque[i] = 255;
            else if (f.sample == Sample::F32)
                reinterpret_cast<float *>(opaque)[i] = 1;
            else
                reinterpret_cast<uint16_t *>(opaque)[i] = f.sample == Sample::F16 ? 0x3C00 : 0xFFFF;
        }
    }
}

// ---- V210: groups of 6 pixels in four words of 3 * 10 bits: U0 Y0 V0, Y1 U1 Y2, V1 Y3 U2, Y4 V2 Y5

struct V210Place {
    uint8_t plane, index;
};
static constexpr V210Place v210[12] = {{1, 0}, {0, 0}, {2, 0}, {0, 1}, {1, 1}, {0, 2}, {2, 1}, {0, 3}, {1, 2}, {0, 4}, {2, 2}, {0, 5}};

static void readV210(const uint32_t *src, uint16_t *const *planes, size_t left, size_t right)
{
    for (size_t group = left / 6; group * 6 < right; ++group) {
        const uint32_t *words = src + group * 4;
        for (size_t k = 0; k < 12; ++k)
            planes[v210[k].plane][group * (v210[k].plane ? 3 : 6) + v210[k].index] = words[k / 3] >> (k % 3 * 10) & 1023;
    }
}

static void writeV210(const uint16_t *const *planes, uint32_t *dst, size_t left, size_t right, size_t width)
{
    for (size_t group = left / 6; group * 6 < right; ++group) {
        uint32_t *words = dst + group * 4;
        for (size_t k = 0; k < 12; ++k) {
            const V210Place place = v210[k];
            const size_t step = place.plane ? 3 : 6, scale = place.plane ? 2 : 1;
            size_t x = group * step + place.index;
            // Groups on the border of two calls are completed by the second
            if (x * scale < left || (x * scale >= right && right < width))
                continue;
            x = std::min(x, (width - 1) / scale);
            const unsigned bit = unsigned(k % 3 * 10);
            words[k / 3] = (words[k / 3] & ~(1023u << bit) & 0x3FFFFFFFu) | uint32_t(planes[place.plane][x]) << bit;
        }
    }
}

// ---- reading ---------------------------------------------------------------------------------

template <class T>
static void split(const T *src, T *const *dst, int components, size_t n, int shift)
{
    if constexpr (std::is_same_v<T, uint16_t>)
        deinterleave(src, dst, components, n, shift);
    else
        deinterleave(src, dst, components, n);
}

template <class T>
static void join(const T *const *src, T *dst, int components, size_t n, int shift)
{
    if constexpr (std::is_same_v<T, uint16_t>)
        interleave(src, dst, components, n, shift);
    else
        interleave(src, dst, components, n);
}

template <class T>
void RowAccess::readRow(int y, unsigned i, size_t left, size_t right)
{
    const FormatInfo &f = *m_view.format;
    const size_t width = size_t(m_view.width);
    const bool chromaRow = f.family == Family::Yuv && (i & ((1u << f.subH) - 1)) == 0;
    const size_t cl = left >> f.subW, cr = std::min((right + (size_t(1) << f.subW) - 1) >> f.subW, (width + f.subW) >> f.subW);
    const unsigned ci = i >> f.subH;
    const int cy = y >> f.subH;
    const size_t end = std::min(right, width);
    const auto src = [&](int p, int row) { return reinterpret_cast<const T *>(m_view.row(p, row)); };

    T *planes[4] = {};
    switch (f.layout) {
    case Layout::Planar: {
        std::memcpy(line<T>(0, i) + left, src(0, y) + left, (end - left) * sizeof(T));
        if (f.family == Family::Rgb || chromaRow) {
            for (int p = 1; p < 3; ++p)
                std::memcpy(line<T>(p, ci) + cl, src(p, cy) + cl, (cr - cl) * sizeof(T));
        }
        if (m_alpha)
            std::memcpy(line<T>(3, i) + left, src(3, y) + left, (end - left) * sizeof(T));
        break;
    }
    case Layout::SemiPlanar: {
        planes[0] = line<T>(0, i) + left;
        split(src(0, y) + left, planes, 1, end - left, f.shift);
        if (chromaRow) {
            planes[0] = line<T>(f.swapped ? 2 : 1, ci) + cl;
            planes[1] = line<T>(f.swapped ? 1 : 2, ci) + cl;
            split(src(1, cy) + 2 * cl, planes, 2, cr - cl, f.shift);
        }
        break;
    }
    case Layout::PackedYuv: {
        T *chroma = reinterpret_cast<T *>(m_row.data());
        T *luma = line<T>(0, i) + left;
        planes[0] = f.swapped ? chroma : luma;
        planes[1] = f.swapped ? luma : chroma;
        split(src(0, y) + 2 * left, planes, 2, (cr - cl) * 2, 0);
        planes[0] = line<T>(1, ci) + cl;
        planes[1] = line<T>(2, ci) + cl;
        split(chroma, planes, 2, cr - cl, 0);
        break;
    }
    case Layout::V210: {
        uint16_t *yuv[3] = {line<uint16_t>(0, i), line<uint16_t>(1, i), line<uint16_t>(2, i)};
        readV210(reinterpret_cast<const uint32_t *>(m_view.row(0, y)), yuv, left, end);
        break;
    }
    case Layout::PackedRgb: {
        planes[0] = line<T>(f.swapped ? 2 : 0, i) + left;
        planes[1] = line<T>(1, i) + left;
        planes[2] = line<T>(f.swapped ? 0 : 2, i) + left;
        if (m_alpha)
            planes[3] = line<T>(3, i) + left;
        split(src(0, y) + left * size_t(f.components), planes, f.components, end - left, 0);
        break;
    }
    case Layout::Rgb10A2: {
        uint16_t *rgb[3] = {line<uint16_t>(0, i) + left, line<uint16_t>(1, i) + left, line<uint16_t>(2, i) + left};
        unpackRgb10a2(reinterpret_cast<const uint32_t *>(m_view.row(0, y)) + left, rgb, end - left);
        break;
    }
    }
    if (right > width) {
        for (int p = 0; p < 4; ++p) {
            if (!m_planes[p] || (f.family == Family::Yuv && (p == 1 || p == 2)))
                continue;
            T *row = line<T>(p, i);
            std::fill(row + width, row + right, row[width - 1]);
        }
    }
}

void RowAccess::read(int y, unsigned i, unsigned left, unsigned right)
{
    const FormatInfo &f = *m_view.format;
    left &= ~63u;
    right = std::min((right + 63) & ~63u, unsigned(m_width));
    for (int k = 0; k < 1 << f.subH; ++k) {
        const int row = std::min(y + k, m_view.height - 1);
        if (f.sample == Sample::U8)
            readRow<uint8_t>(row, i + unsigned(k), left, right);
        else if (f.sample == Sample::F32)
            readRow<float>(row, i + unsigned(k), left, right);
        else
            readRow<uint16_t>(row, i + unsigned(k), left, right);
    }
}

// ---- writing ---------------------------------------------------------------------------------

template <class T>
void RowAccess::writeRow(int y, unsigned i, size_t left, size_t right)
{
    const FormatInfo &f = *m_view.format;
    const size_t width = size_t(m_view.width);
    const bool chromaRow = f.family == Family::Yuv && (i & ((1u << f.subH) - 1)) == 0;
    const size_t cl = left >> f.subW, cr = std::min((right + (size_t(1) << f.subW) - 1) >> f.subW, (width + f.subW) >> f.subW);
    const unsigned ci = i >> f.subH;
    const int cy = y >> f.subH;
    const size_t end = std::min(right, width);
    const auto dst = [&](int p, int row) { return reinterpret_cast<T *>(m_view.row(p, row)); };

    const T *planes[4] = {};
    switch (f.layout) {
    case Layout::Planar: {
        std::memcpy(dst(0, y) + left, line<T>(0, i) + left, (end - left) * sizeof(T));
        if (f.family == Family::Rgb || chromaRow) {
            for (int p = 1; p < 3; ++p)
                std::memcpy(dst(p, cy) + cl, line<T>(p, ci) + cl, (cr - cl) * sizeof(T));
        }
        break;
    }
    case Layout::SemiPlanar: {
        planes[0] = line<T>(0, i) + left;
        join(planes, dst(0, y) + left, 1, end - left, f.shift);
        if (chromaRow) {
            planes[0] = line<T>(f.swapped ? 2 : 1, ci) + cl;
            planes[1] = line<T>(f.swapped ? 1 : 2, ci) + cl;
            join(planes, dst(1, cy) + 2 * cl, 2, cr - cl, f.shift);
        }
        break;
    }
    case Layout::PackedYuv: {
        T *chroma = reinterpret_cast<T *>(m_row.data());
        planes[0] = line<T>(1, ci) + cl;
        planes[1] = line<T>(2, ci) + cl;
        join(planes, chroma, 2, cr - cl, 0);
        const T *luma = line<T>(0, i) + left;
        planes[0] = f.swapped ? chroma : luma;
        planes[1] = f.swapped ? luma : chroma;
        join(planes, dst(0, y) + 2 * left, 2, (cr - cl) * 2, 0);
        break;
    }
    case Layout::V210: {
        const uint16_t *yuv[3] = {line<uint16_t>(0, i), line<uint16_t>(1, i), line<uint16_t>(2, i)};
        writeV210(yuv, reinterpret_cast<uint32_t *>(m_view.row(0, y)), left, right, size_t(m_width));
        break;
    }
    case Layout::PackedRgb: {
        planes[0] = line<T>(f.swapped ? 2 : 0, i) + left;
        planes[1] = line<T>(1, i) + left;
        planes[2] = line<T>(f.swapped ? 0 : 2, i) + left;
        if (f.alpha)
            planes[3] = m_alpha ? line<T>(3, i) + left : reinterpret_cast<const T *>(m_opaque.data());
        join(planes, dst(0, y) + left * size_t(f.components), f.components, end - left, 0);
        break;
    }
    case Layout::Rgb10A2: {
        const uint16_t *rgb[3] = {line<uint16_t>(0, i) + left, line<uint16_t>(1, i) + left, line<uint16_t>(2, i) + left};
        packRgb10a2(rgb, reinterpret_cast<uint32_t *>(m_view.row(0, y)) + left, end - left);
        break;
    }
    }
}

void RowAccess::write(int y, unsigned i, unsigned left, unsigned right)
{
    const FormatInfo &f = *m_view.format;
    for (int k = 0; k < 1 << f.subH && y + k < m_view.height; ++k) {
        if (f.sample == Sample::U8)
            writeRow<uint8_t>(y + k, i + unsigned(k), left, right);
        else if (f.sample == Sample::F32)
            writeRow<float>(y + k, i + unsigned(k), left, right);
        else
            writeRow<uint16_t>(y + k, i + unsigned(k), left, right);
    }
}

} // namespace xvsig
