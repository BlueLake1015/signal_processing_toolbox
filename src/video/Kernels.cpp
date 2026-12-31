#include "Kernels.h"

#undef HWY_TARGET_INCLUDE
#define HWY_TARGET_INCLUDE "video/Kernels.cpp" // this file is compiled once for every instruction set
#include <hwy/foreach_target.h>

#include <hwy/highway.h>

HWY_BEFORE_NAMESPACE();
namespace xvsig {
namespace HWY_NAMESPACE {

namespace hn = hwy::HWY_NAMESPACE;

// ---- interleaving ----------------------------------------------------------------------------

template <class T>
HWY_INLINE T shifted(T value, int right, int left)
{
    if constexpr (sizeof(T) == 2)
        return T(T(value >> right) << left);
    else
        return value;
}

template <class T, class V>
HWY_INLINE V shiftedVector(V v, int right, int left)
{
    if constexpr (sizeof(T) == 2) {
        if (right)
            v = hn::ShiftRightSame(v, right);
        if (left)
            v = hn::ShiftLeftSame(v, left);
    }
    return v;
}

template <class T>
HWY_INLINE void deinterleaveAny(const T *HWY_RESTRICT src, T *const *dst, int components, size_t n, int shift)
{
    const hn::ScalableTag<T> d;
    const size_t N = hn::Lanes(d);
    size_t i = 0;
    hn::Vec<decltype(d)> a, b, c, e;
    const auto put = [&](int component, hn::Vec<decltype(d)> v) HWY_ATTR {
        if (dst[component])
            hn::StoreU(shiftedVector<T>(v, shift, 0), d, dst[component] + i);
    };
    for (; i + N <= n; i += N) {
        switch (components) {
        case 1:
            put(0, hn::LoadU(d, src + i));
            break;
        case 2:
            hn::LoadInterleaved2(d, src + 2 * i, a, b);
            put(0, a), put(1, b);
            break;
        case 3:
            hn::LoadInterleaved3(d, src + 3 * i, a, b, c);
            put(0, a), put(1, b), put(2, c);
            break;
        default:
            hn::LoadInterleaved4(d, src + 4 * i, a, b, c, e);
            put(0, a), put(1, b), put(2, c), put(3, e);
        }
    }
    for (; i < n; ++i) {
        for (int k = 0; k < components; ++k) {
            if (dst[k])
                dst[k][i] = shifted<T>(src[i * size_t(components) + size_t(k)], shift, 0);
        }
    }
}

template <class T>
HWY_INLINE void interleaveAny(const T *const *src, T *HWY_RESTRICT dst, int components, size_t n, int shift)
{
    const hn::ScalableTag<T> d;
    const size_t N = hn::Lanes(d);
    size_t i = 0;
    const auto get = [&](int component) HWY_ATTR { return shiftedVector<T>(hn::LoadU(d, src[component] + i), 0, shift); };
    for (; i + N <= n; i += N) {
        switch (components) {
        case 1:
            hn::StoreU(get(0), d, dst + i);
            break;
        case 2:
            hn::StoreInterleaved2(get(0), get(1), d, dst + 2 * i);
            break;
        case 3:
            hn::StoreInterleaved3(get(0), get(1), get(2), d, dst + 3 * i);
            break;
        default:
            hn::StoreInterleaved4(get(0), get(1), get(2), get(3), d, dst + 4 * i);
        }
    }
    for (; i < n; ++i) {
        for (int k = 0; k < components; ++k)
            dst[i * size_t(components) + size_t(k)] = shifted<T>(src[k][i], 0, shift);
    }
}

void DeinterleaveU8(const uint8_t *src, uint8_t *const *dst, int components, size_t n, int)
{
    deinterleaveAny(src, dst, components, n, 0);
}
void DeinterleaveU16(const uint16_t *src, uint16_t *const *dst, int components, size_t n, int shift)
{
    deinterleaveAny(src, dst, components, n, shift);
}
void DeinterleaveF32(const float *src, float *const *dst, int components, size_t n, int)
{
    deinterleaveAny(src, dst, components, n, 0);
}
void InterleaveU8(const uint8_t *const *src, uint8_t *dst, int components, size_t n, int)
{
    interleaveAny(src, dst, components, n, 0);
}
void InterleaveU16(const uint16_t *const *src, uint16_t *dst, int components, size_t n, int shift)
{
    interleaveAny(src, dst, components, n, shift);
}
void InterleaveF32(const float *const *src, float *dst, int components, size_t n, int)
{
    interleaveAny(src, dst, components, n, 0);
}

void UnpackRgb10a2(const uint32_t *HWY_RESTRICT src, uint16_t *const *rgb, size_t n)
{
    const hn::ScalableTag<uint32_t> d;
    const hn::Rebind<uint16_t, decltype(d)> half;
    const auto mask = hn::Set(d, 1023u);
    size_t i = 0;
    for (; i + hn::Lanes(d) <= n; i += hn::Lanes(d)) {
        const auto v = hn::LoadU(d, src + i);
        hn::StoreU(hn::DemoteTo(half, hn::And(v, mask)), half, rgb[0] + i);
        hn::StoreU(hn::DemoteTo(half, hn::And(hn::ShiftRight<10>(v), mask)), half, rgb[1] + i);
        hn::StoreU(hn::DemoteTo(half, hn::And(hn::ShiftRight<20>(v), mask)), half, rgb[2] + i);
    }
    for (; i < n; ++i) {
        for (int k = 0; k < 3; ++k)
            rgb[k][i] = uint16_t(src[i] >> (10 * k) & 1023);
    }
}

void PackRgb10a2(const uint16_t *const *rgb, uint32_t *HWY_RESTRICT dst, size_t n)
{
    const hn::ScalableTag<uint32_t> d;
    const hn::Rebind<uint16_t, decltype(d)> half;
    const auto alpha = hn::Set(d, 3u << 30);
    size_t i = 0;
    for (; i + hn::Lanes(d) <= n; i += hn::Lanes(d)) {
        const auto r = hn::PromoteTo(d, hn::LoadU(half, rgb[0] + i));
        const auto g = hn::PromoteTo(d, hn::LoadU(half, rgb[1] + i));
        const auto b = hn::PromoteTo(d, hn::LoadU(half, rgb[2] + i));
        hn::StoreU(hn::Or(hn::Or(r, hn::ShiftLeft<10>(g)), hn::Or(hn::ShiftLeft<20>(b), alpha)), d, dst + i);
    }
    for (; i < n; ++i)
        dst[i] = uint32_t(rgb[0][i]) | uint32_t(rgb[1][i]) << 10 | uint32_t(rgb[2][i]) << 20 | 3u << 30;
}

const char *SimdName()
{
    return hwy::TargetName(HWY_TARGET);
}

} // namespace HWY_NAMESPACE
} // namespace xvsig
HWY_AFTER_NAMESPACE();

