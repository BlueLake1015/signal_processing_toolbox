// libplacebo: colour, tone mapping, scaling and shaders on the GPU, with Vulkan
#include <XvSignal/XvSigPlugin.hpp>

#include <libplacebo/log.h>
#include <libplacebo/renderer.h>
#include <libplacebo/shaders/custom.h>
#include <libplacebo/utils/upload.h>
#include <libplacebo/vulkan.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>

namespace {

PFN_vkGetInstanceProcAddr vulkanLoader()
{
#if defined(_WIN32)
    static HMODULE library = LoadLibraryA("vulkan-1.dll");
    return library ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void *>(GetProcAddress(library, "vkGetInstanceProcAddr"))) : nullptr;
#else
    static void *library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!library)
        library = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL); // Android
    return library ? reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library, "vkGetInstanceProcAddr")) : nullptr;
#endif
}

// One GPU for all filters. They share it one after the other.
struct Gpu {
    std::mutex mutex;
    pl_log log = nullptr;
    pl_vulkan vulkan = nullptr;
    std::string message;

    static Gpu &instance()
    {
        static Gpu *gpu = new Gpu;
        return *gpu;
    }

private:
    Gpu()
    {
        pl_log_params log_params{};
        log_params.log_level = PL_LOG_ERR;
        log_params.log_priv = this;
        log_params.log_cb = [](void *self, pl_log_level, const char *text) { static_cast<Gpu *>(self)->message = text; };
        log = pl_log_create(PL_API_VER, &log_params);
        const PFN_vkGetInstanceProcAddr loader = vulkanLoader();
        if (!log || !loader)
            return;
        pl_vk_inst_params instance = pl_vk_inst_default_params;
        instance.get_proc_addr = loader;
        pl_vulkan_params params = pl_vulkan_default_params;
        params.instance_params = &instance;
        params.get_proc_addr = loader;
        params.allow_software = true;
        vulkan = pl_vulkan_create(log, &params);
    }
};

struct Layout {
    int planes;
    int components[3];
    int bytes; // of one component
    int bits, shift;
    bool isFloat;
    int map[4]; // of the first plane
};

Layout layoutOf(int32_t format)
{
    switch (format) {
    case XVSIG_PIX_I420: return {3, {1, 1, 1}, 1, 8, 0, false, {0, 0, 0, 0}};
    case XVSIG_PIX_I420P10: return {3, {1, 1, 1}, 2, 10, 0, false, {0, 0, 0, 0}};
    case XVSIG_PIX_I444P16: return {3, {1, 1, 1}, 2, 16, 0, false, {0, 0, 0, 0}};
    case XVSIG_PIX_NV12: return {2, {1, 2, 0}, 1, 8, 0, false, {0, 0, 0, 0}};
    case XVSIG_PIX_P010: return {2, {1, 2, 0}, 2, 10, 6, false, {0, 0, 0, 0}};
    case XVSIG_PIX_RGBA: return {1, {4, 0, 0}, 1, 8, 0, false, {0, 1, 2, 3}};
    case XVSIG_PIX_BGRA: return {1, {4, 0, 0}, 1, 8, 0, false, {2, 1, 0, 3}};
    case XVSIG_PIX_RGBA16: return {1, {4, 0, 0}, 2, 16, 0, false, {0, 1, 2, 3}};
    default: return {1, {4, 0, 0}, 4, 32, 0, true, {0, 1, 2, 3}}; // RGBAF32
    }
}

