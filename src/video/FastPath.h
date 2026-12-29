#pragma once

#include "../common/ThreadPool.h"
#include "Color.h"
#include "RowAccess.h"

#include <functional>

namespace xvsig {

// A conversion that libyuv can do as a whole, for the option `fast`. Empty if there is none.
using FastConversion = std::function<bool(const View &src, const View &dst, ThreadPool &pool)>;
FastConversion findFastConversion(const View &src, const XvSigColor &srcColor, const View &dst, const XvSigColor &dstColor);

} // namespace xvsig
