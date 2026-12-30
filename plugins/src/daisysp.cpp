#include <XvSignal/XvSigPlugin.hpp>

#include <daisysp.h>

class Effect : public xvsig::Instance {
    enum Kind { Chorus, Flanger, Phaser, Overdrive, Tremolo, Decimator, Autowah, Pitch };

    void start() override
    {
        const float rate = float(task().in.sample_rate), depth = float(number("strength", 0.5)), speed = float(number("rate", 0.5));
        m_mix = float(number("mix", 1));
        m_kind = choice<Kind>("name", "chorus", {{"chorus", Chorus}, {"flanger", Flanger}, {"phaser", Phaser}, {"overdrive", Overdrive}, {"tremolo", Tremolo}, {"decimator", Decimator}, {"autowah", Autowah}, {"pitch", Pitch}});
        m_chorus.Init(rate), m_chorus.SetLfoDepth(depth), m_chorus.SetLfoFreq(speed);
        m_flanger.Init(rate), m_flanger.SetLfoDepth(depth), m_flanger.SetLfoFreq(speed);
        m_phaser.Init(rate), m_phaser.SetLfoDepth(depth), m_phaser.SetLfoFreq(speed);
        m_overdrive.Init(), m_overdrive.SetDrive(depth);
        m_tremolo.Init(rate), m_tremolo.SetDepth(depth), m_tremolo.SetFreq(speed * 10);
        m_decimator.Init(), m_decimator.SetDownsampleFactor(depth), m_decimator.SetBitcrushFactor(depth);
        m_wah.Init(rate), m_wah.SetWah(depth);
        m_pitch.Init(rate), m_pitch.SetTransposition(float(number("pitch", 0)));
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (!in)
            return;
        std::vector<float> out(static_cast<size_t>(frames));
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = in[0][i] + (one(in[0][i]) - in[0][i]) * m_mix;
        const float *planes[1] = {out.data()};
        samples(planes, frames);
    }
    float one(float v)
    {
        switch (m_kind) {
        case Chorus: return m_chorus.Process(v);
        case Flanger: return m_flanger.Process(v);
        case Phaser: return m_phaser.Process(v);
        case Overdrive: return m_overdrive.Process(v);
        case Tremolo: return m_tremolo.Process(v);
        case Decimator: return m_decimator.Process(v);
        case Autowah: return m_wah.Process(v);
        default: return m_pitch.Process(v);
        }
    }
    Kind m_kind = Chorus;
    float m_mix = 1;
    daisysp::Chorus m_chorus;
    daisysp::Flanger m_flanger;
    daisysp::Phaser m_phaser;
    daisysp::Overdrive m_overdrive;
    daisysp::Tremolo m_tremolo;
    daisysp::Decimator m_decimator;
    daisysp::Autowah m_wah;
    daisysp::PitchShifter m_pitch;
};

XVSIG_PLUGIN("daisysp", "1.0", "MIT", "Effects for musical instruments",
             {xvsig::audioOp<Effect>("effect", 20, "name=chorus|flanger|phaser|overdrive|tremolo|decimator|autowah|pitch (chorus)\nstrength=0..1 (0.5)\nrate=0..10 (0.5) Hz\npitch=-12..12 (0) semitones\nmix=0..1 (1)", XVSIG_OP_MONO)})
