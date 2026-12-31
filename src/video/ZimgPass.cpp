#include "ZimgPass.h"

#include <hwy/targets.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace xvsig {

static int roundUp(int value, int shift)
{
    return (value + (1 << shift) - 1) >> shift << shift;
}

static double support(int filter, double a)
{
    switch (filter) {
    case XVSIG_FILTER_POINT:
    case XVSIG_FILTER_BILINEAR:
        return 1;
    case XVSIG_FILTER_BICUBIC:
    case XVSIG_FILTER_SPLINE16:
        return 2;
    case XVSIG_FILTER_SPLINE64:
        return 4;
    case XVSIG_FILTER_LANCZOS:
        return std::isnan(a) ? 3 : a;
    default:
        return 3;
    }
}

void ZimgPass::configure(const Side &src, const Side &dst, const Settings &settings)
{
    m_graphs.clear();
    m_src = src;
    m_dst = dst;
    m_settings = settings;
    m_srcWidth = roundUp(src.width, src.format->subW);
    m_srcHeight = roundUp(src.height, src.format->subH);
    m_dstWidth = roundUp(dst.width, dst.format->subW);
    m_dstHeight = roundUp(dst.height, dst.format->subH);
    m_scaleX = settings.cropWidth != dst.width || settings.cropX != 0;
    m_scaleY = settings.cropHeight != dst.height || settings.cropY != 0;

    // If every row only depends on the same row of the source, strips are pictures of their own
    const bool gray = src.format->family == Family::Gray || dst.format->family == Family::Gray;
    const bool sameChroma = src.format->subH == dst.format->subH
        && (src.format->subH == 0 || src.color.chroma_location == dst.color.chroma_location);
    m_rowByRow = !m_scaleY && (sameChroma || gray);

    // Otherwise a strip is a cutout of the scaled picture. A filter that blurs even without scaling
    // would then be applied vertically although nothing changes in that direction.
    const bool blurs = settings.filter == XVSIG_FILTER_BICUBIC && settings.filterA != 0;
    m_canSplit = settings.dither != XVSIG_DITHER_ERROR_DIFFUSION && (m_rowByRow || m_scaleY || !m_scaleX || !blurs);
    m_margin = m_rowByRow ? 0 : roundUp(int(std::ceil(support(settings.chromaFilter, NAN) * 2)) + 2, 1);
}

static zimg_image_format describe(const ZimgPass::Side &side)
{
    zimg_image_format f;
    zimg_image_format_default(&f, ZIMG_API_VERSION);
    const FormatInfo &format = *side.format;
    switch (format.sample) {
    case Sample::U8:
        f.pixel_type = ZIMG_PIXEL_BYTE;
        break;
    case Sample::U16:
        f.pixel_type = ZIMG_PIXEL_WORD;
        break;
    case Sample::F16:
        f.pixel_type = ZIMG_PIXEL_HALF;
        break;
    case Sample::F32:
        f.pixel_type = ZIMG_PIXEL_FLOAT;
        break;
    }
    f.depth = unsigned(format.depth);
    f.subsample_w = unsigned(format.subW);
    f.subsample_h = unsigned(format.subH);
    f.color_family = format.family == Family::Gray ? ZIMG_COLOR_GREY : format.family == Family::Rgb ? ZIMG_COLOR_RGB : ZIMG_COLOR_YUV;
    f.matrix_coefficients = zimg_matrix_coefficients_e(side.color.matrix);
    f.transfer_characteristics = zimg_transfer_characteristics_e(side.color.transfer);
    f.color_primaries = zimg_color_primaries_e(side.color.primaries);
    f.pixel_range = side.color.range == XVSIG_RANGE_FULL ? ZIMG_RANGE_FULL : ZIMG_RANGE_LIMITED;
    f.chroma_location = zimg_chroma_location_e(side.color.chroma_location - 1);
    f.alpha = side.alpha ? ZIMG_ALPHA_STRAIGHT : ZIMG_ALPHA_NONE;
    return f;
}

const ZimgPass::Graph &ZimgPass::graph(int dstRows, int srcRows, double activeTop, double activeHeight)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_graphs.find({dstRows, srcRows, activeTop, activeHeight});
        if (it != m_graphs.end())
            return *it->second;
    }
    zimg_image_format src = describe(m_src), dst = describe(m_dst);
    src.width = unsigned(m_srcWidth);
    src.height = unsigned(srcRows);
    dst.width = unsigned(m_dstWidth);
    dst.height = unsigned(dstRows);
    // The destination may be a pixel wider than asked for: so is the part of the source, then
    const double width = m_settings.cropWidth * m_dstWidth / m_dst.width;
    if (m_scaleX || width != m_srcWidth) {
        src.active_region.left = m_settings.cropX;
        src.active_region.width = width;
    }
    if (activeTop != 0 || activeHeight != srcRows) {
        src.active_region.top = activeTop;
        src.active_region.height = activeHeight;
    }

    zimg_graph_builder_params params;
    zimg_graph_builder_params_default(&params, ZIMG_API_VERSION);
    params.resample_filter = scales() ? zimg_resample_filter_e(m_settings.filter) : ZIMG_RESIZE_POINT;
    params.filter_param_a = m_settings.filterA;
    params.filter_param_b = m_settings.filterB;
    params.resample_filter_uv = zimg_resample_filter_e(m_settings.chromaFilter);
    if (m_settings.chromaFilter == XVSIG_FILTER_BICUBIC) {
        params.filter_param_a_uv = 0;
        params.filter_param_b_uv = 0.5;
    }
    params.dither_type = zimg_dither_type_e(m_settings.dither);
    params.nominal_peak_luminance = m_settings.sdrWhite;
    // Tables instead of exact powers: ten times as fast, and off by less than 0.05% of the light. zimg would
    // leave out the display curve of HLG with them.
    params.allow_approximate_gamma = m_src.color.transfer != XVSIG_TRANSFER_HLG && m_dst.color.transfer != XVSIG_TRANSFER_HLG;