pl_color_space colorOf(const XvSigFrame &f)
{
    pl_color_space c{};
    switch (f.color.primaries) {
    case XVSIG_PRIMARIES_BT2020: c.primaries = PL_COLOR_PRIM_BT_2020; break;
    case XVSIG_PRIMARIES_BT601: case XVSIG_PRIMARIES_SMPTE240M: c.primaries = PL_COLOR_PRIM_BT_601_525; break;
    case XVSIG_PRIMARIES_BT470BG: c.primaries = PL_COLOR_PRIM_BT_601_625; break;
    case XVSIG_PRIMARIES_BT470M: c.primaries = PL_COLOR_PRIM_BT_470M; break;
    case XVSIG_PRIMARIES_FILM: c.primaries = PL_COLOR_PRIM_FILM_C; break;
    case XVSIG_PRIMARIES_DCI_P3: c.primaries = PL_COLOR_PRIM_DCI_P3; break;
    case XVSIG_PRIMARIES_DISPLAY_P3: c.primaries = PL_COLOR_PRIM_DISPLAY_P3; break;
    default: c.primaries = PL_COLOR_PRIM_BT_709;
    }
    switch (f.color.transfer) {
    case XVSIG_TRANSFER_PQ: c.transfer = PL_COLOR_TRC_PQ; break;
    case XVSIG_TRANSFER_HLG: c.transfer = PL_COLOR_TRC_HLG; break;
    case XVSIG_TRANSFER_SRGB: c.transfer = PL_COLOR_TRC_SRGB; break;
    case XVSIG_TRANSFER_LINEAR: c.transfer = PL_COLOR_TRC_LINEAR; break;
    case XVSIG_TRANSFER_GAMMA22: c.transfer = PL_COLOR_TRC_GAMMA22; break;
    case XVSIG_TRANSFER_GAMMA28: c.transfer = PL_COLOR_TRC_GAMMA28; break;
    default: c.transfer = PL_COLOR_TRC_BT_1886;
    }
    if (f.color.transfer == XVSIG_TRANSFER_PQ) {
        const float peak = f.max_cll > 0 ? f.max_cll : f.max_luminance > 0 ? f.max_luminance : 1000;
        c.hdr.max_luma = peak, c.hdr.min_luma = 0.0001f;
        c.hdr.max_cll = f.max_cll;
    } else if (f.color.transfer != XVSIG_TRANSFER_HLG && f.color.transfer != XVSIG_TRANSFER_LINEAR) {
        c.hdr.max_luma = PL_COLOR_SDR_WHITE, c.hdr.min_luma = 0.0001f; // black is black, not the gray of an old screen
    }
    return c;
}

pl_color_repr reprOf(const XvSigFrame &f)
{
    pl_color_repr r{};
    switch (f.color.matrix) {
    case XVSIG_MATRIX_BT709: r.sys = PL_COLOR_SYSTEM_BT_709; break;
    case XVSIG_MATRIX_BT470BG: case XVSIG_MATRIX_BT601: r.sys = PL_COLOR_SYSTEM_BT_601; break;
    case XVSIG_MATRIX_BT2020: r.sys = PL_COLOR_SYSTEM_BT_2020_NC; break;
    default: r.sys = PL_COLOR_SYSTEM_RGB;
    }
    r.levels = f.color.range == XVSIG_RANGE_FULL ? PL_COLOR_LEVELS_FULL : PL_COLOR_LEVELS_LIMITED;
    r.alpha = PL_ALPHA_INDEPENDENT;
    return r;
}

class Render : public xvsig::Instance {
public:
    ~Render() override
    {
        Gpu &gpu = Gpu::instance();
        std::lock_guard<std::mutex> lock(gpu.mutex);
        for (pl_tex &tex : m_in)
            pl_tex_destroy(gpu.vulkan->gpu, &tex);
        pl_tex_destroy(gpu.vulkan->gpu, &m_out);
        for (const pl_hook *&hook : m_hooks)
            pl_mpv_user_shader_destroy(&hook);
        pl_renderer_destroy(&m_renderer);
    }

