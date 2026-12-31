# XvSignal

Signal processing for video, images and audio, for Windows, Linux and Android: **51 open source
libraries behind one interface**. A program names an operation and, if it likes, a library.

```cpp
#include <XvSignal/XvSignal.hpp>

xvsig::Filter filter("denoise", "opencv", {{"strength", "0.6"}});
filter.process(src, dst);

xvsig::Filter other("denoise", "ffmpeg", {{"method", "bm3d"}});   // the same with another library
xvsig::Filter best("denoise");                                    // or whichever suits best
```

Every library accepts every pixel format, size, colour space, sample format and sample rate: XvSignal
converts where necessary. Its own code does not replace what the libraries can do; it connects them.

| | Operations | Libraries, best first |
|---|---|---|
| **Video** | `convert` `resize` | zimg, FFmpeg, libplacebo, OpenCV, AVIR, libvips, OpenImageIO, Simd, stb, libyuv, CImg, ImageMagick, Leptonica, libwebp |
| | `tonemap` (HDR to SDR) | libplacebo (on the GPU, also with HDR Toys, or on the processor), FFmpeg, OpenCV, Piccante |
| | `color` `lut` | OpenColorIO with ACES, Little CMS, FFmpeg |
| | `sharpen` `blur` `denoise` `deband` | OpenCV, FFmpeg, libplacebo, libvips, Simd, ImageMagick, OpenImageIO, CImg |
| | `deinterlace` `stabilize` | FFmpeg (Bwdif, yadif), znedi3, vid.stab |
| | `upscale` `interpolate` | ncnn (Real-ESRGAN, RIFE), libplacebo (FSR, Anime4K, NVIDIA), znedi3, ONNX Runtime |
| | `compare` | VMAF, SSIMULACRA 2, PSNR and SSIM |
| | `effect` `graph` | 440 filters of FFmpeg, GStreamer, ImageMagick, Leptonica |
| **Images** | `decode` `encode` | Ultra HDR, libwebp, stb, OpenImageIO, libvips, ImageMagick |
| **Audio** | `resample` | soxr, r8brain, libsamplerate, KFR, FFmpeg, miniaudio, liquid-dsp |
| | `stretch` (speed, pitch) | Rubber Band, Signalsmith, Bungee, SoundTouch, sonic |
| | `denoise` `voice` (echo) | DeepFilterNet, RNNoise, GTCRN, WebRTC, SpeexDSP |
| | `effect` `graph` | FFmpeg, JUCE, miniaudio, DaisySP, Faust, GStreamer |
| | `analyze` `fft` | libebur128, aubio, Q; FFTW, KFR, pffft, KISS FFT, liquid-dsp, VkFFT |

[All libraries](docs/LIBRARIES.md) with their licences and systems, and what is not included and why.
[Adding a library](docs/PLUGINS.md) takes about 20 lines.

Each library is a plugin, a file in the folder `xvsignal`: a program only ships those that it uses.
Libraries under the GPL are only built on request and never chosen automatically.

## The core

`XvSignal.dll` or `libXvSignal.so` connects a program with the libraries. The most important ones are inside,
so that it also works without any plugin, except for sharpening and noise reduction. For HDR, ship the plugin
`opencolorio` with it, and for sharpening and noise reduction `opencv`:

| | What it does | Done by |
|---|---|---|
| **Video** | Scaling, cropping to fractions of pixels, colour spaces, PQ, HLG and gamma, dither | [zimg](https://github.com/sekrit-twc/zimg) |
| | HDR to SDR and back: BT.2390, BT.2446 A, Hable, Reinhard, Mobius; gamut mapping | [libplacebo](https://github.com/haasn/libplacebo), its functions for the processor |
| | Applies that, and brightness, contrast, saturation, hue, gamma, 3D LUTs, ICC profiles | [Little CMS](https://github.com/mm2/Little-CMS); tone mapping and LUTs several times faster by [OpenColorIO](https://github.com/AcademySoftwareFoundation/OpenColorIO), if the plugin `opencolorio` is there |
| | Fast 8 bit conversions, rotating, flipping, blending with alpha, PSNR and SSIM | [libyuv](https://github.com/lemenkov/libyuv) |
| | Sharpening (contrast adaptive, unsharp mask), noise reduction, PSNR and SSIM with more than 8 bits | [OpenCV](https://github.com/opencv/opencv), in the plugin `opencv` |
| **Audio** | Sample rate | [libsamplerate](https://github.com/libsndfile/libsamplerate) |
| | Equalizer, limiter | [Signalsmith DSP](https://github.com/Signalsmith-Audio/dsp) |
| | Loudness (EBU R 128), true peak | [libebur128](https://github.com/jiixyj/libebur128) |
| | Speed and pitch | [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) |
| | Voice: noise reduction, automatic gain, echo cancellation | [SpeexDSP](https://github.com/xiph/speexdsp) |
| | Fourier transform | [pffft](https://github.com/marton78/pffft) |

What XvSignal does itself: it reads and writes the 39 pixel formats and 10 sample formats (with
[Highway](https://github.com/google/highway)), mixes channels, adds dither to sound, divides the work between
threads, and decides what has to happen.

It is a single file of 2 to 5 MB that needs nothing but the system. The libraries are inside and
invisible, so they cannot collide with other copies in the same program, for example those in FFmpeg or
libVLC. The same is true for each plugin.

## Use

### One interface for all libraries

| | C++ | C |
|---|---|---|
| Pictures | `filter.process(src, dst)` | `xvSigFilterVideo()` |
| Filters that need several pictures | `tryProcess()`, `next()`, `end()` | `xvSigFilterVideo()`, `xvSigFilterNext()`, `xvSigFilterEnd()` |
| Sound | `audio()`, `read()`, `end()` | `xvSigFilterAudio()`, `xvSigFilterRead()`, `xvSigFilterEnd()` |
| Measurements | `compare()` or `audio()`, then `value("vmaf")` | `xvSigFilterValue()` |
| Image files | `xvsig::decode()`, `xvsig::encode()` | `xvSigImageDecode()`, `xvSigImageEncode()` |
| What is there | | `xvSigCatalog()`, `xvSigLibrariesFor()` |

A filter is for one thread at a time; different filters can run in different threads. A wrong parameter
is an error that lists the right ones. `XvSignalTool` makes all of it available in the
command line:

```bash
XvSignalTool list                                                         # libraries, operations, parameters
XvSignalTool image upscale ncnn small.png large.png size=1920x1080        # Real-ESRGAN
XvSignalTool image effect imagemagick in.jpg out.png name=charcoal
XvSignalTool audio denoise deepfilter noisy.wav clean.wav
XvSignalTool audio stretch bungee in.wav out.wav speed=1.25 pitch=-2
XvSignalTool video deinterlace ffmpeg in.yuv out.yuv --size 1920x1080 --format i420 method=bwdif
```

### Conversion, HDR and scaling with the core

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
| `XvSignal.h` | All of the C interface: `XvSigFilter.h` for the libraries, and `XvSigVideo.h`, `XvSigImage.h`, `XvSigAudio.h` for the core |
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
`bin\XvSignal.dll` next to the program, with the plugins that it uses in a folder `xvsignal`. Only the
plugins `onnxruntime` and `ncnn` need the Visual C++ Redistributable.

### In an Android project

```kotlin
android { buildFeatures { prefab = true } }
dependencies { implementation(files("libs/XvSignal-2.1.0.aar", "libs/XvSignal-ffmpeg-2.1.0.aar")) }
```

```cmake
find_package(XvSignal REQUIRED CONFIG)
target_link_libraries(mylib PRIVATE XvSignal::XvSignal)
```

There is one AAR for the core, with the ABIs arm64-v8a, armeabi-v7a, x86_64 and x86, and one for each
plugin. Those that need other libraries are only for arm64-v8a, except `opencv`, which the core uses for
sharpening and noise reduction. They are for Android 7 (API 24) or later and support 16 KB pages.
Neural networks are in the assets of their AAR, in the folder `xvsignal`: copy them to a folder of the
app and call `xvSigAddPluginFolder()` with it. There is no Kotlin or Java interface.

## Build

```bash
git submodule update --init --depth 1
```

| | Libraries for the plugins, once | XvSignal | Result |
|---|---|---|---|
| Linux | `scripts/get_libraries.sh` | `cmake --preset release && cmake --build --preset release && ctest --preset release -j 8` | `build/bin` |
| Windows, Visual Studio | `powershell -ExecutionPolicy Bypass -File scripts\get_libraries.ps1` | open `XvSignal_vs2022.sln` or `XvSignal_vs2026.sln` | `out\vs2022\Release` |
| Windows, CMake | the same | `scripts\build_windows.bat vs2022` or `vs2026` | `dist\windows-x64-vs2022` |
| Windows, from Linux | the same | `scripts/build_windows_remote.sh -- -i <key> <user>@<host>` | both, in `dist` |
| libplacebo, WebRTC, VMAF and DeepFilterNet for Windows, before the others | `scripts/get_libraries.sh x64-mingw`, on Linux | `scripts/build_mingw_plugins.sh`, on Linux | `dist/windows-mingw-plugins`, which the Windows build includes |
| Android | `ANDROID_HOME=<sdk> scripts/get_libraries.sh arm64-android`, and OpenCV for the other ABIs with `arm-android`, `x86-android` and `x64-android` | `ANDROID_HOME=<sdk> scripts/build_android.sh` | `dist/android/*.aar` |

The first step takes about an hour and up to 10 GB, all of it in `deps`. Without it, the core
and the plugins that need no other library are built. `-DXVSIG_GPL=ON` adds the plugins under the GPL,
`-DXVSIG_PLUGINS="ffmpeg;opencv"` builds only some.

Linux needs GCC or Clang, CMake 3.21, Ninja, Meson, NASM, autotools and pkg-config; Windows only Visual
Studio with C++. The preset `debug` finds errors with
memory and undefined behaviour. The programs in `build-android/<abi>/bin` can be copied to a
device with `adb push` and started there.

### The solutions for Visual Studio

`XvSignal_vs2022.sln` and `XvSignal_vs2026.sln` need neither CMake nor Python nor an extension. Both use the
projects in `vs`, with the compiler of the Visual Studio that opens them. The output folder has the programs,
`XvSignal.dll` and the plugins in `xvsignal`, and runs as it is. F5 starts `XvSignalTool list`.

- **A plugin whose library is missing** is left out with a message. Without `get_libraries.ps1` five plugins remain.
- **Plugins under the GPL** are in a folder of their own in the solution and only built on request: right click,
  Build. `vs\xvsig_znedi3.vcxproj` also needs `git submodule update --init graphengine` in
  `plugins/third_party/znedi3`.
- **Debug** is for the code of XvSignal and its plugins. The libraries stay optimized, and all of it uses the
  release version of the C++ library, because the prebuilt libraries do.
- `scripts\build_windows.bat vs2022 solution` builds the solution in the command line and runs the tests;
  `scripts/build_windows_remote.sh -s` does it from Linux, for both versions.

The projects are written by `scripts/make_vs_projects.py`, from what CMake would do. Run it after adding or
removing a source file or changing a `CMakeLists.txt`, on Windows or from Linux with
`scripts/build_windows_remote.sh -p`; the test `vs_projects` notices missing files. Common settings are in
`vs/XvSignal.props`, which is edited by hand.

## Speed

`XvSignalTool bench` measures it. On a Ryzen 9 5950X with 8 threads, in milliseconds for one picture:

| | ms |
|---|---|
| 1080p NV12 to BGRA | 0.9 (`fast`: 0.1) |
| Scaling NV12 from 2160p to 1080p | 2.8 (`fast`: 0.2) |
| HDR P010 2160p to SDR NV12 2160p | 50 (without the plugin `opencolorio`: 160) |
| HDR P010 2160p to SDR BGRA 1080p | 9 (24) |
| SDR NV12 2160p to HDR P010 2160p | 20 |
| 3D LUT 1080p BGRA | 3 (12) |
| Sharpening 1080p NV12, contrast adaptive | 12 |
| Noise reduction 1080p NV12 | 15 |
| Saturation 1080p NV12 | 22 |

The PC was busy with other programs (load 46 to 90 on 32 threads), so expect better values on a free one.
The number of threads only changes the speed, not the result.

`XvSignalTool convert` processes raw video files; without arguments it lists its options.

## Good to know

- **SDR white in HDR** is 203 cd/m2 (ITU-R BT.2408), not 100. `sdr_white` changes it.
- **SDR to HDR** keeps the look of the picture by default. `inverse_tone_map` expands highlights.
- **Colours that BT.709 cannot show** are made less saturated gradually, which also touches very saturated
  colours inside BT.709 a little. `XVSIG_GAMUT_DESATURATE` leaves those exact in SDR, for logos and graphics.
- **The first HDR picture** takes some tenths of a second longer, because libplacebo calculates a table then.
- **`fast`** trades accuracy for speed: libyuv has colours up to 1% off, and up to 3% in saturated
  blue of BT.709 and BT.2020 on PCs.
- **Error diffusion** runs its last step on one thread.
- **ARM with 32 bits** needs a processor with VFPv4, which all but the oldest devices with Android 7 have.

## Changing it

`src/filter/Filter.cpp` connects programs and plugins, `src/filter/Registry.cpp` finds and loads them, and
`src/filter/Builtin.cpp` puts the libraries of the core behind the same interface. The glue for all others
is in `plugins/src`. `src/video/Video.cpp` starts with a drawing of the pipeline; `ToneMap.cpp` calls
libplacebo, `ColorMap.cpp` Little CMS or OpenColorIO, and `ZimgPass.cpp` zimg. The formulas of the standards are only in
`tests/formulas.h`, to check what the libraries calculate.
A new pixel format needs a line in `Format.cpp` and, if its layout is new, a case in `RowAccess.cpp`.

The libraries in `third_party` are unmodified submodules at fixed versions, compiled by
`third_party/CMakeLists.txt`. After updating one, change its version in `src/common/Common.cpp` and
run `scripts/update_licenses.sh`.

The libraries of the core allow use in closed source programs, provided that
[THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) is passed on with the program. libplacebo is under the
**LGPL**: closed programs have to use XvSignal as a shared library, not with `XVSIG_SHARED=OFF`. For the plugins see
[Licences](docs/PLUGINS.md#licences).
