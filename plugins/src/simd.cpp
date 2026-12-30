#include <XvSignal/XvSigPlugin.hpp>

#include <Simd/SimdLib.h>

class Filter : public xvsig::Instance {
public:
    ~Filter() override
    {
        if (m_context)
            SimdRelease(m_context);
    }
    void start() override
    {
        const XvSigFrame &a = task().src, &b = task().dst;
        m_channels = a.format == XVSIG_PIX_GRAY8 ? 1 : a.format == XVSIG_PIX_BGR24 || a.format == XVSIG_PIX_RGB24 ? 3 : 4;
        const float strength = float(number("strength", 0.5));
        if (operation() == "resize") {
            const bool smaller = b.width * b.height < a.width * a.height;
            const auto method = choice<SimdResizeMethodType>("filter", smaller ? "area" : "bicubic", {{"nearest", SimdResizeMethodNearest}, {"bilinear", SimdResizeMethodBilinear}, {"bicubic", SimdResizeMethodBicubic}, {"area", SimdResizeMethodArea}});
            m_context = SimdResizerInit(size_t(a.width), size_t(a.height), size_t(b.width), size_t(b.height), size_t(m_channels), SimdResizeChannelByte, method);
        } else if (operation() == "blur") {
            const float sigma = 0.5f + 5 * strength;
            m_context = SimdGaussianBlurInit(size_t(a.width), size_t(a.height), size_t(m_channels), &sigma, nullptr);
        } else {
            m_large = strength > 0.5f;
            return;
        }
        if (!m_context)
            xvsig::fail("Simd does not support this size");
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        const auto *in = static_cast<const uint8_t *>(src->data[0]);
        auto *out = static_cast<uint8_t *>(dst.data[0]);
        const size_t is = size_t(src->stride[0]), os = size_t(dst.stride[0]);
        if (operation() == "resize")
            SimdResizerRun(m_context, in, is, out, os);
        else if (operation() == "blur")
            SimdGaussianBlurRun(m_context, in, is, out, os);
        else
            (m_large ? SimdMedianFilterSquare5x5 : SimdMedianFilterSquare3x3)(in, is, size_t(src->width), size_t(src->height), size_t(m_channels), out, os);
        commit();
    }

private:
    void *m_context = nullptr;
    int m_channels = 4;
    bool m_large = false;
};

using xvsig::videoOp;
static const std::vector<int32_t> formats = {XVSIG_PIX_BGRA, XVSIG_PIX_RGBA, XVSIG_PIX_BGR24, XVSIG_PIX_RGB24, XVSIG_PIX_GRAY8};
XVSIG_PLUGIN("simd", "7.2", "MIT", "The Simd library: fast image processing",
             {videoOp<Filter>("resize", 30, "filter=nearest|bilinear|bicubic|area (area if smaller, else bicubic)", formats, XVSIG_OP_RESIZES), videoOp<Filter>("blur", 30, "strength=0..1 (0.5)", formats),
              videoOp<Filter>("denoise", 5, "strength=0..1 (0.5) median filter", formats)})
