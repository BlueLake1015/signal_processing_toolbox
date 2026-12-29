#include "Kernels.h"

#include <algorithm>

#undef HWY_TARGET_INCLUDE
#define HWY_TARGET_INCLUDE "video/Kernels.cpp" // this file is compiled once for every instruction set
#include <hwy/foreach_target.h>

#include <hwy/highway.h>

#include <hwy/contrib/math/math-inl.h>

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

// ---- colour ----------------------------------------------------------------------------------

using DF = hn::ScalableTag<float>;
using VF = hn::Vec<DF>;
constexpr DF df;

HWY_INLINE VF clamp(VF v, VF low, VF high)
{
    return hn::Min(hn::Max(v, low), high);
}

// Position in a RootTable for x = 0..1
struct TableIndex {
    hn::Vec<hn::RebindToSigned<DF>> index;
    VF fraction;
};

HWY_INLINE TableIndex tableIndex(VF x)
{
    const hn::RebindToSigned<DF> di;
    const auto position = hn::Mul(hn::Sqrt(hn::Sqrt(x)), hn::Set(df, float(RootTable::size)));
    const auto index = hn::ConvertTo(di, position);
    return {index, hn::Sub(position, hn::ConvertTo(df, index))};
}

HWY_INLINE TableIndex evenIndex(VF x)
{
    const hn::RebindToSigned<DF> di;
    const auto position = hn::Mul(x, hn::Set(df, float(EvenTable::size)));
    const auto index = hn::ConvertTo(di, position);
    return {index, hn::Sub(position, hn::ConvertTo(df, index))};
}

template <class Table>
HWY_INLINE VF look(const Table &table, const TableIndex &at)
{
    const float *values = table.values.data();
    const auto a = hn::GatherIndex(df, values, at.index);
    const auto b = hn::GatherIndex(df, values + 1, at.index);
    return hn::MulAdd(hn::Sub(b, a), at.fraction, a);
}

HWY_INLINE void multiplyMatrix(const float *m, VF &r, VF &g, VF &b)
{
    const auto row = [&](int i) HWY_ATTR {
        return hn::MulAdd(hn::Set(df, m[i]), r, hn::MulAdd(hn::Set(df, m[i + 1]), g, hn::Mul(hn::Set(df, m[i + 2]), b)));
    };
    const auto x = row(0), y = row(3), z = row(6);
    r = x, g = y, b = z;
}

HWY_INLINE VF maximum(VF a, VF b, VF c)
{
    return hn::Max(hn::Max(a, b), c);
}

HWY_INLINE VF minimum(VF a, VF b, VF c)
{
    return hn::Min(hn::Min(a, b), c);
}

// a + (b - a) * t
HWY_INLINE VF mix(VF a, VF b, VF t)
{
    return hn::MulAdd(hn::Sub(b, a), t, a);
}

