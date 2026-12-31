#include "ToneMap.h"

#include <lcms2.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>
#include <mutex>
#include <new>
#include <tuple>
#include <vector>

namespace xvsig {

static float toPq(float nits)
{
    return pl_hdr_rescale(PL_HDR_NITS, PL_HDR_PQ, nits);
}

static float toNits(float pq)
{
    return pl_hdr_rescale(PL_HDR_PQ, PL_HDR_NITS, pq);
}

const pl_raw_primaries &rawPrimaries(int primaries)
{
    pl_color_primaries p = PL_COLOR_PRIM_BT_709;
    switch (primaries) {
    case XVSIG_PRIMARIES_BT470M:
        p = PL_COLOR_PRIM_BT_470M;
        break;
    case XVSIG_PRIMARIES_BT470BG:
        p = PL_COLOR_PRIM_BT_601_625;
        break;
    case XVSIG_PRIMARIES_BT601:
    case XVSIG_PRIMARIES_SMPTE240M:
        p = PL_COLOR_PRIM_BT_601_525;
        break;
    case XVSIG_PRIMARIES_FILM:
        p = PL_COLOR_PRIM_FILM_C;
        break;
    case XVSIG_PRIMARIES_BT2020:
        p = PL_COLOR_PRIM_BT_2020;
        break;
    case XVSIG_PRIMARIES_DCI_P3:
        p = PL_COLOR_PRIM_DCI_P3;
        break;
    case XVSIG_PRIMARIES_DISPLAY_P3:
        p = PL_COLOR_PRIM_DISPLAY_P3;
        break;
    case XVSIG_PRIMARIES_EBU3213:
        p = PL_COLOR_PRIM_EBU_3213;
        break;
    default:
        break;
    }
    return *pl_raw_primaries_get(p);
}

std::array<double, 9> saturationMatrix(int primaries, double saturation, double hue)
{
    pl_color_system system = PL_COLOR_SYSTEM_BT_709;
    if (primaries == XVSIG_PRIMARIES_BT2020)
        system = PL_COLOR_SYSTEM_BT_2020_NC;
    else if (primaries == XVSIG_PRIMARIES_BT470BG || primaries == XVSIG_PRIMARIES_BT601)
        system = PL_COLOR_SYSTEM_BT_601;
    const auto decode = [&](const pl_color_adjustment &adjustment) {
        pl_color_repr repr{};
        repr.sys = system;
        repr.levels = PL_COLOR_LEVELS_FULL;
        return pl_color_repr_decode(&repr, &adjustment).mat;
    };
    pl_color_adjustment adjustment = pl_color_adjustment_neutral;
    pl_matrix3x3 encode = decode(adjustment); // RGB to YCbCr
    pl_matrix3x3_invert(&encode);
    adjustment.saturation = float(saturation);
    adjustment.hue = float(hue * 3.14159265358979323846 / 180);
    pl_matrix3x3 m = decode(adjustment);
    pl_matrix3x3_mul(&m, &encode);
    std::array<double, 9> result;
    for (size_t i = 0; i < 9; ++i)
        result[i] = double(m.m[i / 3][i % 3]);
    return result;
}

// ---- gamut -----------------------------------------------------------------------------------

// Colours as libplacebo maps them: IPTPQc4
namespace {
struct Ipt {
    pl_matrix3x3 toLms, fromLms;

    Ipt(const pl_raw_primaries &from, const pl_raw_primaries &to) : toLms(pl_ipt_rgb2lms(&from)), fromLms(pl_ipt_lms2rgb(&to)) { }

    void encode(float *c) const // RGB in cd/m2
    {
        pl_matrix3x3_apply(&toLms, c);
        for (int i = 0; i < 3; ++i)
            c[i] = toPq(c[i]);
        pl_matrix3x3_apply(&pl_ipt_lms2ipt, c);
    }
    void decode(float *c) const
    {
        pl_matrix3x3_apply(&pl_ipt_ipt2lms, c);
        for (int i = 0; i < 3; ++i)
            c[i] = toNits(c[i]);
        pl_matrix3x3_apply(&fromLms, c);
    }
};

void mapGamut(const pl_gamut_map_params &params, float *ipt, int count)
{
    pl_gamut_map_params p = params;
    p.lut_size_I = count;
    p.lut_size_C = p.lut_size_h = 1;
    p.lut_stride = 3;
    p.function->map(ipt, &p);
}
} // namespace

// Soft clipping takes libplacebo about 10 microseconds for a colour, and does not depend on the source
// except for its primaries. This table therefore stays in memory. Its input and output are RGB with the
// primaries of the source, in PQ from 0 to the peak, so that colours that do not change are exact.
struct ToneMap::GamutTable {
    static constexpr int size = 33;
    using Key = std::tuple<int, int, double>; // primaries, peak
    Key key;
    cmsPipeline *pipeline = nullptr;

