#include <XvSignal/XvSigPlugin.hpp>

#include <q/fx/biquad.hpp>
#include <q/pitch/pitch_detector.hpp>
#include <q/support/literals.hpp>

namespace q = cycfi::q;
using namespace q::literals;

class Analyze : public xvsig::Instance {
    void start() override
    {
        m_detector = std::make_unique<q::pitch_detector>(q::frequency(number("lowest", 50)), q::frequency(number("highest", 1500)), float(task().in.sample_rate), -45_dB);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        for (int i = 0; i < frames; ++i) {
            if ((*m_detector)(in[0][i]) && m_detector->get_frequency() > 0) {
                value("pitch", double(m_detector->get_frequency()));
                value("pitch_confidence", double(m_detector->periodicity()));
            }
        }
    }
    std::unique_ptr<q::pitch_detector> m_detector;
};

XVSIG_PLUGIN("q", "1.5", "BSL-1.0", "Cycfi Q: detects the pitch of an instrument",
             {xvsig::audioOp<Analyze>("analyze", 30, "lowest= Hz (50)\nhighest= Hz (1500)", XVSIG_OP_NO_OUTPUT | XVSIG_OP_MONO)})
