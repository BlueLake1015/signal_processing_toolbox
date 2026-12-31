// What Meson would write. Only the colour mathematics of libplacebo is compiled, see ../../CMakeLists.txt
#pragma once
#define BUILD_API_VER 387
#define BUILD_FIX_VER 0
#ifdef _WIN32
#define PL_HAVE_WIN32
#else
#define PL_HAVE_PTHREAD
#endif