    void start() override
    {
        Gpu &gpu = Gpu::instance();
        std::lock_guard<std::mutex> lock(gpu.mutex);
        const std::string op = operation();
        m_renderer = pl_renderer_create(gpu.log, gpu.vulkan->gpu);
        const std::string quality = choice<std::string>("quality", "high", {{"high", "high"}, {"default", "default"}, {"fast", "fast"}});
        m_params = quality == "high" ? pl_render_high_quality_params : quality == "fast" ? pl_render_fast_params : pl_render_default_params;
        m_params.peak_detect_params = nullptr; // every picture on its own
        m_params.deband_params = nullptr;
        m_params.background = PL_CLEAR_SKIP, m_params.border = PL_CLEAR_SKIP;
        if (has("filter")) {
            const pl_filter_config *filter = pl_find_filter_config(text("filter").c_str(), PL_FILTER_SCALING);
            if (!filter)
                throw std::invalid_argument("filter=" + text("filter") + " is unknown; for example: bilinear, bicubic, mitchell, spline36, lanczos, ewa_lanczos, ewa_lanczossharp");
            m_params.upscaler = m_params.downscaler = filter;
        }
        m_colorMap = m_params.color_map_params ? *m_params.color_map_params : pl_color_map_default_params;
        if (has("curve")) {
            m_colorMap.tone_mapping_function = pl_find_tone_map_function(text("curve").c_str());
            if (!m_colorMap.tone_mapping_function)
                throw std::invalid_argument("curve=" + text("curve") + " is unknown; possible: clip, st2094-40, st2094-10, bt2390, bt2446a, spline, reinhard, mobius, hable, gamma, linear");
        }
        m_colorMap.inverse_tone_mapping = number("expand", 0) != 0;
        m_params.color_map_params = &m_colorMap;
        if (op == "deband") {
            m_deband = pl_deband_default_params;
            m_deband.iterations = int(number("iterations", 2));
            m_deband.threshold = float(1 + number("strength", 0.5) * 8);
            m_deband.grain = float(number("grain", 0));
            m_params.deband_params = &m_deband;
        }
        const std::string shaders = has("shader") ? text("shader") : op == "upscale" ? "FSR.glsl" : "";
        for (size_t from = 0; from < shaders.size();) { // several files with ; between them
            const size_t to = std::min(shaders.find(';', from), shaders.size());
            const std::string name = shaders.substr(from, to - from);
            std::ifstream file(name, std::ios::binary);
            if (!file) // one of those that come with the plugin
                file.clear(), file.open(dataFile("shaders/" + name), std::ios::binary);
            std::stringstream source;
            source << file.rdbuf();
            if (!file)
                throw std::invalid_argument("cannot read " + name);
            const pl_hook *hook = pl_mpv_user_shader_parse(gpu.vulkan->gpu, source.str().data(), source.str().size());
            if (!hook)
                throw std::invalid_argument(name + " is not a shader for mpv: " + gpu.message);
            m_hooks.push_back(hook);
            from = to + 1;
        }
        m_params.hooks = m_hooks.data();
        m_params.num_hooks = int(m_hooks.size());
    }

    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        Gpu &gpu = Gpu::instance();
        std::lock_guard<std::mutex> lock(gpu.mutex);
        const pl_gpu device = gpu.vulkan->gpu;
        pl_frame image{}, target{};
        const Layout in = layoutOf(src->format);
        image.num_planes = in.planes;
        image.repr = reprOf(*src);
        image.color = colorOf(*src);
        image.crop = {0, 0, float(src->width), float(src->height)};
        image.repr.bits = {in.bytes * 8, in.isFloat ? 32 : in.bits, in.isFloat ? 0 : in.shift};
        for (int p = 0; p < in.planes; ++p) {
            pl_plane_data data{};
            data.type = in.isFloat ? PL_FMT_FLOAT : PL_FMT_UNORM;
            const bool half = p && src->format != XVSIG_PIX_I444P16;
            data.width = half ? (src->width + 1) / 2 : src->width;
            data.height = half ? (src->height + 1) / 2 : src->height;
            for (int c = 0; c < in.components[p]; ++c) {
                data.component_size[c] = in.bytes * 8;
                data.component_map[c] = p == 0 ? in.map[c] : p + c;
            }
            data.pixel_stride = size_t(in.components[p] * in.bytes);
            data.row_stride = size_t(src->stride[p]);
            data.pixels = src->data[p];
            if (!pl_upload_plane(device, &image.planes[p], &m_in[p], &data))
                xvsig::fail("the picture cannot be copied to the GPU: " + gpu.message);
        }
        if (in.planes > 1)
            pl_frame_set_chroma_location(&image, pl_chroma_location(src->color.chroma_location));

