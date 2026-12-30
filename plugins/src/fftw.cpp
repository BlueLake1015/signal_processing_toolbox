#include <XvSignal/XvSigPlugin.hpp>

#include <fftw3.h>

#include <cstring>
#include <mutex>

static std::mutex planner; // only the execution of plans is safe with several threads

class Fourier : public xvsig::Instance {
public:
    ~Fourier() override
    {
        std::lock_guard<std::mutex> lock(planner);
        fftwf_destroy_plan(m_forward);
        fftwf_destroy_plan(m_backward);
        fftwf_free(m_real);
        fftwf_free(m_complex);
    }
    void start() override
    {
        std::lock_guard<std::mutex> lock(planner);
        const int n = task().size;
        m_real = fftwf_alloc_real(size_t(n));
        m_complex = fftwf_alloc_complex(size_t(n) / 2 + 1);
        m_forward = fftwf_plan_dft_r2c_1d(n, m_real, m_complex, FFTW_ESTIMATE);
        m_backward = fftwf_plan_dft_c2r_1d(n, m_complex, m_real, FFTW_ESTIMATE);
        if (!m_forward || !m_backward)
            xvsig::fail("this size is not supported");
    }
    void fft(const float *in, float *out, bool inverse) override
    {
        const size_t real = size_t(task().size) * sizeof(float), complex = (size_t(task().size) / 2 + 1) * sizeof(fftwf_complex);
        std::memcpy(inverse ? static_cast<void *>(m_complex) : m_real, in, inverse ? complex : real);
        fftwf_execute(inverse ? m_backward : m_forward);
        std::memcpy(out, inverse ? static_cast<void *>(m_real) : m_complex, inverse ? real : complex);
    }

private:
    float *m_real = nullptr;
    fftwf_complex *m_complex = nullptr;
    fftwf_plan m_forward = nullptr, m_backward = nullptr;
};

XVSIG_PLUGIN("fftw", "3.3.11", "GPL-2.0-or-later", "The fastest Fourier transform in the West", {xvsig::fftOp<Fourier>(90)})
