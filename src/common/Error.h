#pragma once

#include "XvSignal/XvSigCommon.h"

#include <exception>
#include <new>

namespace xvsig {

// Stores the message for xvSigLastError() and returns `result`.
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
XvSigResult
fail(XvSigResult result, const char *format, ...);

// No exception may leave the C interface.
template <class Function>
XvSigResult guarded(Function &&function)
{
    try {
        return function();
    } catch (const std::bad_alloc &) {
        return fail(XVSIG_ERR_NOMEM, "out of memory");
    } catch (const std::exception &e) {
        return fail(XVSIG_ERR_FAILED, "%s", e.what());
    }
}

// Copies the options of a caller that may have been compiled with an older, shorter struct.
template <class Options>
bool readOptions(Options &to, const Options *from, void (*init)(Options *))
{
    init(&to);
    if (!from)
        return true;
    if (from->struct_size < sizeof(uint32_t) || from->struct_size > 65536)
        return false;
    const size_t size = from->struct_size < sizeof(Options) ? from->struct_size : sizeof(Options);
    const auto *source = reinterpret_cast<const unsigned char *>(from);
    auto *target = reinterpret_cast<unsigned char *>(&to);
    for (size_t i = sizeof(uint32_t); i < size; ++i)
        target[i] = source[i];
    return true;
}

} // namespace xvsig
