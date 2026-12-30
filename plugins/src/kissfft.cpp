#include <XvSignal/XvSigPlugin.hpp>

#include <kiss_fftr.h>

class Fourier : public xvsig::Instance {
public:
    ~Fourier() override
    {
        kiss_fftr_free(m_forward);
        kiss_fftr_free(m_backward);
    }
    void start() override
    {
        m_forward = kiss_fftr_alloc(task().size, 0, nullptr, nullptr);
        m_backward = kiss_fftr_alloc(task().size, 1, nullptr, nullptr);
        if (!m_forward || !m_backward)
            xvsig::fail("this size is not supported");
    }
    void fft(const float *in, float *out, bool inverse) override
    {
        if (inverse)
            kiss_fftri(m_backward, reinterpret_cast<const kiss_fft_cpx *>(in), out);
        else
            kiss_fftr(m_forward, in, reinterpret_cast<kiss_fft_cpx *>(out));
    }

private:
    kiss_fftr_cfg m_forward = nullptr, m_backward = nullptr;
};

XVSIG_PLUGIN("kissfft", "131.2", "BSD-3-Clause", "Keep it simple, stupid: Fourier transform of any even size", {xvsig::fftOp<Fourier>(40)})
