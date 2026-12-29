#pragma once

#include "Format.h"

#include <array>

namespace xvsig {

using Matrix3 = std::array<std::array<double, 3>, 3>;

bool isHdr(int transfer); // PQ or HLG
bool isWideGamut(int primaries); // clearly larger than BT.709
// Different numbers that mean the same light need no conversion
bool sameLight(const XvSigColor &a, const XvSigColor &b);

// Replaces everything unspecified; see XvSigVideo.h for the rules.
XvSigColor resolveSource(const XvSigFrame &frame, const FormatInfo &format, const XvSigColor &destination);
XvSigColor resolveDestination(const XvSigFrame &frame, const FormatInfo &format, const XvSigColor &source,
                              const FormatInfo &sourceFormat);

// ---- mathematics, in double precision to fill tables and as reference for tests

double pqToNits(double value);
double nitsToPq(double nits);
// Display light to signal. `light`: 1.0 is the white of SDR, or 1000 cd/m2 for HLG (without its OOTF).
double encodeTransfer(int transfer, double light);
double decodeTransfer(int transfer, double value); // the reverse; PQ in units of 10000 cd/m2

Matrix3 rgbToXyz(int primaries);
Matrix3 primariesMatrix(int from, int to); // linear RGB to linear RGB, both with white D65
Matrix3 multiply(const Matrix3 &a, const Matrix3 &b);
std::array<double, 3> lumaWeights(int primaries);

// Tone curves: cd/m2 in, cd/m2 out
double toneCurve(int method, double nits, double sourcePeak, double targetPeak);
double inverseToneCurve(int method, double nits, double sourcePeak, double targetPeak);

} // namespace xvsig
