#pragma once

#include "RowAccess.h"

namespace xvsig {

// Rows of RGB between two steps, as separate planes in one block of memory
class Planes {
public:
    // format: RGBP16 or RGBPF32. Rows `from` to `to` of a picture.
    void reserve(int32_t format, int width, int height, int from, int to, bool alpha)
    {
        const FormatInfo &f = *formatInfo(format);
        const size_t rowBytes = (size_t(width) * size_t(f.sampleBytes()) + 63) / 64 * 64;
        const int planes = alpha ? 4 : 3;
        // Planes that start at the same place of a memory page would get into each other's way
        const size_t plane = rowBytes * size_t(to - from) + 256;
        uint8_t *memory = m_memory.reserve(plane * size_t(planes));
        m_view = {};
        m_view.format = &f;
        m_view.width = width;
        m_view.height = height;
        m_view.top = from;
        m_view.rows = to - from;
        m_view.alpha = alpha;
        for (int p = 0; p < planes; ++p) {
            m_view.data[p] = memory + plane * size_t(p);
            m_view.stride[p] = ptrdiff_t(rowBytes);
        }
    }
    const View &view() const { return m_view; }

private:
    AlignedBuffer<uint8_t> m_memory;
    View m_view;
};

} // namespace xvsig
