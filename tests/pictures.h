// Simple, slow access to the samples of every pixel format, independent of the code of the library
#pragma once

#include "check.h"

struct FormatFacts {
    XvSigPixelFormat id;
    const char *name;
    int depth; // 0: float
    int subW, subH;
    bool rgb, gray;
};

inline const std::vector<FormatFacts> &allFormats()
{
    static const std::vector<FormatFacts> list = {
        {XVSIG_PIX_I420, "I420", 8, 1, 1, false, false},        {XVSIG_PIX_I422, "I422", 8, 1, 0, false, false},
        {XVSIG_PIX_I444, "I444", 8, 0, 0, false, false},        {XVSIG_PIX_I420P10, "I420P10", 10, 1, 1, false, false},
        {XVSIG_PIX_I422P10, "I422P10", 10, 1, 0, false, false}, {XVSIG_PIX_I444P10, "I444P10", 10, 0, 0, false, false},
        {XVSIG_PIX_I420P12, "I420P12", 12, 1, 1, false, false}, {XVSIG_PIX_I422P12, "I422P12", 12, 1, 0, false, false},
        {XVSIG_PIX_I444P12, "I444P12", 12, 0, 0, false, false}, {XVSIG_PIX_I420P16, "I420P16", 16, 1, 1, false, false},
        {XVSIG_PIX_I422P16, "I422P16", 16, 1, 0, false, false}, {XVSIG_PIX_I444P16, "I444P16", 16, 0, 0, false, false},
        {XVSIG_PIX_NV12, "NV12", 8, 1, 1, false, false},        {XVSIG_PIX_NV21, "NV21", 8, 1, 1, false, false},
        {XVSIG_PIX_NV16, "NV16", 8, 1, 0, false, false},        {XVSIG_PIX_P010, "P010", 10, 1, 1, false, false},
        {XVSIG_PIX_P012, "P012", 12, 1, 1, false, false},       {XVSIG_PIX_P016, "P016", 16, 1, 1, false, false},
        {XVSIG_PIX_P210, "P210", 10, 1, 0, false, false},       {XVSIG_PIX_YUY2, "YUY2", 8, 1, 0, false, false},
        {XVSIG_PIX_UYVY, "UYVY", 8, 1, 0, false, false},        {XVSIG_PIX_V210, "V210", 10, 1, 0, false, false},
        {XVSIG_PIX_GRAY8, "GRAY8", 8, 0, 0, false, true},       {XVSIG_PIX_GRAY10, "GRAY10", 10, 0, 0, false, true},
        {XVSIG_PIX_GRAY12, "GRAY12", 12, 0, 0, false, true},    {XVSIG_PIX_GRAY16, "GRAY16", 16, 0, 0, false, true},
        {XVSIG_PIX_RGB24, "RGB24", 8, 0, 0, true, false},       {XVSIG_PIX_BGR24, "BGR24", 8, 0, 0, true, false},
        {XVSIG_PIX_RGBA, "RGBA", 8, 0, 0, true, false},         {XVSIG_PIX_BGRA, "BGRA", 8, 0, 0, true, false},
        {XVSIG_PIX_RGB10A2, "RGB10A2", 10, 0, 0, true, false},  {XVSIG_PIX_RGBA16, "RGBA16", 16, 0, 0, true, false},
        {XVSIG_PIX_RGBAF16, "RGBAF16", 0, 0, 0, true, false},   {XVSIG_PIX_RGBAF32, "RGBAF32", 0, 0, 0, true, false},
        {XVSIG_PIX_RGBP, "RGBP", 8, 0, 0, true, false},         {XVSIG_PIX_RGBP10, "RGBP10", 10, 0, 0, true, false},
        {XVSIG_PIX_RGBP12, "RGBP12", 12, 0, 0, true, false},    {XVSIG_PIX_RGBP16, "RGBP16", 16, 0, 0, true, false},
        {XVSIG_PIX_RGBPF32, "RGBPF32", 0, 0, 0, true, false},
    };
    return list;
}

inline const FormatFacts &facts(int format)
{
    // Called for every sample
    static const std::vector<const FormatFacts *> table = [] {
        std::vector<const FormatFacts *> t(128);
        for (const FormatFacts &f : allFormats())
            t[size_t(f.id)] = &f;
        return t;
    }();
    return *table.at(size_t(format));
}

inline float halfToFloat(uint16_t h)
{
    const int e = h >> 10 & 31, m = h & 1023;
    const float v = e == 0 ? std::ldexp(float(m), -24) : std::ldexp(float(m + 1024), e - 25);
    return h >> 15 ? -v : v;
}

// 11 bits of precision, for 0 and 2^-14..65504
inline uint16_t floatToHalf(float v)
{
    if (v <= 0)
        return 0;
    int e;
    const float m = std::frexp(v, &e);
    return uint16_t((e + 14) << 10 | (int(std::lround(m * 2048)) - 1024));
}

