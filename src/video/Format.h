#pragma once

#include "XvSignal/XvSigVideo.h"

namespace xvsig {

enum class Layout { Planar, SemiPlanar, PackedYuv, V210, PackedRgb, Rgb10A2 };
enum class Family { Gray, Yuv, Rgb };
enum class Sample { U8, U16, F16, F32 };

struct FormatInfo {
    int32_t id;
    const char *name;
    Layout layout;
    Family family;
    Sample sample;
    int depth;
    int shift; // position of the lowest bit in 16 bit samples
    int subW, subH; // log2 of the chroma subsampling
    int planes;
    int components; // of an interleaved plane
    bool alpha;
    bool swapped; // VU instead of UV, BGR instead of RGB, UYVY instead of YUY2

    int sampleBytes() const { return sample == Sample::U8 ? 1 : sample == Sample::F32 ? 4 : 2; }
    bool isFloat() const { return sample == Sample::F16 || sample == Sample::F32; }
};

const FormatInfo *formatInfo(int32_t format); // nullptr if unknown

// Bytes of one row and number of rows of a plane
size_t planeRowBytes(const FormatInfo &format, int width, int plane);
int planeRows(const FormatInfo &format, int height, int plane);

// Checks everything in a frame that can be checked
XvSigResult checkFrame(const XvSigFrame *frame, const char *name);

} // namespace xvsig
