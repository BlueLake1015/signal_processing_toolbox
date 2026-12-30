#include <XvSignal/XvSigPlugin.hpp>

#include <OpenImageIO/filesystem.h>
#include <OpenImageIO/imagebuf.h>
#include <OpenImageIO/imagebufalgo.h>
#include <OpenImageIO/imageio.h>

#include <cstring>

using namespace OIIO;

static TypeDesc typeOf(int32_t format)
{
    return format == XVSIG_PIX_RGBAF32 ? TypeDesc::FLOAT : format == XVSIG_PIX_RGBAF16 ? TypeDesc::HALF : format == XVSIG_PIX_RGBA16 ? TypeDesc::UINT16 : TypeDesc::UINT8;
}
static int channelsOf(int32_t format)
{
    return format == XVSIG_PIX_GRAY8 ? 1 : format == XVSIG_PIX_RGB24 ? 3 : 4;
}

class Filter : public xvsig::Instance {
    static ImageBuf wrap(const XvSigFrame &f)
    {
        const ImageSpec spec(f.width, f.height, channelsOf(f.format), typeOf(f.format));
        return ImageBuf(spec, f.data[0], AutoStride, f.stride[0]);
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        const ImageBuf in = wrap(*src);
        ImageBuf out = wrap(dst);
        const std::string op = operation();
        const float strength = float(number("strength", 0.5));
        const int threads = int(number("threads", 0));
        const ROI roi(0, dst.width, 0, dst.height, 0, 1, 0, channelsOf(dst.format));
        bool ok;
        if (op == "resize")
            ok = ImageBufAlgo::resize(out, in, {{"filtername", text("filter", "")}}, roi, threads);
        else if (op == "sharpen")
            ok = ImageBufAlgo::unsharp_mask(out, in, "gaussian", float(number("radius", 1)) * 3, strength * 2, 0, roi, threads);
        else if (op == "blur")
            ok = ImageBufAlgo::convolve(out, in, ImageBufAlgo::make_kernel("gaussian", 1 + strength * 15, 1 + strength * 15), true, roi, threads);
        else
            ok = ImageBufAlgo::median_filter(out, in, strength > 0.5f ? 5 : 3, 0, roi, threads);
        if (!ok)
            xvsig::fail(out.geterror());
        commit();
    }
};

class Decode : public xvsig::Instance {
    void decode(const void *data, size_t size) override
    {
        Filesystem::IOMemReader memory(data, size);
        // The name only helps to find the type; the content decides
        const std::unique_ptr<ImageInput> file = ImageInput::open("memory", nullptr, &memory);
        if (!file)
            xvsig::fail(geterror());
        const ImageSpec &spec = file->spec();
        const bool real = spec.format.is_floating_point();
        XvSigFrame frame{};
        frame.width = spec.width, frame.height = spec.height;
        frame.format = real ? XVSIG_PIX_RGBAF32 : spec.format.size() > 1 ? XVSIG_PIX_RGBA16 : spec.nchannels == 1 ? XVSIG_PIX_GRAY8 : spec.nchannels == 3 ? XVSIG_PIX_RGB24 : XVSIG_PIX_RGBA;
        frame.color.transfer = real ? XVSIG_TRANSFER_LINEAR : XVSIG_TRANSFER_SRGB;
        frame.color.primaries = XVSIG_PRIMARIES_BT709;
        frame = begin(frame);
        const int channels = channelsOf(frame.format), available = std::min(spec.nchannels, channels);
        const TypeDesc type = typeOf(frame.format);
        const stride_t pixel = stride_t(type.size()) * channels;
        if (!file->read_image(0, 0, 0, available, type, frame.data[0], pixel, frame.stride[0]))
            xvsig::fail(file->geterror());
        for (int y = 0; y < frame.height && available < channels; ++y) { // gray, or no alpha
            auto *row = static_cast<uint8_t *>(frame.data[0]) + y * frame.stride[0];
            const size_t unit = type.size();
            const float one = 1;
            const uint16_t full = 0xFFFF;
            for (int x = 0; x < frame.width; ++x, row += pixel) {
                for (int c = available; c < 3; ++c)
                    std::memcpy(row + size_t(c) * unit, row, unit);
                if (available != 4)
                    std::memcpy(row + 3 * unit, available == 2 ? static_cast<const void *>(row + unit) : unit == 4 ? static_cast<const void *>(&one) : &full, unit);
            }
        }
        commit();
    }
};

class Encode : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        const std::string type = task().type;
        const std::unique_ptr<ImageOutput> file = ImageOutput::create("picture." + type);
        if (!file)
            xvsig::fail(geterror());
        std::vector<unsigned char> memory;
        Filesystem::IOVecOutput proxy(memory);
        const bool alpha = type != "jpg" && type != "hdr";
        ImageSpec spec(src->width, src->height, channelsOf(src->format) == 4 && !alpha ? 3 : channelsOf(src->format), type == "jpg" ? TypeDesc::UINT8 : type == "exr" ? TypeDesc(TypeDesc::HALF) : type == "hdr" ? TypeDesc(TypeDesc::FLOAT) : typeOf(src->format));
        if (has("quality"))
            spec.attribute("CompressionQuality", int(number("quality", 90)));
        if (has("compression"))
            spec.attribute("compression", text("compression"));
        if (!file->supports("ioproxy") || !file->set_ioproxy(&proxy))
            xvsig::fail(type + " cannot be written to memory");
        if (!file->open("picture." + type, spec) || !file->write_image(typeOf(src->format), src->data[0], stride_t(typeOf(src->format).size()) * channelsOf(src->format), src->stride[0]) || !file->close())
            xvsig::fail(file->geterror());
        bytes(memory.data(), memory.size());
    }
};

using xvsig::videoOp;
static const std::vector<int32_t> formats = {XVSIG_PIX_RGBA, XVSIG_PIX_RGB24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF16, XVSIG_PIX_RGBAF32};
XVSIG_PLUGIN("openimageio", OIIO_VERSION_STRING, "Apache-2.0", "Image files and processing for visual effects: EXR, TIFF, PNG, JPEG, WebP, HDR and more",
             {videoOp<Filter>("resize", 35, "filter=box|triangle|gaussian|catmull-rom|blackman-harris|lanczos3|mitchell|cubic|bspline (blackman-harris or lanczos3)\nthreads=0..64 (0)", formats, XVSIG_OP_RESIZES),
              videoOp<Filter>("sharpen", 25, "strength=0..1 (0.5)\nradius=0.3..10 (1)\nthreads=0..64 (0)", formats), videoOp<Filter>("blur", 25, "strength=0..1 (0.5)\nthreads=0..64 (0)", formats),
              videoOp<Filter>("denoise", 10, "strength=0..1 (0.5) median filter\nthreads=0..64 (0)", formats), xvsig::decodeOp<Decode>(50),
              xvsig::encodeOp<Encode>(60, "type=png|jpg|tif|exr|webp|hdr|dpx|bmp\nquality=1..100 (90)\ncompression= such as zip, dwaa, lzw", formats)})