void ColorRow(const ColorStage &s, float *HWY_RESTRICT rp, float *HWY_RESTRICT gp, float *HWY_RESTRICT bp, size_t n)
{
    const auto zero = hn::Zero(df), one = hn::Set(df, 1.f), tiny = hn::Set(df, 1e-9f);
    const auto inPeak = hn::Set(df, s.inPeak), inScale = hn::Set(df, 1 / s.inPeak);
    const auto outPeak = hn::Set(df, s.outPeak), outScale = hn::Set(df, 1 / s.outPeak);
    const auto lr = hn::Set(df, s.luma[0]), lg = hn::Set(df, s.luma[1]), lb = hn::Set(df, s.luma[2]);
    const auto sr = hn::Set(df, s.sceneLuma[0]), sg = hn::Set(df, s.sceneLuma[1]), sb = hn::Set(df, s.sceneLuma[2]);
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        auto r = hn::Load(df, rp + i), g = hn::Load(df, gp + i), b = hn::Load(df, bp + i);
        if (s.decode) {
            r = look(s.light, evenIndex(clamp(r, zero, one)));
            g = look(s.light, evenIndex(clamp(g, zero, one)));
            b = look(s.light, evenIndex(clamp(b, zero, one)));
        }
        if (s.ootf) {
            const auto y = hn::MulAdd(sr, r, hn::MulAdd(sg, g, hn::Mul(sb, b)));
            const auto gain = look(s.ootfGain, tableIndex(clamp(y, zero, one)));
            r = hn::Mul(r, gain), g = hn::Mul(g, gain), b = hn::Mul(b, gain);
        }
        if (s.toneMap) {
            const auto top = maximum(r, g, b);
            const auto at = tableIndex(clamp(hn::Mul(top, inScale), zero, one));
            auto gain = look(s.gain, at);
            // Brighter than the metadata promised
            gain = hn::IfThenElse(hn::Gt(top, inPeak), hn::Div(hn::Set(df, s.peakGain * s.inPeak), hn::Max(top, tiny)), gain);
            const auto white = hn::Max(hn::Mul(top, gain), zero), t = look(s.whiten, at);
            r = mix(hn::Mul(r, gain), white, t);
            g = mix(hn::Mul(g, gain), white, t);
            b = mix(hn::Mul(b, gain), white, t);
        }
        multiplyMatrix(s.matrix, r, g, b);
        if (s.desaturate) {
            // Move towards the gray of the same luminance until every component fits. The distance from
            // gray is 1 on the border of what the destination can show, first at 0 and then at the peak.
            const auto y = clamp(hn::MulAdd(lr, r, hn::MulAdd(lg, g, hn::Mul(lb, b))), zero, outPeak);
            const auto keepOf = [&](VF distance) HWY_ATTR {
                if (!s.compress)
                    return hn::Div(one, hn::Max(distance, one));
                // Above 0.9 it approaches 1 without reaching it
                const auto knee = hn::Set(df, 0.9f), rest = hn::Set(df, 0.1f);
                const auto over = hn::Max(hn::Sub(distance, knee), zero);
                const auto reduced = hn::MulAdd(rest, hn::Div(over, hn::Add(over, rest)), knee);
                return hn::IfThenElse(hn::Gt(distance, knee), hn::Div(reduced, hn::Max(distance, knee)), one);
            };
            const auto keepLow = keepOf(hn::Div(hn::Sub(y, minimum(r, g, b)), hn::Max(y, tiny)));
            r = mix(y, r, keepLow), g = mix(y, g, keepLow), b = mix(y, b, keepLow);
            const auto keepHigh = keepOf(hn::Div(hn::Sub(maximum(r, g, b), y), hn::Max(hn::Sub(outPeak, y), tiny)));
            r = mix(y, r, keepHigh), g = mix(y, g, keepHigh), b = mix(y, b, keepHigh);
        }
        r = clamp(r, zero, outPeak), g = clamp(g, zero, outPeak), b = clamp(b, zero, outPeak);
        if (s.inverseOotf) {
            const auto y = hn::MulAdd(lr, r, hn::MulAdd(lg, g, hn::Mul(lb, b)));
            const auto gain = look(s.inverseOotfGain, tableIndex(clamp(hn::Mul(y, outScale), zero, one)));
            r = hn::Min(hn::Mul(r, gain), outPeak), g = hn::Min(hn::Mul(g, gain), outPeak), b = hn::Min(hn::Mul(b, gain), outPeak);
        }
        if (s.encode) {
            r = look(s.transfer, tableIndex(hn::Min(hn::Mul(r, outScale), one)));
            g = look(s.transfer, tableIndex(hn::Min(hn::Mul(g, outScale), one)));
            b = look(s.transfer, tableIndex(hn::Min(hn::Mul(b, outScale), one)));
        }
        hn::Store(r, df, rp + i), hn::Store(g, df, gp + i), hn::Store(b, df, bp + i);
    }
}

