#pragma once

#include "Format.h"

namespace xvsig {

bool isHdr(int transfer); // PQ or HLG
bool isWideGamut(int primaries); // clearly larger than BT.709
// Different numbers that mean the same light need no conversion
bool sameLight(const XvSigColor &a, const XvSigColor &b);

// Replaces everything unspecified; see XvSigVideo.h for the rules.
XvSigColor resolveSource(const XvSigFrame &frame, const FormatInfo &format, const XvSigColor &destination);
XvSigColor resolveDestination(const XvSigFrame &frame, const FormatInfo &format, const XvSigColor &source,
                              const FormatInfo &sourceFormat);

} // namespace xvsig
