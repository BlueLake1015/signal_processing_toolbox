/*
 * XvSigImage.h - operations on still pictures. They work on the frames of XvSigVideo.h and are just
 * as usable for video. Scaling and colour conversion of images: see xvSigVideoProcess().
 */
#ifndef XVSIG_IMAGE_H
#define XVSIG_IMAGE_H

#include "XvSigVideo.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XvSigFlip { XVSIG_FLIP_NONE = 0, XVSIG_FLIP_HORIZONTAL = 1, XVSIG_FLIP_VERTICAL = 2 } XvSigFlip;

/* Rotates clockwise by 0, 90, 180 or 270 degrees and then flips. Both frames need the same format;
 * for 90 and 270 degrees dst has width and height exchanged. Packed 4:2:2 cannot be rotated, and
 * other 4:2:2 formats only by 180 degrees. */
XVSIG_API XvSigResult xvSigRotate(const XvSigFrame *src, const XvSigFrame *dst, int32_t degrees, int32_t flip);

/* Draws an RGBA or BGRA picture on top of dst (same format) at x, y; parts outside are cut off.
 * premultiplied: the colours of `overlay` already contain its alpha. opacity: 0..1. */
XVSIG_API XvSigResult xvSigBlend(const XvSigFrame *dst, const XvSigFrame *overlay, int32_t x, int32_t y, float opacity,
                                 int32_t premultiplied);

/* ---- ICC profiles ------------------------------------------------------ */

typedef enum XvSigIntent {
    XVSIG_INTENT_PERCEPTUAL = 0,
    XVSIG_INTENT_RELATIVE = 1, /* with black point compensation */
    XVSIG_INTENT_SATURATION = 2,
    XVSIG_INTENT_ABSOLUTE = 3
} XvSigIntent;

typedef struct XvSigIcc XvSigIcc;

/* Converts colours between two RGB profiles, given as the content of .icc files or as embedded in
 * JPEG and PNG. NULL stands for sRGB. src_format and dst_format: RGB24, BGR24, RGBA, BGRA, RGBA16
 * or RGBAF32. Alpha is copied. */
XVSIG_API XvSigResult xvSigIccCreate(const void *src_profile, size_t src_size, const void *dst_profile, size_t dst_size,
                                     int32_t src_format, int32_t dst_format, int32_t intent, XvSigIcc **icc);
XVSIG_API void xvSigIccDestroy(XvSigIcc *icc);
XVSIG_API XvSigResult xvSigIccProcess(XvSigIcc *icc, const XvSigFrame *src, const XvSigFrame *dst);

/* Writes an ICC profile for primaries and an SDR transfer function, to embed in files. With
 * buffer == NULL it only returns the size. */
XVSIG_API XvSigResult xvSigIccMakeProfile(int32_t primaries, int32_t transfer, void *buffer, size_t *size);

#ifdef __cplusplus
}
#endif

#endif