void AdjustRow(const AdjustStage &s, float *HWY_RESTRICT rp, float *HWY_RESTRICT gp, float *HWY_RESTRICT bp, size_t n)
{
    const auto zero = hn::Zero(df), one = hn::Set(df, 1.f);
    const auto scale = hn::Set(df, s.scale), offset = hn::Set(df, s.offset), power = hn::Set(df, s.power);
    const auto finish = [&](VF v) HWY_ATTR {
        v = clamp(hn::MulAdd(v, scale, offset), zero, one);
        if (s.power != 1) {
            const auto dark = hn::Lt(v, hn::Set(df, 1e-6f));
            v = hn::IfThenZeroElse(dark, hn::Exp(df, hn::Mul(hn::Log(df, hn::IfThenElse(dark, one, v)), power)));
        }
        return v;
    };
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        auto r = hn::Load(df, rp + i), g = hn::Load(df, gp + i), b = hn::Load(df, bp + i);
        multiplyMatrix(s.matrix, r, g, b);
        hn::Store(finish(r), df, rp + i), hn::Store(finish(g), df, gp + i), hn::Store(finish(b), df, bp + i);
    }
}

// Tetrahedral interpolation: keeps gray exactly gray, and reads 4 instead of 8 entries
void LutRow(const LutStage &s, float *HWY_RESTRICT rp, float *HWY_RESTRICT gp, float *HWY_RESTRICT bp, size_t n)
{
    const hn::RebindToSigned<DF> di;
    using VI = hn::Vec<decltype(di)>;
    const auto zero = hn::Zero(df), last = hn::Set(df, float(s.size - 1)), strength = hn::Set(df, s.strength);
    const VI top = hn::Set(di, s.size - 2);
    const VI stepR = hn::Set(di, 4), stepG = hn::Set(di, 4 * s.size), stepB = hn::Set(di, 4 * s.size * s.size);
    const auto split = [&](VF v, int k, VI &index, VF &fraction) HWY_ATTR {
        const auto scale = hn::Set(df, float(s.size - 1) / (s.high[k] - s.low[k]));
        const auto position = clamp(hn::Mul(hn::Sub(v, hn::Set(df, s.low[k])), scale), zero, last);
        index = hn::Min(hn::ConvertTo(di, position), top);
        fraction = hn::Sub(position, hn::ConvertTo(df, index));
    };
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        const auto r = hn::Load(df, rp + i), g = hn::Load(df, gp + i), b = hn::Load(df, bp + i);
        VI ir, ig, ib;
        VF fr, fg, fb;
        split(r, 0, ir, fr), split(g, 1, ig, fg), split(b, 2, ib, fb);
        const VI base = hn::Add(hn::Mul(ir, stepR), hn::Add(hn::Mul(ig, stepG), hn::Mul(ib, stepB)));
        const auto high = maximum(fr, fg, fb), low = minimum(fr, fg, fb);
        const auto middle = hn::Sub(hn::Add(fr, hn::Add(fg, fb)), hn::Add(high, low));
        // From the corner along the axis with the highest fraction, then all but the lowest, then all
        const VI all = hn::Add(stepR, hn::Add(stepG, stepB));
        const auto rHigh = hn::And(hn::Ge(fr, fg), hn::Ge(fr, fb)), gHigh = hn::Ge(fg, fb);
        const VI first = hn::IfThenElse(hn::RebindMask(di, rHigh), stepR, hn::IfThenElse(hn::RebindMask(di, gHigh), stepG, stepB));
        const auto bLow = hn::And(hn::Lt(fb, fr), hn::Lt(fb, fg)), gLow = hn::Lt(fg, fr);
        const VI lowest = hn::IfThenElse(hn::RebindMask(di, bLow), stepB, hn::IfThenElse(hn::RebindMask(di, gLow), stepG, stepR));
        const VI i1 = hn::Add(base, first), i2 = hn::Add(base, hn::Sub(all, lowest)), i3 = hn::Add(base, all);
        const auto w0 = hn::Sub(hn::Set(df, 1.f), high), w1 = hn::Sub(high, middle), w2 = hn::Sub(middle, low);
        const auto component = [&](int k, VF old) HWY_ATTR {
            const float *data = s.data + k;
            const auto v = hn::MulAdd(hn::GatherIndex(df, data, base), w0,
                                      hn::MulAdd(hn::GatherIndex(df, data, i1), w1,
                                                 hn::MulAdd(hn::GatherIndex(df, data, i2), w2, hn::Mul(hn::GatherIndex(df, data, i3), low))));
            return mix(old, v, strength);
        };
        hn::Store(component(0, r), df, rp + i), hn::Store(component(1, g), df, gp + i), hn::Store(component(2, b), df, bp + i);
    }
}

