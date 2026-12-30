#include <XvSignal/XvSigPlugin.hpp>

#include <rnnoise.h>

class Denoise : public xvsig::Instance {
public:
    ~Denoise() override
    {
        if (m_state)
            rnnoise_destroy(m_state);
    }
    void start() override
    {
        m_strength = float(number("strength", 1));
        m_state = rnnoise_create(nullptr);
        if (!m_state)
            throw std::bad_alloc();
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (!in)
            return;
        std::vector<float> data(in[0], in[0] + frames), out(static_cast<size_t>(frames));
        for (float &v : data)
            v *= 32768; // RNNoise expects the range of 16 bit samples
        value("voice", double(rnnoise_process_frame(m_state, out.data(), data.data())));
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = (out[i] * m_strength + data[i] * (1 - m_strength)) / 32768;
        const float *planes[1] = {out.data()};
        samples(planes, frames);
    }

private:
    DenoiseState *m_state = nullptr;
    float m_strength = 1;
};

XVSIG_PLUGIN("rnnoise", "0.2", "BSD-3-Clause", "Voices without noise, with a small neural network",
             {xvsig::audioOp<Denoise>("denoise", 70, "strength=0..1 (1)", XVSIG_OP_MONO, 48000, 480)})
