#include <XvSignal/XvSigPlugin.hpp>

#include <aubio/aubio.h>

#include <algorithm>
#include <cmath>
#include <vector>

class Analyze : public xvsig::Instance {
    static constexpr uint_t window = 2048, hop = 512;

public:
    ~Analyze() override
    {
        if (m_tempo) del_aubio_tempo(m_tempo);
        if (m_pitch) del_aubio_pitch(m_pitch);
        if (m_onset) del_aubio_onset(m_onset);
        if (m_in) del_fvec(m_in);
        if (m_out) del_fvec(m_out);
    }
    void start() override
    {
        const uint_t rate = uint_t(task().in.sample_rate);
        m_tempo = new_aubio_tempo("default", window, hop, rate);
        m_pitch = new_aubio_pitch("yinfft", window, hop, rate);
        m_onset = new_aubio_onset("default", window, hop, rate);
        m_in = new_fvec(hop);
        m_out = new_fvec(2);
        if (!m_tempo || !m_pitch || !m_onset || !m_in || !m_out)
            xvsig::fail("aubio does not support this sample rate");
        aubio_pitch_set_unit(m_pitch, "Hz");
    }
    void audio(const float *const *in, int, const float *const *) override
    {
        if (!in)
            return;
        std::copy(in[0], in[0] + hop, m_in->data);
        aubio_tempo_do(m_tempo, m_in, m_out);
        aubio_onset_do(m_onset, m_in, m_out);
        m_onsets += m_out->data[0] != 0;
        aubio_pitch_do(m_pitch, m_in, m_out);
        if (m_out->data[0] > 0)
            m_pitches.push_back(m_out->data[0]);
        if (!m_pitches.empty()) {
            std::vector<float> sorted = m_pitches;
            std::nth_element(sorted.begin(), sorted.begin() + ptrdiff_t(sorted.size() / 2), sorted.end());
            value("pitch", double(sorted[sorted.size() / 2]));
        }
        value("tempo", double(aubio_tempo_get_bpm(m_tempo)));
        value("tempo_confidence", double(aubio_tempo_get_confidence(m_tempo)));
        value("onsets", m_onsets);
    }

private:
    aubio_tempo_t *m_tempo = nullptr;
    aubio_pitch_t *m_pitch = nullptr;
    aubio_onset_t *m_onset = nullptr;
    fvec_t *m_in = nullptr, *m_out = nullptr;
    std::vector<float> m_pitches;
    int m_onsets = 0;
};

XVSIG_PLUGIN("aubio", "0.5", "GPL-3.0-or-later", "Tempo, pitch and onsets of music", {xvsig::audioOp<Analyze>("analyze", 40, "", XVSIG_OP_NO_OUTPUT | XVSIG_OP_MONO, 0, 512)})
