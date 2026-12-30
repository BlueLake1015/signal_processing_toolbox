#include <XvSignal/XvSigPlugin.hpp>

extern "C" {
#include <libvmaf/libvmaf.h>
}

#include <cstring>
#include <thread>

class Compare : public xvsig::Instance {
public:
    ~Compare() override
    {
        if (m_model)
            vmaf_model_destroy(m_model);
        if (m_vmaf)
            vmaf_close(m_vmaf);
    }
    void start() override
    {
        VmafConfiguration config{};
        config.log_level = VMAF_LOG_LEVEL_ERROR;
        config.n_threads = unsigned(number("threads", std::min(std::thread::hardware_concurrency(), 8u)));
        check(vmaf_init(&m_vmaf, config));
        const std::string name = text("model", task().src.height > 1440 ? "vmaf_4k_v0.6.1" : "vmaf_v0.6.1");
        VmafModelConfig model{};
        if (vmaf_model_load(&m_model, &model, name.c_str()))
            throw std::invalid_argument("model=" + name + " is unknown; possible: vmaf_v0.6.1, vmaf_v0.6.1neg, vmaf_4k_v0.6.1, vmaf_4k_v0.6.1neg");
        check(vmaf_use_features_from_model(m_vmaf, m_model));
        for (const char *feature : {"psnr", "float_ssim"})
            check(vmaf_use_feature(m_vmaf, feature, nullptr));
    }
    VmafPicture copy(const XvSigFrame &f)
    {
        const bool deep = f.format == XVSIG_PIX_I420P10;
        VmafPicture picture;
        check(vmaf_picture_alloc(&picture, VMAF_PIX_FMT_YUV420P, deep ? 10 : 8, unsigned(f.width), unsigned(f.height)));
        for (int p = 0; p < 3; ++p) {
            for (unsigned y = 0; y < picture.h[p]; ++y)
                std::memcpy(static_cast<uint8_t *>(picture.data[p]) + ptrdiff_t(y) * picture.stride[p], static_cast<const uint8_t *>(f.data[p]) + ptrdiff_t(y) * f.stride[p], picture.w[p] * (deep ? 2u : 1u));
        }
        return picture;
    }
    // The results are there after the last picture
    void video(const XvSigFrame *src, const XvSigFrame *reference) override
    {
        if (src) {
            VmafPicture ref = copy(*reference), distorted = copy(*src);
            check(vmaf_read_pictures(m_vmaf, &ref, &distorted, m_count++));
            return;
        }
        if (!m_count)
            return;
        check(vmaf_read_pictures(m_vmaf, nullptr, nullptr, 0));
        double score = 0;
        check(vmaf_score_pooled(m_vmaf, m_model, VMAF_POOL_METHOD_MEAN, &score, 0, m_count - 1));
        value("vmaf", score);
        if (!vmaf_feature_score_pooled(m_vmaf, "psnr_y", VMAF_POOL_METHOD_MEAN, &score, 0, m_count - 1))
            value("psnr_y", score);
        if (!vmaf_feature_score_pooled(m_vmaf, "float_ssim", VMAF_POOL_METHOD_MEAN, &score, 0, m_count - 1))
            value("ssim", score);
    }

private:
    static void check(int error)
    {
        if (error)
            xvsig::fail("libvmaf error " + std::to_string(error));
    }
    VmafContext *m_vmaf = nullptr;
    VmafModel *m_model = nullptr;
    unsigned m_count = 0;
};

XVSIG_PLUGIN("vmaf", vmaf_version(), "BSD-2-Clause-Patent", "Netflix VMAF: quality as viewers see it. The values are there after xvSigFilterEnd()",
             {xvsig::videoOp<Compare>("compare", 60, "model=vmaf_v0.6.1|vmaf_v0.6.1neg|vmaf_4k_v0.6.1|vmaf_4k_v0.6.1neg (vmaf_v0.6.1, 4k above 1440 rows)\nthreads=0..64 (8)", {XVSIG_PIX_I420, XVSIG_PIX_I420P10}, XVSIG_OP_REFERENCE | XVSIG_OP_NO_OUTPUT)})
