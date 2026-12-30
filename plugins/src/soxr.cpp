#include <XvSignal/XvSigPlugin.hpp>

#include <soxr.h>

#include <cmath>

class Resample : public xvsig::Instance {
public:
    ~Resample() override { soxr_delete(m_soxr); }
    void start() override
    {
        const unsigned long recipe = choice<unsigned long>("quality", "high", {{"best", SOXR_VHQ}, {"high", SOXR_HQ}, {"medium", SOXR_MQ}, {"low", SOXR_LQ}, {"quick", SOXR_QQ}});
        const soxr_io_spec_t io = soxr_io_spec(SOXR_FLOAT32_S, SOXR_FLOAT32_S);
        const soxr_quality_spec_t quality = soxr_quality_spec(recipe, 0);
        soxr_error_t error = nullptr;
        m_soxr = soxr_create(task().in.sample_rate, task().out.sample_rate, unsigned(channels()), &error, &io, &quality, nullptr);
        if (error)
            xvsig::fail(error);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        const int size = int(std::ceil(frames * double(task().out.sample_rate) / task().in.sample_rate)) + 1024;
        std::vector<std::vector<float>> out = planes(size);
        float *pointers[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < out.size(); ++c)
            pointers[c] = out[c].data();
        size_t made = 0;
        do { // at the end several times, until nothing is left
            if (const soxr_error_t error = soxr_process(m_soxr, in, size_t(frames), nullptr, pointers, size_t(size), &made))
                xvsig::fail(error);
            samples(out, int(made));
        } while (!in && made > 0);
    }

private:
    soxr_t m_soxr = nullptr;
};

XVSIG_PLUGIN("soxr", "0.1.3", "LGPL-2.1-or-later", "The SoX resampler",
             {xvsig::audioOp<Resample>("resample", 70, "quality=best|high|medium|low|quick (high)", XVSIG_OP_RESAMPLES)})
