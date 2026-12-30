#include <XvSignal/XvSigPlugin.hpp>

#include <rubberband/RubberBandStretcher.h>

#include <algorithm>
#include <cmath>

using RubberBand::RubberBandStretcher;

class Stretch : public xvsig::Instance {
    static constexpr int block = 1024;

    void start() override
    {
        m_speed = number("speed", 1);
        const int engine = choice<int>("engine", "finer", {{"finer", RubberBandStretcher::OptionEngineFiner}, {"faster", RubberBandStretcher::OptionEngineFaster}});
        const int formants = number("formants", 0) != 0 ? RubberBandStretcher::OptionFormantPreserved : RubberBandStretcher::OptionFormantShifted;
        m_stretcher = std::make_unique<RubberBandStretcher>(size_t(task().in.sample_rate), size_t(channels()), RubberBandStretcher::OptionProcessRealTime | engine | formants, 1 / m_speed, std::pow(2, number("pitch", 0) / 12));
        m_stretcher->setMaxProcessSize(block);
        m_skip = int(m_stretcher->getStartDelay());
        const std::vector<std::vector<float>> silence = planes(block); // recommended before the first sample
        const float *pointers[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < silence.size(); ++c)
            pointers[c] = silence[c].data();
        for (int pad = int(m_stretcher->getPreferredStartPad()); pad > 0; pad -= block)
            m_stretcher->process(pointers, size_t(std::min(pad, block)), false);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in)
            m_expected += frames / m_speed;
        for (int from = 0; from < frames; from += block) {
            const float *pointers[XVSIG_MAX_CHANNELS];
            for (int c = 0; c < channels(); ++c)
                pointers[c] = in[c] + from;
            m_stretcher->process(pointers, size_t(std::min(block, frames - from)), false);
            fetch();
        }
        if (!in) {
            const std::vector<std::vector<float>> silence = planes(1);
            const float *pointers[XVSIG_MAX_CHANNELS];
            for (size_t c = 0; c < silence.size(); ++c)
                pointers[c] = silence[c].data();
            m_stretcher->process(pointers, 1, true);
            fetch();
        }
    }
    void fetch()
    {
        while (m_stretcher->available() > 0) {
            const int n = m_stretcher->available();
            std::vector<std::vector<float>> out = planes(n);
            float *pointers[XVSIG_MAX_CHANNELS];
            for (size_t c = 0; c < out.size(); ++c)
                pointers[c] = out[c].data();
            const int made = int(m_stretcher->retrieve(pointers, size_t(n)));
            if (made <= 0)
                return;
            const int skip = std::min(m_skip, made);
            m_skip -= skip;
            const float *result[XVSIG_MAX_CHANNELS];
            for (size_t c = 0; c < out.size(); ++c)
                result[c] = out[c].data() + skip;
            const int rest = int(std::clamp<long long>(std::llround(m_expected) - m_made, 0, made - skip));
            samples(result, rest);
            m_made += rest;
        }
    }
    std::unique_ptr<RubberBandStretcher> m_stretcher;
    double m_speed = 1, m_expected = 0;
    long long m_made = 0;
    int m_skip = 0;
};

XVSIG_PLUGIN("rubberband", RUBBERBAND_VERSION, "GPL-2.0-or-later", "Speed and pitch in studio quality",
             {xvsig::audioOp<Stretch>("stretch", 80, "speed=0.05..20 (1)\npitch=-24..24 (0) semitones\nengine=finer|faster (finer)\nformants=0|1 (0) 1 keeps the character of voices")})
