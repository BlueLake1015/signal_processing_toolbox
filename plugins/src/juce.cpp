#include <XvSignal/XvSigPlugin.hpp>

#include <juce_dsp/juce_dsp.h>

class Effect : public xvsig::Instance {
    enum Kind { Reverb, Chorus, Phaser, Compressor, Limiter, Gate, Ladder, Convolution };

    void start() override
    {
        const juce::dsp::ProcessSpec spec{double(task().in.sample_rate), juce::uint32(block), juce::uint32(channels())};
        const float strength = float(number("strength", 0.5)), rate = float(number("rate", 0.5)), threshold = float(number("threshold", -20));
        m_kind = choice<Kind>("name", "reverb", {{"reverb", Reverb}, {"chorus", Chorus}, {"phaser", Phaser}, {"compressor", Compressor}, {"limiter", Limiter}, {"gate", Gate}, {"ladder", Ladder}, {"convolution", Convolution}});
        if (m_kind == Reverb && channels() > 2)
            throw std::invalid_argument("the reverb needs one or two channels");
        juce::Reverb::Parameters room;
        room.roomSize = strength, room.wetLevel = float(number("mix", 0.33)), room.dryLevel = 1 - room.wetLevel;
        m_reverb.setParameters(room), m_reverb.prepare(spec);
        m_chorus.prepare(spec), m_chorus.setDepth(strength), m_chorus.setRate(rate), m_chorus.setMix(float(number("mix", 0.5)));
        m_phaser.prepare(spec), m_phaser.setDepth(strength), m_phaser.setRate(rate), m_phaser.setMix(float(number("mix", 0.5)));
        m_compressor.prepare(spec), m_compressor.setThreshold(threshold), m_compressor.setRatio(float(number("ratio", 4)));
        m_limiter.prepare(spec), m_limiter.setThreshold(threshold);
        m_gate.prepare(spec), m_gate.setThreshold(threshold), m_gate.setRatio(float(number("ratio", 10)));
        m_ladder.prepare(spec), m_ladder.setMode(juce::dsp::LadderFilterMode::LPF24), m_ladder.setCutoffFrequencyHz(float(number("frequency", 1000))), m_ladder.setResonance(strength);
        if (m_kind == Convolution) {
            if (!has("file"))
                throw std::invalid_argument("file= is missing: an impulse response as .wav");
            m_convolution = std::make_unique<juce::dsp::Convolution>(juce::dsp::Convolution::Latency{0});
            m_convolution->prepare(spec);
            m_convolution->loadImpulseResponse(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String(text("file"))), juce::dsp::Convolution::Stereo::yes, juce::dsp::Convolution::Trim::yes, 0);
        }
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        for (int from = 0; from < frames; from += block) {
            const int n = std::min(block, frames - from);
            std::vector<std::vector<float>> out = planes(n);
            float *pointers[XVSIG_MAX_CHANNELS];
            for (size_t c = 0; c < out.size(); ++c) {
                std::copy_n(in[c] + from, n, out[c].begin());
                pointers[c] = out[c].data();
            }
            juce::dsp::AudioBlock<float> data(pointers, out.size(), size_t(n));
            const juce::dsp::ProcessContextReplacing<float> context(data);
            switch (m_kind) {
            case Reverb: m_reverb.process(context); break;
            case Chorus: m_chorus.process(context); break;
            case Phaser: m_phaser.process(context); break;
            case Compressor: m_compressor.process(context); break;
            case Limiter: m_limiter.process(context); break;
            case Gate: m_gate.process(context); break;
            case Ladder: m_ladder.process(context); break;
            default: m_convolution->process(context);
            }
            samples(out, n);
        }
    }

    static constexpr int block = 512;
    Kind m_kind = Reverb;
    juce::dsp::Reverb m_reverb;
    juce::dsp::Chorus<float> m_chorus;
    juce::dsp::Phaser<float> m_phaser;
    juce::dsp::Compressor<float> m_compressor;
    juce::dsp::Limiter<float> m_limiter;
    juce::dsp::NoiseGate<float> m_gate;
    juce::dsp::LadderFilter<float> m_ladder;
    std::unique_ptr<juce::dsp::Convolution> m_convolution;
};

XVSIG_PLUGIN("juce", "9", "AGPL-3.0-only", "Effects of the JUCE framework",
             {xvsig::audioOp<Effect>("effect", 40, "name=reverb|chorus|phaser|compressor|limiter|gate|ladder (reverb) or convolution\nstrength=0..1 (0.5) size, depth or resonance\nmix=0..1 (0.33 or 0.5)\nrate=0..99 (0.5) Hz\nthreshold=-100..0 (-20) dB\nratio=1..100 (4)\nfrequency= Hz (1000) of the ladder filter\nfile= impulse response for convolution")})
