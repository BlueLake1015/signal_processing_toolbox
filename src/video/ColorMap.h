#pragma once

#include "Color.h"
#include "Planes.h"
#include "ToneMap.h"

#include <lcms2.h>

#include <memory>

namespace xvsig {

// Changes that only depend on the colour of a pixel: tone mapping, adjustments and 3D LUTs, in this
// order. Little CMS does the work, or, if it is only one table and the plugin is there, OpenColorIO, which
// is several times faster. Here are only the tables for them.
class ColorMap {
public:
    ColorMap();
    ~ColorMap();
    void clear();
    bool empty() const { return !m_pipeline; }

    // from, to: RGB that differs in light. The settings say how one becomes the other. highest: the signal
    // of the brightest light in the source; everything above it becomes the same.
    void addLight(const XvSigColor &from, const XvSigColor &to, const ToneMap::Settings &settings, double highest, ThreadPool &pool);
    void addAdjustments(const XvSigVideoOptions &options, int primaries);
    void addLut(const XvSigLut3D &lut, float strength);

    // Returns the format for run(): RGBPF32, or RGBP16 if that is allowed and faster
    int32_t finish(bool words);
    const char *library() const { return m_fast ? "OpenColorIO" : "Little CMS"; }
    void run(const View &rows) const; // in place, by several threads at the same time

private:
    void add(cmsStage *stage);
    void addCurve(cmsToneCurve *curve);
    void addTable(int size, std::vector<float> &&table, double highest);

    struct FreePipeline {
        void operator()(cmsPipeline *p) const { cmsPipelineFree(p); }
    };
    struct FreeTransform {
        void operator()(void *t) const { cmsDeleteTransform(t); }
    };
    std::unique_ptr<cmsPipeline, FreePipeline> m_pipeline;
    std::unique_ptr<std::remove_pointer_t<cmsHTRANSFORM>, FreeTransform> m_transform;
    class Fast; // OpenColorIO
    std::unique_ptr<Fast> m_fast;
    std::vector<float> m_table; // if it is the only step
    int m_size = 0;
    double m_highest = 1;
    bool m_limit = false; // to 0..1
};

} // namespace xvsig
