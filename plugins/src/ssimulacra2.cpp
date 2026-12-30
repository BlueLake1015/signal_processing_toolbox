#include <XvSignal/XvSigPlugin.hpp>

#include <lib/jxl/codec_in_out.h>
#include <lib/jxl/enc_color_management.h>
#include <ssimulacra2.h>

class Compare : public xvsig::Instance {
    static jxl::CodecInOut wrap(const XvSigFrame &f)
    {
        jxl::Image3F image(size_t(f.width), size_t(f.height));
        for (size_t c = 0; c < 3; ++c) {
            for (int y = 0; y < f.height; ++y)
                std::copy_n(reinterpret_cast<const float *>(static_cast<const uint8_t *>(f.data[c]) + y * f.stride[c]), f.width, image.PlaneRow(c, size_t(y)));
        }
        jxl::CodecInOut io;
        io.metadata.m.SetFloat32Samples();
        io.metadata.m.color_encoding = jxl::ColorEncoding::SRGB();
        io.SetFromImage(std::move(image), io.metadata.m.color_encoding);
        return io;
    }
    void video(const XvSigFrame *src, const XvSigFrame *reference) override
    {
        if (!src)
            return;
        if (src->width < 8 || src->height < 8)
            throw std::invalid_argument("the pictures have to be at least 8 pixels wide and high");
        const jxl::CodecInOut picture = wrap(*src), original = wrap(*reference);
        m_sum += ComputeSSIMULACRA2(original.Main(), picture.Main()).Score();
        value("ssimulacra2", m_sum / ++m_count); // the mean of all pictures so far
    }
    double m_sum = 0;
    int m_count = 0;
};

XVSIG_PLUGIN("ssimulacra2", "2.1", "BSD-3-Clause", "Quality of still pictures as viewers see it: 100 identical, 90 no visible difference, 70 high, 50 medium",
             {xvsig::videoOp<Compare>("compare", 50, "", {XVSIG_PIX_RGBPF32}, XVSIG_OP_REFERENCE | XVSIG_OP_NO_OUTPUT)})
