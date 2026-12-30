#include <XvSignal/XvSigPlugin.hpp>

#include <vips/vips.h>

#include <cstring>

struct Unref {
    void operator()(VipsImage *i) const { g_object_unref(i); }
};
using Image = std::unique_ptr<VipsImage, Unref>;

[[noreturn]] static void failed()
{
    const std::string message = vips_error_buffer();
    vips_error_clear();
    xvsig::fail(message.empty() ? "libvips failed" : message);
}

static int32_t available()
{
    return VIPS_INIT("xvsignal") == 0;
}

static Image wrap(const XvSigFrame &f)
{
    const bool deep = f.format == XVSIG_PIX_RGBA16;
    const int bands = f.format == XVSIG_PIX_GRAY8 ? 1 : f.format == XVSIG_PIX_RGB24 ? 3 : 4;
    const size_t row = size_t(f.width * bands * (deep ? 2 : 1));
    std::vector<uint8_t> packed(row * size_t(f.height));
    for (int y = 0; y < f.height; ++y)
        std::memcpy(packed.data() + size_t(y) * row, static_cast<const uint8_t *>(f.data[0]) + y * f.stride[0], row);
    Image image(vips_image_new_from_memory_copy(packed.data(), packed.size(), f.width, f.height, bands, deep ? VIPS_FORMAT_USHORT : VIPS_FORMAT_UCHAR));
    if (!image)
        failed();
    VipsImage *tagged = nullptr;
    const VipsInterpretation meaning = bands == 1 ? VIPS_INTERPRETATION_B_W : deep ? VIPS_INTERPRETATION_RGB16 : VIPS_INTERPRETATION_sRGB;
    if (vips_copy(image.get(), &tagged, "interpretation", meaning, nullptr))
        failed();
    return Image(tagged);
}

class Filter : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const Image in = wrap(*src);
        const std::string op = operation();
        const double strength = number("strength", 0.5);
        VipsImage *result = nullptr;
        int error;
        if (op == "resize") {
            const auto kernel = choice<VipsKernel>("filter", "lanczos3", {{"nearest", VIPS_KERNEL_NEAREST}, {"linear", VIPS_KERNEL_LINEAR}, {"cubic", VIPS_KERNEL_CUBIC}, {"mitchell", VIPS_KERNEL_MITCHELL}, {"lanczos2", VIPS_KERNEL_LANCZOS2}, {"lanczos3", VIPS_KERNEL_LANCZOS3}});
            error = vips_resize(in.get(), &result, double(task().dst.width) / src->width, "vscale", double(task().dst.height) / src->height, "kernel", kernel, nullptr);
        } else if (op == "sharpen") {
            error = vips_sharpen(in.get(), &result, "sigma", number("radius", 1), "m2", strength * 6, nullptr);
        } else if (op == "blur") {
            error = vips_gaussblur(in.get(), &result, 0.3 + 5 * strength, nullptr);
        } else {
            error = vips_median(in.get(), &result, strength > 0.5 ? 5 : 3, nullptr);
        }
        if (error)
            failed();
        Image out(result);
        const VipsBandFormat format = src->format == XVSIG_PIX_RGBA16 ? VIPS_FORMAT_USHORT : VIPS_FORMAT_UCHAR;
        if (vips_image_get_format(out.get()) != format) {
            VipsImage *cast = nullptr;
            if (vips_cast(out.get(), &cast, format, nullptr))
                failed();
            out.reset(cast);
        }
        size_t size = 0;
        const std::unique_ptr<void, void (*)(void *)> memory(vips_image_write_to_memory(out.get(), &size), g_free);
        if (!memory)
            failed();
        XvSigFrame made{}; // rounding can make it a pixel larger or smaller
        made.width = vips_image_get_width(out.get()), made.height = vips_image_get_height(out.get());
        const XvSigFrame dst = begin(made);
        const size_t row = size / size_t(made.height);
        for (int y = 0; y < made.height; ++y)
            std::memcpy(static_cast<uint8_t *>(dst.data[0]) + y * dst.stride[0], static_cast<uint8_t *>(memory.get()) + size_t(y) * row, row);
        commit();
    }
};

class Decode : public xvsig::Instance {
    void decode(const void *data, size_t size) override
    {
        Image file(vips_image_new_from_buffer(data, size, "", nullptr));
        if (!file)
            failed();
        VipsImage *next = nullptr;
        const bool deep = vips_image_get_format(file.get()) == VIPS_FORMAT_USHORT;
        if (vips_colourspace(file.get(), &next, deep ? VIPS_INTERPRETATION_RGB16 : VIPS_INTERPRETATION_sRGB, nullptr))
            failed();
        file.reset(next);
        if (!vips_image_hasalpha(file.get())) {
            if (vips_addalpha(file.get(), &next, nullptr))
                failed();
            file.reset(next);
        }
        if (vips_cast(file.get(), &next, deep ? VIPS_FORMAT_USHORT : VIPS_FORMAT_UCHAR, nullptr))
            failed();
        file.reset(next);
        const std::unique_ptr<void, void (*)(void *)> memory(vips_image_write_to_memory(file.get(), &size), g_free);
        if (!memory)
            failed();
        XvSigFrame frame{};
        frame.width = vips_image_get_width(file.get()), frame.height = vips_image_get_height(file.get());
        frame.format = deep ? XVSIG_PIX_RGBA16 : XVSIG_PIX_RGBA;
        frame.color.transfer = XVSIG_TRANSFER_SRGB, frame.color.primaries = XVSIG_PRIMARIES_BT709;
        frame = begin(frame);
        const size_t row = size / size_t(frame.height);
        for (int y = 0; y < frame.height; ++y)
            std::memcpy(static_cast<uint8_t *>(frame.data[0]) + y * frame.stride[0], static_cast<uint8_t *>(memory.get()) + size_t(y) * row, row);
        commit();
    }
};

class Encode : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        const Image image = wrap(*src);
        const std::string type = task().type, suffix = "." + type + (type == "png" ? "" : "[Q=" + std::to_string(int(number("quality", 90))) + "]");
        void *data = nullptr;
        size_t size = 0;
        if (vips_image_write_to_buffer(image.get(), suffix.c_str(), &data, &size, nullptr))
            failed();
        const std::unique_ptr<void, void (*)(void *)> memory(data, g_free);
        bytes(data, size);
    }
};

using xvsig::videoOp;
static const std::vector<int32_t> formats = {XVSIG_PIX_RGBA, XVSIG_PIX_RGB24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16};
XVSIG_PLUGIN("vips", VIPS_VERSION, "LGPL-2.1-or-later", "libvips: fast processing of large images",
             {videoOp<Filter>("resize", 38, "filter=nearest|linear|cubic|mitchell|lanczos2|lanczos3 (lanczos3)", formats, XVSIG_OP_RESIZES), videoOp<Filter>("sharpen", 30, "strength=0..1 (0.5)\nradius=0.3..10 (1)", formats),
              videoOp<Filter>("blur", 35, "strength=0..1 (0.5)", formats), videoOp<Filter>("denoise", 8, "strength=0..1 (0.5) median filter", formats), xvsig::decodeOp<Decode>(40),
              xvsig::encodeOp<Encode>(40, "type=png|jpg|webp\nquality=1..100 (90)", formats)},
             available)
