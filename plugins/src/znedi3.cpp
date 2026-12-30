#include <XvSignal/XvSigPlugin.hpp>

#include <znedi3.h>

#include <algorithm>
#include <cstring>

struct FreeFilter {
    void operator()(znedi3_filter *f) const { znedi3_filter_free(f); }
};
using Filter = std::unique_ptr<znedi3_filter, FreeFilter>;

struct Plane { // rows of floats, aligned as the library wants them
    int w = 0, h = 0;
    ptrdiff_t stride = 0;
    std::vector<uint8_t> memory;
    uint8_t *data = nullptr;
    void allocate(int width, int height)
    {
        w = width, h = height;
        stride = (width * 4 + 127) / 64 * 64;
        memory.resize(size_t(stride) * size_t(h) + 64);
        data = memory.data() + (64 - reinterpret_cast<uintptr_t>(memory.data()) % 64) % 64;
    }
    float *row(int y) const { return reinterpret_cast<float *>(data + y * stride); }
};

class Nnedi : public xvsig::Instance {
    const znedi3_weights *weights() const
    {
        static const znedi3_weights *loaded = znedi3_weights_from_file(dataFile("nnedi3_weights.bin").c_str());
        if (!loaded)
            xvsig::fail("nnedi3_weights.bin is damaged");
        return loaded;
    }
    Filter filter(int w, int h) const
    {
        znedi3_filter_params p;
        znedi3_filter_params_default(&p);
        p.pixel_type = ZNEDI3_PIXEL_FLOAT;
        p.bit_depth = 32;
        p.nns = choice<znedi3_nns_e>("neurons", "32", {{"16", ZNEDI3_NNS_16}, {"32", ZNEDI3_NNS_32}, {"64", ZNEDI3_NNS_64}, {"128", ZNEDI3_NNS_128}, {"256", ZNEDI3_NNS_256}});
        p.cpu = ZNEDI3_CPU_AUTO;
        Filter f(znedi3_filter_create(weights(), &p, unsigned(w), unsigned(h)));
        if (!f)
            xvsig::fail("the picture is too small");
        return f;
    }
    // parity: of the rows that are made, 0 for the upper ones
    void run(const znedi3_filter *f, const Plane &in, Plane &out, int parity)
    {
        m_temp.resize(znedi3_filter_get_tmp_size(f) + 64);
        uint8_t *temp = m_temp.data() + (64 - reinterpret_cast<uintptr_t>(m_temp.data()) % 64) % 64;
        out.allocate(in.w, in.h);
        znedi3_filter_process(f, in.data, in.stride, out.data, out.stride, temp, parity);
    }
    // Twice as high: the rows of `in` stay, and the ones below them are new
    Plane doubled(const Plane &in)
    {
        Plane made, out;
        const Filter f = filter(in.w, in.h);
        run(f.get(), in, made, 1);
        out.allocate(in.w, in.h * 2);
        for (int y = 0; y < in.h; ++y) {
            std::copy_n(in.row(y), in.w, out.row(2 * y));
            std::copy_n(made.row(y), in.w, out.row(2 * y + 1));
        }
        return out;
    }
    static Plane turned(const Plane &in)
    {
        Plane out;
        out.allocate(in.h, in.w);
        for (int y = 0; y < in.h; ++y) {
            for (int x = 0; x < in.w; ++x)
                out.row(x)[y] = in.row(y)[x];
        }
        return out;
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const bool upscale = operation() == "upscale";
        XvSigFrame dst = begin();
        const int parity = text("field", "top") == "bottom" ? 1 : 0; // the field that is kept
        for (int p = 0; p < 3; ++p) {
            const auto rowOf = [&](const XvSigFrame &f, int y) { return reinterpret_cast<float *>(static_cast<uint8_t *>(f.data[p]) + y * f.stride[p]); };
            const int w = src->width, h = src->height;
            if (upscale) {
                Plane in;
                in.allocate(w, h);
                for (int y = 0; y < h; ++y)
                    std::copy_n(rowOf(*src, y), w, in.row(y));
                const Plane out = turned(doubled(turned(doubled(in))));
                for (int y = 0; y < dst.height; ++y)
                    std::copy_n(out.row(y), dst.width, rowOf(dst, y));
            } else {
                const int rows = h / 2;
                Plane field, made;
                field.allocate(w, rows);
                for (int y = 0; y < rows; ++y)
                    std::copy_n(rowOf(*src, 2 * y + parity), w, field.row(y));
                const Filter f = filter(w, rows);
                run(f.get(), field, made, !parity);
                for (int y = 0; y < h; ++y)
                    std::copy_n(y % 2 == parity ? rowOf(*src, y) : made.row(std::min(y / 2, rows - 1)), w, rowOf(dst, y));
            }
        }
        commit();
    }
    void start() override
    {
        if (operation() == "upscale" && (task().dst.width != task().src.width * 2 || task().dst.height != task().src.height * 2))
            throw std::invalid_argument("znedi3 makes pictures exactly twice as wide and high");
        weights();
    }
    std::vector<uint8_t> m_temp;
};

XVSIG_PLUGIN("znedi3", "3.3", "GPL-2.0-only", "nnedi3: fills in rows with a neural network",
             {xvsig::videoOp<Nnedi>("deinterlace", 50, "field=top|bottom (top) the one that is kept\nneurons=16|32|64|128|256 (32)", {XVSIG_PIX_RGBPF32}),
              xvsig::videoOp<Nnedi>("upscale", 40, "neurons=16|32|64|128|256 (32)", {XVSIG_PIX_RGBPF32}, XVSIG_OP_RESIZES | XVSIG_OP_HALF_PIXEL)})
