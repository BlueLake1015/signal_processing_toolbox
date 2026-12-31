#include "ColorMap.h"

#include "../filter/Registry.h"
#include "Lut3D.h"
#include "ZimgPass.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <stdexcept>

namespace xvsig {

// Steps of the table for each component. The signal of PQ is even enough that 65 leave errors of less
// than half a step of 10 bits.
static constexpr int lightSize = 65;

// The operation "lut" of the OpenColorIO plugin, without the filter around it: the table is handed over in
// memory, and all threads use one instance.
class ColorMap::Fast {
public:
    static std::unique_ptr<Fast> make(const std::vector<float> &table, int size, double highest)
    {
        const std::vector<Match> found = findOperation(XVSIG_KIND_VIDEO, "lut", "opencolorio");
        if (found.empty())
            return nullptr;
        std::unique_ptr<Fast> fast(new Fast);
        fast->m_plugin = found[0].plugin;
        fast->m_table = table.data();
        fast->m_size = std::to_string(size);
        fast->m_highest = std::to_string(highest);
        XvSigTask task{};
        task.operation = found[0].operation;
        fast->m_instance = fast->m_plugin->open(&host, fast.get(), &task);
        fast->m_table = nullptr; // it has a copy
        return fast->m_instance ? std::move(fast) : nullptr;
    }
    ~Fast()
    {
        if (m_instance)
            m_plugin->close(m_instance);
    }
    void run(const View &v) const
    {
        XvSigFrame frame{};
        frame.width = v.width, frame.height = v.rows, frame.format = XVSIG_PIX_RGBPF32;
        for (int p = 0; p < 3; ++p)
            frame.data[p] = v.data[p], frame.stride[p] = v.stride[p];
        target = &frame;
        const XvSigResult result = m_plugin->video(m_instance, &frame, nullptr);
        target = nullptr;
        if (result != XVSIG_OK)
            throw std::runtime_error("OpenColorIO could not change the colours");
    }

private:
    const char *param(const std::string &name) const
    {
        if (name == "table") // not text, but the numbers
            return static_cast<const char *>(static_cast<const void *>(m_table));
        return name == "size" ? m_size.c_str() : name == "highest" ? m_highest.c_str() : nullptr;
    }

