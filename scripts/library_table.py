#!/usr/bin/env python3
"""Writes the table in docs/LIBRARIES.md from what `XvSignalTool list` prints.

    scripts/library_table.py linux.txt windows.txt android.txt
"""
import re
import sys
from pathlib import Path

LINKS = {
    "zimg": "sekrit-twc/zimg", "libyuv": "lemenkov/libyuv", "lcms2": "mm2/Little-CMS", "libsamplerate": "libsndfile/libsamplerate",
    "signalsmith": "Signalsmith-Audio/signalsmith-stretch", "speexdsp": "xiph/speexdsp", "libebur128": "jiixyj/libebur128", "pffft": "marton78/pffft",
    "soxr": "chirlu/soxr", "r8brain": "avaneev/r8brain-free-src", "miniaudio": "mackron/miniaudio", "liquid": "jgaeddert/liquid-dsp",
    "kissfft": "mborgerding/kissfft", "fftw": "FFTW/fftw3", "kfr": "kfrlib/kfr", "sonic": "waywardgeek/sonic", "bungee": "bungee-audio-stretch/bungee",
    "rubberband": "breakfastquay/rubberband", "rnnoise": "xiph/rnnoise", "daisysp": "daisyaudio/DaisySP", "q": "cycfi/q", "aubio": "aubio/aubio",
    "ffmpeg": "FFmpeg/FFmpeg", "opencv": "opencv/opencv", "avir": "avaneev/avir", "stb": "nothings/stb", "cimg": "GreycLab/CImg", "webp": "webmproject/libwebp",
    "vidstab": "georgmartius/vid.stab", "znedi3": "sekrit-twc/znedi3", "vmaf": "Netflix/vmaf", "ultrahdr": "google/libultrahdr", "piccante": "cnr-isti-vclab/piccante",
    "libplacebo": "haasn/libplacebo", "libplacebo-cpu": "haasn/libplacebo", "opencolorio": "AcademySoftwareFoundation/OpenColorIO", "openimageio": "AcademySoftwareFoundation/OpenImageIO",
    "leptonica": "DanBloomberg/leptonica", "simd": "ermig1979/Simd", "ncnn": "Tencent/ncnn", "vips": "libvips/libvips", "imagemagick": "ImageMagick/ImageMagick",
    "onnxruntime": "microsoft/onnxruntime", "ssimulacra2": "cloudinary/ssimulacra2", "deepfilter": "Rikorose/DeepFilterNet", "juce": "juce-framework/JUCE",
    "faust": "grame-cncm/faust", "vkfft": "DTolm/VkFFT", "gstreamer": "GStreamer/gstreamer",
}
ELSEWHERE = {"soundtouch": "https://www.surina.net/soundtouch/", "webrtc": "https://gitlab.freedesktop.org/pulseaudio/webrtc-audio-processing"}


def catalog(path):
    libraries = {}
    for line in Path(path).read_text().splitlines():
        if m := re.match(r"(\S+) .*?\((\S[^()]*(?:\([^)]*\)[^()]*)*)\) - (.*)", line):
            name = m[1]
            libraries[name] = {"license": m[2], "description": m[3], "operations": {}}
        elif m := re.match(r"  (video|audio|image) (\S+)$", line):
            libraries[name]["operations"].setdefault(m[1], []).append(m[2])
    return libraries


def main():
    systems = [catalog(p) for p in sys.argv[1:4]]
    everything = {}
    for system in systems:
        for name, library in system.items():
            everything.setdefault(name, library)
    rows = ["| Library | Operations | Licence | Linux | Windows | Android |", "|---|---|---|---|---|---|"]
    for name in sorted(everything):
        library = everything[name]
        link = ELSEWHERE.get(name) or (f"https://github.com/{LINKS[name]}" if name in LINKS else "")
        title = f"[`{name}`]({link})" if link else f"`{name}`"
        operations = "<br>".join(f"{kind}: {', '.join(names)}" for kind, names in library["operations"].items())
        marks = " | ".join("yes" if name in system else "" for system in systems)
        rows.append(f"| {title} {library['description']} | {operations} | {library['license']} | {marks} |")
    path = Path(__file__).parent.parent / "docs" / "LIBRARIES.md"
    text = path.read_text()
    start, end = "<!-- table -->\n", "<!-- end of the table -->"
    head, rest = text.split(start)
    path.write_text(head + start + "\n".join(rows) + "\n" + end + rest.split(end)[1])
    print(len(everything), "libraries;", ", ".join(str(len(s)) for s in systems))


main()