    GamutTable() = default;
    GamutTable(const GamutTable &) = delete;
    GamutTable &operator=(const GamutTable &) = delete;
    ~GamutTable()
    {
        if (pipeline)
            cmsPipelineFree(pipeline);
    }

    static std::shared_ptr<const GamutTable> get(const Settings &s, const pl_gamut_map_params &params, ThreadPool &pool)
    {
        static std::mutex mutex;
        static std::list<std::shared_ptr<const GamutTable>> tables; // the last one first
        const Key key{s.from, s.to, s.out};
        const auto find = [&]() -> std::shared_ptr<const GamutTable> {
            const auto it = std::find_if(tables.begin(), tables.end(), [&](const auto &t) { return t->key == key; });
            if (it == tables.end())
                return nullptr;
            tables.splice(tables.begin(), tables, it);
            return tables.front();
        };
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (auto known = find())
                return known;
        }
        auto made = make(key, params, float(s.out), rawPrimaries(s.from), pool);
        std::lock_guard<std::mutex> lock(mutex);
        if (auto known = find())
            return known;
        tables.push_front(made);
        if (tables.size() > 8)
            tables.pop_back();
        return made;
    }

private:
    static std::shared_ptr<const GamutTable> make(const Key &key, const pl_gamut_map_params &params, float peak, const pl_raw_primaries &source, ThreadPool &pool)
    {
        const Ipt ipt(source, source);
        const float top = toPq(peak);
        std::vector<float> values(size_t(size) * size * size * 3);
        pool.run(size * size, [&](int row, int) {
            float line[size * 3];
            for (int i = 0; i < size; ++i) {
                const int place[3] = {row / size, row % size, i};
                for (int k = 0; k < 3; ++k)
                    line[i * 3 + k] = toNits(top * float(place[k]) / float(size - 1));
                ipt.encode(line + i * 3);
            }
            mapGamut(params, line, size);
            for (int i = 0; i < size; ++i) {
                ipt.decode(line + i * 3);
                for (int k = 0; k < 3; ++k) // may be negative: outside of the primaries of the source
                    line[i * 3 + k] = std::copysign(toPq(std::abs(line[i * 3 + k])), line[i * 3 + k]) / top;
            }
            std::copy(line, line + size * 3, values.begin() + row * size * 3);
        });
        auto table = std::make_shared<GamutTable>();
        table->key = key;
        table->pipeline = cmsPipelineAlloc(nullptr, 3, 3);
        cmsStage *stage = table->pipeline ? cmsStageAllocCLutFloat(nullptr, size, 3, 3, values.data()) : nullptr;
        if (!stage || !cmsPipelineInsertStage(table->pipeline, cmsAT_END, stage))
            throw std::bad_alloc();
        return table;
    }
};

// ---- everything together ---------------------------------------------------------------------

