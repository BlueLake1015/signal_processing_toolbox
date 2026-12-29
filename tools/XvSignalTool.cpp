// XvSignalTool - converts raw video files with XvSignal, compares them, and measures its speed.
#include <XvSignal/XvSignal.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

static const std::map<std::string, int> formats = {
    {"i420", XVSIG_PIX_I420}, {"i422", XVSIG_PIX_I422}, {"i444", XVSIG_PIX_I444}, {"i420p10", XVSIG_PIX_I420P10},
    {"i422p10", XVSIG_PIX_I422P10}, {"i444p10", XVSIG_PIX_I444P10}, {"i420p12", XVSIG_PIX_I420P12}, {"i422p12", XVSIG_PIX_I422P12},
    {"i444p12", XVSIG_PIX_I444P12}, {"i420p16", XVSIG_PIX_I420P16}, {"i422p16", XVSIG_PIX_I422P16}, {"i444p16", XVSIG_PIX_I444P16},
    {"nv12", XVSIG_PIX_NV12}, {"nv21", XVSIG_PIX_NV21}, {"nv16", XVSIG_PIX_NV16}, {"p010", XVSIG_PIX_P010}, {"p012", XVSIG_PIX_P012},
    {"p016", XVSIG_PIX_P016}, {"p210", XVSIG_PIX_P210}, {"yuy2", XVSIG_PIX_YUY2}, {"uyvy", XVSIG_PIX_UYVY}, {"v210", XVSIG_PIX_V210},
    {"gray8", XVSIG_PIX_GRAY8}, {"gray10", XVSIG_PIX_GRAY10}, {"gray12", XVSIG_PIX_GRAY12}, {"gray16", XVSIG_PIX_GRAY16},
    {"rgb24", XVSIG_PIX_RGB24}, {"bgr24", XVSIG_PIX_BGR24}, {"rgba", XVSIG_PIX_RGBA}, {"bgra", XVSIG_PIX_BGRA},
    {"rgb10a2", XVSIG_PIX_RGB10A2}, {"rgba16", XVSIG_PIX_RGBA16}, {"rgbaf16", XVSIG_PIX_RGBAF16}, {"rgbaf32", XVSIG_PIX_RGBAF32},
    {"rgbp", XVSIG_PIX_RGBP}, {"rgbp10", XVSIG_PIX_RGBP10}, {"rgbp12", XVSIG_PIX_RGBP12}, {"rgbp16", XVSIG_PIX_RGBP16}, {"rgbpf32", XVSIG_PIX_RGBPF32}};

static const char usage[] = R"(XvSignalTool convert <in> <out> [options]   converts a raw video file
XvSignalTool compare <a> <b> [options]      PSNR and SSIM of two raw video files
XvSignalTool bench [threads] [filter]       measures the speed

The files contain nothing but pictures without gaps, as ffmpeg -f rawvideo writes them.

Input:   --size 1920x1080  --format i420  --color sdr|sdr601|sdr2020|pq|hlg|p3  --range limited|full  --peak <cd/m2>
Output:  --out-size, --out-format, --out-color, --out-range, --out-peak         (default: as the input)
Options: --scale bilinear|bicubic|spline16|spline36|spline64|lanczos  --dither none|ordered|blue|diffusion
         --tonemap bt2390|bt2446a|hable|reinhard|mobius|clip  --gamut compress|desaturate|clip
         --expand  --sdr-white <cd/m2>
         --cas 0..1  --unsharp <amount>,<radius>  --denoise 0..1  --lut <file.cube>
         --brightness, --contrast, --saturation, --hue, --gamma <value>
         --fast  --threads <n>
Formats:)";

[[noreturn]] static void die(const std::string &message)
{
    std::fprintf(stderr, "XvSignalTool: %s\n", message.c_str());
    std::exit(1);
}

template <class T>
static int choose(const std::string &value, const T &names)
{
    const auto it = names.find(value);
    if (it == names.end())
        die("unknown value " + value);
    return it->second;
}

