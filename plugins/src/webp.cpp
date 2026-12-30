#include <XvSignal/XvSigPlugin.hpp>

#include <cstring>

#include <webp/decode.h>
#include <webp/encode.h>
#include <webp/sharpyuv/sharpyuv.h>
#include <webp/sharpyuv/sharpyuv_csp.h>

// RGB to 4:2:0 without dark or bright seams at coloured edges
class Convert : public xvsig::Instance {
    void start() override
    {
        const XvSigFrame &src = task().src, &dst = task().dst;
        if (src.width != dst.width || src.height != dst.height)
            throw std::invalid_argument("sharpyuv cannot change the size");
        if (src.color.primaries != dst.color.primaries || src.color.transfer != dst.color.transfer)
            throw std::invalid_argument("sharpyuv cannot change the colour space");
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        const int bits = dst.format == XVSIG_PIX_I420 ? 8 : dst.format == XVSIG_PIX_I420P10 ? 10 : 12;
        const bool deep = src->format == XVSIG_PIX_RGBA16;
        const SharpYuvColorSpace space = {dst.color.matrix == XVSIG_MATRIX_BT2020 ? 0.2627f : dst.color.matrix == XVSIG_MATRIX_BT709 ? 0.2126f : 0.299f, dst.color.matrix == XVSIG_MATRIX_BT2020 ? 0.0593f : dst.color.matrix == XVSIG_MATRIX_BT709 ? 0.0722f : 0.114f, bits, dst.color.range == XVSIG_RANGE_FULL ? kSharpYuvRangeFull : kSharpYuvRangeLimited};
        SharpYuvConversionMatrix matrix;
        SharpYuvComputeConversionMatrix(&space, &matrix);
        const auto *rgb = static_cast<const uint8_t *>(src->data[0]);
        const int unit = deep ? 2 : 1, step = deep ? 8 : src->format == XVSIG_PIX_RGB24 ? 3 : 4;
        if (!SharpYuvConvert(rgb, rgb + unit, rgb + 2 * unit, step, int(src->stride[0]), deep ? 16 : 8, dst.data[0], int(dst.stride[0]), dst.data[1], int(dst.stride[1]), dst.data[2], int(dst.stride[2]), bits, src->width, src->height, &matrix))
            xvsig::fail("sharpyuv could not convert the picture");
        commit();
    }
};

class Decode : public xvsig::Instance {
    void decode(const void *data, size_t size) override
    {
        WebPBitstreamFeatures info;
        if (WebPGetFeatures(static_cast<const uint8_t *>(data), size, &info) != VP8_STATUS_OK)
            xvsig::fail("not a WebP file");
        XvSigFrame frame{};
        frame.width = info.width, frame.height = info.height;
        frame.format = info.has_alpha ? XVSIG_PIX_RGBA : XVSIG_PIX_RGB24;
        frame.color.transfer = XVSIG_TRANSFER_SRGB, frame.color.primaries = XVSIG_PRIMARIES_BT709;
        frame = begin(frame);
        const size_t room = size_t(frame.stride[0]) * size_t(frame.height);
        auto *out = static_cast<uint8_t *>(frame.data[0]);
        if (!(info.has_alpha ? WebPDecodeRGBAInto : WebPDecodeRGBInto)(static_cast<const uint8_t *>(data), size, out, room, int(frame.stride[0])))
            xvsig::fail("the WebP file is damaged");
        commit();
    }
};

class Encode : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        WebPConfig config;
        WebPPicture picture;
        if (!WebPConfigPreset(&config, WEBP_PRESET_DEFAULT, float(number("quality", 85))) || !WebPPictureInit(&picture))
            xvsig::fail("libwebp has another version than its headers");
        config.lossless = number("lossless", 0) != 0;
        config.use_sharp_yuv = number("sharp", 0) != 0;
        picture.use_argb = config.lossless || config.use_sharp_yuv;
        picture.width = src->width, picture.height = src->height;
        const auto *data = static_cast<const uint8_t *>(src->data[0]);
        picture.custom_ptr = this;
        picture.writer = [](const uint8_t *bytes, size_t size, const WebPPicture *p) {
            static_cast<Encode *>(p->custom_ptr)->bytes(bytes, size);
            return 1;
        };
        const bool ok = (src->format == XVSIG_PIX_RGBA ? WebPPictureImportRGBA : WebPPictureImportRGB)(&picture, data, int(src->stride[0])) && WebPEncode(&config, &picture);
        WebPPictureFree(&picture);
        if (!ok)
            xvsig::fail("libwebp error " + std::to_string(int(picture.error_code)));
    }
};

XVSIG_PLUGIN("webp", "1.6.0", "BSD-3-Clause", "libwebp: WebP files, and sharp conversion of RGB to 4:2:0",
             {xvsig::videoOp<Convert>("convert", 0, "", {XVSIG_PIX_RGB24, XVSIG_PIX_RGBA, XVSIG_PIX_RGBA16, XVSIG_PIX_I420, XVSIG_PIX_I420P10, XVSIG_PIX_I420P12}, XVSIG_OP_COLORS),
              xvsig::decodeOp<Decode>(70), xvsig::encodeOp<Encode>(70, "type=webp\nquality=0..100 (85)\nlossless=0|1 (0)\nsharp=0|1 (0) better coloured edges", {XVSIG_PIX_RGB24, XVSIG_PIX_RGBA})})
