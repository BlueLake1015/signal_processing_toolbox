// Takes interleaved pixels apart and puts them together, one row at a time, with Highway: in versions
// for SSE4, AVX2, AVX-512 and NEON that are chosen at run time.
#pragma once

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

} // namespace xvsig
