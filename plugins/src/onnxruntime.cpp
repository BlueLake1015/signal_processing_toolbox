// Neural networks with ONNX Runtime: GTCRN for voices, and any model that turns one image into another
#include <XvSignal/XvSigPlugin.hpp>

#include <kiss_fftr.h>
#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>

static Ort::Env &environment()
{
    static Ort::Env *env = new Ort::Env(ORT_LOGGING_LEVEL_ERROR, "xvsignal");
    return *env;
}

static Ort::Session load(const std::string &file, int threads)
{
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(threads);
    options.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
    return Ort::Session(environment(), std::filesystem::path(file).c_str(), options);
}

// Works on spectra of 512 samples at 16 kHz, half of which overlap
class Denoise : public xvsig::Instance {
    static constexpr int size = 512, hop = 256;

public:
    ~Denoise() override
    {
        kiss_fftr_free(m_forward);
        kiss_fftr_free(m_backward);
    }
    void start() override
    {
        m_session = load(has("model") ? text("model") : dataFile("gtcrn.onnx"), 1);
        m_forward = kiss_fftr_alloc(size, 0, nullptr, nullptr);
        m_backward = kiss_fftr_alloc(size, 1, nullptr, nullptr);
        for (int i = 0; i < size; ++i)
            m_window[size_t(i)] = std::sqrt(0.5f - 0.5f * std::cos(2 * 3.14159265f * float(i) / size));
        m_strength = float(number("strength", 1));
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        std::vector<float> silence(hop);
        if (in && frames != hop)
            return;
        std::copy(m_input.begin() + hop, m_input.end(), m_input.begin());
        std::copy_n(in ? in[0] : silence.data(), hop, m_input.begin() + hop);
        std::array<float, size> data;
        for (size_t i = 0; i < size; ++i)
            data[i] = m_input[i] * m_window[i];
        std::array<kiss_fft_cpx, size / 2 + 1> spectrum;
        kiss_fftr(m_forward, data.data(), spectrum.data());

        const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t mix[] = {1, size / 2 + 1, 1, 2}, conv[] = {2, 1, 16, 16, 33}, tra[] = {2, 3, 1, 1, 16}, inter[] = {2, 1, 33, 16};
        std::array<Ort::Value, 4> inputs = {Ort::Value::CreateTensor<float>(memory, &spectrum[0].r, spectrum.size() * 2, mix, 4), Ort::Value::CreateTensor<float>(memory, m_conv.data(), m_conv.size(), conv, 5),
                                            Ort::Value::CreateTensor<float>(memory, m_tra.data(), m_tra.size(), tra, 5), Ort::Value::CreateTensor<float>(memory, m_inter.data(), m_inter.size(), inter, 4)};
        const char *names[] = {"mix", "conv_cache", "tra_cache", "inter_cache"}, *results[] = {"enh", "conv_cache_out", "tra_cache_out", "inter_cache_out"};
        std::vector<Ort::Value> outputs = m_session.Run(Ort::RunOptions{nullptr}, names, inputs.data(), 4, results, 4);
        const float *enhanced = outputs[0].GetTensorData<float>();
        for (size_t i = 0; i < spectrum.size(); ++i) {
            spectrum[i].r += (enhanced[2 * i] - spectrum[i].r) * m_strength;
            spectrum[i].i += (enhanced[2 * i + 1] - spectrum[i].i) * m_strength;
        }
        std::copy_n(outputs[1].GetTensorData<float>(), m_conv.size(), m_conv.begin());
        std::copy_n(outputs[2].GetTensorData<float>(), m_tra.size(), m_tra.begin());
        std::copy_n(outputs[3].GetTensorData<float>(), m_inter.size(), m_inter.begin());

        kiss_fftri(m_backward, spectrum.data(), data.data());
        std::vector<float> out(hop);
        for (size_t i = 0; i < hop; ++i)
            out[i] = m_overlap[i] + data[i] * m_window[i] / size;
        for (size_t i = 0; i < hop; ++i)
            m_overlap[i] = data[i + hop] * m_window[i + hop] / size;
        const float *planes[1] = {out.data()};
        if (m_started) // the first half of the first window is before the beginning
            samples(planes, hop);
        m_started = true;
    }

private:
    Ort::Session m_session{nullptr};
    kiss_fftr_cfg m_forward = nullptr, m_backward = nullptr;
    std::array<float, size> m_window{}, m_input{};
    std::array<float, hop> m_overlap{};
    std::vector<float> m_conv = std::vector<float>(2 * 16 * 16 * 33), m_tra = std::vector<float>(2 * 3 * 16), m_inter = std::vector<float>(2 * 33 * 16);
    float m_strength = 1;
    bool m_started = false;
};

// One image in, one image out, RGB from 0 to 1 in the order N C H W
class Image : public xvsig::Instance {
    void start() override
    {
        if (!has("model"))
            throw std::invalid_argument("model= is missing: an .onnx file");
        m_session = load(text("model"), int(number("threads", 0)));
        Ort::AllocatorWithDefaultOptions allocator;
        m_input = m_session.GetInputNameAllocated(0, allocator).get();
        m_output = m_session.GetOutputNameAllocated(0, allocator).get();
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const size_t w = size_t(src->width), h = size_t(src->height);
        std::vector<float> data(w * h * 3);
        for (size_t c = 0; c < 3; ++c) {
            for (size_t y = 0; y < h; ++y)
                std::memcpy(&data[(c * h + y) * w], static_cast<const uint8_t *>(src->data[c]) + ptrdiff_t(y) * src->stride[c], w * sizeof(float));
        }
        const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        const int64_t shape[] = {1, 3, int64_t(h), int64_t(w)};
        const Ort::Value input = Ort::Value::CreateTensor<float>(memory, data.data(), data.size(), shape, 4);
        const char *in = m_input.c_str(), *out = m_output.c_str();
        const std::vector<Ort::Value> result = m_session.Run(Ort::RunOptions{nullptr}, &in, &input, 1, &out, 1);
        const std::vector<int64_t> made = result[0].GetTensorTypeAndShapeInfo().GetShape();
        if (made.size() != 4 || made[1] != 3)
            xvsig::fail("the network does not return an RGB image");
        XvSigFrame size{};
        size.width = int(made[3]), size.height = int(made[2]);
        const XvSigFrame dst = begin(size);
        const float *from = result[0].GetTensorData<float>();
        for (int c = 0; c < 3; ++c) {
            for (int y = 0; y < dst.height; ++y, from += dst.width)
                std::memcpy(static_cast<uint8_t *>(dst.data[c]) + y * dst.stride[c], from, size_t(dst.width) * sizeof(float));
        }
        commit();
    }
    Ort::Session m_session{nullptr};
    std::string m_input, m_output;
};

using xvsig::videoOp;
XVSIG_PLUGIN("onnxruntime", "1.32.0", "MIT", "Neural networks in ONNX files; contains GTCRN for voices",
             {xvsig::audioOp<Denoise>("denoise", 60, "strength=0..1 (1)\nmodel= another version of GTCRN", XVSIG_OP_MONO, 16000, 256),
              videoOp<Image>("upscale", 10, "model= .onnx file: RGB image, N C H W, 0..1\nthreads=0..64 (0)", {XVSIG_PIX_RGBPF32}, XVSIG_OP_RESIZES),
              videoOp<Image>("effect", 10, "model= .onnx file: RGB image, N C H W, 0..1\nthreads=0..64 (0)", {XVSIG_PIX_RGBPF32})})
