#pragma once

#include "../common/ThreadPool.h"
#include "XvSignal/XvSigVideo.h"

#include <libplacebo/gamut_mapping.h>
#include <libplacebo/tone_mapping.h>

#include <array>
#include <memory>

namespace xvsig {

// The primaries of libplacebo for a value of XvSigPrimaries
const pl_raw_primaries &rawPrimaries(int primaries);

// Rotates (degrees) and scales the colour differences of RGB, as the controls of a television do
std::array<double, 9> saturationMatrix(int primaries, double saturation, double hue);

// Fits the light of a source into what a destination can show, or expands it, with the tone curves and
// the gamut mapping of libplacebo.
class ToneMap {
public:
    struct Settings {
        int from = 0, to = 0; // XvSigPrimaries
        double in = 0, out = 0; // brightest light in cd/m2
        double white = 203; // of SDR
        bool toneMap = false; // from in to out, else both are the same
        int curve = XVSIG_TONEMAP_BT2390; // if out is less than in; the way back is always BT.2446 A
        float whiten = 0; // how white the brightest highlights get, 0..1
        bool gamut = false;
        int gamutMap = XVSIG_GAMUT_COMPRESS;
    };
    ToneMap(const Settings &settings, ThreadPool &pool);
    ~ToneMap();

    // Linear light, where 1 is SDR white. Can be called by several threads at the same time.
    void run(float *r, float *g, float *b, size_t n) const;

    struct GamutTable;

private:
    float curve(float nits) const;

    Settings m_settings;
    pl_tone_map_params m_tone{};
    pl_gamut_map_params m_gamut{};
    pl_matrix3x3 m_primaries;
    double m_whitenFrom = 0, m_whitenTo = 1; // PQ
    std::shared_ptr<const GamutTable> m_table;
};

} // namespace xvsig
