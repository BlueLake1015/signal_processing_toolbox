/*
 * XvSigCommon.h - results, versions and export macros of XvSignal.
 *
 * XvSignal has a plain C interface, so that one binary works with every compiler: a DLL built
 * with Visual Studio 2022 can be used from Visual Studio 2026, MinGW, or through JNI, P/Invoke
 * and ctypes. C++ programs can use the classes in XvSignal.hpp instead.
 *
 * Rules that hold everywhere:
 *   - Functions that can fail return an XvSigResult; xvSigLastError() has the details.
 *   - Fill option structs with their xvSig...Init() function, then change what you need. Their
 *     struct_size member lets later versions append members without breaking programs.
 *   - One object is used by one thread at a time. Different objects are independent.
 *   - Destroy functions accept NULL.
 */
#ifndef XVSIG_COMMON_H
#define XVSIG_COMMON_H

#include <stddef.h>
#include <stdint.h>

#if defined(XVSIG_STATIC)
#define XVSIG_API
#elif defined(_WIN32)
#if defined(XVSIG_BUILD)
#define XVSIG_API __declspec(dllexport)
#else
#define XVSIG_API __declspec(dllimport)
#endif
#else
#define XVSIG_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XvSigResult {
    XVSIG_OK = 0,
    XVSIG_AGAIN = 1, /* filters: no result yet, more input is needed */
    XVSIG_ERR_INVALID = -1,     /* an argument is wrong */
    XVSIG_ERR_UNSUPPORTED = -2, /* valid, but this combination is not implemented */
    XVSIG_ERR_NOMEM = -3,
    XVSIG_ERR_FAILED = -4
} XvSigResult;

/* What went wrong in the last failed call of this thread. Never NULL. */
XVSIG_API const char *xvSigLastError(void);

/* "1.0.0" */
XVSIG_API const char *xvSigVersion(void);

/* One line for logs: version, the vector instructions in use, the libraries inside. */
XVSIG_API const char *xvSigBuildInfo(void);

#ifdef __cplusplus
}
#endif

#endif