// Component c (Y U V, R G B, or 3 for alpha) at x, y in units of that component
struct Sample {
    uint8_t *at;
    int kind; // bytes; 0: a field of a 32 bit word; -4: float; -2: half
    int shift;
};

inline Sample locate(const XvSigFrame &f, int c, int x, int y)
{
    const auto row = [&](int p) { return static_cast<uint8_t *>(f.data[p]) + y * f.stride[p]; };
    switch (f.format) {
    case XVSIG_PIX_NV12:
    case XVSIG_PIX_NV16:
        return c == 0 ? Sample{row(0) + x, 1, 0} : Sample{row(1) + 2 * x + c - 1, 1, 0};
    case XVSIG_PIX_NV21:
        return c == 0 ? Sample{row(0) + x, 1, 0} : Sample{row(1) + 2 * x + 2 - c, 1, 0};
    case XVSIG_PIX_P010:
    case XVSIG_PIX_P210:
    case XVSIG_PIX_P012:
    case XVSIG_PIX_P016: {
        const int shift = f.format == XVSIG_PIX_P016 ? 0 : f.format == XVSIG_PIX_P012 ? 4 : 6;
        return c == 0 ? Sample{row(0) + 2 * x, 2, shift} : Sample{row(1) + 4 * x + 2 * (c - 1), 2, shift};
    }
    case XVSIG_PIX_YUY2:
        return {row(0) + (c == 0 ? 2 * x : 4 * x + 2 * c - 1), 1, 0};
    case XVSIG_PIX_UYVY:
        return {row(0) + (c == 0 ? 2 * x + 1 : 4 * x + 2 * c - 2), 1, 0};
    case XVSIG_PIX_V210: {
        static const int place[3][6] = {{1, 3, 5, 7, 9, 11}, {0, 4, 8, 0, 0, 0}, {2, 6, 10, 0, 0, 0}};
        const int n = c ? 3 : 6, k = place[c][x % n];
        return {row(0) + x / n * 16 + k / 3 * 4, 0, k % 3 * 10};
    }
    case XVSIG_PIX_RGB24:
        return {row(0) + 3 * x + c, 1, 0};
    case XVSIG_PIX_BGR24:
        return {row(0) + 3 * x + 2 - c, 1, 0};
    case XVSIG_PIX_RGBA:
        return {row(0) + 4 * x + c, 1, 0};
    case XVSIG_PIX_BGRA:
        return {row(0) + 4 * x + (c == 3 ? 3 : 2 - c), 1, 0};
    case XVSIG_PIX_RGB10A2:
        return {row(0) + 4 * x, 0, 10 * c};
    case XVSIG_PIX_RGBA16:
        return {row(0) + 8 * x + 2 * c, 2, 0};
    case XVSIG_PIX_RGBAF16:
        return {row(0) + 8 * x + 2 * c, -2, 0};
    case XVSIG_PIX_RGBAF32:
        return {row(0) + 16 * x + 4 * c, -4, 0};
    case XVSIG_PIX_RGBPF32:
        return {row(c) + 4 * x, -4, 0};
    default:
        return facts(f.format).depth > 8 ? Sample{row(c) + 2 * x, 2, 0} : Sample{row(c) + x, 1, 0};
    }
}

inline double get(const XvSigFrame &f, int c, int x, int y)
{
    const Sample s = locate(f, c, x, y);
    uint16_t v16;
    uint32_t v32;
    float v;
    switch (s.kind) {
    case 1:
        return *s.at;
    case 2:
        std::memcpy(&v16, s.at, 2);
        return v16 >> s.shift;
    case -2:
        std::memcpy(&v16, s.at, 2);
        return halfToFloat(v16);
    case -4:
        std::memcpy(&v, s.at, 4);
        return v;
    default:
        std::memcpy(&v32, s.at, 4);
        return v32 >> s.shift & 1023;
    }
}

inline void put(const XvSigFrame &f, int c, int x, int y, double value)
{
    const Sample s = locate(f, c, x, y);
    uint16_t v16;
    uint32_t v32;
    const float v = float(value);
    switch (s.kind) {
    case 1:
        *s.at = uint8_t(std::lround(value));
        break;
    case 2:
        v16 = uint16_t(std::lround(value) << s.shift);
        std::memcpy(s.at, &v16, 2);
        break;
    case -2:
        v16 = floatToHalf(v);
        std::memcpy(s.at, &v16, 2);
        break;
    case -4:
        std::memcpy(s.at, &v, 4);
        break;
    default:
        std::memcpy(&v32, s.at, 4);
        v32 = (v32 & ~(1023u << s.shift)) | uint32_t(std::lround(value)) << s.shift;
        if (f.format == XVSIG_PIX_RGB10A2)
            v32 |= 3u << 30;
        std::memcpy(s.at, &v32, 4);
    }
}

