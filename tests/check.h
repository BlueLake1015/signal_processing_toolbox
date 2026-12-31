// A very small test framework. Every test program prints what failed and returns the number of failures.
#pragma once

#include <XvSignal/XvSignal.hpp>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>

inline int failures = 0;
inline int checks = 0;

// "test_video 3/9" only runs the third group, so that ctest can run all of them at the same time.
// The number behind the slash has to be right: otherwise a new group could be forgotten.
inline int onlyGroup = 0, expectedGroups = 0, groups = 0;
inline void selectGroup(int argc, char **argv)
{
    if (argc > 1 && std::sscanf(argv[1], "%d/%d", &onlyGroup, &expectedGroups) != 2)
        std::exit(2);
}

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
inline bool
check(bool ok, const char *format, ...)
{
    ++checks;
    if (ok)
        return true;
    if (++failures <= 40) {
        std::printf("FAILED ");
        va_list args;
        va_start(args, format);
        std::vprintf(format, args);
        va_end(args);
        std::printf("\n");
    }
    return false;
}

inline bool near(double value, double expected, double tolerance, const char *what)
{
    return check(std::abs(value - expected) <= tolerance, "%s: %.6f instead of %.6f +- %.6f", what, value, expected, tolerance);
}

// Sharpening, noise reduction and a part of the comparison are done by a plugin, which is not there when
// XvSignal was built without scripts/get_libraries.*
inline bool hasOpenCv()
{
    XvSigFilter *filter = nullptr;
    const bool result = xvSigFilterCreate("sharpen", "opencv", nullptr, &filter) == XVSIG_OK;
    xvSigFilterDestroy(filter);
    return result;
}

inline void run(const char *name, const std::function<void()> &test, bool possible = true)
{
    if (++groups != onlyGroup && onlyGroup)
        return;
    if (!possible) {
        std::printf("skipped %s: the OpenCV plugin is missing\n", name);
        return;
    }
    const int before = failures, count = checks;
    try {
        test();
    } catch (const std::exception &e) {
        check(false, "exception: %s", e.what());
    }
    std::printf("%s %s (%d checks)\n", failures == before ? "ok    " : "FAILED", name, checks - count);
    std::fflush(stdout);
}

inline int finish()
{
    if (onlyGroup && (expectedGroups != groups || onlyGroup > groups))
        check(false, "there are %d groups instead of %d: change tests/CMakeLists.txt", groups, expectedGroups);
    std::printf("%d of %d checks failed\n%s\n", failures, checks, xvSigBuildInfo());
    return failures ? 1 : 0;
}