#if HWY_ARCH_X86
    // That is only true for the version for AVX2. zimg would use others that are off by up to 0.5%: tables for
    // SSE2, also if gathering is slow, as with Zen 2, and short polynomials for AVX-512.
    if (m_src.color.transfer != m_dst.color.transfer || m_src.color.primaries != m_dst.color.primaries) {
        if (hwy::SupportedTargets() & HWY_AVX2)
            params.cpu_type = ZIMG_CPU_X86_AVX2;
        else
            params.allow_approximate_gamma = 0;
    }
#endif

    auto result = std::make_unique<Graph>();
    result->graph.reset(zimg_filter_graph_build(&src, &dst, &params));
    if (!result->graph || zimg_filter_graph_get_tmp_size(result->graph.get(), &result->memory)
        || zimg_filter_graph_get_input_buffering(result->graph.get(), &result->inputLines)
        || zimg_filter_graph_get_output_buffering(result->graph.get(), &result->outputLines)) {
        char message[200] = "";
        zimg_get_last_error(message, sizeof(message));
        throw std::runtime_error(std::string("zimg: ") + message);
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    return *m_graphs.emplace(std::make_tuple(dstRows, srcRows, activeTop, activeHeight), std::move(result)).first->second;
}

// zimg can use the memory directly if it has separate planes and is aligned
static bool isDirect(const View &view, int width, int height, bool alpha)
{
    if (view.format->layout != Layout::Planar || view.width != width || view.height != height || alpha != view.alpha)
        return false;
    for (int p = 0; p < 4; ++p) {
        if ((reinterpret_cast<uintptr_t>(view.data[p]) | uintptr_t(view.stride[p])) & 31)
            return false;
    }
    return true;
}

namespace {
struct Rows {
    RowAccess *access;
    int first;
};
}

static int readRows(void *user, unsigned i, unsigned left, unsigned right)
{
    const Rows &rows = *static_cast<Rows *>(user);
    rows.access->read(rows.first + int(i), i, left, right);
    return 0;
}

static int writeRows(void *user, unsigned i, unsigned left, unsigned right)
{
    const Rows &rows = *static_cast<Rows *>(user);
    rows.access->write(rows.first + int(i), i, left, right);
    return 0;
}

template <class Buffer>
static void setPlanes(Buffer &buffer, const View *direct, RowAccess &access, int row)
{
    for (int p = 0; p < 4; ++p) {
        auto &plane = buffer.plane[p];
        if (direct) {
            plane.data = direct->data[p] ? direct->row(p, row >> direct->chromaShift(p)) : nullptr;
            plane.stride = direct->stride[p];
            plane.mask = ZIMG_BUFFER_MAX;
        } else {
            plane.data = access.plane(p);
            plane.stride = access.stride(p);
            plane.mask = access.mask(p);
        }
    }
}

void ZimgPass::run(int y0, int y1, const View &src, const View &dst, ZimgScratch &scratch)
{
    if (y1 == m_dst.height)
        y1 = m_dstHeight;
    // The rows of the source that this strip can see, and those that it shows
    int first = y0, rows = y1 - y0;
    double top = 0, height = rows;
    if (!m_rowByRow) {
        const double scale = m_settings.cropHeight / m_dst.height;
        first = src.top;
        rows = roundUp(src.top + src.rows, m_src.format->subH) - first;
        top = m_settings.cropY + y0 * scale - first;
        height = (y1 - y0) * scale;
    }
    const Graph &g = graph(y1 - y0, rows, top, height);

    zimg_image_buffer_const input = {ZIMG_API_VERSION, {}};
    zimg_image_buffer output = {ZIMG_API_VERSION, {}};
    const bool directIn = isDirect(src, m_srcWidth, m_srcHeight, m_src.alpha);
    const bool directOut = isDirect(dst, m_dstWidth, m_dstHeight, m_dst.alpha);
    const auto lines = [](unsigned needed, int all) {
        const unsigned mask = zimg_select_buffer_mask(needed);
        int count = mask == ZIMG_BUFFER_MAX ? all : int(mask) + 1;
        int power = 1;
        while (power < count)
            power *= 2;
        return power;
    };
    Rows inRows{&scratch.input, first}, outRows{&scratch.output, y0};
    if (!directIn)
        scratch.input.prepare(src, m_srcWidth, m_srcHeight, lines(g.inputLines, rows), m_src.alpha);
    if (!directOut)
        scratch.output.prepare(dst, m_dstWidth, m_dstHeight, lines(g.outputLines, y1 - y0), m_dst.alpha);
    setPlanes(input, directIn ? &src : nullptr, scratch.input, first);
    setPlanes(output, directOut ? &dst : nullptr, scratch.output, y0);
    if (zimg_filter_graph_process(g.graph.get(), &input, &output, scratch.memory.reserve(g.memory), directIn ? nullptr : readRows, &inRows,
                                  directOut ? nullptr : writeRows, &outRows))
        throw std::runtime_error("zimg could not convert the picture");
}

} // namespace xvsig