static double number(const std::string &text)
{
    char *end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (text.empty() || *end)
        die("not a number: " + text);
    return v;
}

static void setSize(XvSigFrame &f, const std::string &text)
{
    if (std::sscanf(text.c_str(), "%dx%d", &f.width, &f.height) != 2)
        die("a size looks like 1920x1080, not " + text);
}

static XvSigColor colorOf(const std::string &name)
{
    static const std::map<std::string, XvSigColor> colors = {
        {"sdr", {XVSIG_MATRIX_BT709, XVSIG_TRANSFER_BT709, XVSIG_PRIMARIES_BT709, 0, 0}},
        {"sdr601", {XVSIG_MATRIX_BT601, XVSIG_TRANSFER_BT601, XVSIG_PRIMARIES_BT601, 0, 0}},
        {"sdr2020", {XVSIG_MATRIX_BT2020, XVSIG_TRANSFER_BT2020_10, XVSIG_PRIMARIES_BT2020, 0, 0}},
        {"pq", {XVSIG_MATRIX_BT2020, XVSIG_TRANSFER_PQ, XVSIG_PRIMARIES_BT2020, 0, 0}},
        {"hlg", {XVSIG_MATRIX_BT2020, XVSIG_TRANSFER_HLG, XVSIG_PRIMARIES_BT2020, 0, 0}},
        {"p3", {XVSIG_MATRIX_BT709, XVSIG_TRANSFER_SRGB, XVSIG_PRIMARIES_DISPLAY_P3, 0, 0}}};
    const auto it = colors.find(name);
    if (it == colors.end())
        die("unknown color " + name);
    return it->second;
}

static size_t sizeOf(XvSigFrame f)
{
    size_t size = 0;
    xvsig::check(xvSigFrameLayout(&f, nullptr, 1, &size));
    return size;
}

// ---- measuring -------------------------------------------------------------------------------

static void measure(const char *name, const char *filter, const std::function<std::string()> &work)
{
    if (filter && !std::strstr(name, filter))
        return;
    using Clock = std::chrono::steady_clock;
    std::string how = work(); // tables, memory and threads
    double best = 1e9, total = 0;
    for (int i = 0; (i < 5 || total < 0.4) && i < 200 && total < 4; ++i) {
        const auto start = Clock::now();
        work();
        const double t = std::chrono::duration<double>(Clock::now() - start).count();
        best = std::min(best, t);
        total += t;
    }
    std::printf("%-44s %8.2f ms   %s\n", name, best * 1000, how.c_str());
    std::fflush(stdout);
}

static void benchVideo(const char *name, const char *filter, int threads, XvSigFrame a, XvSigFrame b, const std::function<void(XvSigVideoOptions &)> &set = {})
{
    if (filter && !std::strstr(name, filter))
        return;
    xvsig::check(xvSigFrameAlloc(&a));
    xvsig::check(xvSigFrameAlloc(&b));
    for (int p = 0; p < xvSigFormatPlanes(a.format); ++p) {
        size_t bytes = 0;
        int32_t rows = 0;
        xvsig::check(xvSigFormatPlaneSize(a.format, a.width, a.height, p, &bytes, &rows));
        for (int y = 0; y < rows; ++y) {
            for (size_t x = 0; x < bytes; ++x)
                static_cast<uint8_t *>(a.data[p])[size_t(y) * size_t(a.stride[p]) + x] = uint8_t(a.format == XVSIG_PIX_P010 && x % 2 == 0 ? 0 : 60 + (x / 8 + size_t(y)) % 100);
        }
    }
    xvsig::Video video(threads);
    if (set)
        set(video.options());
    measure(name, nullptr, [&] {
        video.process(a, b);
        return video.describe();
    });
    xvSigFrameFree(&a);
    xvSigFrameFree(&b);
}

static XvSigFrame frame(int w, int h, int format, const char *color = nullptr)
{
    XvSigFrame f{};
    f.width = w, f.height = h, f.format = format;
    if (color)
        f.color = colorOf(color);
    return f;
}

