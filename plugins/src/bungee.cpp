#include <XvSignal/XvSigPlugin.hpp>

#include <bungee/Bungee.h>
#include <bungee/Stream.h>

#include <algorithm>
#include <cmath>
#include <limits>

class Stretch : public xvsig::Instance {
    static constexpr int block = 512;
    using Engine = Bungee::Stretcher<Bungee::Basic>;

    void start() override
    {
        m_speed = number("speed", 1);
        if (!(m_speed >= 0.1 && m_speed <= 10))
            throw std::invalid_argument("speed has to be between 0.1 and 10");
        m_pitch = std::pow(2, number("pitch", 0) / 12);
        m_engine = std::make_unique<Engine>(Bungee::SampleRates{task().in.sample_rate, task().in.sample_rate}, channels());
        m_stream = std::make_unique<Bungee::Stream<Bungee::Basic>>(*m_engine, block, channels());
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in) {
            m_expected += frames / m_speed;
            for (int from = 0; from < frames; from += block)
                put(in, from, std::min(block, frames - from));
        } else {
            for (int i = 0; i < 1000 && m_made < std::llround(m_expected); ++i)
                put(nullptr, 0, block);
        }
    }
    void put(const float *const *in, int from, int n)
    {
        const float *input[XVSIG_MAX_CHANNELS];
        for (int c = 0; in && c < channels(); ++c)
            input[c] = in[c] + from;
        std::vector<std::vector<float>> out = planes(int(std::ceil(n / m_speed)) + 2);
        float *output[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < out.size(); ++c)
            output[c] = out[c].data();
        int made = m_stream->process(in ? input : nullptr, output, n, n / m_speed, m_pitch);
        m_position += made;
        // The result is late by the latency of the stream, in frames of the input
        const int skip = int(std::clamp<double>(std::round(m_stream->latency() / m_speed) - double(m_position - made), 0, made));
        made = int(std::min<long long>(made - skip, std::llround(m_expected) - m_made));
        const float *result[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < out.size(); ++c)
            result[c] = out[c].data() + skip;
        samples(result, std::max(made, 0));
        m_made += std::max(made, 0);
    }
    std::unique_ptr<Engine> m_engine;
    std::unique_ptr<Bungee::Stream<Bungee::Basic>> m_stream;
    double m_speed = 1, m_pitch = 1, m_expected = 0;
    long long m_made = 0, m_position = 0;
};

XVSIG_PLUGIN("bungee", "2.4", "MPL-2.0", "Speed and pitch in high quality",
             {xvsig::audioOp<Stretch>("stretch", 50, "speed=0.1..10 (1)\npitch=-24..24 (0) semitones")})