        XvSigFrame result{};
        if (in.planes > 1) { // shaders for mpv want YUV, but what comes out is always RGB
            result.width = task().dst.width, result.height = task().dst.height;
            result.format = XVSIG_PIX_RGBA16;
        }
        const XvSigFrame dst = begin(result);
        const Layout out = layoutOf(dst.format);
        const pl_fmt format = pl_find_fmt(device, out.isFloat ? PL_FMT_FLOAT : PL_FMT_UNORM, 4, out.bytes * 8, out.bytes * 8, pl_fmt_caps(PL_FMT_CAP_RENDERABLE | PL_FMT_CAP_HOST_READABLE));
        if (!format)
            xvsig::fail("the GPU does not have this pixel format");
        pl_tex_params tex{};
        tex.w = dst.width, tex.h = dst.height, tex.format = format;
        tex.renderable = tex.host_readable = true;
        tex.blit_dst = format->caps & PL_FMT_CAP_BLITTABLE;
        tex.storable = format->caps & PL_FMT_CAP_STORABLE;
        if (!pl_tex_recreate(device, &m_out, &tex))
            xvsig::fail("no memory on the GPU");
        target.num_planes = 1;
        target.planes[0].texture = m_out;
        target.planes[0].components = 4;
        for (int c = 0; c < 4; ++c)
            target.planes[0].component_mapping[c] = out.map[c];
        target.repr = reprOf(dst);
        target.repr.bits = {out.bytes * 8, out.isFloat ? 32 : out.bits, 0};
        target.color = number("shader_colors", 0) != 0 ? image.color : colorOf(dst);
        target.crop = {0, 0, float(dst.width), float(dst.height)};
        if (!pl_render_image(m_renderer, &image, &target, &m_params))
            xvsig::fail("the GPU could not render: " + gpu.message);
        pl_tex_transfer_params download{};
        download.tex = m_out;
        download.row_pitch = size_t(dst.stride[0]);
        download.ptr = dst.data[0];
        if (!pl_tex_download(device, &download))
            xvsig::fail("the result cannot be copied from the GPU: " + gpu.message);
        commit();
    }

private:
    pl_renderer m_renderer = nullptr;
    pl_render_params m_params{};
    pl_color_map_params m_colorMap{};
    pl_deband_params m_deband{};
    std::vector<const pl_hook *> m_hooks;
    pl_tex m_in[3] = {}, m_out = nullptr;
};

int32_t available()
{
    return Gpu::instance().vulkan != nullptr;
}

const std::vector<int32_t> formats = {XVSIG_PIX_RGBA16, XVSIG_PIX_RGBA, XVSIG_PIX_BGRA, XVSIG_PIX_RGBAF32};
const std::vector<int32_t> yuv = {XVSIG_PIX_I444P16, XVSIG_PIX_I420, XVSIG_PIX_I420P10, XVSIG_PIX_NV12, XVSIG_PIX_P010};
std::vector<int32_t> joined(std::vector<int32_t> a, const std::vector<int32_t> &b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}
const std::vector<int32_t> tonemapFormats = joined(formats, yuv);
#define SHADERS "shader= files for mpv, with ; between them. Included: FSR.glsl, NVScaler.glsl, NVSharpen.glsl, Anime4K_Upscale_CNN_x2_M.glsl, Anime4K_Restore_CNN_M.glsl and hdr-toys/"
const char params[] = "quality=high|default|fast (high)\nfilter= bilinear, bicubic, mitchell, spline36, lanczos, ewa_lanczossharp ... (ewa_lanczossharp)\n"
                      "curve=clip|st2094-40|st2094-10|bt2390|bt2446a|spline|reinhard|mobius|hable|gamma|linear (spline)\nexpand=0|1 (0) SDR to HDR with brighter highlights\n" SHADERS "\nshader_colors=0|1 (0) 1: the shaders convert the colours, as those of HDR Toys do";
const int all = XVSIG_OP_RESIZES | XVSIG_OP_COLORS;
using xvsig::videoOp;

} // namespace

#define TEXT_OF(x) #x
#define VERSION_TEXT(major, minor) TEXT_OF(major) "." TEXT_OF(minor)

XVSIG_PLUGIN("libplacebo", VERSION_TEXT(PL_MAJOR_VER, PL_API_VER), "LGPL-2.1-or-later", "The renderer of mpv, on the GPU",
             {videoOp<Render>("tonemap", 70, params, tonemapFormats, all), videoOp<Render>("convert", 50, params, formats, all), videoOp<Render>("resize", 55, params, formats, all),
              videoOp<Render>("deband", 60, "strength=0..1 (0.5)\niterations=1..16 (2)\ngrain=0..32 (0)\nquality=high|default|fast (high)", formats),
              videoOp<Render>("upscale", 20, params, yuv, XVSIG_OP_RESIZES), videoOp<Render>("effect", 20, SHADERS "\nquality=high|default|fast (high)", yuv, XVSIG_OP_RESIZES)},
             available)
