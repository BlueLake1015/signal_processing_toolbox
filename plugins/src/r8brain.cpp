#include <XvSignal/XvSigPlugin.hpp>

#include <CDSPResampler.h>

#include <algorithm>
#include <cmath>

class Resample : public xvsig::Instance {
    static constexpr int block = 4096;

public:
    void start() override
    {
        m_ratio = double(task().out.sample_rate) / task().in.sample_rate;
        m_resampler = std::make_unique<r8b::CDSPResampler24>(task().in.sample_rate, task().out.sample_rate, block);
        m_buffer.resize(block);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in) {
            m_expected += frames * m_ratio;
            for (int from = 0; from < frames; from += block) {
                const int n = std::min(block, frames - from);
                std::copy(in[0] + from, in[0] + from + n, m_buffer.begin());
                put(n);
            }
        } else { // silence moves the rest out
            for (int i = 0; i < 100 && double(m_made) < std::round(m_expected); ++i) {
                std::fill(m_buffer.begin(), m_buffer.end(), 0.0);
                put(block);
            }
        }
    }

private:
    void put(int n)
    {
        double *result = nullptr;
        const int made = m_resampler->process(m_buffer.data(), n, result);
        const int wanted = int(std::min<long long>(made, std::llround(m_expected) - m_made)); // the resampler may be ahead by rounding
        std::vector<float> out(size_t(std::max(wanted, 0)));
        std::transform(result, result + out.size(), out.begin(), [](double v) { return float(v); });
        const float *planes[1] = {out.data()};
        samples(planes, int(out.size()));
        m_made += (long long)out.size();
    }

    std::unique_ptr<r8b::CDSPResampler24> m_resampler;
    std::vector<double> m_buffer;
    double m_ratio = 1, m_expected = 0;
    long long m_made = 0;
};

XVSIG_PLUGIN("r8brain", "6.5", "MIT", "Sample rate conversion of very high quality",
             {xvsig::audioOp<Resample>("resample", 65, "", XVSIG_OP_RESAMPLES | XVSIG_OP_MONO)})
