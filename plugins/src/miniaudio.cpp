#include <XvSignal/XvSigPlugin.hpp>

#include <algorithm>
#include <cmath>

#define MA_NO_DEVICE_IO
#define MA_NO_ENGINE
#define MA_NO_ENCODING
#define MA_NO_DECODING
#define MA_NO_GENERATION
#define MA_API static
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

class Resample : public xvsig::Instance {
public:
    ~Resample() override
    {
        if (m_ready)
            ma_resampler_uninit(&m_resampler, nullptr);
    }
    void start() override
    {
        ma_resampler_config config = ma_resampler_config_init(ma_format_f32, ma_uint32(channels()), ma_uint32(task().in.sample_rate), ma_uint32(task().out.sample_rate), ma_resample_algorithm_linear);
        config.linear.lpfOrder = ma_uint32(number("order", 8));
        if (ma_resampler_init(&config, nullptr, &m_resampler) != MA_SUCCESS)
            xvsig::fail("cannot create the resampler");
        m_ready = true;
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        std::vector<float> data = in ? interleaved(in, frames) : std::vector<float>(size_t(ma_resampler_get_input_latency(&m_resampler)) * size_t(channels()));
        ma_uint64 count = data.size() / size_t(channels());
        ma_uint64 made = ma_uint64(std::ceil(double(count) * task().out.sample_rate / task().in.sample_rate)) + 16;
        std::vector<float> out(size_t(made) * size_t(channels()));
        if (ma_resampler_process_pcm_frames(&m_resampler, data.data(), &count, out.data(), &made) != MA_SUCCESS)
            xvsig::fail("the resampler failed");
        samplesInterleaved(out.data(), int(made));
    }

private:
    ma_resampler m_resampler;
    bool m_ready = false;
};

// Filters of miniaudio
class Effect : public xvsig::Instance {
public:
    ~Effect() override
    {
        if (!m_ready)
            return;
        switch (m_kind) {
        case 0: ma_lpf_uninit(&m_low, nullptr); break;
        case 1: ma_hpf_uninit(&m_high, nullptr); break;
        case 2: ma_bpf_uninit(&m_band, nullptr); break;
        case 3: ma_notch2_uninit(&m_notch, nullptr); break;
        case 4: ma_peak2_uninit(&m_peak, nullptr); break;
        case 5: ma_loshelf2_uninit(&m_lowShelf, nullptr); break;
        default: ma_hishelf2_uninit(&m_highShelf, nullptr);
        }
    }
    void start() override
    {
        const double rate = task().in.sample_rate, frequency = number("frequency", 1000), gain = number("gain", 6), q = number("q", 0.7071);
        const ma_uint32 n = ma_uint32(channels()), r = ma_uint32(rate);
        m_kind = choice<int>("name", "lowpass", {{"lowpass", 0}, {"highpass", 1}, {"bandpass", 2}, {"notch", 3}, {"peak", 4}, {"lowshelf", 5}, {"highshelf", 6}});
        ma_result result = MA_SUCCESS;
        switch (m_kind) {
        case 0: { const auto c = ma_lpf_config_init(ma_format_f32, n, r, frequency, 4); result = ma_lpf_init(&c, nullptr, &m_low); break; }
        case 1: { const auto c = ma_hpf_config_init(ma_format_f32, n, r, frequency, 4); result = ma_hpf_init(&c, nullptr, &m_high); break; }
        case 2: { const auto c = ma_bpf_config_init(ma_format_f32, n, r, frequency, 4); result = ma_bpf_init(&c, nullptr, &m_band); break; }
        case 3: { const auto c = ma_notch2_config_init(ma_format_f32, n, r, q, frequency); result = ma_notch2_init(&c, nullptr, &m_notch); break; }
        case 4: { const auto c = ma_peak2_config_init(ma_format_f32, n, r, gain, q, frequency); result = ma_peak2_init(&c, nullptr, &m_peak); break; }
        case 5: { const auto c = ma_loshelf2_config_init(ma_format_f32, n, r, gain, 1, frequency); result = ma_loshelf2_init(&c, nullptr, &m_lowShelf); break; }
        default: { const auto c = ma_hishelf2_config_init(ma_format_f32, n, r, gain, 1, frequency); result = ma_hishelf2_init(&c, nullptr, &m_highShelf); }
        }
        if (result != MA_SUCCESS)
            throw std::invalid_argument("the filter does not accept these parameters");
        m_ready = true;
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (!in)
            return;
        std::vector<float> d = interleaved(in, frames);
        const ma_uint64 n = ma_uint64(frames);
        switch (m_kind) {
        case 0: ma_lpf_process_pcm_frames(&m_low, d.data(), d.data(), n); break;
        case 1: ma_hpf_process_pcm_frames(&m_high, d.data(), d.data(), n); break;
        case 2: ma_bpf_process_pcm_frames(&m_band, d.data(), d.data(), n); break;
        case 3: ma_notch2_process_pcm_frames(&m_notch, d.data(), d.data(), n); break;
        case 4: ma_peak2_process_pcm_frames(&m_peak, d.data(), d.data(), n); break;
        case 5: ma_loshelf2_process_pcm_frames(&m_lowShelf, d.data(), d.data(), n); break;
        default: ma_hishelf2_process_pcm_frames(&m_highShelf, d.data(), d.data(), n);
        }
        samplesInterleaved(d.data(), frames);
    }

private:
    int m_kind = 0;
    bool m_ready = false;
    ma_lpf m_low{};
    ma_hpf m_high{};
    ma_bpf m_band{};
    ma_notch2 m_notch{};
    ma_peak2 m_peak{};
    ma_loshelf2 m_lowShelf{};
    ma_hishelf2 m_highShelf{};
};

XVSIG_PLUGIN("miniaudio", MA_VERSION_STRING, "MIT-0", "Resampler and filters of miniaudio",
             {xvsig::audioOp<Resample>("resample", 20, "order=0..8 (8) of the low pass", XVSIG_OP_RESAMPLES),
              xvsig::audioOp<Effect>("effect", 30, "name=lowpass|highpass|bandpass|notch|peak|lowshelf|highshelf (lowpass)\nfrequency= Hz (1000)\ngain= dB (6)\nq=0.1..20 (0.7071)")})
