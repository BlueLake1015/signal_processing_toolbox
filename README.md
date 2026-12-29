# XvSignal

Signal processing for video, images and audio in one library, for Windows, Linux and Android.
It combines well-known open source libraries behind one interface that starts with `XvSignal`.

| | What it does | Done by |
|---|---|---|
| **Video** | Pixel formats: 39, from NV12, P010 and V210 to float RGB | own code |
| | Colour: BT.601, BT.709, BT.2020, P3, ICtCp, limited and full range | [zimg](https://github.com/sekrit-twc/zimg), own code |
| | HDR to SDR, SDR to HDR, PQ and HLG: BT.2390, BT.2446 A, Hable, Reinhard, Mobius | own code on [Highway](https://github.com/google/highway) |
| | Scaling: bilinear, bicubic, spline, Lanczos; cropping to fractions of pixels | zimg |
| | Dither: ordered, blue noise, error diffusion | zimg |
| | Sharpening: contrast adaptive, unsharp mask; noise reduction; blur | own code, after [FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS) |
| | Brightness, contrast, saturation, hue, gamma; 3D LUTs from `.cube` files | own code |
| | Fast 8 bit conversions | [libyuv](https://github.com/lemenkov/libyuv) |
| **Images** | Rotating, flipping, blending with alpha | libyuv, own code |
| | ICC profiles | [Little CMS](https://github.com/mm2/Little-CMS) |
| | PSNR and SSIM | own code |
| **Audio** | Sample formats, dither, channel mixing (mono to 7.1) | own code |
| | Sample rate | [libsamplerate](https://github.com/libsndfile/libsamplerate) |
| | Loudness (EBU R 128), true peak | [libebur128](https://github.com/jiixyj/libebur128) |
| | Limiter, equalizer | own code |
| | Speed and pitch | [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) |
| | Voice: noise reduction, automatic gain, echo cancellation | [SpeexDSP](https://github.com/xiph/speexdsp) |
| | Fourier transform | [pffft](https://github.com/marton78/pffft) |

The result is a single file (`XvSignal.dll`, `libXvSignal.so`) of 2 to 5 MB that needs nothing but
the system. The libraries are inside and invisible, so they cannot collide with other copies in the
same program, for example those in FFmpeg or libVLC.

## Use

A conversion needs no configuration: it follows from the descriptions of the two pictures.

```cpp
#include <XvSignal/XvSignal.hpp>

xvsig::Frame hdr(3840, 2160, XVSIG_PIX_P010), sdr(1920, 1080, XVSIG_PIX_BGRA);
hdr->color.transfer = XVSIG_TRANSFER_PQ;

xvsig::Video video;                                  // keep it for all pictures
video.options().sharpen = XVSIG_SHARPEN_CAS;         // optional
video.options().sharpen_amount = 0.4f;
video.process(hdr, sdr);                             // scales, maps to SDR, sharpens, dithers
```

To use memory that already exists, such as that of a decoder, fill an `XvSigFrame`. The colour
values are those of ITU-T H.273, the same as in FFmpeg:

```cpp
XvSigFrame src{};
src.width = f->width, src.height = f->height, src.format = XVSIG_PIX_I420P10;
src.color = {f->colorspace, f->color_trc, f->color_primaries, f->color_range, f->chroma_location};
for (int i = 0; i < 3; ++i)
    src.data[i] = f->data[i], src.stride[i] = f->linesize[i];
```

The headers in [`include/XvSignal`](include/XvSignal) describe everything:

| Header | |
|---|---|
| `XvSignal.h` | All of the C interface: `XvSigCommon.h`, `XvSigVideo.h`, `XvSigImage.h`, `XvSigAudio.h` |
| `XvSignal.hpp` | The same as C++17 classes that clean up after themselves and throw exceptions |

[`examples`](examples) has a program in C (HDR to SDR) and one in C++ (loudness). The names do not
collide with `XvCore`, so that a program can use both.

The interface of the binary is plain C. One DLL therefore works with every version of Visual Studio,
with MinGW, and from other languages.

### In a CMake project

```cmake
find_package(XvSignal REQUIRED)      # -DCMAKE_PREFIX_PATH=<dist folder>
target_link_libraries(MyProgram PRIVATE Xv::XvSignal)
```

or with the source as a subfolder: `add_subdirectory(XvSignal)` and the same second line. In this
case `-DXVSIG_SHARED=OFF` links it statically.

### In a Visual Studio project

Add `include` to the include directories, `lib\XvSignal.lib` to the linker input, and put
`bin\XvSignal.dll` next to the program. The Visual C++ Redistributable is not needed.

### In an Android project

```kotlin
android { buildFeatures { prefab = true } }
dependencies { implementation(files("libs/XvSignal-1.0.0.aar")) }
```

```cmake
find_package(XvSignal REQUIRED CONFIG)
target_link_libraries(mylib PRIVATE XvSignal::XvSignal)
```

The AAR has the ABIs arm64-v8a, armeabi-v7a, x86_64 and x86, for Android 7 (API 24) or later, and
supports 16 KB pages. It contains no Kotlin or Java interface.

## Build

```bash
git submodule update --init --depth 1
```

| | Command | Result |
|---|---|---|
| Linux | `cmake --preset release && cmake --build --preset release && ctest --preset release -j 8` | `build/bin` |
| Windows | `scripts\build_windows.bat vs2022` or `vs2026` | `dist\windows-x64-vs2022` |
| Windows, from Linux | `scripts/build_windows_remote.sh -- -i <key> <user>@<host>` | both, in `dist` |
| Android | `ANDROID_HOME=<sdk> scripts/build_android.sh` | `dist/android/XvSignal-1.0.0.aar` |

Linux needs GCC or Clang, CMake 3.21 and Ninja; Windows only Visual Studio with C++, or open the
folder in Visual Studio, which reads `CMakePresets.json`. The preset `debug` finds errors with
memory and undefined behaviour. The programs in `build-android/<abi>/bin` can be copied to a
device with `adb push` and started there.

## Speed

`XvSignalTool bench` measures it. On a Ryzen 9 5950X with 8 threads, in milliseconds for one picture:

| | ms |
|---|---|
| 1080p NV12 to BGRA | 0.9 (`fast`: 0.1) |
| Scaling NV12 from 2160p to 1080p | 2.8 (`fast`: 0.2) |
| HDR P010 2160p to SDR NV12 2160p | 48 |
| HDR P010 2160p to SDR BGRA 1080p | 9.6 |
| Sharpening 1080p NV12 | 2.8 |

The PC was busy with other programs (load 46 on 32 threads), so expect better values on a free one.
The number of threads only changes the speed, not the result.

`XvSignalTool convert` processes raw video files; without arguments it lists its options.

## Good to know

- **SDR white in HDR** is 203 cd/m2 (ITU-R BT.2408), not 100. `sdr_white` changes it.
- **SDR to HDR** keeps the look of the picture by default. `inverse_tone_map` expands highlights.
- **Colours that BT.709 cannot show** are made less saturated gradually, which also touches very saturated
  colours inside BT.709 a little. `XVSIG_GAMUT_DESATURATE` leaves those exact, for logos and graphics.
- **`fast`** trades accuracy for speed: libyuv has colours up to 1% off, and up to 3% in saturated
  blue of BT.709 and BT.2020 on PCs.
- **Error diffusion** runs its last step on one thread.
- **ARM with 32 bits** needs a processor with VFPv4, which all but the oldest devices with Android 7 have.
- Not included: anything on the GPU, deinterlacing, HDR10+ and Dolby Vision metadata, reading files.

## Changing it

`src/video/Video.cpp` starts with a drawing of the pipeline. New vector code goes into
`src/video/Kernels.cpp`, which is written once and compiled for SSE4, AVX2, AVX-512 and NEON.
A new pixel format needs a line in `Format.cpp` and, if its layout is new, a case in `RowAccess.cpp`.

The libraries in `third_party` are unmodified submodules at fixed versions, compiled by
`third_party/CMakeLists.txt`. After updating one, change its version in `src/common/Common.cpp` and
run `scripts/update_licenses.sh`.

All of them allow use in closed source programs, provided that
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) is passed on with the program.