#if HWY_ONCE
namespace xvsig {

HWY_EXPORT(DeinterleaveU8);
HWY_EXPORT(DeinterleaveU16);
HWY_EXPORT(DeinterleaveF32);
HWY_EXPORT(InterleaveU8);
HWY_EXPORT(InterleaveU16);
HWY_EXPORT(InterleaveF32);
HWY_EXPORT(UnpackRgb10a2);
HWY_EXPORT(PackRgb10a2);
HWY_EXPORT(SimdName);

const char *simdName()
{
    return HWY_DYNAMIC_DISPATCH(SimdName)();
}
void deinterleave(const uint8_t *src, uint8_t *const *dst, int components, size_t n)
{
    HWY_DYNAMIC_DISPATCH(DeinterleaveU8)(src, dst, components, n, 0);
}
void deinterleave(const uint16_t *src, uint16_t *const *dst, int components, size_t n, int shiftRight)
{
    HWY_DYNAMIC_DISPATCH(DeinterleaveU16)(src, dst, components, n, shiftRight);
}
void deinterleave(const float *src, float *const *dst, int components, size_t n)
{
    HWY_DYNAMIC_DISPATCH(DeinterleaveF32)(src, dst, components, n, 0);
}
void interleave(const uint8_t *const *src, uint8_t *dst, int components, size_t n)
{
    HWY_DYNAMIC_DISPATCH(InterleaveU8)(src, dst, components, n, 0);
}
void interleave(const uint16_t *const *src, uint16_t *dst, int components, size_t n, int shiftLeft)
{
    HWY_DYNAMIC_DISPATCH(InterleaveU16)(src, dst, components, n, shiftLeft);
}
void interleave(const float *const *src, float *dst, int components, size_t n)
{
    HWY_DYNAMIC_DISPATCH(InterleaveF32)(src, dst, components, n, 0);
}
void unpackRgb10a2(const uint32_t *src, uint16_t *const *rgb, size_t n)
{
    HWY_DYNAMIC_DISPATCH(UnpackRgb10a2)(src, rgb, n);
}
void packRgb10a2(const uint16_t *const *rgb, uint32_t *dst, size_t n)
{
    HWY_DYNAMIC_DISPATCH(PackRgb10a2)(rgb, dst, n);
}

} // namespace xvsig
#endif
