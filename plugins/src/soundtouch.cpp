#include <XvSignal/XvSigPlugin.hpp>

#include <SoundTouch.h>

#include <cmath>
#include <type_traits>

static_assert(std::is_same_v<soundtouch::SAMPLETYPE, float>, "SoundTouch has to be built for float samples");

class Stretch : public xvsig::Instance {
    void start() override
    {
        m_speed = number("speed", 1);
        m_touch.setSampleRate(unsigned(task().in.sample_rate));
        m_touch.setChannels(unsigned(channels()));
        m_touch.setTempo(m_speed);
        m_touch.setPitchSemiTones(number("pitch", 0));
        m_touch.setSetting(SETTING_USE_QUICKSEEK, has("quick") && number("quick", 0) != 0);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in) {
            m_touch.putSamples(interleaved(in, frames).data(), unsigned(frames));
            m_expected += frames / m_speed;
        } else {
            m_touch.flush();
        }
        std::vector<float> out(size_t(m_touch.numSamples()) * size_t(channels()));
        int made = int(m_touch.receiveSamples(out.data(), m_touch.numSamples()));
        if (!in) // flush() adds silence
            made = std::min(made, std::max(int(std::llround(m_expected) - m_made), 0));
        m_made += made;
        samplesInterleaved(out.data(), made);
    }
    soundtouch::SoundTouch m_touch;
    double m_speed = 1, m_expected = 0;
    long long m_made = 0;
};

XVSIG_PLUGIN("soundtouch", SOUNDTOUCH_VERSION, "LGPL-2.1-or-later", "Speed and pitch with little computing time",
             {xvsig::audioOp<Stretch>("stretch", 30, "speed=0.1..10 (1)\npitch=-60..60 (0) semitones\nquick=0|1 (0)")})