    static thread_local const XvSigFrame *target;
    static const XvSigHost host;
    const XvSigPlugin *m_plugin = nullptr;
    void *m_instance = nullptr;
    const float *m_table = nullptr;
    std::string m_size, m_highest;
};

thread_local const XvSigFrame *ColorMap::Fast::target = nullptr;
const XvSigHost ColorMap::Fast::host = {
    sizeof(XvSigHost),
    [](void *, const char *) {},
    [](void *context, const char *name) { return static_cast<const Fast *>(context)->param(name); },
    [](void *, int32_t) -> const char * { return nullptr; },
    [](void *, XvSigFrame *frame) { // in place
        *frame = *target;
        return XVSIG_OK;
    },
    [](void *) { return XVSIG_OK; },
    nullptr,
    nullptr,
    [](void *, const char *, double) {},
    [](void *, const char *) -> const char * { return nullptr; }};

ColorMap::ColorMap() = default;
ColorMap::~ColorMap() = default;

void ColorMap::clear()
{
    m_fast.reset();
    m_transform.reset();
    m_pipeline.reset();
    m_table.clear();
    m_limit = false;
}

void ColorMap::add(cmsStage *stage)
{
    if (!stage)
        throw std::bad_alloc();
    if (!m_pipeline)
        m_pipeline.reset(cmsPipelineAlloc(nullptr, 3, 3));
    if (!m_pipeline || !cmsPipelineInsertStage(m_pipeline.get(), cmsAT_END, stage)) {
        cmsStageFree(stage);
        throw std::bad_alloc();
    }
    m_table.clear();
}

void ColorMap::addCurve(cmsToneCurve *curve)
{
    cmsToneCurve *const curves[3] = {curve, curve, curve};
    cmsStage *stage = curve ? cmsStageAllocToneCurves(nullptr, 3, curves) : nullptr;
    if (curve)
        cmsFreeToneCurve(curve);
    add(stage);
}

// Three components, the first of which changes slowest. highest: the input of the last step.
void ColorMap::addTable(int size, std::vector<float> &&table, double highest)
{
    const bool only = empty();
    if (highest != 1) {
        const double scale = 1 / highest, m[9] = {scale, 0, 0, 0, scale, 0, 0, 0, scale};
        add(cmsStageAllocMatrix(nullptr, 3, 3, m, nullptr));
    }
    add(cmsStageAllocCLutFloat(nullptr, cmsUInt32Number(size), 3, 3, table.data()));
    if (only) {
        m_table = std::move(table);
        m_size = size;
        m_highest = highest;
    }
}

// zimg knows all transfer functions, so that the table is a small picture for it
static void convertTable(const Planes &from, const XvSigColor &fromColor, const Planes &to, const XvSigColor &toColor, double white, ThreadPool &pool)
{
    const View &in = from.view(), &out = to.view();
    ZimgPass::Settings settings;
    settings.cropWidth = in.width, settings.cropHeight = in.height;
    settings.sdrWhite = white;
    ZimgPass pass;
    pass.configure({in.format, fromColor, in.width, in.height, false}, {out.format, toColor, in.width, in.height, false}, settings);
    std::vector<ZimgScratch> scratch(static_cast<size_t>(pool.size()));
    const int rows = 128;
    std::atomic<bool> failed{false};
    pool.run((in.height + rows - 1) / rows, [&](int i, int worker) {
        try {
            pass.run(i * rows, std::min((i + 1) * rows, in.height), in, out, scratch[size_t(worker)]);
        } catch (...) {
            failed = true;
        }
    });
    if (failed)
        throw std::runtime_error("zimg could not make the colour table");
}

void ColorMap::addLight(const XvSigColor &from, const XvSigColor &to, const ToneMap::Settings &settings, double highest, ThreadPool &pool)
{
    const ToneMap map(settings, pool);
    constexpr int n = lightSize, width = n * n;
    Planes signal, light, result;
    for (Planes *p : {&signal, &light, &result})
        p->reserve(XVSIG_PIX_RGBPF32, width, n, 0, n, false);
    const auto row = [](const Planes &p, int plane, int y) { return reinterpret_cast<float *>(p.view().row(plane, y)); };
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < width; ++x) { // the order of Little CMS: blue changes fastest
            row(signal, 0, y)[x] = float(highest * y / (n - 1));
            row(signal, 1, y)[x] = float(highest * (x / n) / (n - 1));
            row(signal, 2, y)[x] = float(highest * (x % n) / (n - 1));
        }
    }
    const auto linear = [](int primaries) { return XvSigColor{0, XVSIG_TRANSFER_LINEAR, primaries, XVSIG_RANGE_FULL, XVSIG_CHROMA_LEFT}; };
    convertTable(signal, from, light, linear(from.primaries), settings.white, pool);
    pool.run(n, [&](int y, int) { map.run(row(light, 0, y), row(light, 1, y), row(light, 2, y), size_t(width)); });
    convertTable(light, linear(to.primaries), result, to, settings.white, pool);

    std::vector<float> table(size_t(width) * n * 3);
    float *out = table.data();
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < width; ++x, out += 3) {
            for (int p = 0; p < 3; ++p)
                out[p] = row(result, p, y)[x];
        }
    }
    addTable(n, std::move(table), highest);
}

void ColorMap::addAdjustments(const XvSigVideoOptions &o, int primaries)
{
    std::array<double, 9> m = saturationMatrix(primaries, o.saturation, o.hue);
    for (double &v : m)
        v *= o.contrast;
    const double middle = 0.5 - 0.5 * o.contrast + o.brightness, offset[3] = {middle, middle, middle};
    add(cmsStageAllocMatrix(nullptr, 3, 3, m.data(), offset));
    if (o.gamma != 1) {
        addCurve(cmsBuildGamma(nullptr, 1.0 / o.gamma));
    }
    m_limit = true;
}

void ColorMap::addLut(const XvSigLut3D &lut, float strength)
{
    const size_t n = size_t(lut.size);
    if (std::any_of(lut.low, lut.low + 3, [](float v) { return v != 0; }) || std::any_of(lut.high, lut.high + 3, [](float v) { return v != 1; })) {
        double m[9] = {}, offset[3];
        for (int k = 0; k < 3; ++k) {
            m[k * 4] = 1.0 / (double(lut.high[k]) - lut.low[k]);
            offset[k] = -lut.low[k] * m[k * 4];
        }
        add(cmsStageAllocMatrix(nullptr, 3, 3, m, offset));
    }
    std::vector<float> table(n * n * n * 3);
    float *out = table.data();
    for (size_t r = 0; r < n; ++r) {
        for (size_t g = 0; g < n; ++g) {
            for (size_t b = 0; b < n; ++b, out += 3) {
                const size_t place[3] = {r, g, b};
                const float *entry = &lut.data[((b * n + g) * n + r) * 3];
                for (size_t k = 0; k < 3; ++k) {
                    const float old = lut.low[k] + (lut.high[k] - lut.low[k]) * float(place[k]) / float(n - 1);
                    out[k] = old + (entry[k] - old) * strength;
                }
            }
        }
    }
    addTable(lut.size, std::move(table), 1);
    m_limit = false;
}