ToneMap::ToneMap(const Settings &settings, ThreadPool &pool) : m_settings(settings)
{
    const pl_raw_primaries &from = rawPrimaries(settings.from), &to = rawPrimaries(settings.to);
    m_primaries = pl_get_color_mapping_matrix(&from, &to, PL_INTENT_RELATIVE_COLORIMETRIC);

    static const pl_tone_map_function *const curves[] = {&pl_tone_map_bt2390, &pl_tone_map_bt2446a, &pl_tone_map_hable,
                                                         &pl_tone_map_reinhard, &pl_tone_map_mobius, &pl_tone_map_clip};
    const bool expand = settings.out > settings.in;
    m_tone.function = expand ? &pl_tone_map_bt2446a : curves[settings.curve];
    m_tone.constants.knee_offset = 0.5f; // as in ITU-R BT.2390
    m_tone.constants.reinhard_contrast = 0.5f;
    m_tone.constants.linear_knee = 0.3f;
    const pl_hdr_scaling scaling = m_tone.function->scaling; // what its curve is defined in
    m_tone.lut_size = 1;
    m_tone.input_scaling = m_tone.output_scaling = scaling;
    m_tone.input_max = pl_hdr_rescale(PL_HDR_NITS, scaling, float(settings.in));
    m_tone.output_max = pl_hdr_rescale(PL_HDR_NITS, scaling, float(settings.out));
    m_whitenFrom = double(toPq(float(settings.out / 2)));
    m_whitenTo = double(toPq(float(settings.in)));
    if (expand)
        m_settings.whiten = 0;

    m_gamut.function = settings.gamutMap == XVSIG_GAMUT_COMPRESS ? &pl_gamut_map_softclip : settings.gamutMap == XVSIG_GAMUT_DESATURATE ? &pl_gamut_map_desaturate : &pl_gamut_map_clip;
    m_gamut.input_gamut = from;
    m_gamut.output_gamut = to;
    m_gamut.max_luma = toPq(float(settings.out));
    m_gamut.constants.softclip_knee = 0.9f; // only the most saturated tenth changes
    m_gamut.constants.softclip_desat = 0.35f;
    if (settings.gamut && settings.gamutMap == XVSIG_GAMUT_COMPRESS)
        m_table = GamutTable::get(settings, m_gamut, pool);
}

ToneMap::~ToneMap() = default;

float ToneMap::curve(float nits) const
{
    // pl_tone_map_sample() would prepare the parameters again for every value
    float x = pl_hdr_rescale(PL_HDR_NITS, m_tone.input_scaling, std::min(nits, float(m_settings.in)));
    (m_settings.out > m_settings.in ? m_tone.function->map_inverse : m_tone.function->map)(&x, &m_tone);
    return pl_hdr_rescale(m_tone.output_scaling, PL_HDR_NITS, std::clamp(x, 0.f, m_tone.output_max));
}

void ToneMap::run(float *r, float *g, float *b, size_t n) const
{
    const float white = float(m_settings.white), peak = float(m_settings.out);
    const Ipt ipt(rawPrimaries(m_settings.from), rawPrimaries(m_settings.to));
    for (size_t i = 0; i < n; ++i) {
        float c[3] = {std::max(r[i], 0.f) * white, std::max(g[i], 0.f) * white, std::max(b[i], 0.f) * white};
        if (m_settings.toneMap) {
            // The curve is for the highest component, and the others follow: hues stay what they are
            const float top = std::max({c[0], c[1], c[2]}), result = curve(top);
            const float gain = top > 1e-6f ? result / top : 0;
            float t = 0;
            if (m_settings.whiten > 0 && m_whitenTo > m_whitenFrom) {
                t = float(std::clamp((double(toPq(top)) - m_whitenFrom) / (m_whitenTo - m_whitenFrom), 0.0, 1.0));
                t = m_settings.whiten * t * t * (3 - 2 * t);
            }
            for (float &v : c)
                v = v * gain + (result - v * gain) * t;
        }
        if (m_table) {
            const float scale = toPq(peak);
            float in[3], out[3];
            for (int k = 0; k < 3; ++k)
                in[k] = toPq(c[k]) / scale;
            cmsPipelineEvalFloat(in, out, m_table->pipeline);
            for (int k = 0; k < 3; ++k)
                c[k] = std::copysign(toNits(std::abs(out[k]) * scale), out[k]);
            pl_matrix3x3_apply(&m_primaries, c);
        } else {
            float inside[3] = {c[0], c[1], c[2]};
            pl_matrix3x3_apply(&m_primaries, inside);
            const float low = std::min({inside[0], inside[1], inside[2]}), high = std::max({inside[0], inside[1], inside[2]});
            // Colours that the destination can show stay exactly what they are
            if (m_settings.gamut && m_settings.gamutMap == XVSIG_GAMUT_DESATURATE && (low < -1e-5f * peak || high > 1.00001f * peak)) {
                ipt.encode(c);
                mapGamut(m_gamut, c, 1);
                ipt.decode(c);
            } else {
                std::copy(inside, inside + 3, c);
            }
        }
        r[i] = std::clamp(c[0], 0.f, peak) / white;
        g[i] = std::clamp(c[1], 0.f, peak) / white;
        b[i] = std::clamp(c[2], 0.f, peak) / white;
    }
}

} // namespace xvsig
