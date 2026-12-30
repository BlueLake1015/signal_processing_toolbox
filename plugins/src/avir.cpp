#include <XvSignal/XvSigPlugin.hpp>

#include <avir/avir.h>
#include <avir/lancir.h>

#include <cstring>

class Resize : public xvsig::Instance {
    void start() override
    {
        m_fast = choice<bool>("method", "avir", {{"avir", false}, {"lancir", true}});
        const int bits = task().src.format == XVSIG_PIX_RGBA16 ? 16 : 8;
        m_resizer = std::make_unique<avir::CImageResizer<>>(bits);
    }
    template <class T>
    void run(const XvSigFrame &src, const XvSigFrame &dst, int components)
    {
        // The destination has no stride parameter: the result is packed
        std::vector<T> out(size_t(dst.width) * size_t(dst.height) * size_t(components));
        const int stride = int(src.stride[0] / ptrdiff_t(sizeof(T)));
        const T *in = static_cast<const T *>(src.data[0]);
        if (m_fast)
            m_lancir.resizeImage(in, src.width, src.height, out.data(), dst.width, dst.height, components, nullptr);
        else
            m_resizer->resizeImage(in, src.width, src.height, stride, out.data(), dst.width, dst.height, components, 0);
        for (int y = 0; y < dst.height; ++y)
            std::memcpy(static_cast<uint8_t *>(dst.data[0]) + y * dst.stride[0], out.data() + size_t(y) * size_t(dst.width * components), size_t(dst.width * components) * sizeof(T));
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        const int components = src->format == XVSIG_PIX_GRAY8 ? 1 : src->format == XVSIG_PIX_RGB24 || src->format == XVSIG_PIX_BGR24 ? 3 : 4;
        if (src->format == XVSIG_PIX_RGBA16)
            run<uint16_t>(*src, dst, components);
        else if (src->format == XVSIG_PIX_RGBAF32)
            run<float>(*src, dst, components);
        else
            run<uint8_t>(*src, dst, components);
        commit();
    }
    bool m_fast = false;
    std::unique_ptr<avir::CImageResizer<>> m_resizer;
    avir::CLancIR m_lancir;
};

XVSIG_PLUGIN("avir", "3.1", "MIT", "Image resizing of very high quality",
             {xvsig::videoOp<Resize>("resize", 40, "method=avir|lancir (avir) lancir is faster", {XVSIG_PIX_RGBA, XVSIG_PIX_BGRA, XVSIG_PIX_RGB24, XVSIG_PIX_BGR24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32}, XVSIG_OP_RESIZES)})
