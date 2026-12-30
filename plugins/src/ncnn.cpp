// Neural networks with ncnn: Real-ESRGAN makes pictures larger, RIFE makes pictures in between
#include <XvSignal/XvSigPlugin.hpp>

#include <cpu.h>
#include <layer.h>
#include <net.h>
#if NCNN_VULKAN
#include <gpu.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

class Network : public xvsig::Instance {
protected:
    // name.param and name.bin are in the folder of the plugin, or `name` contains a path
    void load(const std::string &name, bool gpu)
    {
        std::string base = name;
        if (name.find_first_of("/\\") == std::string::npos) {
            base = dataFile(name + ".param");
            base.resize(base.size() - 6);
        }
#if NCNN_VULKAN
        m_net.opt.use_vulkan_compute = gpu && ncnn::get_gpu_count() > 0;
#endif
        m_net.opt.num_threads = threads();
        if (m_net.load_param((base + ".param").c_str()) || m_net.load_model((base + ".bin").c_str()))
            throw std::invalid_argument("cannot load " + base + ".param and .bin");
    }
    int threads() const { return int(number("threads", std::min(ncnn::get_physical_cpu_count(), 16))); }
    ncnn::Net m_net;
};

class Upscale : public Network {
    static constexpr int border = 10; // what a tile needs around it

    void start() override
    {
        std::string model = text("model", "realesr-animevideov3");
        m_scale = 4;
        if (model == "realesr-animevideov3") { // has a version for each factor
            m_scale = std::clamp(int(std::ceil(std::max(double(task().dst.width) / task().src.width, double(task().dst.height) / task().src.height) - 0.01)), 2, 4);
            model += "-x" + std::to_string(m_scale);
        }
        load(model, number("gpu", 0) != 0);
        m_tile = int(number("tile", 200));
        if (m_tile < 32)
            throw std::invalid_argument("tile has to be at least 32");
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        XvSigFrame size{};
        size.width = src->width * m_scale, size.height = src->height * m_scale;
        const XvSigFrame dst = begin(size);
        const auto *in = static_cast<const uint8_t *>(src->data[0]);
        for (int y = 0; y < src->height; y += m_tile) {
            for (int x = 0; x < src->width; x += m_tile) {
                const int w = std::min(m_tile, src->width - x), h = std::min(m_tile, src->height - y);
                ncnn::Mat data(w + 2 * border, h + 2 * border, 3);
                for (int c = 0; c < 3; ++c) {
                    float *out = data.channel(c);
                    for (int v = -border; v < h + border; ++v) {
                        const uint8_t *row = in + ptrdiff_t(std::clamp(y + v, 0, src->height - 1)) * src->stride[0];
                        for (int u = -border; u < w + border; ++u)
                            *out++ = float(row[std::clamp(x + u, 0, src->width - 1) * 3 + c]) / 255;
                    }
                }
                ncnn::Extractor extractor = m_net.create_extractor();
                ncnn::Mat result;
                if (extractor.input("data", data) || extractor.extract("output", result) || result.w != data.w * m_scale || result.h != data.h * m_scale)
                    xvsig::fail("the network does not fit");
                for (int v = 0; v < h * m_scale; ++v) {
                    uint8_t *row = static_cast<uint8_t *>(dst.data[0]) + ptrdiff_t(y * m_scale + v) * dst.stride[0] + x * m_scale * 3;
                    for (int c = 0; c < 3; ++c) {
                        const float *from = result.channel(c).row(v + border * m_scale) + border * m_scale;
                        for (int u = 0; u < w * m_scale; ++u)
                            row[u * 3 + c] = uint8_t(std::lround(std::clamp(from[u], 0.f, 1.f) * 255));
                    }
                }
            }
        }
        commit();
    }
    int m_scale = 4, m_tile = 200;
};

