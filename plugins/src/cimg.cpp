#include <XvSignal/XvSigPlugin.hpp>

#define cimg_display 0
#define cimg_verbosity 0
#include <CImg.h>

#include <cstring>

class Filter : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        cimg_library::CImg<float> image(unsigned(src->width), unsigned(src->height), 1, 3);
        for (int c = 0; c < 3; ++c) {
            for (int y = 0; y < src->height; ++y) {
                const float *row = reinterpret_cast<const float *>(static_cast<const uint8_t *>(src->data[c]) + y * src->stride[c]);
                for (int x = 0; x < src->width; ++x)
                    image(unsigned(x), unsigned(y), 0, unsigned(c)) = row[x] * 255;
            }
        }
        const std::string op = operation();
        const float strength = float(number("strength", 0.5));
        try {
            if (op == "resize") {
                const int filter = choice<int>("filter", "lanczos", {{"nearest", 1}, {"average", 2}, {"linear", 3}, {"cubic", 5}, {"lanczos", 6}});
                image.resize(dst.width, dst.height, 1, 3, filter);
            } else if (op == "sharpen") {
                image.sharpen(strength * 200, choice<bool>("method", "diffusion", {{"diffusion", false}, {"shock", true}}));
            } else if (op == "blur") {
                image.blur(0.3f + 5 * strength);
            } else {
                switch (choice<int>("method", "patch", {{"patch", 0}, {"bilateral", 1}, {"anisotropic", 2}, {"median", 3}})) {
                case 0: image.blur_patch(cimg_library::CImg<float>(image), 2, 5 + 30 * strength, 5, 5, 1); break;
                case 1: image.blur_bilateral(cimg_library::CImg<float>(image), 2, 5 + 60 * strength); break;
                case 2: image.blur_anisotropic(strength * 60); break;
                default: image.blur_median(strength > 0.5f ? 5 : 3);
                }
            }
        } catch (const cimg_library::CImgException &e) {
            xvsig::fail(e.what());
        }
        for (int c = 0; c < 3; ++c) {
            for (int y = 0; y < dst.height; ++y) {
                float *row = reinterpret_cast<float *>(static_cast<uint8_t *>(dst.data[c]) + y * dst.stride[c]);
                for (int x = 0; x < dst.width; ++x)
                    row[x] = image(unsigned(x), unsigned(y), 0, unsigned(c)) / 255;
            }
        }
        commit();
    }
};

using xvsig::videoOp;
XVSIG_PLUGIN("cimg", "4.1", "CECILL-C", "The CImg library, with the denoisers of G'MIC",
             {videoOp<Filter>("resize", 15, "filter=nearest|average|linear|cubic|lanczos (lanczos)", {XVSIG_PIX_RGBPF32}, XVSIG_OP_RESIZES),
              videoOp<Filter>("sharpen", 15, "strength=0..1 (0.5)\nmethod=diffusion|shock (diffusion)", {XVSIG_PIX_RGBPF32}),
              videoOp<Filter>("blur", 15, "strength=0..1 (0.5)", {XVSIG_PIX_RGBPF32}),
              videoOp<Filter>("denoise", 15, "strength=0..1 (0.5)\nmethod=patch|bilateral|anisotropic|median (patch)", {XVSIG_PIX_RGBPF32})})
