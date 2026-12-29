// The vector code of XvSignal, in versions for SSE4, AVX2, AVX-512 and NEON that are chosen at run
// time. All functions work on one row.
#pragma once

#include "../common/AlignedBuffer.h"

#include <cstddef>
#include <cstdint>

namespace xvsig {

const char *simdName();

// ---- interleaved <-> planar. `n`: samples per component. Rows may have any alignment and size.
void deinterleave(const uint8_t *src, uint8_t *const *dst, int components, size_t n);
void deinterleave(const uint16_t *src, uint16_t *const *dst, int components, size_t n, int shiftRight);
void deinterleave(const float *src, float *const *dst, int components, size_t n);
void interleave(const uint8_t *const *src, uint8_t *dst, int components, size_t n);
void interleave(const uint16_t *const *src, uint16_t *dst, int components, size_t n, int shiftLeft);
void interleave(const float *const *src, float *dst, int components, size_t n);
void unpackRgb10a2(const uint32_t *src, uint16_t *const *rgb, size_t n);
void packRgb10a2(const uint16_t *const *rgb, uint32_t *dst, size_t n);

// The rows of the following filters are float, aligned, and have room for whole registers behind
// the end (see FloatPlanes in Video.cpp).

// A function given as table of size + 1 values plus one more, over the fourth root of its argument:
// that gives dark values the precision they need. Values between the entries are interpolated.
struct RootTable {
    static constexpr int size = 4096;
    AlignedBuffer<float> values;
    template <class Function> // function(x) for x = 0..1
    void fill(Function &&function)
    {
        float *v = values.reserve(size + 2);
        for (int i = 0; i <= size; ++i) {
            const double t = double(i) / size;
            v[i] = float(function(t * t * t * t));
        }
        v[size + 1] = v[size];
    }
};

// The same over the argument itself, for functions that are flat near 0
struct EvenTable {
    static constexpr int size = 4096;
    AlignedBuffer<float> values;
    template <class Function>
    void fill(Function &&function)
    {
        float *v = values.reserve(size + 2);
        for (int i = 0; i <= size; ++i)
            v[i] = float(function(double(i) / size));
        v[size + 1] = v[size];
    }
};

// The signal of the source to light, to the signal of the destination
struct ColorStage {
    bool decode = true;
    EvenTable light;
    bool ootf = false; // HLG: light so far is that of the scene
    float sceneLuma[3] = {};
    RootTable ootfGain; // over the luminance of the scene, 0..1
    bool toneMap = false;
    RootTable gain; // of the highest component, over 0..inPeak
    RootTable whiten; // how far to go to white
    float inPeak = 1; // in units of SDR white, like all values here
    float peakGain = 1; // gain at inPeak
    float matrix[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1}; // primaries
    bool desaturate = true; // else clip
    bool compress = true; // gradually
    float luma[3] = {}; // of the destination
    float outPeak = 1;
    bool inverseOotf = false; // HLG
    RootTable inverseOotfGain; // over 0..outPeak
    bool encode = true;
    RootTable transfer; // over 0..outPeak
};
void colorRow(const ColorStage &stage, float *r, float *g, float *b, size_t n);

struct AdjustStage {
    float matrix[9]; // saturation and hue
    float scale = 1, offset = 0; // contrast and brightness
    float power = 1; // 1 / gamma
};
void adjustRow(const AdjustStage &stage, float *r, float *g, float *b, size_t n);

struct LutStage {
    int size = 0;
    const float *data = nullptr; // R, G, B, 0
    float low[3] = {0, 0, 0}, high[3] = {1, 1, 1};
    float strength = 1;
};
void lutRow(const LutStage &stage, float *r, float *g, float *b, size_t n);

// rows[y]: the rows above, at, and below the result, with at least `radius` valid values on each side.
void casRow(const float *const rows[3], float *out, size_t n, float amount);
constexpr int denoiseRadius = 2;
// rows[component][y], y = 0..4
void denoiseRow(const float *const rows[3][5], float *const out[3], size_t n, float strength);
// Weighted sum of rows (vertical) or neighbours (horizontal); weights[0] is the middle
void blurColumns(const float *const *rows, float *out, size_t n, const float *weights, int radius);
void blurRow(const float *row, float *out, size_t n, const float *weights, int radius);
// out = row + amount * (row - blurred)
void unsharpRow(const float *row, const float *blurred, float *out, size_t n, float amount);

} // namespace xvsig
