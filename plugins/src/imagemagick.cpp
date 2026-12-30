#include <XvSignal/XvSigPlugin.hpp>

#include <MagickWand/MagickWand.h>

#include <cstring>

struct DestroyWand {
    void operator()(MagickWand *w) const { DestroyMagickWand(w); }
};
using Wand = std::unique_ptr<MagickWand, DestroyWand>;

static int32_t available()
{
    MagickWandGenesis();
    return IsMagickWandInstantiated() == MagickTrue;
}

static void check(MagickWand *wand, MagickBooleanType ok)
{
    if (ok == MagickTrue)
        return;
    ExceptionType severity;
    char *text = MagickGetException(wand, &severity);
    const std::string message = text && *text ? text : "ImageMagick failed";
    MagickRelinquishMemory(text);
    xvsig::fail(message);
}

static StorageType storage(int32_t format)
{
    return format == XVSIG_PIX_RGBAF32 ? FloatPixel : format == XVSIG_PIX_RGBA16 ? ShortPixel : CharPixel;
}

static Wand wrap(const XvSigFrame &f)
{
    const size_t row = size_t(f.width) * 4 * (f.format == XVSIG_PIX_RGBAF32 ? 4 : f.format == XVSIG_PIX_RGBA16 ? 2 : 1);
    std::vector<uint8_t> packed(row * size_t(f.height));
    for (int y = 0; y < f.height; ++y)
        std::memcpy(packed.data() + size_t(y) * row, static_cast<const uint8_t *>(f.data[0]) + y * f.stride[0], row);
    Wand wand(NewMagickWand());
    check(wand.get(), MagickConstituteImage(wand.get(), size_t(f.width), size_t(f.height), "RGBA", storage(f.format), packed.data()));
    return wand;
}

static void unwrap(MagickWand *wand, const XvSigFrame &f)
{
    const size_t row = size_t(f.width) * 4 * (f.format == XVSIG_PIX_RGBAF32 ? 4 : f.format == XVSIG_PIX_RGBA16 ? 2 : 1);
    for (int y = 0; y < f.height; ++y) {
        std::vector<uint8_t> line(row);
        check(wand, MagickExportImagePixels(wand, 0, y, size_t(f.width), 1, "RGBA", storage(f.format), line.data()));
        std::memcpy(static_cast<uint8_t *>(f.data[0]) + y * f.stride[0], line.data(), row);
    }
}

class Filter : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const Wand owner = wrap(*src);
        MagickWand *w = owner.get();
        const std::string op = operation();
        const double strength = number("strength", 0.5);
        if (op == "resize") {
            const ssize_t filter = ParseCommandOption(MagickFilterOptions, MagickFalse, text("filter", "Undefined").c_str());
            if (filter < 0)
                throw std::invalid_argument("filter=" + text("filter") + " is unknown; see: magick -list filter");
            check(w, MagickResizeImage(w, size_t(task().dst.width), size_t(task().dst.height), FilterType(filter)));
        } else if (op == "sharpen") {
            check(w, choice<bool>("method", "unsharp", {{"unsharp", false}, {"adaptive", true}}) ? MagickAdaptiveSharpenImage(w, 0, 0.3 + strength * 3) : MagickUnsharpMaskImage(w, 0, number("radius", 1), strength * 2, 0));
        } else if (op == "blur") {
            check(w, MagickGaussianBlurImage(w, 0, 0.3 + 5 * strength));
        } else if (op == "denoise") {
            const int method = choice<int>("method", "wavelet", {{"wavelet", 0}, {"selective", 1}, {"kuwahara", 2}, {"despeckle", 3}});
            check(w, method == 0 ? MagickWaveletDenoiseImage(w, QuantumRange * strength * 0.12, 0) : method == 1 ? MagickSelectiveBlurImage(w, 0, 2, QuantumRange * (0.02 + strength * 0.15)) : method == 2 ? MagickKuwaharaImage(w, 2, 1) : MagickDespeckleImage(w));
        } else {
            switch (choice<int>("name", "vignette", {{"vignette", 0}, {"charcoal", 1}, {"oil", 2}, {"sepia", 3}, {"sketch", 4}, {"emboss", 5}, {"edge", 6}, {"swirl", 7}, {"solarize", 8}, {"normalize", 9}, {"autolevel", 10}, {"clahe", 11}, {"motionblur", 12}})) {
            case 0: check(w, MagickVignetteImage(w, 0, 1 + strength * 40, 0, 0)); break;
            case 1: check(w, MagickCharcoalImage(w, 0, 0.5 + strength * 2)); break;
            case 2: check(w, MagickOilPaintImage(w, 1 + strength * 5, 1)); break;
            case 3: check(w, MagickSepiaToneImage(w, QuantumRange * (0.6 + strength * 0.35))); break;
            case 4: check(w, MagickSketchImage(w, 0, 1 + strength * 5, 45)); break;
            case 5: check(w, MagickEmbossImage(w, 0, 0.5 + strength * 2)); break;
            case 6: check(w, MagickEdgeImage(w, 1 + strength * 3)); break;
            case 7: check(w, MagickSwirlImage(w, strength * 360, BilinearInterpolatePixel)); break;
            case 8: check(w, MagickSolarizeImage(w, QuantumRange * strength)); break;
            case 9: check(w, MagickNormalizeImage(w)); break;
            case 10: check(w, MagickAutoLevelImage(w)); break;
            case 11: check(w, MagickCLAHEImage(w, size_t(src->width / 8), size_t(src->height / 8), 128, 1 + strength * 4)); break;
            default: check(w, MagickMotionBlurImage(w, 0, 1 + strength * 10, number("angle", 0)));
            }
        }
        XvSigFrame made{};
        made.width = int(MagickGetImageWidth(w)), made.height = int(MagickGetImageHeight(w));
        const XvSigFrame dst = begin(made);
        unwrap(w, dst);
        commit();
    }
};

