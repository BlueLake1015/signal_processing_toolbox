#include "../common/Error.h"
#include "../common/ThreadPool.h"
#include "../video/Color.h"
#include "XvSignal/XvSigImage.h"

#include <lcms2.h>

#include <algorithm>
#include <memory>
#include <type_traits>

using namespace xvsig;

namespace {

struct CloseProfile {
    void operator()(void *profile) const { cmsCloseProfile(profile); }
};
using Profile = std::unique_ptr<std::remove_pointer_t<cmsHPROFILE>, CloseProfile>;

struct CloseContext {
    void operator()(cmsContext context) const { cmsDeleteContext(context); }
};
using Context = std::unique_ptr<std::remove_pointer_t<cmsContext>, CloseContext>;

struct CloseTransform {
    void operator()(cmsHTRANSFORM transform) const { cmsDeleteTransform(transform); }
};
using Transform = std::unique_ptr<std::remove_pointer_t<cmsHTRANSFORM>, CloseTransform>;

cmsUInt32Number lcmsFormat(int32_t format)
{
    switch (format) {
    case XVSIG_PIX_RGB24:
        return TYPE_RGB_8;
    case XVSIG_PIX_BGR24:
        return TYPE_BGR_8;
    case XVSIG_PIX_RGBA:
        return TYPE_RGBA_8;
    case XVSIG_PIX_BGRA:
        return TYPE_BGRA_8;
    case XVSIG_PIX_RGBA16:
        return TYPE_RGBA_16;
    case XVSIG_PIX_RGBAF32:
        return TYPE_RGBA_FLT;
    default:
        return 0;
    }
}

} // namespace

struct XvSigIcc {
    Context context;
    Transform transform;
    int32_t srcFormat, dstFormat;
    ThreadPool pool{0};
};

XvSigResult xvSigIccCreate(const void *src_profile, size_t src_size, const void *dst_profile, size_t dst_size, int32_t src_format,
                           int32_t dst_format, int32_t intent, XvSigIcc **icc)
{
    if (!icc)
        return fail(XVSIG_ERR_INVALID, "icc is NULL");
    *icc = nullptr;
    if (intent < 0 || intent > XVSIG_INTENT_ABSOLUTE)
        return fail(XVSIG_ERR_INVALID, "bad intent");
    const cmsUInt32Number in = lcmsFormat(src_format), out = lcmsFormat(dst_format);
    if (!in || !out)
        return fail(XVSIG_ERR_UNSUPPORTED, "ICC conversion needs RGB24, BGR24, RGBA, BGRA, RGBA16 or RGBAF32");
    return guarded([&] {
        auto created = std::make_unique<XvSigIcc>();
        created->srcFormat = src_format;
        created->dstFormat = dst_format;
        created->context.reset(cmsCreateContext(nullptr, nullptr));
        cmsContext context = created->context.get();
        const auto open = [&](const void *data, size_t size) {
            return Profile(data ? cmsOpenProfileFromMemTHR(context, data, cmsUInt32Number(size)) : cmsCreate_sRGBProfileTHR(context));
        };
        const Profile from = open(src_profile, src_size), to = open(dst_profile, dst_size);
        if (!from || !to)
            return fail(XVSIG_ERR_INVALID, "the %s ICC profile is damaged", from ? "second" : "first");
        if (cmsGetColorSpace(from.get()) != cmsSigRgbData || cmsGetColorSpace(to.get()) != cmsSigRgbData)
            return fail(XVSIG_ERR_UNSUPPORTED, "only RGB profiles are supported");
        // Without the cache of the last pixel, one transform can be used by several threads
        cmsUInt32Number flags = cmsFLAGS_NOCACHE;
        if (T_EXTRA(in) && T_EXTRA(out))
            flags |= cmsFLAGS_COPY_ALPHA;
        if (intent == XVSIG_INTENT_RELATIVE)
            flags |= cmsFLAGS_BLACKPOINTCOMPENSATION;
        created->transform.reset(cmsCreateTransformTHR(context, from.get(), in, to.get(), out, cmsUInt32Number(intent), flags));
        if (!created->transform)
            return fail(XVSIG_ERR_UNSUPPORTED, "there is no conversion between these profiles");
        *icc = created.release();
        return XVSIG_OK;
    });
}

void xvSigIccDestroy(XvSigIcc *icc)
{
    delete icc;
}

