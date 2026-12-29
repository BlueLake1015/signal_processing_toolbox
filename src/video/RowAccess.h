#pragma once

#include "../common/AlignedBuffer.h"
#include "Format.h"

namespace xvsig {

// A picture, or some rows of it, in memory of the caller or our own
struct View {
    const FormatInfo *format = nullptr;
    int width = 0, height = 0; // of the whole picture
    int top = 0; // the first row in memory; a multiple of the vertical subsampling
    int rows = 0; // in memory
    uint8_t *data[4] = {};
    ptrdiff_t stride[4] = {};
    bool alpha = false; // planar formats: plane 3 is alpha

    static View of(const XvSigFrame &frame);

    int chromaShift(int plane) const { return plane == 1 || plane == 2 ? format->subH : 0; }
    uint8_t *row(int plane, int y) const { return data[plane] + ptrdiff_t(y - (top >> chromaShift(plane))) * stride[plane]; }
};

// Converts between the pixel formats of the caller and separate planes of the same depth, where the
// value is in the low bits. That is what zimg works with.
class RowAccess {
public:
    // Room for `lines` rows (a power of 2) that are used in turns. width and height: those of the
    // planes, which are rounded up for formats with subsampling.
    void prepare(const View &view, int width, int height, int lines, bool alpha);

    uint8_t *plane(int p) { return m_planes[p]; }
    ptrdiff_t stride(int p) const { return m_strides[p]; }
    unsigned mask(int p) const { return m_masks[p]; }

    // Row y of the picture (and the ones that share its chroma) to or from line i, columns left to
    // right. Beyond the right and lower edge, the last pixel is repeated.
    void read(int y, unsigned i, unsigned left, unsigned right);
    void write(int y, unsigned i, unsigned left, unsigned right);

private:
    template <class T>
    void readRow(int y, unsigned i, size_t left, size_t right);
    template <class T>
    void writeRow(int y, unsigned i, size_t left, size_t right);
    template <class T>
    T *line(int p, unsigned i)
    {
        return reinterpret_cast<T *>(m_planes[p] + ptrdiff_t(i & m_masks[p]) * m_strides[p]);
    }

    View m_view;
    int m_width = 0, m_height = 0;
    bool m_alpha = false;
    AlignedBuffer<uint8_t> m_memory, m_row, m_opaque;
    uint8_t *m_planes[4] = {};
    ptrdiff_t m_strides[4] = {};
    unsigned m_masks[4] = {};
};

} // namespace xvsig