// A frame between guard bytes, optionally at an odd address or upside down
class GuardedFrame {
public:
    GuardedFrame(int width, int height, int format, size_t align = 64, size_t offset = 0, bool flipped = false)
    {
        frame.width = width, frame.height = height, frame.format = format;
        size_t size = 0;
        xvsig::check(xvSigFrameLayout(&frame, nullptr, align, &size));
        m_memory.assign(size + 2 * guard + 64, 0xCD);
        uint8_t *start = m_memory.data();
        start += (64 - reinterpret_cast<uintptr_t>(start) % 64) % 64 + guard + offset;
        xvsig::check(xvSigFrameLayout(&frame, start, align, &size));
        for (int p = 0; p < xvSigFormatPlanes(format); ++p) {
            size_t bytes = 0;
            int32_t rows = 0;
            xvsig::check(xvSigFormatPlaneSize(format, width, height, p, &bytes, &rows));
            for (int y = 0; y < rows; ++y)
                std::memset(static_cast<uint8_t *>(frame.data[p]) + y * frame.stride[p], 0, bytes);
            if (flipped) {
                frame.data[p] = static_cast<uint8_t *>(frame.data[p]) + (rows - 1) * frame.stride[p];
                frame.stride[p] = -frame.stride[p];
            }
        }
    }
    operator const XvSigFrame &() const { return frame; }

    // Nothing outside the picture was written, including the gaps between the rows
    bool intact()
    {
        std::vector<uint8_t> copy = m_memory;
        for (int p = 0; p < xvSigFormatPlanes(frame.format); ++p) {
            size_t bytes = 0;
            int32_t rows = 0;
            xvsig::check(xvSigFormatPlaneSize(frame.format, frame.width, frame.height, p, &bytes, &rows));
            for (int y = 0; y < rows; ++y)
                std::memset(copy.data() + (static_cast<uint8_t *>(frame.data[p]) + y * frame.stride[p] - m_memory.data()), 0xCD, bytes);
        }
        for (uint8_t v : copy) {
            if (v != 0xCD)
                return false;
        }
        return true;
    }

    static constexpr size_t guard = 256;
    XvSigFrame frame{};

private:
    std::vector<uint8_t> m_memory;
};

inline int componentWidth(const XvSigFrame &f, int c)
{
    const FormatFacts &i = facts(f.format);
    return !i.rgb && c ? (f.width + i.subW) >> i.subW : f.width;
}

inline int componentHeight(const XvSigFrame &f, int c)
{
    const FormatFacts &i = facts(f.format);
    return !i.rgb && c ? (f.height + i.subH) >> i.subH : f.height;
}

inline int components(const XvSigFrame &f)
{
    return facts(f.format).gray ? 1 : 3;
}

inline double peakOf(const XvSigFrame &f)
{
    const int depth = facts(f.format).depth;
    return depth ? (1 << depth) - 1 : 1;
}

// function(c, x, y) with x and y from 0 to 1 returns 0..1
inline void fill(const XvSigFrame &f, const std::function<double(int c, double x, double y)> &function)
{
    for (int c = 0; c < components(f); ++c) {
        const int w = componentWidth(f, c), h = componentHeight(f, c);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x)
                put(f, c, x, y, function(c, (x + 0.5) / w, (y + 0.5) / h) * peakOf(f));
        }
    }
    const bool alpha = f.format == XVSIG_PIX_RGBA || f.format == XVSIG_PIX_BGRA || f.format == XVSIG_PIX_RGBA16
        || f.format == XVSIG_PIX_RGBAF16 || f.format == XVSIG_PIX_RGBAF32;
    for (int y = 0; alpha && y < f.height; ++y) {
        for (int x = 0; x < f.width; ++x)
            put(f, 3, x, y, peakOf(f));
    }
}

inline void fillRandom(const XvSigFrame &f, unsigned seed)
{
    std::mt19937 random(seed);
    fill(f, [&](int, double, double) { return facts(f.format).depth ? random() / 4294967295.0 : (random() % 1024) / 1024.0; });
}

struct Difference {
    double highest = 0, mean = 0;
};

// In units of full scale
inline Difference difference(const XvSigFrame &a, const XvSigFrame &b)
{
    Difference d;
    double count = 0;
    for (int c = 0; c < components(a); ++c) {
        for (int y = 0; y < componentHeight(a, c); ++y) {
            for (int x = 0; x < componentWidth(a, c); ++x) {
                const double e = std::abs(get(a, c, x, y) / peakOf(a) - get(b, c, x, y) / peakOf(b));
                d.highest = std::max(d.highest, e);
                d.mean += e;
                ++count;
            }
        }
    }
    d.mean /= count;
    return d;
}
