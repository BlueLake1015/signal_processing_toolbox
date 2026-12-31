// Included before the files of libplacebo, which are written for GCC and Clang
#pragma once
#define _USE_MATH_DEFINES
#include <math.h>
#include <process.h>
#include <windows.h>
#define __attribute__(x)
#define __builtin_unreachable() __assume(0)
#define __stdcall // x64 only has one way to call functions, and Visual Studio does not accept it in this place
