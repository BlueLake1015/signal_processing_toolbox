/* RNNoise includes this file of Opus on ARM, but does not contain it */
#pragma once
#include <string.h>
#define OPUS_CLEAR(dst, n) (memset((dst), 0, (n) * sizeof(*(dst))))