static int bench(int threads, const char *filter)
{
    std::printf("%s, %s\n\nTime for one picture, or for one second of 48 kHz stereo sound:\n", xvSigBuildInfo(), threads ? (std::to_string(threads) + " threads").c_str() : "all threads");
    const XvSigFrame nv12 = frame(1920, 1080, XVSIG_PIX_NV12, "sdr"), i420 = frame(1920, 1080, XVSIG_PIX_I420, "sdr"), bgra = frame(1920, 1080, XVSIG_PIX_BGRA);
    const XvSigFrame nv12Large = frame(3840, 2160, XVSIG_PIX_NV12, "sdr"), bgraLarge = frame(3840, 2160, XVSIG_PIX_BGRA), pq = frame(3840, 2160, XVSIG_PIX_P010, "pq");
    const auto fast = [](XvSigVideoOptions &o) { o.fast = 1; };
    const auto cas = [](XvSigVideoOptions &o) { o.sharpen = XVSIG_SHARPEN_CAS, o.sharpen_amount = 0.5f; };
    benchVideo("1080p NV12 -> BGRA", filter, threads, nv12, bgra);
    benchVideo("1080p NV12 -> BGRA, fast", filter, threads, nv12, bgra, fast);
    benchVideo("1080p BGRA -> NV12", filter, threads, bgra, nv12);
    benchVideo("1080p I420 -> NV12", filter, threads, i420, nv12);
    benchVideo("2160p NV12 -> BGRA", filter, threads, nv12Large, bgraLarge);
    benchVideo("2160p NV12 -> BGRA, fast", filter, threads, nv12Large, bgraLarge, fast);
    benchVideo("scale NV12 2160p -> 1080p", filter, threads, nv12Large, nv12);
    benchVideo("scale NV12 2160p -> 1080p, fast", filter, threads, nv12Large, nv12, fast);
    benchVideo("scale NV12 1080p -> 2160p", filter, threads, nv12, nv12Large);
    benchVideo("HDR P010 2160p -> SDR NV12 2160p", filter, threads, pq, nv12Large);
    benchVideo("HDR P010 2160p -> SDR BGRA 1080p", filter, threads, pq, bgra);
    benchVideo("SDR NV12 2160p -> HDR P010 2160p", filter, threads, nv12Large, pq);
    benchVideo("sharpen 1080p NV12, CAS", filter, threads, nv12, nv12, cas);
    benchVideo("sharpen 1080p NV12, unsharp mask", filter, threads, nv12, nv12, [](XvSigVideoOptions &o) { o.sharpen = XVSIG_SHARPEN_UNSHARP, o.sharpen_amount = 0.5f; });
    benchVideo("denoise 1080p NV12", filter, threads, nv12, nv12, [](XvSigVideoOptions &o) { o.denoise = 0.5f; });
    benchVideo("adjust 1080p NV12", filter, threads, nv12, nv12, [](XvSigVideoOptions &o) { o.contrast = 1.1f, o.saturation = 1.2f; });
    std::vector<float> values;
    for (int i = 0; i < 33 * 33 * 33; ++i)
        values.insert(values.end(), {float(i % 33) / 32, float(i / 33 % 33) / 32, float(i / 1089) / 32});
    const xvsig::Lut3D lut(33, values.data());
    benchVideo("3D LUT 1080p BGRA", filter, threads, bgra, bgra, [&](XvSigVideoOptions &o) { o.lut = lut.get(); });
    benchVideo("dither P010 -> NV12 2160p, error diffusion", filter, threads, frame(3840, 2160, XVSIG_PIX_P010, "sdr"), nv12Large, [](XvSigVideoOptions &o) { o.dither = XVSIG_DITHER_ERROR_DIFFUSION; });

    xvsig::Frame turnedFrom(1920, 1080, XVSIG_PIX_NV12), turned(1080, 1920, XVSIG_PIX_NV12);
    measure("rotate 1080p NV12 by 90 degrees", filter, [&] {
        xvsig::rotate(turnedFrom, turned, 90);
        return std::string("one thread");
    });

    std::vector<float> sound(96000), result(200000);
    for (size_t i = 0; i < sound.size(); ++i)
        sound[i] = float(std::sin(double(i) * 0.05) * 0.5);
    for (auto [quality, name] : {std::pair<int, const char *>{XVSIG_RESAMPLE_BEST, "audio 48 -> 44.1 kHz, best"}, {XVSIG_RESAMPLE_MEDIUM, "audio 48 -> 44.1 kHz, medium"}, {XVSIG_RESAMPLE_FAST, "audio 48 -> 44.1 kHz, fast"}}) {
        XvSigAudioConverterOptions o;
        xvSigAudioConverterOptionsInit(&o);
        o.resample = quality;
        xvsig::AudioConverter converter({XVSIG_SAMPLE_F32, 48000, 2}, {XVSIG_SAMPLE_F32, 44100, 2}, &o);
        measure(name, filter, [&] {
            const void *in = sound.data();
            void *out = result.data();
            converter.process(&in, 48000, &out, 100000, true);
            return std::string("libsamplerate");
        });
    }
    xvsig::Stretch stretch(48000, 2);
    measure("audio speed 1.5", filter, [&] {
        stretch.process(sound.data(), 48000, result.data(), 32000);
        return std::string("Signalsmith Stretch");
    });
    return 0;
}