// The layer that RIFE adds to ncnn: moves the pixels of an image. After warp.cpp of rife-ncnn-vulkan
// (MIT licence, Copyright (c) 2021 nihui), without the version for the GPU.
class Warp : public ncnn::Layer {
public:
    Warp() { one_blob_only = false; }
    int forward(const std::vector<ncnn::Mat> &bottom, std::vector<ncnn::Mat> &top, const ncnn::Option &option) const override
    {
        const ncnn::Mat &image = bottom[0], &flow = bottom[1];
        const int w = image.w, h = image.h;
        ncnn::Mat &out = top[0];
        out.create(w, h, image.c, size_t(4), option.blob_allocator);
        if (out.empty())
            return -100;
#pragma omp parallel for num_threads(option.num_threads)
        for (int c = 0; c < image.c; ++c) {
            const ncnn::Mat channel = image.channel(c);
            const float *fx = flow.channel(0), *fy = flow.channel(1);
            float *to = out.channel(c);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const float sx = float(x) + *fx++, sy = float(y) + *fy++;
                    const int left = int(std::floor(sx)), above = int(std::floor(sy));
                    const float a = sx - float(left), b = sy - float(above);
                    const int x0 = std::clamp(left, 0, w - 1), x1 = std::clamp(left + 1, 0, w - 1);
                    const float *r0 = channel.row(std::clamp(above, 0, h - 1)), *r1 = channel.row(std::clamp(above + 1, 0, h - 1));
                    *to++ = (r0[x0] * (1 - a) + r0[x1] * a) * (1 - b) + (r1[x0] * (1 - a) + r1[x1] * a) * b;
                }
            }
        }
        return 0;
    }
};
DEFINE_LAYER_CREATOR(Warp)

class Interpolate : public Network {
    void start() override
    {
        m_factor = int(number("factor", 2));
        if (m_factor < 2 || m_factor > 8)
            throw std::invalid_argument("factor has to be between 2 and 8");
        m_net.register_custom_layer("rife.Warp", Warp_layer_creator);
        load(text("model", "rife-v4.6"), false);
    }
    void put(const ncnn::Mat &picture)
    {
        const XvSigFrame dst = begin();
        for (int c = 0; c < 3; ++c) {
            for (int y = 0; y < dst.height; ++y) {
                const float *from = picture.channel(c).row(y);
                uint8_t *row = static_cast<uint8_t *>(dst.data[0]) + y * dst.stride[0] + c;
                for (int x = 0; x < dst.width; ++x)
                    row[x * 3] = uint8_t(std::lround(std::clamp(from[x], 0.f, 1.f) * 255));
            }
        }
        commit();
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const int w = (src->width + 31) / 32 * 32, h = (src->height + 31) / 32 * 32;
        ncnn::Mat now(w, h, 3);
        for (int c = 0; c < 3; ++c) {
            float *to = now.channel(c);
            for (int y = 0; y < h; ++y) {
                const uint8_t *row = static_cast<const uint8_t *>(src->data[0]) + ptrdiff_t(std::min(y, src->height - 1)) * src->stride[0];
                for (int x = 0; x < w; ++x)
                    *to++ = float(row[std::min(x, src->width - 1) * 3 + c]) / 255;
            }
        }
        for (int i = 1; !m_last.empty() && i < m_factor; ++i) {
            ncnn::Mat time(w, h, 1), middle;
            time.fill(float(i) / float(m_factor));
            ncnn::Extractor extractor = m_net.create_extractor();
            if (extractor.input("in0", m_last) || extractor.input("in1", now) || extractor.input("in2", time) || extractor.extract("out0", middle))
                xvsig::fail("the network does not fit");
            put(middle);
        }
        put(now);
        m_last = now;
    }
    ncnn::Mat m_last;
    int m_factor = 2;
};

using xvsig::videoOp;
XVSIG_PLUGIN("ncnn", "2026-10", "BSD-3-Clause AND MIT", "Neural networks: Real-ESRGAN and RIFE",
             {videoOp<Upscale>("upscale", 60, "model= realesr-animevideov3, realesrgan-x4plus, realesrgan-x4plus-anime, or a path without .param (realesr-animevideov3)\ntile=32..1000 (200)\ngpu=0|1 (0)\nthreads=1..64", {XVSIG_PIX_RGB24}, XVSIG_OP_RESIZES),
              videoOp<Interpolate>("interpolate", 60, "factor=2..8 (2)\nmodel= (rife-v4.6)\nthreads=1..64", {XVSIG_PIX_RGB24})})
