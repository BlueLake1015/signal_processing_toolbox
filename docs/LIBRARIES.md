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
| [`lcms2`](https://github.com/mm2/Little-CMS) Little CMS: colour management with ICC profiles | video: color | MIT | yes | yes | yes |
| [`leptonica`](https://github.com/DanBloomberg/leptonica) Scanned documents: straightens them and evens out the background | video: effect, resize, sharpen | BSD-2-Clause | yes | yes | yes |
| [`libebur128`](https://github.com/jiixyj/libebur128) Loudness after EBU R 128 | audio: analyze | MIT | yes | yes | yes |
| [`libplacebo`](https://github.com/haasn/libplacebo) The renderer of mpv, on the GPU | video: tonemap, convert, resize, deband, upscale, effect | LGPL-2.1-or-later | yes | yes |  |
| [`libsamplerate`](https://github.com/libsndfile/libsamplerate) Sample rate conversion | audio: resample | BSD-2-Clause | yes | yes | yes |
| [`libyuv`](https://github.com/lemenkov/libyuv) Very fast scaling and conversion of 8 bit video | video: convert, resize | BSD-3-Clause | yes | yes | yes |
| [`liquid`](https://github.com/jgaeddert/liquid-dsp) liquid-dsp: software radio | audio: resample, fft | MIT | yes |  |  |
| [`miniaudio`](https://github.com/mackron/miniaudio) Resampler and filters of miniaudio | audio: resample, effect | MIT-0 | yes | yes | yes |
| [`ncnn`](https://github.com/Tencent/ncnn) Neural networks: Real-ESRGAN and RIFE | video: upscale, interpolate | BSD-3-Clause AND MIT | yes | yes | yes |
| [`onnxruntime`](https://github.com/microsoft/onnxruntime) Neural networks in ONNX files; contains GTCRN for voices | audio: denoise<br>video: upscale, effect | MIT | yes | yes | yes |
| [`opencolorio`](https://github.com/AcademySoftwareFoundation/OpenColorIO) Colour management of film production, with ACES | video: color, lut | BSD-3-Clause | yes | yes | yes |
| [`opencv`](https://github.com/opencv/opencv) Computer vision library | video: resize, sharpen, blur, denoise, tonemap | Apache-2.0 | yes | yes | yes |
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
| `xvsignal` The filters that are part of XvSignal itself | video: tonemap, sharpen, blur, denoise, lut, compare | MIT | yes | yes | yes |
| [`zimg`](https://github.com/sekrit-twc/zimg) Scaling, colour spaces and dither | video: convert, resize | WTFPL | yes | yes | yes |
| [`znedi3`](https://github.com/sekrit-twc/znedi3) nnedi3: fills in rows with a neural network | video: deinterlace, upscale | GPL-2.0-only | yes | yes |  |
<!-- end of the table -->

`zimg`, `libyuv`, `xvsignal`, `lcms2`, `libsamplerate`, `signalsmith`, `speexdsp`, `libebur128` and
`pffft` are inside XvSignal itself. All others are plugins.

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
- DeepFilterNet for Windows has to be built with Rust 1.88: newer versions together with the linker of
  MinGW make a DLL that crashes. `get_libraries.sh` takes care of that.
- `libplacebo` and `vkfft` need a driver for Vulkan. Without a graphics card they work with a software
  driver such as Mesa's lavapipe, but slowly.
