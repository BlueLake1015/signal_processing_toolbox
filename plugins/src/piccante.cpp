#include <XvSignal/XvSigPlugin.hpp>

#define PIC_DISABLE_OPENGL
#define PIC_DISABLE_QT
#define PIC_DISABLE_EIGEN
#define PIC_STB_DISABLE // it reads and writes no files
#include <util/std_util.hpp>
namespace pic {
template <>
inline float *delete_s(float *data) // floats are always allocated as arrays
{
    delete[] data;
    return nullptr;
}
} // namespace pic
#include <piccante.hpp>

#include <algorithm>
#include <cstring>

class ToneMap : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        pic::Image image(1, src->width, src->height, 3);
        for (int y = 0; y < src->height; ++y) {
            const float *row = reinterpret_cast<const float *>(static_cast<const uint8_t *>(src->data[0]) + y * src->stride[0]);
            for (int x = 0; x < src->width; ++x) {
                for (int c = 0; c < 3; ++c)
                    image(x, y)[c] = std::max(row[x * 4 + c], 0.f) * 203; // cd/m2
            }
        }
        pic::Image *result = nullptr;
        switch (choice<int>("curve", "reinhard", {{"reinhard", 0}, {"drago", 1}, {"durand", 2}})) {
        case 0: result = pic::ReinhardTMO(float(number("key", 0.18)), -1, 8, pic::SIG_TMO).Process(pic::Single(&image)); break;
        case 1: result = pic::DragoTMO(100, float(number("bias", 0.85))).Process(pic::Single(&image)); break;
        default: result = pic::DurandTMO(float(number("contrast", 5))).Process(pic::Single(&image));
        }
        const std::unique_ptr<pic::Image> owner(result);
        if (!result)
            xvsig::fail("Piccante could not process the picture");
        const XvSigFrame dst = begin();
        for (int y = 0; y < dst.height; ++y) {
            float *row = reinterpret_cast<float *>(static_cast<uint8_t *>(dst.data[0]) + y * dst.stride[0]);
            for (int x = 0; x < dst.width; ++x) {
                for (int c = 0; c < 3; ++c)
                    row[x * 4 + c] = std::min(std::max((*result)(x, y)[c], 0.f), 1.f);
                row[x * 4 + 3] = 1;
            }
        }
        commit();
    }
};

XVSIG_PLUGIN("piccante", "2026-12", "MPL-2.0", "Tone mapping for photographs, from research",
             {xvsig::videoOp<ToneMap>("tonemap", 20, "curve=reinhard|drago|durand (reinhard)\nkey=0.01..1 (0.18) brightness, reinhard\nbias=0.5..1 (0.85) drago\ncontrast=1..100 (5) durand", {XVSIG_PIX_RGBAF32}, XVSIG_OP_LINEAR)})
