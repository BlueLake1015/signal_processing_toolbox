#include <XvSignal/XvSigPlugin.hpp>

#include <cmath>
#include <complex>
#include <cstring>

#include <liquid/liquid.h>

class Resample : public xvsig::Instance {
public:
    ~Resample() override
    {
        if (m_resampler)
            msresamp_rrrf_destroy(m_resampler);
    }
    void start() override
    {
        m_ratio = double(task().out.sample_rate) / task().in.sample_rate;
        m_resampler = msresamp_rrrf_create(float(m_ratio), float(number("attenuation", 80)));
        m_skip = int(std::lround(double(msresamp_rrrf_get_delay(m_resampler)) * m_ratio));
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        const std::vector<float> silence(size_t(in ? 0 : std::ceil(msresamp_rrrf_get_delay(m_resampler))) + 1);
        std::vector<float> data(in ? in[0] : silence.data(), in ? in[0] + frames : silence.data() + silence.size());
        std::vector<float> out(size_t(std::ceil(double(data.size()) * m_ratio)) * 2 + 64);
        unsigned int made = 0;
        msresamp_rrrf_execute(m_resampler, data.data(), unsigned(data.size()), out.data(), &made);
        const int skip = std::min(m_skip, int(made)); // the delay of the filter
        m_skip -= skip;
        const float *planes[1] = {out.data() + skip};
        samples(planes, int(made) - skip);
    }

private:
    msresamp_rrrf m_resampler = nullptr;
    double m_ratio = 1;
    int m_skip = 0;
};

class Fourier : public xvsig::Instance {
public:
    ~Fourier() override
    {
        if (m_forward)
            fft_destroy_plan(m_forward);
        if (m_backward)
            fft_destroy_plan(m_backward);
    }
    void start() override
    {
        const size_t n = size_t(task().size);
        m_in.resize(n), m_out.resize(n);
        m_forward = fft_create_plan(unsigned(n), m_in.data(), m_out.data(), LIQUID_FFT_FORWARD, 0);
        m_backward = fft_create_plan(unsigned(n), m_in.data(), m_out.data(), LIQUID_FFT_BACKWARD, 0);
    }
    void fft(const float *in, float *out, bool inverse) override
    {
        const size_t n = m_in.size();
        if (inverse) {
            for (size_t i = 0; i <= n / 2; ++i) {
                m_in[i] = {in[2 * i], in[2 * i + 1]};
                m_in[(n - i) % n] = i ? std::conj(m_in[i]) : m_in[i];
            }
            fft_execute(m_backward);
            for (size_t i = 0; i < n; ++i)
                out[i] = m_out[i].real();
        } else {
            for (size_t i = 0; i < n; ++i)
                m_in[i] = in[i];
            fft_execute(m_forward);
            std::memcpy(out, m_out.data(), (n / 2 + 1) * sizeof(m_out[0]));
        }
    }

private:
    std::vector<std::complex<float>> m_in, m_out;
    fftplan m_forward = nullptr, m_backward = nullptr;
};

XVSIG_PLUGIN("liquid", LIQUID_VERSION, "MIT", "liquid-dsp: software radio",
             {xvsig::audioOp<Resample>("resample", 15, "attenuation=40..100 (80) dB", XVSIG_OP_RESAMPLES | XVSIG_OP_MONO), xvsig::fftOp<Fourier>(20)})
