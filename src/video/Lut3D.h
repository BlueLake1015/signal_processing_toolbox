#pragma once

#include "../common/AlignedBuffer.h"
#include "XvSignal/XvSigVideo.h"

struct XvSigLut3D {
    int size = 0;
    float low[3] = {0, 0, 0}, high[3] = {1, 1, 1};
    xvsig::AlignedBuffer<float> data; // R, G, B, 0
};