int32_t ColorMap::finish(bool words)
{
    if (!m_table.empty() && m_size <= 129) // more than it accepts
        m_fast = Fast::make(m_table, m_size, m_highest);
    if (m_fast) {
        std::vector<float>().swap(m_table);
        return XVSIG_PIX_RGBPF32;
    }
    // Little CMS is much faster with 16 bits, which is enough for a single table between two signals
    words = words && !m_table.empty() && m_size < 256 && std::all_of(m_table.begin(), m_table.end(), [](float v) { return v >= 0 && v <= 1; });
    if (words) {
        std::vector<cmsUInt16Number> table(m_table.size());
        const std::vector<float> values = std::move(m_table);
        std::transform(values.begin(), values.end(), table.begin(), [](float v) { return cmsUInt16Number(std::lround(v * 65535)); });
        m_pipeline.reset();
        if (m_highest != 1) {
            std::vector<cmsUInt16Number> steps(4096);
            for (size_t i = 0; i < steps.size(); ++i)
                steps[i] = cmsUInt16Number(std::lround(std::min(double(i) / double(steps.size() - 1) / m_highest, 1.0) * 65535));
            addCurve(cmsBuildTabulatedToneCurve16(nullptr, cmsUInt32Number(steps.size()), steps.data()));
        }
        add(cmsStageAllocCLut16bit(nullptr, cmsUInt32Number(m_size), 3, 3, table.data()));
    }
    std::vector<float>().swap(m_table);

    struct Close {
        void operator()(void *p) const { cmsCloseProfile(p); }
    };
    const std::unique_ptr<std::remove_pointer_t<cmsHPROFILE>, Close> profile(cmsCreateProfilePlaceholder(nullptr));
    if (!profile)
        throw std::bad_alloc();
    cmsSetProfileVersion(profile.get(), 4.4);
    cmsSetDeviceClass(profile.get(), cmsSigLinkClass);
    cmsSetColorSpace(profile.get(), cmsSigRgbData);
    cmsSetPCS(profile.get(), cmsSigRgbData);
    const cmsUInt32Number type = words ? TYPE_RGB_16_PLANAR : TYPE_RGB_FLT | PLANAR_SH(1);
    // Without the first flag, several threads could not use it, and without the second one it would turn the
    // highest signal into white, which SDR in HDR is not. A table of 16 bits stays as it is.
    const cmsUInt32Number flags = cmsFLAGS_NOCACHE | cmsFLAGS_NOWHITEONWHITEFIXUP | (words ? cmsFLAGS_GRIDPOINTS(m_size) | cmsFLAGS_CLUT_PRE_LINEARIZATION : cmsFLAGS_NOOPTIMIZE);
    if (cmsWriteTag(profile.get(), words ? cmsSigAToB0Tag : cmsSigDToB0Tag, m_pipeline.get()))
        m_transform.reset(cmsCreateTransform(profile.get(), type, nullptr, type, INTENT_PERCEPTUAL, flags));
    if (!m_transform)
        throw std::runtime_error("Little CMS could not make the colour table");
    return words ? XVSIG_PIX_RGBP16 : XVSIG_PIX_RGBPF32;
}

void ColorMap::run(const View &v) const
{
    if (m_fast) {
        m_fast->run(v);
        return;
    }
    const auto plane = cmsUInt32Number(v.data[1] - v.data[0]);
    cmsDoTransformLineStride(m_transform.get(), v.data[0], v.data[0], cmsUInt32Number(v.width), cmsUInt32Number(v.rows), cmsUInt32Number(v.stride[0]),
                             cmsUInt32Number(v.stride[0]), plane, plane);
    for (int p = 0; m_limit && p < 3; ++p) {
        for (int y = 0; y < v.rows; ++y) {
            float *row = reinterpret_cast<float *>(v.data[p] + y * v.stride[p]);
            for (int x = 0; x < v.width; ++x)
                row[x] = std::min(std::max(row[x], 0.f), 1.f);
        }
    }
}

} // namespace xvsig