class Decode : public xvsig::Instance {
    void decode(const void *data, size_t size) override
    {
        const Wand wand(NewMagickWand());
        check(wand.get(), MagickReadImageBlob(wand.get(), data, size));
        MagickResetIterator(wand.get());
        MagickNextImage(wand.get());
        XvSigFrame frame{};
        frame.width = int(MagickGetImageWidth(wand.get())), frame.height = int(MagickGetImageHeight(wand.get()));
        frame.format = MagickGetImageDepth(wand.get()) > 8 ? XVSIG_PIX_RGBA16 : XVSIG_PIX_RGBA;
        frame.color.transfer = XVSIG_TRANSFER_SRGB, frame.color.primaries = XVSIG_PRIMARIES_BT709;
        frame = begin(frame);
        unwrap(wand.get(), frame);
        commit();
    }
};

class Encode : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        const Wand wand = wrap(*src);
        check(wand.get(), MagickSetImageFormat(wand.get(), task().type));
        check(wand.get(), MagickSetImageCompressionQuality(wand.get(), size_t(number("quality", 90))));
        size_t size = 0;
        unsigned char *data = MagickGetImageBlob(wand.get(), &size);
        if (!data)
            check(wand.get(), MagickFalse);
        bytes(data, size);
        MagickRelinquishMemory(data);
    }
};

using xvsig::videoOp;
static const std::vector<int32_t> formats = {XVSIG_PIX_RGBA, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32};
XVSIG_PLUGIN("imagemagick", MagickLibVersionText, "ImageMagick", "Images in every format, with many effects",
             {videoOp<Filter>("resize", 10, "filter= a name of magick -list filter, such as Lanczos, Mitchell, RobidouxSharp", formats, XVSIG_OP_RESIZES),
              videoOp<Filter>("sharpen", 10, "strength=0..1 (0.5)\nradius=0.3..10 (1)\nmethod=unsharp|adaptive (unsharp)", formats), videoOp<Filter>("blur", 10, "strength=0..1 (0.5)", formats),
              videoOp<Filter>("denoise", 20, "strength=0..1 (0.5)\nmethod=wavelet|selective|kuwahara|despeckle (wavelet)", formats),
              videoOp<Filter>("effect", 30, "name=vignette|charcoal|oil|sepia|sketch|emboss|edge|swirl|solarize|normalize|autolevel|clahe|motionblur (vignette)\nstrength=0..1 (0.5)\nangle= degrees (0)", formats),
              xvsig::decodeOp<Decode>(20), xvsig::encodeOp<Encode>(20, "type=png|jpg|gif|bmp|tif|webp|tga|ppm|psd|ico\nquality=1..100 (90)", formats)},
             available)
