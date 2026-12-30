#include <XvSignal/XvSigPlugin.hpp>

#include <leptonica/allheaders.h>

#include <algorithm>

struct FreePix {
    void operator()(PIX *p) const { pixDestroy(&p); }
};
using Pix_ = std::unique_ptr<PIX, FreePix>;

class Filter : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        Pix_ in(pixCreate(src->width, src->height, 32));
        if (!in)
            throw std::bad_alloc();
        for (int y = 0; y < src->height; ++y) {
            const uint8_t *row = static_cast<const uint8_t *>(src->data[0]) + y * src->stride[0];
            l_uint32 *line = pixGetData(in.get()) + y * pixGetWpl(in.get());
            for (int x = 0; x < src->width; ++x, row += 4)
                composeRGBAPixel(row[0], row[1], row[2], row[3], line + x);
        }
        const std::string op = operation();
        const float strength = float(number("strength", 0.5));
        Pix_ out;
        if (op == "resize")
            out.reset(pixScaleToSize(in.get(), task().dst.width, task().dst.height));
        else if (op == "sharpen")
            out.reset(pixUnsharpMasking(in.get(), int(number("radius", 1)), strength));
        else {
            switch (choice<int>("name", "deskew", {{"deskew", 0}, {"background", 1}, {"contrast", 2}, {"bilateral", 3}})) {
            case 0: out.reset(pixDeskew(in.get(), std::min(src->width, src->height) < 1000 ? 1 : 2)); break;
            case 1: out.reset(pixBackgroundNormSimple(in.get(), nullptr, nullptr)); break;
            case 2: out.reset(pixContrastTRC(nullptr, in.get(), strength)); break;
            default: out.reset(pixBilateral(in.get(), 3, 10 + strength * 60, 10, 1));
            }
        }
        if (!out)
            xvsig::fail("Leptonica could not process the picture");
        Pix_ full(pixConvertTo32(out.get()));
        XvSigFrame size{};
        size.width = pixGetWidth(full.get()), size.height = pixGetHeight(full.get());
        const XvSigFrame dst = begin(size);
        for (int y = 0; y < dst.height; ++y) {
            uint8_t *row = static_cast<uint8_t *>(dst.data[0]) + y * dst.stride[0];
            const l_uint32 *line = pixGetData(full.get()) + y * pixGetWpl(full.get());
            for (int x = 0; x < dst.width; ++x, row += 4) {
                l_int32 r, g, b;
                extractRGBValues(line[x], &r, &g, &b);
                row[0] = uint8_t(r), row[1] = uint8_t(g), row[2] = uint8_t(b), row[3] = 255;
            }
        }
        commit();
    }
};

using xvsig::videoOp;
XVSIG_PLUGIN("leptonica", "1.87", "BSD-2-Clause", "Scanned documents: straightens them and evens out the background",
             {videoOp<Filter>("effect", 20, "name=deskew|background|contrast|bilateral (deskew)\nstrength=0..1 (0.5)", {XVSIG_PIX_RGBA}),
              videoOp<Filter>("resize", 5, "", {XVSIG_PIX_RGBA}, XVSIG_OP_RESIZES), videoOp<Filter>("sharpen", 5, "strength=0..1 (0.5)\nradius=1..10 (1)", {XVSIG_PIX_RGBA})})
