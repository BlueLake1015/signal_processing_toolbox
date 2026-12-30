#include <XvSignal/XvSigPlugin.hpp>

#include <api/audio/audio_processing.h>

using webrtc::AudioProcessing;

class Voice : public xvsig::Instance {
    void start() override
    {
        AudioProcessing::Config config;
        const bool voice = operation() == "voice";
        config.pipeline.multi_channel_capture = config.pipeline.multi_channel_render = channels() > 1;
        config.high_pass_filter.enabled = true;
        config.echo_canceller.enabled = voice && number("echo", 1) != 0;
        config.echo_canceller.mobile_mode = voice && number("mobile", 0) != 0;
        const int level = choice<int>("noise", "high", {{"off", -1}, {"low", 0}, {"moderate", 1}, {"high", 2}, {"very_high", 3}});
        config.noise_suppression.enabled = level >= 0;
        if (level >= 0)
            config.noise_suppression.level = AudioProcessing::Config::NoiseSuppression::Level(level);
        config.gain_controller2.enabled = voice && number("gain", 0) != 0;
        config.gain_controller2.adaptive_digital.enabled = config.gain_controller2.enabled;
        m_echo = config.echo_canceller.enabled;
        m_processing = webrtc::AudioProcessingBuilder().SetConfig(config).Create();
        if (!m_processing)
            xvsig::fail("cannot create the audio processing");
    }
    void audio(const float *const *in, int frames, const float *const *reference) override
    {
        if (!in)
            return;
        const webrtc::StreamConfig stream(task().in.sample_rate, size_t(channels()));
        std::vector<std::vector<float>> out = planes(frames);
        float *pointers[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < out.size(); ++c)
            pointers[c] = out[c].data();
        if (reference && m_echo) {
            check(m_processing->ProcessReverseStream(reference, stream, stream, pointers));
            m_processing->set_stream_delay_ms(int(number("delay_ms", 0)));
        }
        check(m_processing->ProcessStream(in, stream, stream, pointers));
        samples(out, frames);
    }
    static void check(int result)
    {
        if (result != AudioProcessing::kNoError)
            xvsig::fail("WebRTC error " + std::to_string(result));
    }
    rtc::scoped_refptr<AudioProcessing> m_processing;
    bool m_echo = false;
};

XVSIG_PLUGIN("webrtc", "2.1", "BSD-3-Clause", "The voice processing of web browsers: echo, noise, gain",
             {xvsig::audioOp<Voice>("voice", 80, "echo=0|1 (1)\ndelay_ms=0..500 (0) between loudspeaker and microphone\nnoise=off|low|moderate|high|very_high (high)\ngain=0|1 (0) automatic gain\nmobile=0|1 (0) less computing time", 0, 0, -1),
              xvsig::audioOp<Voice>("denoise", 40, "noise=off|low|moderate|high|very_high (high)", 0, 0, -1)})
