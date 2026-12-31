#include "Error.h"

#include "../video/Kernels.h"

#include <cstdarg>
#include <cstdio>

namespace xvsig {

static thread_local char lastError[256] = "";

XvSigResult fail(XvSigResult result, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    std::vsnprintf(lastError, sizeof(lastError), format, args);
    va_end(args);
    return result;
}

} // namespace xvsig

const char *xvSigLastError(void)
{
    return xvsig::lastError;
}

const char *xvSigVersion(void)
{
    return XVSIG_VERSION;
}

const char *xvSigBuildInfo(void)
{
    static thread_local char text[320];
    std::snprintf(text, sizeof(text),
                  "XvSignal " XVSIG_VERSION " (%s; zimg 3.0.6, libyuv, Highway 1.4.0, Little CMS 2.20, libplacebo 7.387, "
                  "libsamplerate 0.2.2, SpeexDSP 1.2.1, libebur128 1.2.6, Signalsmith Stretch 1.4.0 and DSP 1.7.3, pffft 1.3.2)",
                  xvsig::simdName());
    return text;
}
