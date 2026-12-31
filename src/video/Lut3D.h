#pragma once

#include "XvSignal/XvSigVideo.h"

#include <vector>

struct XvSigLut3D {
    int size = 0;
    float low[3] = {0, 0, 0}, high[3] = {1, 1, 1};
    std::vector<float> data; // R, G, B; red changes fastest
};
