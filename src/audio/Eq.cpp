#include "../common/Error.h"
#include "XvSignal/XvSigAudio.h"

#include <signalsmith-dsp/filters.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace xvsig;

// Every band is a filter of Signalsmith DSP for each channel, after the "Audio EQ Cookbook" of Robert
// Bristow-Johnson
using Biquad = signalsmith::filters::BiquadStatic<double>;

static void design(Biquad &filter, const XvSigEqBand &band, double rate)
{
    constexpr auto cookbook = signalsmith::filters::BiquadDesign::cookbook;
    const double f = band.frequency / rate, q = band.q > 0 ? double(band.q) : Biquad::defaultQ, db = band.gain_db;
    switch (band.type) {
    case XVSIG_EQ_LOW_SHELF:
        filter.lowShelfDbQ(f, db, q, cookbook);
        break;
    case XVSIG_EQ_HIGH_SHELF:
        filter.highShelfDbQ(f, db, q, cookbook);
        break;
    case XVSIG_EQ_LOW_PASS:
        filter.lowpassQ(f, q, cookbook);
        break;
    case XVSIG_EQ_HIGH_PASS:
        filter.highpassQ(f, q, cookbook);
        break;
    case XVSIG_EQ_BAND_PASS:
        filter.bandpassQ(f, q, cookbook);
        break;
    case XVSIG_EQ_NOTCH:
        filter.notchQ(f, q, cookbook);
        break;
    default:
        filter.peakDbQ(f, db, q, cookbook);
    }
}

struct XvSigEq {
    int rate = 0, channels = 0;
    std::vector<XvSigEqBand> now, target;
    std::vector<Biquad> filters; // one for each channel, band after band
    bool moving = false;

    void apply()
    {
        for (size_t b = 0; b < now.size(); ++b) {
            for (size_t c = 0; c < size_t(channels); ++c)
                design(filters[b * size_t(channels) + c], now[b], rate);
        }
    }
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
        std::vector<XvSigEqBand> target(bands, bands + count);
        for (XvSigEqBand &b : target)
            b.q = b.q > 0 ? b.q : float(Biquad::defaultQ);
        const bool sameTypes = target.size() == eq->now.size()
            && std::equal(target.begin(), target.end(), eq->now.begin(), [](const XvSigEqBand &a, const XvSigEqBand &b) { return a.type == b.type; });
        if (target.size() != eq->now.size())
            eq->filters.assign(size_t(count * eq->channels), Biquad());
        eq->target = std::move(target);
        eq->moving = sameTypes;
        if (!sameTypes) {
            eq->now = eq->target;
            eq->apply();
        }
        return XVSIG_OK;
    });
}

void xvSigEqProcess(XvSigEq *eq, float *samples, int32_t frames)
{
    if (!eq || !samples)
        return;
    const size_t channels = size_t(eq->channels);
    // New settings are reached in steps of 32 frames
    const float pace = float(1 - std::exp(-32.0 / (0.01 * eq->rate)));
    for (int from = 0; from < frames; from += 32) {
        const int to = frames - from < 32 ? frames : from + 32;
        if (eq->moving) {
            eq->moving = false;
            const auto approach = [&](float &v, float wanted) {
                if (v == wanted)
                    return;
                const float next = v + (wanted - v) * pace;
                v = std::abs(wanted - next) <= std::abs(wanted) * 1e-5f || next == v ? wanted : next;
                eq->moving = true;
            };
            for (size_t b = 0; b < eq->now.size(); ++b) {
                XvSigEqBand &k = eq->now[b];
                const XvSigEqBand &t = eq->target[b];
                approach(k.frequency, t.frequency), approach(k.gain_db, t.gain_db), approach(k.q, t.q);
            }
            eq->apply();
        }
        for (size_t i = 0; i < eq->filters.size(); ++i) {
            Biquad &filter = eq->filters[i];
            for (size_t s = size_t(from) * channels + i % channels; s < size_t(to) * channels; s += channels)
                samples[s] = float(filter(samples[s]));
        }
    }
}

void xvSigEqReset(XvSigEq *eq)
{
    if (!eq)
        return;
    eq->now = eq->target;
    eq->moving = false;
    eq->apply();
    for (Biquad &filter : eq->filters)
        filter.reset();
}

double xvSigEqResponse(const XvSigEq *eq, double frequency)
{
    if (!eq)
        return 0;
    double db = 0;
    for (const XvSigEqBand &band : eq->target) {
        Biquad filter;
        design(filter, band, eq->rate);
        db += filter.responseDb(frequency / eq->rate);
    }
    return std::max(db, -300.0);
}