// ---- neighbourhood filters -------------------------------------------------------------------

// Contrast Adaptive Sharpening, after ffx_cas.h of AMD FidelityFX (MIT licence), without its scaling
void CasRow(const float *const rows[3], float *HWY_RESTRICT out, size_t n, float amount)
{
    const float *HWY_RESTRICT above = rows[0], *HWY_RESTRICT row = rows[1], *HWY_RESTRICT below = rows[2];
    const auto zero = hn::Zero(df), one = hn::Set(df, 1.f), two = hn::Set(df, 2.f), tiny = hn::Set(df, 1e-6f);
    const auto strength = hn::Set(df, -amount / 5);
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        const auto a = hn::LoadU(df, above + i - 1), b = hn::Load(df, above + i), c = hn::LoadU(df, above + i + 1);
        const auto d = hn::LoadU(df, row + i - 1), e = hn::Load(df, row + i), f = hn::LoadU(df, row + i + 1);
        const auto g = hn::LoadU(df, below + i - 1), h = hn::Load(df, below + i), k = hn::LoadU(df, below + i + 1);
        // The cross counts twice, the corners once
        auto low = hn::Min(minimum(d, e, f), hn::Min(b, h));
        auto high = hn::Max(maximum(d, e, f), hn::Max(b, h));
        low = hn::Add(low, hn::Min(low, hn::Min(hn::Min(a, c), hn::Min(g, k))));
        high = hn::Add(high, hn::Max(high, hn::Max(hn::Max(a, c), hn::Max(g, k))));
        // Less where the contrast already is high
        const auto room = hn::Div(hn::Min(low, hn::Sub(two, high)), hn::Max(high, tiny));
        const auto w = hn::Mul(hn::Sqrt(clamp(room, zero, one)), strength);
        const auto sum = hn::MulAdd(hn::Add(hn::Add(b, d), hn::Add(f, h)), w, e);
        hn::Store(clamp(hn::Div(sum, hn::MulAdd(hn::Set(df, 4.f), w, one)), zero, one), df, out + i);
    }
}

// Bilateral filter: averages the neighbours that have a similar colour
void DenoiseRow(const float *const rows[3][5], float *const out[3], size_t n, float strength)
{
    static constexpr float distance[3] = {1.f, 0.7f, 0.35f}; // weight in each direction
    const auto zero = hn::Zero(df), one = hn::Set(df, 1.f);
    const float range = 0.02f + 0.13f * strength;
    const auto scale = hn::Set(df, 1 / (range * range)), amount = hn::Set(df, std::min(1.f, strength * 8));
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        const auto r = hn::Load(df, rows[0][2] + i), g = hn::Load(df, rows[1][2] + i), b = hn::Load(df, rows[2][2] + i);
        auto sumR = r, sumG = g, sumB = b, total = one;
        for (int y = 0; y < 5; ++y) {
            for (int x = -2; x <= 2; ++x) {
                if (y == 2 && x == 0)
                    continue;
                const ptrdiff_t at = ptrdiff_t(i) + x;
                const auto r2 = hn::LoadU(df, rows[0][y] + at), g2 = hn::LoadU(df, rows[1][y] + at), b2 = hn::LoadU(df, rows[2][y] + at);
                const auto dr = hn::Sub(r2, r), dg = hn::Sub(g2, g), db = hn::Sub(b2, b);
                const auto difference = hn::MulAdd(dr, dr, hn::MulAdd(dg, dg, hn::Mul(db, db)));
                const auto similar = hn::Max(hn::NegMulAdd(difference, scale, one), zero);
                const auto w = hn::Mul(hn::Mul(similar, similar), hn::Set(df, distance[x < 0 ? -x : x] * distance[y < 2 ? 2 - y : y - 2]));
                sumR = hn::MulAdd(r2, w, sumR), sumG = hn::MulAdd(g2, w, sumG), sumB = hn::MulAdd(b2, w, sumB);
                total = hn::Add(total, w);
            }
        }
        hn::Store(mix(r, hn::Div(sumR, total), amount), df, out[0] + i);
        hn::Store(mix(g, hn::Div(sumG, total), amount), df, out[1] + i);
        hn::Store(mix(b, hn::Div(sumB, total), amount), df, out[2] + i);
    }
}

