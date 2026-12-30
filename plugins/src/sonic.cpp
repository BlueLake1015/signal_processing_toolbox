#include <XvSignal/XvSigPlugin.hpp>

#include <cmath>

extern "C" {
#include <sonic.h>
}

class Stretch : public xvsig::Instance {
public:
    ~Stretch() override
    {
        if (m_stream)
            sonicDestroyStream(m_stream);
    }
    void start() override
    {
        m_stream = sonicCreateStream(task().in.sample_rate, channels());
        if (!m_stream)
            throw std::bad_alloc();
        sonicSetSpeed(m_stream, float(number("speed", 1)));
        sonicSetPitch(m_stream, float(std::pow(2, number("pitch", 0) / 12)));
        sonicSetQuality(m_stream, 1);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in ? !sonicWriteFloatToStream(m_stream, interleaved(in, frames).data(), frames) : !sonicFlushStream(m_stream))
            throw std::bad_alloc();
        std::vector<float> out(size_t(sonicSamplesAvailable(m_stream)) * size_t(channels()));
        const int made = out.empty() ? 0 : sonicReadFloatFromStream(m_stream, out.data(), sonicSamplesAvailable(m_stream));
        samplesInterleaved(out.data(), made);
    }

private:
    sonicStream m_stream = nullptr;
};

XVSIG_PLUGIN("sonic", "0.2", "Apache-2.0", "Speech at up to several times the speed",
             {xvsig::audioOp<Stretch>("stretch", 20, "speed=0.05..20 (1)\npitch=-24..24 (0) semitones")})
