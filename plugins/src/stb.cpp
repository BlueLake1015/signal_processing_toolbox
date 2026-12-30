#include <XvSignal/XvSigPlugin.hpp>

#include <cstring>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include <stb_image.h>
#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

class Resize : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        const stbir_pixel_layout layout = src->format == XVSIG_PIX_GRAY8 ? STBIR_1CHANNEL : src->format == XVSIG_PIX_RGB24 || src->format == XVSIG_PIX_BGR24 ? STBIR_RGB : STBIR_4CHANNEL;
        const stbir_datatype type = src->format == XVSIG_PIX_RGBA16 ? STBIR_TYPE_UINT16 : src->format == XVSIG_PIX_RGBAF32 ? STBIR_TYPE_FLOAT : STBIR_TYPE_UINT8;
        const stbir_filter filter = choice<stbir_filter>("filter", "default", {{"default", STBIR_FILTER_DEFAULT}, {"box", STBIR_FILTER_BOX}, {"triangle", STBIR_FILTER_TRIANGLE}, {"bspline", STBIR_FILTER_CUBICBSPLINE}, {"catmullrom", STBIR_FILTER_CATMULLROM}, {"mitchell", STBIR_FILTER_MITCHELL}, {"point", STBIR_FILTER_POINT_SAMPLE}});
        if (!stbir_resize(src->data[0], src->width, src->height, int(src->stride[0]), dst.data[0], dst.width, dst.height, int(dst.stride[0]), layout, type, STBIR_EDGE_CLAMP, filter))
            throw std::bad_alloc();
        commit();
    }
};

class Decode : public xvsig::Instance {
    void decode(const void *data, size_t size) override
    {
        const auto *file = static_cast<const stbi_uc *>(data);
        int w = 0, h = 0, n = 0;
        const bool hdr = stbi_is_hdr_from_memory(file, int(size)), deep = !hdr && stbi_is_16_bit_from_memory(file, int(size));
        if (!stbi_info_from_memory(file, int(size), &w, &h, &n) && !hdr)
            xvsig::fail(stbi_failure_reason());
        const bool alpha = n == 2 || n == 4 || hdr || deep;
        const int components = alpha ? 4 : 3;
        void *pixels = hdr ? static_cast<void *>(stbi_loadf_from_memory(file, int(size), &w, &h, &n, 4)) : deep ? static_cast<void *>(stbi_load_16_from_memory(file, int(size), &w, &h, &n, 4)) : stbi_load_from_memory(file, int(size), &w, &h, &n, components);
        if (!pixels)
            xvsig::fail(stbi_failure_reason());
        const std::unique_ptr<void, void (*)(void *)> owner(pixels, stbi_image_free);
        XvSigFrame frame{};
        frame.width = w, frame.height = h;
        frame.format = hdr ? XVSIG_PIX_RGBAF32 : deep ? XVSIG_PIX_RGBA16 : alpha ? XVSIG_PIX_RGBA : XVSIG_PIX_RGB24;
        frame.color.transfer = hdr ? XVSIG_TRANSFER_LINEAR : XVSIG_TRANSFER_SRGB;
        frame.color.primaries = XVSIG_PRIMARIES_BT709;
        frame = begin(frame);
        const size_t row = size_t(w) * size_t(components) * (hdr ? 4 : deep ? 2 : 1);
        for (int y = 0; y < h; ++y)
            std::memcpy(static_cast<uint8_t *>(frame.data[0]) + y * frame.stride[0], static_cast<uint8_t *>(pixels) + size_t(y) * row, row);
        commit();
    }
};

class Encode : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        const int n = src->format == XVSIG_PIX_GRAY8 ? 1 : src->format == XVSIG_PIX_RGB24 ? 3 : 4;
        std::vector<uint8_t> packed;
        for (int y = 0; y < src->height; ++y) {
            const auto *row = static_cast<const uint8_t *>(src->data[0]) + y * src->stride[0];
            packed.insert(packed.end(), row, row + src->width * n);
        }
        const auto write = [](void *self, void *data, int size) { static_cast<Encode *>(self)->bytes(data, size_t(size)); };
        const std::string type = task().type;
        const int ok = type == "png" ? stbi_write_png_to_func(write, this, src->width, src->height, n, packed.data(), src->width * n)
            : type == "jpg"          ? stbi_write_jpg_to_func(write, this, src->width, src->height, n, packed.data(), int(number("quality", 90)))
            : type == "bmp"          ? stbi_write_bmp_to_func(write, this, src->width, src->height, n, packed.data())
                                     : stbi_write_tga_to_func(write, this, src->width, src->height, n, packed.data());
        if (!ok)
            xvsig::fail("the picture could not be written");
    }
};

XVSIG_PLUGIN("stb", "2026-08", "MIT OR Unlicense", "Small image library: reads and writes PNG, JPEG, BMP, TGA, reads GIF, PSD, HDR, PNM",
             {xvsig::videoOp<Resize>("resize", 25, "filter=default|box|triangle|bspline|catmullrom|mitchell|point (default)", {XVSIG_PIX_RGBA, XVSIG_PIX_BGRA, XVSIG_PIX_RGB24, XVSIG_PIX_BGR24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32}, XVSIG_OP_RESIZES),
              xvsig::decodeOp<Decode>(60), xvsig::encodeOp<Encode>(30, "type=png|jpg|bmp|tga\nquality=1..100 (90) jpg", {XVSIG_PIX_RGB24, XVSIG_PIX_RGBA, XVSIG_PIX_GRAY8})})