void BlurColumns(const float *const *rows, float *HWY_RESTRICT out, size_t n, const float *weights, int radius)
{
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        auto sum = hn::Mul(hn::Load(df, rows[radius] + i), hn::Set(df, weights[0]));
        for (int k = 1; k <= radius; ++k)
            sum = hn::MulAdd(hn::Add(hn::Load(df, rows[radius - k] + i), hn::Load(df, rows[radius + k] + i)), hn::Set(df, weights[k]), sum);
        hn::Store(sum, df, out + i);
    }
}

void BlurRow(const float *HWY_RESTRICT row, float *HWY_RESTRICT out, size_t n, const float *weights, int radius)
{
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        auto sum = hn::Mul(hn::Load(df, row + i), hn::Set(df, weights[0]));
        for (int k = 1; k <= radius; ++k)
            sum = hn::MulAdd(hn::Add(hn::LoadU(df, row + i - k), hn::LoadU(df, row + i + k)), hn::Set(df, weights[k]), sum);
        hn::Store(sum, df, out + i);
    }
}

void UnsharpRow(const float *HWY_RESTRICT row, const float *HWY_RESTRICT blurred, float *HWY_RESTRICT out, size_t n, float amount)
{
    const auto zero = hn::Zero(df), one = hn::Set(df, 1.f), a = hn::Set(df, amount);
    for (size_t i = 0; i < n; i += hn::Lanes(df)) {
        const auto v = hn::Load(df, row + i);
        hn::Store(clamp(hn::MulAdd(hn::Sub(v, hn::Load(df, blurred + i)), a, v), zero, one), df, out + i);
    }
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
HWY_EXPORT(ColorRow);
HWY_EXPORT(AdjustRow);
HWY_EXPORT(LutRow);
HWY_EXPORT(CasRow);
HWY_EXPORT(DenoiseRow);
HWY_EXPORT(BlurColumns);
HWY_EXPORT(BlurRow);
HWY_EXPORT(UnsharpRow);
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
void colorRow(const ColorStage &stage, float *r, float *g, float *b, size_t n)
{
    HWY_DYNAMIC_DISPATCH(ColorRow)(stage, r, g, b, n);
}
void adjustRow(const AdjustStage &stage, float *r, float *g, float *b, size_t n)
{
    HWY_DYNAMIC_DISPATCH(AdjustRow)(stage, r, g, b, n);
}
void lutRow(const LutStage &stage, float *r, float *g, float *b, size_t n)
{
    HWY_DYNAMIC_DISPATCH(LutRow)(stage, r, g, b, n);
}
void casRow(const float *const rows[3], float *out, size_t n, float amount)
{
    HWY_DYNAMIC_DISPATCH(CasRow)(rows, out, n, amount);
}
void denoiseRow(const float *const rows[3][5], float *const out[3], size_t n, float strength)
{
    HWY_DYNAMIC_DISPATCH(DenoiseRow)(rows, out, n, strength);
}
void blurColumns(const float *const *rows, float *out, size_t n, const float *weights, int radius)
{
    HWY_DYNAMIC_DISPATCH(BlurColumns)(rows, out, n, weights, radius);
}
void blurRow(const float *row, float *out, size_t n, const float *weights, int radius)
{
    HWY_DYNAMIC_DISPATCH(BlurRow)(row, out, n, weights, radius);
}
void unsharpRow(const float *row, const float *blurred, float *out, size_t n, float amount)
{
    HWY_DYNAMIC_DISPATCH(UnsharpRow)(row, blurred, out, n, amount);
}

} // namespace xvsig
#endif
