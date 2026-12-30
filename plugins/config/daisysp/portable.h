// DaisySP takes every 32 bit ARM processor for its own Cortex-M7 and uses instructions that ARMv7 in phones lacks.
// Included before its files, this makes it use its portable code instead.
#pragma once
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#undef __arm__
