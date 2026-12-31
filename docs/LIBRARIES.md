# Libraries

All of these are called in the same way, see [XvSigFilter.h](../include/XvSignal/XvSigFilter.h).
`XvSignalTool list` prints what is present on a computer, with every parameter. "yes" means that the
library passed its tests on this system.

<!-- table -->
| Library | Operations | Licence | Linux | Windows | Android |
|---|---|---|---|---|---|
| [`aubio`](https://github.com/aubio/aubio) Tempo, pitch and onsets of music | audio: analyze | GPL-3.0-or-later | yes | yes |  |
| [`avir`](https://github.com/avaneev/avir) Image resizing of very high quality | video: resize | MIT | yes | yes | yes |
| [`bungee`](https://github.com/bungee-audio-stretch/bungee) Speed and pitch in high quality | audio: stretch | MPL-2.0 | yes | yes | yes |
| [`cimg`](https://github.com/GreycLab/CImg) The CImg library, with the denoisers of G'MIC | video: resize, sharpen, blur, denoise | CECILL-C | yes | yes | yes |
| [`daisysp`](https://github.com/daisyaudio/DaisySP) Effects for musical instruments | audio: effect | MIT | yes | yes | yes |
| [`deepfilter`](https://github.com/Rikorose/DeepFilterNet) DeepFilterNet 3: voices without noise, better and slower than RNNoise | audio: denoise | MIT OR Apache-2.0 | yes | yes |  |
| [`faust`](https://github.com/grame-cncm/faust) Programs in the Faust language for signal processing | audio: graph | GPL-2.0-or-later | yes |  |  |
| [`ffmpeg`](https://github.com/FFmpeg/FFmpeg) libavfilter, libswscale and libswresample | video: resize, sharpen, blur, denoise, deband, deinterlace, stabilize, interpolate, lut, tonemap, effect, graph<br>audio: resample, stretch, denoise, effect, graph | LGPL-2.1-or-later | yes | yes | yes |
| [`fftw`](https://github.com/FFTW/fftw3) The fastest Fourier transform in the West | audio: fft | GPL-2.0-or-later | yes | yes |  |
| [`gstreamer`](https://github.com/GStreamer/gstreamer) Elements of the GStreamer that is installed on the system | video: graph<br>audio: graph | LGPL-2.1-or-later | yes |  |  |
| [`imagemagick`](https://github.com/ImageMagick/ImageMagick) Images in every format, with many effects | video: resize, sharpen, blur, denoise, effect<br>image: decode, encode | ImageMagick | yes |  |  |
| [`juce`](https://github.com/juce-framework/JUCE) Effects of the JUCE framework | audio: effect | AGPL-3.0-only | yes |  |  |
| [`kfr`](https://github.com/kfrlib/kfr) Fast C++ DSP framework | audio: resample, fft | GPL-2.0-or-later | yes | yes |  |
| [`kissfft`](https://github.com/mborgerding/kissfft) Keep it simple, stupid: Fourier transform of any even size | audio: fft | BSD-3-Clause | yes | yes | yes |
| [`lcms2`](https://github.com/mm2/Little-CMS) Little CMS: colour management with ICC profiles | video: color, lut | MIT | yes | yes | yes |
| [`leptonica`](https://github.com/DanBloomberg/leptonica) Scanned documents: straightens them and evens out the background | video: effect, resize, sharpen | BSD-2-Clause | yes | yes | yes |
| [`libebur128`](https://github.com/jiixyj/libebur128) Loudness after EBU R 128 | audio: analyze | MIT | yes | yes | yes |
| [`libplacebo`](https://github.com/haasn/libplacebo) The renderer of mpv, on the GPU | video: tonemap, convert, resize, deband, upscale, effect | LGPL-2.1-or-later | yes | yes |  |
| [`libplacebo-cpu`](https://github.com/haasn/libplacebo) The tone curves and gamut mapping of libplacebo, on the processor | video: tonemap | LGPL-2.1-or-later | yes | yes | yes |
| [`libsamplerate`](https://github.com/libsndfile/libsamplerate) Sample rate conversion | audio: resample | BSD-2-Clause | yes | yes | yes |
| [`libyuv`](https://github.com/lemenkov/libyuv) Very fast scaling and conversion of 8 bit video | video: convert, resize, compare | BSD-3-Clause | yes | yes | yes |
| [`liquid`](https://github.com/jgaeddert/liquid-dsp) liquid-dsp: software radio | audio: resample, fft | MIT | yes |  |  |
| [`miniaudio`](https://github.com/mackron/miniaudio) Resampler and filters of miniaudio | audio: resample, effect | MIT-0 | yes | yes | yes |
| [`ncnn`](https://github.com/Tencent/ncnn) Neural networks: Real-ESRGAN and RIFE | video: upscale, interpolate | BSD-3-Clause AND MIT | yes | yes | yes |
| [`onnxruntime`](https://github.com/microsoft/onnxruntime) Neural networks in ONNX files; contains GTCRN for voices | audio: denoise<br>video: upscale, effect | MIT | yes | yes | yes |
| [`opencolorio`](https://github.com/AcademySoftwareFoundation/OpenColorIO) Colour management of film production, with ACES | video: color, lut | BSD-3-Clause | yes | yes | yes |
| [`opencv`](https://github.com/opencv/opencv) Computer vision library | video: resize, sharpen, blur, denoise, compare, tonemap | Apache-2.0 | yes | yes | yes |
| [`openimageio`](https://github.com/AcademySoftwareFoundation/OpenImageIO) Image files and processing for visual effects: EXR, TIFF, PNG, JPEG, WebP, HDR and more | video: resize, sharpen, blur, denoise<br>image: decode, encode | Apache-2.0 | yes | yes |  |
| [`pffft`](https://github.com/marton78/pffft) Pretty fast Fourier transform | audio: fft | BSD-3-Clause | yes | yes | yes |
| [`piccante`](https://github.com/cnr-isti-vclab/piccante) Tone mapping for photographs, from research | video: tonemap | MPL-2.0 | yes | yes | yes |
| [`q`](https://github.com/cycfi/q) Cycfi Q: detects the pitch of an instrument | audio: analyze | BSL-1.0 | yes | yes | yes |
| [`r8brain`](https://github.com/avaneev/r8brain-free-src) Sample rate conversion of very high quality | audio: resample | MIT | yes | yes | yes |
| [`rnnoise`](https://github.com/xiph/rnnoise) Voices without noise, with a small neural network | audio: denoise | BSD-3-Clause | yes | yes | yes |
| [`rubberband`](https://github.com/breakfastquay/rubberband) Speed and pitch in studio quality | audio: stretch | GPL-2.0-or-later | yes | yes |  |
| [`signalsmith`](https://github.com/Signalsmith-Audio/signalsmith-stretch) Signalsmith Stretch: speed and pitch | audio: stretch | MIT | yes | yes | yes |
| [`simd`](https://github.com/ermig1979/Simd) The Simd library: fast image processing | video: resize, blur, denoise | MIT | yes | yes |  |
| [`sonic`](https://github.com/waywardgeek/sonic) Speech at up to several times the speed | audio: stretch | Apache-2.0 | yes | yes | yes |
| [`soundtouch`](https://www.surina.net/soundtouch/) Speed and pitch with little computing time | audio: stretch | LGPL-2.1-or-later | yes | yes | yes |
| [`soxr`](https://github.com/chirlu/soxr) The SoX resampler | audio: resample | LGPL-2.1-or-later | yes | yes | yes |
| [`speexdsp`](https://github.com/xiph/speexdsp) Noise, gain and echo of voices | audio: denoise, voice | BSD-3-Clause | yes | yes | yes |
| [`ssimulacra2`](https://github.com/cloudinary/ssimulacra2) Quality of still pictures as viewers see it: 100 identical, 90 no visible difference, 70 high, 50 medium | video: compare | BSD-3-Clause | yes | yes | yes |
| [`stb`](https://github.com/nothings/stb) Small image library: reads and writes PNG, JPEG, BMP, TGA, reads GIF, PSD, HDR, PNM | video: resize<br>image: decode, encode | MIT OR Unlicense | yes | yes | yes |
| [`ultrahdr`](https://github.com/google/libultrahdr) JPEG files that are HDR on new screens and SDR on old ones | image: decode, encode | Apache-2.0 | yes | yes | yes |
| [`vidstab`](https://github.com/georgmartius/vid.stab) vid.stab: steadies shaky video | video: stabilize | GPL-2.0-or-later | yes | yes |  |
| [`vips`](https://github.com/libvips/libvips) libvips: fast processing of large images | video: resize, sharpen, blur, denoise<br>image: decode, encode | LGPL-2.1-or-later | yes |  |  |
| [`vkfft`](https://github.com/DTolm/VkFFT) Fourier transform on the GPU, for very long signals | audio: fft | MIT | yes | yes |  |
| [`vmaf`](https://github.com/Netflix/vmaf) Netflix VMAF: quality as viewers see it. The values are there after xvSigFilterEnd() | video: compare | BSD-2-Clause-Patent | yes | yes | yes |
| [`webp`](https://github.com/webmproject/libwebp) libwebp: WebP files, and sharp conversion of RGB to 4:2:0 | video: convert<br>image: decode, encode | BSD-3-Clause | yes | yes | yes |
| [`webrtc`](https://gitlab.freedesktop.org/pulseaudio/webrtc-audio-processing) The voice processing of web browsers: echo, noise, gain | audio: voice, denoise | BSD-3-Clause | yes | yes |  |
| [`zimg`](https://github.com/sekrit-twc/zimg) Scaling, colour spaces and dither | video: convert, resize | WTFPL | yes | yes | yes |
| [`znedi3`](https://github.com/sekrit-twc/znedi3) nnedi3: fills in rows with a neural network | video: deinterlace, upscale | GPL-2.0-only | yes | yes |  |
<!-- end of the table -->

`zimg`, `libyuv`, `libplacebo-cpu`, `lcms2`, `libsamplerate`, `signalsmith`, `speexdsp`, `libebur128` and
`pffft` are inside XvSignal itself. All others are plugins. For 32 bit ARM and x86, Android only has the
plugins `opencv`, `r8brain`, `rnnoise`, `sonic`, `daisysp`, `piccante` and `ssimulacra2`.

## Versions, and how they are linked

Everything is compiled from source and linked statically, so that a plugin is one file with its library
inside. Only ONNX Runtime and GStreamer are not.

| | Libraries |
|---|---|
| Inside XvSignal, compiled with it | zimg 3.0.6, libyuv 2026-12-28, Little CMS 2.20, libplacebo 7.387.0 (only its colour mathematics), libsamplerate 0.2.2, Signalsmith Stretch 1.4.0, Signalsmith DSP 1.7.3, SpeexDSP 1.2.1, libebur128 1.2.6, pffft 1.3.2 |
| Plugins, library compiled with them | r8brain 6.5, sonic 2026-03-14, Rubber Band 4.0.0, RNNoise 0.2, DaisySP 2026-09-28, vid.stab 1.1.2, znedi3 r3.3, libultrahdr 2.0.2, SSIMULACRA 2 2.1, JUCE 9.0.7 |
| Plugins, library consists of headers | Piccante 2026-12-16, VkFFT 1.3.4, AVIR 3.1, CImg 4.1.0, stb 2026-08-02, miniaudio 0.11.26, Q 1.5.5 |
| Plugins, static library built before by vcpkg | FFmpeg 9.1, OpenCV 4.14.0, OpenColorIO 2.6.0, OpenImageIO 3.2.1.2, libvips 8.19.0, Leptonica 1.87.0, libwebp 1.6.0, Simd 7.2.165, ncnn 2026-10-20, soxr 0.1.3, SoundTouch 2.4.1, Bungee 2.4.43, KISS FFT 131.2.0, liquid-dsp 1.8.4, FFTW 3.3.11, KFR 6.3.1, aubio 2024-01-03, VMAF 3.2.1 (for Windows by `get_libraries.sh`) |
| Plugins, static library built before by `get_libraries.sh` | libplacebo 7.387.0, webrtc-audio-processing 2.1, ImageMagick 7.1.2-39, DeepFilterNet 0.5.7 (commit `7b14b89`), Faust 2.95.5 |
| Official binary, next to the plugin | ONNX Runtime 1.32.0, for Android 1.27.0 |
| Installed on the system | GStreamer 1.x |

The submodules, `plugins/vcpkg.json` with the vcpkg commit in `scripts/get_libraries.*`, and
`scripts/downloads.txt` fix these versions.

## Libraries that these need

They are inside XvSignal or the plugins, too. "Android" is arm64.

| Library | Purpose | Needed by | Licence | Linux | Windows | Android |
|---|---|---|---|---|---|---|
| [Highway](https://github.com/google/highway) 1.4.0 | Vector code for SSE4, AVX2, AVX-512 and NEON | XvSignal, `ssimulacra2` | Apache-2.0 OR BSD-3-Clause | yes | yes | yes |
| [signalsmith-linear](https://github.com/Signalsmith-Audio/linear) 0.6.6 | Fourier transform and vectors | `signalsmith` | MIT | yes | yes | yes |
| [zlib](https://www.zlib.net/) 1.4 | Compression | libpng, libtiff, minizip-ng, GLib, `opencv`, `openimageio`, `leptonica`, `imagemagick` | Zlib | yes | yes | yes |
| [liblzma](https://tukaani.org/xz/) 5.8.5 | Compression | libtiff, minizip-ng | 0BSD | yes | yes | yes |
| [zstd](https://github.com/facebook/zstd) 1.6.0 | Compression | OpenEXR, minizip-ng | BSD-3-Clause OR GPL-2.0-only | yes | yes | yes |
| [bzip2](https://sourceware.org/bzip2/) 1.0.8 | Compression | minizip-ng | bzip2-1.0.6 | yes | yes | yes |
| [libdeflate](https://github.com/ebiggers/libdeflate) 1.27 | Compression | OpenEXR | MIT | yes | yes |  |
| [libjpeg-turbo](https://libjpeg-turbo.org/) 3.2.2 | JPEG files | libtiff, `openimageio`, `leptonica`, `ultrahdr`, `vips`, `imagemagick` | BSD-3-Clause AND IJG | yes | yes | yes |
| [libpng](https://github.com/pnggroup/libpng) 1.6.59 | PNG files | `openimageio`, `leptonica`, `vips`, `imagemagick` | libpng-2.0 | yes | yes | yes |
| [libtiff](https://libtiff.gitlab.io/libtiff/) 4.7.2 | TIFF files | `openimageio`, `leptonica`, `imagemagick` | libtiff | yes | yes | yes |
| [libwebp](https://github.com/webmproject/libwebp) 1.6.0 | WebP files | `webp`, `openimageio`, `vips`, `imagemagick` | BSD-3-Clause | yes | yes | yes |
| [OpenEXR](https://www.openexr.com) 3.5.5 | EXR files | `openimageio` | BSD-3-Clause | yes | yes |  |
| [OpenJPH](https://github.com/aous72/OpenJPH) 0.32.0 | JPEG 2000 compression in EXR files | OpenEXR | BSD-2-Clause | yes | yes |  |
| [Imath](https://github.com/AcademySoftwareFoundation/Imath) 3.2.3 | Vectors, and numbers of 16 bit | OpenEXR, `opencolorio` | BSD-3-Clause | yes | yes | yes |
| [minizip-ng](https://github.com/zlib-ng/minizip-ng) 4.1.0 | Colour configurations in archives | `opencolorio` | Zlib | yes | yes | yes |
| [OpenSSL](https://www.openssl.org) 3.5.10 | Encryption of archives. On Windows the system does it | minizip-ng | Apache-2.0 | yes |  | yes |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) 0.9.0 | Reads colour configurations | `opencolorio` | MIT | yes | yes | yes |
| [Expat](https://github.com/libexpat/libexpat) 2.11.0 | Reads XML | `opencolorio`, `vips` | MIT | yes | yes | yes |
| [pystring](https://github.com/imageworks/pystring) 1.2.0 | Text functions | `opencolorio` | BSD-3-Clause | yes | yes | yes |
| [sse2neon](https://github.com/DLTcollab/sse2neon) 1.9.1 | SSE code on ARM | `opencolorio` | MIT |  |  | yes |
| [OpenColorIO](https://opencolorio.org/) 2.6.0 | Colour spaces | `opencolorio`, `openimageio` | BSD-3-Clause | yes | yes | yes |
| [fmt](https://github.com/fmtlib/fmt) 12.2.1 | Text formatting | `openimageio` | MIT | yes | yes |  |
| [robin-map](https://github.com/Tessil/robin-map) 1.4.1 | Hash tables | `openimageio` | MIT | yes | yes |  |
| [cpu_features](https://github.com/google/cpu_features) 0.11.0 | Detects the processor | `opencv` | Apache-2.0 |  |  | yes |
| [image_io](https://github.com/google/libultrahdr/tree/main/third_party/image_io) | Metadata in JPEG files | `ultrahdr` | Apache-2.0 | yes | yes | yes |
| [Little CMS](https://github.com/mm2/Little-CMS) 2.19.1 | ICC profiles. XvSignal and `ssimulacra2` contain 2.20 | `vips`, `imagemagick` | MIT | yes |  |  |
| [GLib](https://docs.gtk.org/glib/) 2.90.3 | Objects, threads and files | `vips` | LGPL-2.1-or-later | yes |  |  |
| [libffi](https://github.com/libffi/libffi) 3.8.2 | Function calls at run time | GLib | MIT | yes |  |  |
| [PCRE2](https://github.com/PCRE2Project/pcre2) 10.50 | Regular expressions | GLib | BSD-3-Clause | yes |  |  |
| [glslang](https://github.com/KhronosGroup/glslang) 16.7.0 | Compiles shaders for the GPU | `libplacebo`, `ncnn`, `vkfft` | BSD-3-Clause and others | yes | yes |  |
| [Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) 1.4.363 | Access to the GPU | `libplacebo`, `ncnn`, `vkfft` | Apache-2.0 OR MIT | yes | yes |  |
| [fast_float](https://github.com/fastfloat/fast_float) | Reads numbers | `libplacebo` | Apache-2.0 OR MIT OR BSL-1.0 | yes | yes |  |
| [graphengine](https://github.com/sekrit-twc/graphengine) | Processes a picture in strips | `znedi3` | WTFPL | yes | yes |  |
| [Eigen](https://eigen.tuxfamily.org) 5.0.1 | Matrices | `bungee` | MPL-2.0 | yes | yes | yes |
| [pffft](https://bitbucket.org/jpommier/pffft/) 1.0.0 | Fourier transform. XvSignal contains 1.3.2 | `bungee` | BSD-like (FFTPACK) | yes | yes | yes |
| [KISS FFT](https://github.com/mborgerding/kissfft) 131.2.0 | Fourier transform | `kissfft`, `onnxruntime` | BSD-3-Clause | yes | yes | yes |
| [Cycfi infra](https://github.com/cycfi/infra) 2026-10-09 | Basic C++ classes | `q` | MIT | yes | yes | yes |
| [Abseil](https://github.com/abseil/abseil-cpp) 20240722.0 | Basic C++ classes | `webrtc` | Apache-2.0 | yes | yes |  |
| About 100 Rust crates, such as [tract](https://github.com/sonos/tract) 0.21.4 | Neural network, Fourier transform, reading the model | `deepfilter` | MIT, Apache-2.0 and similar | yes | yes |  |

Some libraries also contain code of others in their own source. All licence texts are installed in
`share/doc/XvSignal/licenses`, see [PLUGINS.md](PLUGINS.md).

## Needed on the computer

XvSignal itself and all other plugins need only the operating system, on Linux with `libstdc++`.

| Plugin | Needs |
|---|---|
| `libplacebo`, `vkfft` | A driver for Vulkan, which brings the Vulkan loader |
| `ncnn` | Linux: `libgomp`. Windows: `vcomp140.dll` of the Visual C++ Redistributable. Uses Vulkan if it is there |
| `onnxruntime` | Its ONNX Runtime file next to it. Windows: the Visual C++ Redistributable |
| `gstreamer` | GStreamer 1.x with its plugins |

## Neural networks and shaders

| File | Purpose | Plugin | Licence |
|---|---|---|---|
| [`realesr-animevideov3-*`, `realesrgan-*`](https://github.com/xinntao/Real-ESRGAN) | Upscaling | `ncnn` | BSD-3-Clause |
| [`rife-v4.6`](https://github.com/nihui/rife-ncnn-vulkan) | Pictures in between | `ncnn` | MIT |
| [`gtcrn.onnx`](https://github.com/Xiaobin-Rong/gtcrn) | Voices without noise | `onnxruntime` | MIT |
| [`DeepFilterNet3_onnx.tar.gz`](https://github.com/Rikorose/DeepFilterNet) | Voices without noise | `deepfilter` | MIT OR Apache-2.0 |
| [RNNoise data](https://media.xiph.org/rnnoise/models/) | Voices without noise; compiled into the plugin | `rnnoise` | BSD-3-Clause |
| [`nnedi3_weights.bin`](https://github.com/sekrit-twc/znedi3) | Fills in rows | `znedi3` | GPL-2.0-only |
| [`FSR.glsl`](https://gist.github.com/agyild/82219c545228d70c5604f865ce0b0ce5) | AMD FSR: upscaling | `libplacebo` | MIT |
| [`NVScaler.glsl`, `NVSharpen.glsl`](https://gist.github.com/agyild/7e8951915b2bf24526a9343d951db214) | NVIDIA Image Scaling: upscaling, sharpening | `libplacebo` | MIT |
| [`Anime4K_*.glsl`](https://github.com/bloc97/Anime4K) | Upscaling and repair of drawn films | `libplacebo` | MIT |
| [`hdr-toys`](https://github.com/natural-harmonia-gropius/hdr-toys) | HDR to SDR | `libplacebo` | MIT |
| [PBR Neutral](https://github.com/KhronosGroup/ToneMapping) | Tone mapping with natural colours; not installed, stays in `plugins/third_party` | `opencolorio` | Apache-2.0 |

## Only for building

None of these end up in a plugin: vcpkg, Meson, Ninja, pkgconf, ffmpeg-bin2c, the gettext tools, Jinja and
MarkupSafe (for libplacebo), cxxopts (for Bungee's command line program), and Rust 1.88.0 (for DeepFilterNet).
`scripts/get_libraries.*` fetch them, but `get_libraries.sh` expects Meson and Ninja on the system.

## Through another library

| | |
|---|---|
| Bwdif, yadif, BM3D, non-local means, deshake and 400 more filters | `ffmpeg`: `deinterlace`, `denoise`, `stabilize`, or `effect` with `name=` |
| AMD FSR and CAS, NVIDIA Image Scaling, Anime4K, HDR Toys | `libplacebo` with `shader=`, for example `FSR.glsl`; the files are included |
| Real-ESRGAN, RIFE | `ncnn`: `upscale`, `interpolate` |
| GTCRN | `onnxruntime`: `denoise` |
| ACES | `opencolorio`, whose built-in configuration contains it |
| Khronos PBR Neutral | `opencolorio`: `color` with `config=` the file `plugins/third_party/tonemapping/PBR_Neutral/config.ocio`, `from=Linear Rec.709`, `display=sRGB` and `view=PBR Neutral` |
| libsharpyuv | `webp`: `convert` |

HDR Toys converts the colours itself:

```bash
XvSignalTool video tonemap libplacebo in.yuv out.yuv --size 3840x2160 --format p010 --color pq --out-format nv12 --out-color sdr \
    shader_colors=1 "shader=hdr-toys/utils/clip_both.glsl;hdr-toys/transfer-function/pq_inv.glsl;hdr-toys/tone-mapping/bt2446a.glsl;hdr-toys/gamut-mapping/bottosson.glsl;hdr-toys/transfer-function/bt1886.glsl"
```

## Not included

| | Why |
|---|---|
| CV-CUDA, DALI, AMD RPP, Intel VPL, FidelityFX SDK, Arm Compute Library | Need hardware that was not there to test them. FFmpeg and OpenCV can be built with some of them |
| MLT, libopenshot | Engines for the timeline of an editor: they would call XvSignal, not the other way round |
| VapourSynth, AviSynth+ | Hosts for scripts, with plugin interfaces of their own. Their best known filters are here: Bwdif, znedi3, BM3D, CAS |
| Halide | A language that is compiled together with a program |
| xsimd, SIMDe | Tools for writing vector code; there is nothing to call. XvSignal uses Highway |
| FastDVDnet | Only published for PyTorch |
| Essentia | AGPL, and hard to build outside Linux. `aubio` covers tempo, pitch and onsets |
| dovi_tool, hdr10plus_tool | Edit metadata of video files instead of processing pictures |

## Known weaknesses of the libraries

- VMAF returns its values after `xvSigFilterEnd()`.
- FFmpeg's `stretch` changes only the speed, not the pitch.
- Piccante 2026-12 returns black pictures with Ward's operator, which is therefore not offered.
- VkFFT 1.3.4 loses about 50 kB with every transform that is created, and vid.stab 1.1.2 about 1 kB with
  every picture. Their plugins free it.
- ONNX Runtime 1.28 to 1.32 for Android crash while loading on the emulator of a PC. Android therefore gets
  1.27, the other systems 1.32.
- OpenEXR 3.5.5 needs Android 9 (API 28), because of `aligned_alloc`. XvSignal is for Android 7 and later,
  where `openimageio`, which needs OpenEXR, is therefore left out.
- DeepFilterNet for Windows has to be built with Rust 1.88: newer versions together with the linker of
  MinGW make a DLL that crashes. `get_libraries.sh` takes care of that.
- miniaudio 0.11.26 cuts off samples when it changes float to 16 bits: after 16 bits to float and back, only
  one of the 65536 values is the same. XvSignal therefore converts sample formats itself.
- libplacebo's soft clipping takes about 10 microseconds for a colour. The core calculates it once for a table.
- `libplacebo` and `vkfft` need a driver for Vulkan. Without a graphics card they work with a software
  driver such as Mesa's lavapipe, but slowly.
