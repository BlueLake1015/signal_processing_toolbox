#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <cmath>
#include <complex>
#include <memory>
#include <vector>

using namespace xvsig;

// Biquad filters after the "Audio EQ Cookbook" of Robert Bristow-Johnson
namespace {
struct Coefficients {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
};

Coefficients design(const XvSigEqBand &band, double rate)
{
    const double w = 2 * 3.14159265358979323846 * band.frequency / rate, c = std::cos(w), s = std::sin(w);
    const double q = band.q > 0 ? band.q : 0.70710678118654752, alpha = s / (2 * q);
    const double a = std::pow(10, band.gain_db / 40), root = 2 * std::sqrt(a) * alpha;
    double b0, b1, b2, a0, a1, a2;
    switch (band.type) {
    case XVSIG_EQ_LOW_SHELF:
        b0 = a * ((a + 1) - (a - 1) * c + root), b1 = 2 * a * ((a - 1) - (a + 1) * c), b2 = a * ((a + 1) - (a - 1) * c - root);
        a0 = (a + 1) + (a - 1) * c + root, a1 = -2 * ((a - 1) + (a + 1) * c), a2 = (a + 1) + (a - 1) * c - root;
        break;
    case XVSIG_EQ_HIGH_SHELF:
        b0 = a * ((a + 1) + (a - 1) * c + root), b1 = -2 * a * ((a - 1) + (a + 1) * c), b2 = a * ((a + 1) + (a - 1) * c - root);
        a0 = (a + 1) - (a - 1) * c + root, a1 = 2 * ((a - 1) - (a + 1) * c), a2 = (a + 1) - (a - 1) * c - root;
        break;
    case XVSIG_EQ_LOW_PASS:
        b0 = (1 - c) / 2, b1 = 1 - c, b2 = b0, a0 = 1 + alpha, a1 = -2 * c, a2 = 1 - alpha;
        break;
    case XVSIG_EQ_HIGH_PASS:
        b0 = (1 + c) / 2, b1 = -1 - c, b2 = b0, a0 = 1 + alpha, a1 = -2 * c, a2 = 1 - alpha;
        break;
    case XVSIG_EQ_BAND_PASS:
        b0 = alpha, b1 = 0, b2 = -alpha, a0 = 1 + alpha, a1 = -2 * c, a2 = 1 - alpha;
        break;
    case XVSIG_EQ_NOTCH:
        b0 = 1, b1 = -2 * c, b2 = 1, a0 = 1 + alpha, a1 = -2 * c, a2 = 1 - alpha;
        break;
    default:
        b0 = 1 + alpha * a, b1 = -2 * c, b2 = 1 - alpha * a, a0 = 1 + alpha / a, a1 = -2 * c, a2 = 1 - alpha / a;
    }
    return {b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
}
} // namespace

struct XvSigEq {
    int rate = 0, channels = 0;
    std::vector<Coefficients> now, target;
    std::vector<double> state; // 2 for each band and channel
};

XvSigResult xvSigEqCreate(int32_t sample_rate, int32_t channels, XvSigEq **eq)
{
    if (!eq)
        return fail(XVSIG_ERR_INVALID, "eq is NULL");
    *eq = nullptr;
    if (sample_rate < 1000 || sample_rate > 768000 || channels < 1 || channels > XVSIG_MAX_CHANNELS)
        return fail(XVSIG_ERR_INVALID, "bad sample rate or number of channels");
    return guarded([&] {
        auto created = std::make_unique<XvSigEq>();
        created->rate = sample_rate;
        created->channels = channels;
        *eq = created.release();
        return XVSIG_OK;
    });
}

void xvSigEqDestroy(XvSigEq *eq)
{
    delete eq;
}

XvSigResult xvSigEqSetBands(XvSigEq *eq, const XvSigEqBand *bands, int32_t count)
{
    if (!eq || count < 0 || count > 64 || (count > 0 && !bands))
        return fail(XVSIG_ERR_INVALID, "bad argument");
    for (int i = 0; i < count; ++i) {
        const XvSigEqBand &b = bands[i];
        if (b.type < 0 || b.type > XVSIG_EQ_NOTCH || !(b.frequency > 0 && b.frequency < 0.5 * eq->rate) || !(std::abs(b.gain_db) <= 60)
            || !(b.q >= 0 && b.q <= 1000))
            return fail(XVSIG_ERR_INVALID, "band %d of the equalizer is wrong", i);
    }
    return guarded([&] {
        std::vector<Coefficients> target;
        for (int i = 0; i < count; ++i)
            target.push_back(design(bands[i], eq->rate));
        if (target.size() != eq->now.size()) {
            eq->now = target;
            eq->state.assign(size_t(count * eq->channels) * 2, 0.0);
        }
        eq->target = std::move(target);
        return XVSIG_OK;
    });
}

void xvSigEqProcess(XvSigEq *eq, float *samples, int32_t frames)
{
    if (!eq || !samples)
        return;
    const int channels = eq->channels;
    // New settings are reached in steps of 32 frames
    const double pace = 1 - std::exp(-32.0 / (0.01 * eq->rate));
    for (int from = 0; from < frames; from += 32) {
        const int to = frames - from < 32 ? frames : from + 32;
        for (size_t b = 0; b < eq->now.size(); ++b) {
            Coefficients &k = eq->now[b];
            const Coefficients &t = eq->target[b];
            k.b0 += (t.b0 - k.b0) * pace, k.b1 += (t.b1 - k.b1) * pace, k.b2 += (t.b2 - k.b2) * pace;
            k.a1 += (t.a1 - k.a1) * pace, k.a2 += (t.a2 - k.a2) * pace;
            for (int c = 0; c < channels; ++c) {
                double *state = &eq->state[(b * size_t(channels) + size_t(c)) * 2];
                double s1 = state[0], s2 = state[1];
                for (int i = from; i < to; ++i) {
                    float &sample = samples[i * channels + c];
                    const double x = sample, y = k.b0 * x + s1;
                    s1 = k.b1 * x - k.a1 * y + s2;
                    s2 = k.b2 * x - k.a2 * y;
                    sample = float(y);
                }
                // Numbers that are almost 0 would make some processors very slow
                state[0] = std::abs(s1) < 1e-30 ? 0 : s1;
                state[1] = std::abs(s2) < 1e-30 ? 0 : s2;
            }
        }
    }
}

void xvSigEqReset(XvSigEq *eq)
{
    if (!eq)
        return;
    eq->now = eq->target;
    std::fill(eq->state.begin(), eq->state.end(), 0.0);
}

double xvSigEqResponse(const XvSigEq *eq, double frequency)
{
    if (!eq)
        return 0;
    const std::complex<double> z = std::polar(1.0, -2 * 3.14159265358979323846 * frequency / eq->rate);
    double gain = 1;
    for (const Coefficients &k : eq->target)
        gain *= std::abs((k.b0 + k.b1 * z + k.b2 * z * z) / (1.0 + k.a1 * z + k.a2 * z * z));
    return 20 * std::log10(std::max(gain, 1e-15));
}