// ---- files -----------------------------------------------------------------------------------

int main(int argc, char **argv)
try {
    const std::string command = argc > 1 ? argv[1] : "";
    if (command == "bench")
        return bench(argc > 2 ? std::atoi(argv[2]) : 0, argc > 3 ? argv[3] : nullptr);
    if ((command != "convert" && command != "compare") || argc < 4) {
        std::printf("%s\n\n%s", xvSigBuildInfo(), usage);
        for (const auto &f : formats)
            std::printf(" %s", f.first.c_str());
        std::printf("\n");
        return argc > 1 ? 1 : 0;
    }

    XvSigFrame in = frame(0, 0, XVSIG_PIX_I420), out{};
    XvSigVideoOptions o;
    xvSigVideoOptionsInit(&o);
    std::unique_ptr<xvsig::Lut3D> lut;
    for (int i = 4; i < argc; ++i) {
        const std::string name = argv[i];
        if (name == "--fast") {
            o.fast = 1;
            continue;
        }
        if (name == "--expand") {
            o.inverse_tone_map = XVSIG_INVERSE_BT2446A;
            continue;
        }
        if (++i >= argc)
            die(name + " needs a value");
        const std::string value = argv[i];
        const std::map<std::string, int> ranges = {{"limited", XVSIG_RANGE_LIMITED}, {"full", XVSIG_RANGE_FULL}};
        if (name == "--size")
            setSize(in, value);
        else if (name == "--out-size")
            setSize(out, value);
        else if (name == "--format")
            in.format = choose(value, formats);
        else if (name == "--out-format")
            out.format = choose(value, formats);
        else if (name == "--color") {
            const int range = in.color.range;
            in.color = colorOf(value);
            in.color.range = range;
        } else if (name == "--out-color") {
            const int range = out.color.range;
            out.color = colorOf(value);
            out.color.range = range;
        } else if (name == "--range")
            in.color.range = choose(value, ranges);
        else if (name == "--out-range")
            out.color.range = choose(value, ranges);
        else if (name == "--peak")
            in.max_cll = float(number(value));
        else if (name == "--out-peak")
            out.max_luminance = float(number(value));
        else if (name == "--scale")
            o.scale_filter = choose(value, std::map<std::string, int>{{"point", 0}, {"bilinear", 1}, {"bicubic", 2}, {"spline16", 3}, {"spline36", 4}, {"lanczos", 5}, {"spline64", 6}});
        else if (name == "--dither")
            o.dither = choose(value, std::map<std::string, int>{{"none", 0}, {"ordered", 1}, {"blue", 2}, {"diffusion", 3}});
        else if (name == "--tonemap")
            o.tone_map = choose(value, std::map<std::string, int>{{"bt2390", 0}, {"bt2446a", 1}, {"hable", 2}, {"reinhard", 3}, {"mobius", 4}, {"clip", 5}});
        else if (name == "--gamut")
            o.gamut_map = choose(value, std::map<std::string, int>{{"compress", 0}, {"desaturate", 1}, {"clip", 2}});
        else if (name == "--sdr-white")
            o.sdr_white = float(number(value));
        else if (name == "--cas")
            o.sharpen = XVSIG_SHARPEN_CAS, o.sharpen_amount = float(number(value));
        else if (name == "--unsharp") {
            o.sharpen = XVSIG_SHARPEN_UNSHARP;
            if (std::sscanf(value.c_str(), "%f,%f", &o.sharpen_amount, &o.sharpen_radius) < 1)
                die("--unsharp looks like 0.5,1.5");
        } else if (name == "--denoise")
            o.denoise = float(number(value));
        else if (name == "--brightness")
            o.brightness = float(number(value));
        else if (name == "--contrast")
            o.contrast = float(number(value));
        else if (name == "--saturation")
            o.saturation = float(number(value));
        else if (name == "--hue")
            o.hue = float(number(value));
        else if (name == "--gamma")
            o.gamma = float(number(value));
        else if (name == "--threads")
            o.threads = int(number(value));
        else if (name == "--lut") {
            std::ifstream file(value, std::ios::binary);
            if (!file)
                die("cannot open " + value);
            std::stringstream text;
            text << file.rdbuf();
            lut = std::make_unique<xvsig::Lut3D>(xvsig::Lut3D::parseCube(text.str()));
            o.lut = lut->get();
        } else
            die("unknown option " + name);
    }
    if (!in.width)
        die("--size is missing");
    if (!out.width)
        out.width = in.width, out.height = in.height;
    if (!out.format)
        out.format = in.format;

    std::ifstream file(argv[2], std::ios::binary);
    if (!file)
        die(std::string("cannot open ") + argv[2]);
    std::vector<char> a(sizeOf(in)), b(sizeOf(command == "compare" ? in : out));
    xvsig::check(xvSigFrameLayout(&in, a.data(), 1, nullptr));
    int count = 0;

    if (command == "compare") {
        std::ifstream other(argv[3], std::ios::binary);
        if (!other)
            die(std::string("cannot open ") + argv[3]);
        XvSigFrame second = in;
        xvsig::check(xvSigFrameLayout(&second, b.data(), 1, nullptr));
        XvSigQuality sum{};
        for (; file.read(a.data(), std::streamsize(a.size())) && other.read(b.data(), std::streamsize(b.size())); ++count) {
            const XvSigQuality q = xvsig::compare(in, second);
            sum.psnr_all += q.psnr_all;
            for (int c = 0; c < 3; ++c)
                sum.psnr[c] += q.psnr[c], sum.ssim[c] += q.ssim[c];
        }
        if (!count)
            die("no complete picture");
        std::printf("%d pictures  PSNR %.2f dB (%.2f %.2f %.2f)  SSIM %.5f %.5f %.5f\n", count, sum.psnr_all / count, sum.psnr[0] / count, sum.psnr[1] / count, sum.psnr[2] / count,
                    sum.ssim[0] / count, sum.ssim[1] / count, sum.ssim[2] / count);
        return 0;
    }

    xvsig::check(xvSigFrameLayout(&out, b.data(), 1, nullptr));
    std::ofstream result(argv[3], std::ios::binary);
    if (!result)
        die(std::string("cannot write ") + argv[3]);
    xvsig::Video video(o.threads);
    video.options() = o;
    for (; file.read(a.data(), std::streamsize(a.size())); ++count) {
        video.process(in, out);
        if (!result.write(b.data(), std::streamsize(b.size())))
            die(std::string("cannot write ") + argv[3]);
    }
    std::printf("%d pictures: %s\n", count, video.describe().c_str());
    return count ? 0 : 1;
} catch (const std::exception &e) {
    die(e.what());
}
