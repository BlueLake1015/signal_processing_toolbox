#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <speex/speex_echo.h>
#include <speex/speex_preprocess.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace xvsig;

struct XvSigVoice {
    ~XvSigVoice()
    {
        if (preprocess)
            speex_preprocess_state_destroy(preprocess);
        if (echo)
            speex_echo_state_destroy(echo);
    }
    SpeexPreprocessState *preprocess = nullptr;
    SpeexEchoState *echo = nullptr;
    std::vector<int16_t> cleaned;
};

void xvSigVoiceOptionsInit(XvSigVoiceOptions *options, int32_t sample_rate)
{
    std::memset(options, 0, sizeof(*options));
    options->struct_size = sizeof(*options);
    options->frame_size = sample_rate / 50;
    options->noise_reduction_db = 15;
}

XvSigResult xvSigVoiceCreate(int32_t sample_rate, const XvSigVoiceOptions *options, XvSigVoice **voice)
{
    if (!voice)
        return fail(XVSIG_ERR_INVALID, "voice is NULL");
    *voice = nullptr;
    if (sample_rate < 8000 || sample_rate > 48000)
        return fail(XVSIG_ERR_INVALID, "bad sample rate %d: 8000 to 48000 are possible", int(sample_rate));
    XvSigVoiceOptions o;
    xvSigVoiceOptionsInit(&o, sample_rate);
    if (options) {
        if (options->struct_size < sizeof(uint32_t))
            return fail(XVSIG_ERR_INVALID, "initialize the options with xvSigVoiceOptionsInit()");
        std::memcpy(&o, options, std::min(size_t(options->struct_size), sizeof(o)));
    }
    if (o.frame_size < sample_rate / 200 || o.frame_size > sample_rate / 10 || !(o.noise_reduction_db >= 0 && o.noise_reduction_db <= 60)
        || !(o.agc_level >= 0 && o.agc_level <= 1) || !(o.echo_tail_ms >= 0 && o.echo_tail_ms <= 1000))
        return fail(XVSIG_ERR_INVALID, "a voice option is out of range");
    return guarded([&] {
        auto v = std::make_unique<XvSigVoice>();
        v->preprocess = speex_preprocess_state_init(o.frame_size, sample_rate);
        if (!v->preprocess)
            throw std::bad_alloc();
        int on = o.noise_reduction_db > 0;
        speex_preprocess_ctl(v->preprocess, SPEEX_PREPROCESS_SET_DENOISE, &on);
        int suppress = -int(std::lround(o.noise_reduction_db));
        speex_preprocess_ctl(v->preprocess, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &suppress);
        on = o.agc_level > 0;
        speex_preprocess_ctl(v->preprocess, SPEEX_PREPROCESS_SET_AGC, &on);
        if (on) {
            float level = o.agc_level * 32768;
            speex_preprocess_ctl(v->preprocess, SPEEX_PREPROCESS_SET_AGC_LEVEL, &level);
        }
        if (o.echo_tail_ms > 0) {
            v->echo = speex_echo_state_init(o.frame_size, int(o.echo_tail_ms * float(sample_rate) / 1000));
            if (!v->echo)
                throw std::bad_alloc();
            int rate = sample_rate;
            speex_echo_ctl(v->echo, SPEEX_ECHO_SET_SAMPLING_RATE, &rate);
            speex_preprocess_ctl(v->preprocess, SPEEX_PREPROCESS_SET_ECHO_STATE, v->echo);
        }
        v->cleaned.resize(size_t(o.frame_size));
        *voice = v.release();
        return XVSIG_OK;
    });
}

void xvSigVoiceDestroy(XvSigVoice *voice)
{
    delete voice;
}

XvSigResult xvSigVoiceProcess(XvSigVoice *voice, int16_t *samples, const int16_t *playback)
{
    if (!voice || !samples)
        return fail(XVSIG_ERR_INVALID, "bad argument");
    if (playback && !voice->echo)
        return fail(XVSIG_ERR_INVALID, "echo cancellation is off: set echo_tail_ms");
    if (playback) {
        speex_echo_cancellation(voice->echo, samples, playback, voice->cleaned.data());
        std::copy(voice->cleaned.begin(), voice->cleaned.end(), samples);
    }
    speex_preprocess_run(voice->preprocess, samples);
    return XVSIG_OK;
}