XvSigResult xvSigIccProcess(XvSigIcc *icc, const XvSigFrame *src, const XvSigFrame *dst)
{
    if (!icc)
        return fail(XVSIG_ERR_INVALID, "icc is NULL");
    if (const XvSigResult result = checkFrame(src, "src"))
        return result;
    if (const XvSigResult result = checkFrame(dst, "dst"))
        return result;
    if (src->format != icc->srcFormat || dst->format != icc->dstFormat || src->width != dst->width || src->height != dst->height)
        return fail(XVSIG_ERR_INVALID, "the pictures have other formats than the conversion, or different sizes");
    return guarded([&] {
        const FormatInfo &f = *formatInfo(dst->format);
        const bool opaque = f.alpha && !formatInfo(src->format)->alpha;
        const int rows = 16;
        icc->pool.run((src->height + rows - 1) / rows, [&](int i, int) {
            for (int y = i * rows; y < std::min((i + 1) * rows, int(src->height)); ++y) {
                uint8_t *out = static_cast<uint8_t *>(dst->data[0]) + y * dst->stride[0];
                cmsDoTransform(icc->transform.get(), static_cast<const uint8_t *>(src->data[0]) + y * src->stride[0], out, cmsUInt32Number(src->width));
                for (int x = 0; opaque && x < dst->width; ++x) {
                    if (f.sample == Sample::U8)
                        out[x * 4 + 3] = 255;
                    else if (f.sample == Sample::U16)
                        reinterpret_cast<uint16_t *>(out)[x * 4 + 3] = 65535;
                    else
                        reinterpret_cast<float *>(out)[x * 4 + 3] = 1;
                }
            }
        });
        return XVSIG_OK;
    });
}

XvSigResult xvSigIccMakeProfile(int32_t primaries, int32_t transfer, void *buffer, size_t *size)
{
    if (!size)
        return fail(XVSIG_ERR_INVALID, "size is NULL");
    if (isHdr(transfer))
        return fail(XVSIG_ERR_UNSUPPORTED, "there are no usual ICC profiles for PQ and HLG");
    return guarded([&] {
        const Context owner(cmsCreateContext(nullptr, nullptr));
        cmsContext context = owner.get();
        const Matrix3 xyz = rgbToXyz(primaries);
        const auto point = [&](double x, double y, double z) { return cmsCIExyY{x / (x + y + z), y / (x + y + z), 1}; };
        const cmsCIExyY white = point(xyz[0][0] + xyz[0][1] + xyz[0][2], xyz[1][0] + xyz[1][1] + xyz[1][2], xyz[2][0] + xyz[2][1] + xyz[2][2]);
        const cmsCIExyYTRIPLE rgb = {point(xyz[0][0], xyz[1][0], xyz[2][0]), point(xyz[0][1], xyz[1][1], xyz[2][1]),
                                     point(xyz[0][2], xyz[1][2], xyz[2][2])};
        struct FreeCurve {
            void operator()(cmsToneCurve *c) const { cmsFreeToneCurve(c); }
        };
        std::unique_ptr<cmsToneCurve, FreeCurve> curve;
        if (transfer == XVSIG_TRANSFER_SRGB || transfer == 0 || transfer == 2) {
            const double srgb[5] = {2.4, 1 / 1.055, 0.055 / 1.055, 1 / 12.92, 0.04045};
            curve.reset(cmsBuildParametricToneCurve(context, 4, srgb));
        } else {
            const double gamma = transfer == XVSIG_TRANSFER_LINEAR ? 1.0 : transfer == XVSIG_TRANSFER_GAMMA22 ? 2.2 : transfer == XVSIG_TRANSFER_GAMMA28 ? 2.8 : 2.4;
            curve.reset(cmsBuildGamma(context, gamma));
        }
        cmsToneCurve *curves[3] = {curve.get(), curve.get(), curve.get()};
        const Profile profile(curve ? cmsCreateRGBProfileTHR(context, &white, &rgb, curves) : nullptr);
        cmsUInt32Number needed = 0;
        if (!profile || !cmsSaveProfileToMem(profile.get(), nullptr, &needed))
            return fail(XVSIG_ERR_FAILED, "Little CMS could not make the profile");
        if (buffer) {
            if (*size < needed)
                return fail(XVSIG_ERR_INVALID, "the profile needs %u bytes", unsigned(needed));
            if (!cmsSaveProfileToMem(profile.get(), buffer, &needed))
                return fail(XVSIG_ERR_FAILED, "Little CMS could not make the profile");
        }
        *size = needed;
        return XVSIG_OK;
    });
}
