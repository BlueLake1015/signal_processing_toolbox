#include <XvSignal/XvSigPlugin.hpp>

#include <kfr/dft.hpp>
#include <kfr/dsp.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

class Resample : public xvsig::Instance {
    void start() override
    {
        const auto quality = choice<kfr::sample_rate_conversion_quality>("quality", "high", {{"high", kfr::sample_rate_conversion_quality::high},
                                                                                       {"normal", kfr::sample_rate_conversion_quality::normal}, {"draft", kfr::sample_rate_conversion_quality::draft}});
        const int common = std::gcd(task().out.sample_rate, task().in.sample_rate);
        m_ratio = double(task().out.sample_rate) / task().in.sample_rate;
        m_converter = std::make_unique<kfr::samplerate_converter<float>>(quality, (long long)(task().out.sample_rate / common), (long long)(task().in.sample_rate / common));
        m_skip = int(std::lround(m_converter->get_fractional_delay() * m_ratio)); // the delay counts samples of the input
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        const size_t n = in ? size_t(frames) : size_t(std::ceil(m_converter->get_fractional_delay())) + 1;
        kfr::univector<float> data(n, 0.f);
        if (in)
            std::copy_n(in[0], n, data.begin());
        kfr::univector<float> out(m_converter->output_size_for_input((long long)n));
        m_converter->process(out, data);
        const int skip = std::min(m_skip, int(out.size()));
        m_skip -= skip;
        const float *planes[1] = {out.data() + skip};
        samples(planes, int(out.size()) - skip);
    }
    std::unique_ptr<kfr::samplerate_converter<float>> m_converter;
    double m_ratio = 1;
    int m_skip = 0;
};

class Fourier : public xvsig::Instance {
    void start() override
    {
        const size_t n = size_t(task().size);
        if (n % 4)
            throw std::invalid_argument("the size has to be a multiple of 4");
        m_plan = std::make_unique<kfr::dft_plan_real<float>>(n);
        m_temp.resize(m_plan->temp_size);
        m_real.resize(n);
        m_complex.resize(n / 2 + 1);
    }
    void fft(const float *in, float *out, bool inverse) override
    {
        if (inverse) {
            std::copy_n(reinterpret_cast<const kfr::complex<float> *>(in), m_complex.size(), m_complex.begin());
            m_plan->execute(m_real, m_complex, m_temp);
            std::copy(m_real.begin(), m_real.end(), out);
        } else {
            std::copy_n(in, m_real.size(), m_real.begin());
            m_plan->execute(m_complex, m_real, m_temp);
            std::copy(m_complex.begin(), m_complex.end(), reinterpret_cast<kfr::complex<float> *>(out));
        }
    }
    std::unique_ptr<kfr::dft_plan_real<float>> m_plan;
    kfr::univector<kfr::u8> m_temp;
    kfr::univector<float> m_real;
    kfr::univector<kfr::complex<float>> m_complex;
};

XVSIG_PLUGIN("kfr", "6.3.1", "GPL-2.0-or-later", "Fast C++ DSP framework",
             {xvsig::audioOp<Resample>("resample", 60, "quality=high|normal|draft (high)", XVSIG_OP_RESAMPLES | XVSIG_OP_MONO), xvsig::fftOp<Fourier>(80)})
