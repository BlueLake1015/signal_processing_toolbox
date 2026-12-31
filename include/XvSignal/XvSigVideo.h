/*
 * XvSigVideo.h - pictures: conversion of format, size, colour space and dynamic range, and filters.
 *
 *     XvSigVideoOptions options;
 *     xvSigVideoOptionsInit(&options);
 *     XvSigVideo *video;
 *     xvSigVideoCreate(&options, &video);
 *     xvSigVideoProcess(video, &source, &destination);   // for every picture
 *     xvSigVideoDestroy(video);
 *
 * There is nothing to configure for a conversion: it follows from the descriptions of the two
 * frames. A PQ source and an SDR destination, for example, give a tone mapped picture. When the
 * frames change, the next call adapts by itself.
 *
 * Everything happens in one pass: conversion, scaling (zimg), tone mapping (libplacebo), adjustments, LUT
 * (Little CMS), noise reduction and sharpening (OpenCV), and only the result is rounded, with dither.
 */
#ifndef XVSIG_VIDEO_H
#define XVSIG_VIDEO_H

#include "XvSigCommon.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- pixel formats ----------------------------------------------------- */

/* More than 8 bits: 16 bit little-endian samples. P10 and P12 have the value in the low bits
 * (as in FFmpeg), P010, P012 and P210 in the high bits (as in Direct3D and MediaCodec).
 * The planes of planar formats are Y, U, V and R, G, B; FFmpeg's GBRP has them in another order,
 * so assign the pointers accordingly. Names of packed formats give the order in memory. */
typedef enum XvSigPixelFormat {
    XVSIG_PIX_NONE = 0,
    /* YUV, three planes */
    XVSIG_PIX_I420 = 1,
    XVSIG_PIX_I422 = 2,
    XVSIG_PIX_I444 = 3,
    XVSIG_PIX_I420P10 = 4,
    XVSIG_PIX_I422P10 = 5,
    XVSIG_PIX_I444P10 = 6,
    XVSIG_PIX_I420P12 = 7,
    XVSIG_PIX_I422P12 = 8,
    XVSIG_PIX_I444P12 = 9,
    XVSIG_PIX_I420P16 = 10,
    XVSIG_PIX_I422P16 = 11,
    XVSIG_PIX_I444P16 = 12,
    /* YUV, two planes: Y and interleaved UV */
    XVSIG_PIX_NV12 = 20,
    XVSIG_PIX_NV21 = 21, /* VU instead of UV */
    XVSIG_PIX_NV16 = 22, /* 4:2:2 */
    XVSIG_PIX_P010 = 23,
    XVSIG_PIX_P012 = 24,
    XVSIG_PIX_P016 = 25,
    XVSIG_PIX_P210 = 26, /* 4:2:2 */
    /* YUV 4:2:2, one plane */
    XVSIG_PIX_YUY2 = 30,
    XVSIG_PIX_UYVY = 31,
    XVSIG_PIX_V210 = 32, /* 10 bit, 6 pixels in 16 bytes, for SDI */
    /* only Y */
    XVSIG_PIX_GRAY8 = 40,
    XVSIG_PIX_GRAY10 = 41,
    XVSIG_PIX_GRAY12 = 42,
    XVSIG_PIX_GRAY16 = 43,
    /* RGB, one plane */
    XVSIG_PIX_RGB24 = 50,
    XVSIG_PIX_BGR24 = 51,
    XVSIG_PIX_RGBA = 52,
    XVSIG_PIX_BGRA = 53,
    XVSIG_PIX_RGB10A2 = 54, /* 32 bit word, R in the low bits: DXGI R10G10B10A2, Android RGBA_1010102 */
    XVSIG_PIX_RGBA16 = 55,
    XVSIG_PIX_RGBAF16 = 56,
    XVSIG_PIX_RGBAF32 = 57,
    /* RGB, three planes */
    XVSIG_PIX_RGBP = 60,
    XVSIG_PIX_RGBP10 = 61,
    XVSIG_PIX_RGBP12 = 62,
    XVSIG_PIX_RGBP16 = 63,
    XVSIG_PIX_RGBPF32 = 64
} XvSigPixelFormat;

/* ---- colour ------------------------------------------------------------ */

/* The numbers are those of ITU-T H.273, which FFmpeg, H.264, HEVC and AV1 use as well: values of
 * AVFrame can be assigned with a cast. 0 and 2 mean "unspecified": a source is then assumed to be
 * BT.709, or BT.601 up to 576 lines, and RGB to be sRGB, or whatever SDR colours the destination
 * has. A destination takes over the source, with two exceptions that make the simple cases right:
 * 8 bit RGB never becomes HDR, and changing only the transfer between SDR and HDR also changes the
 * primaries to BT.709 or BT.2020. */
typedef enum XvSigMatrix {
    XVSIG_MATRIX_UNSPECIFIED = 0,
    XVSIG_MATRIX_BT709 = 1,
    XVSIG_MATRIX_BT470BG = 5, /* BT.601 */
    XVSIG_MATRIX_BT601 = 6,
    XVSIG_MATRIX_SMPTE240M = 7,
    XVSIG_MATRIX_YCGCO = 8,
    XVSIG_MATRIX_BT2020 = 9,
    XVSIG_MATRIX_ICTCP = 14 /* BT.2100, only with PQ or HLG */
} XvSigMatrix;

typedef enum XvSigTransfer {
    XVSIG_TRANSFER_UNSPECIFIED = 0,
    XVSIG_TRANSFER_BT709 = 1, /* shown with the gamma of BT.1886 */
    XVSIG_TRANSFER_GAMMA22 = 4,
    XVSIG_TRANSFER_GAMMA28 = 5,
    XVSIG_TRANSFER_BT601 = 6,
    XVSIG_TRANSFER_SMPTE240M = 7,
    XVSIG_TRANSFER_LINEAR = 8, /* 1.0 is the white of SDR, see sdr_white */
    XVSIG_TRANSFER_SRGB = 13,
    XVSIG_TRANSFER_BT2020_10 = 14,
    XVSIG_TRANSFER_BT2020_12 = 15,
    XVSIG_TRANSFER_PQ = 16, /* HDR10, HDR10+, Dolby Vision with a compatible base layer */
    XVSIG_TRANSFER_HLG = 18
} XvSigTransfer;

typedef enum XvSigPrimaries {
    XVSIG_PRIMARIES_UNSPECIFIED = 0,
    XVSIG_PRIMARIES_BT709 = 1, /* also sRGB */
    XVSIG_PRIMARIES_BT470M = 4,
    XVSIG_PRIMARIES_BT470BG = 5, /* BT.601 with 625 lines */
    XVSIG_PRIMARIES_BT601 = 6,   /* BT.601 with 525 lines */
    XVSIG_PRIMARIES_SMPTE240M = 7,
    XVSIG_PRIMARIES_FILM = 8,
    XVSIG_PRIMARIES_BT2020 = 9,
    XVSIG_PRIMARIES_DCI_P3 = 11,
    XVSIG_PRIMARIES_DISPLAY_P3 = 12,
    XVSIG_PRIMARIES_EBU3213 = 22
} XvSigPrimaries;

/* Unspecified: limited for YUV, full for RGB and gray. */
typedef enum XvSigRange {
    XVSIG_RANGE_UNSPECIFIED = 0,
    XVSIG_RANGE_LIMITED = 1, /* 16-235 */
    XVSIG_RANGE_FULL = 2     /* 0-255 */
} XvSigRange;

/* Values of AVChromaLocation. Unspecified: left, or top left for BT.2020 in 4:2:0. */
typedef enum XvSigChromaLocation {
    XVSIG_CHROMA_UNSPECIFIED = 0,
    XVSIG_CHROMA_LEFT = 1,
    XVSIG_CHROMA_CENTER = 2,
    XVSIG_CHROMA_TOP_LEFT = 3
} XvSigChromaLocation;

typedef struct XvSigColor {
    int32_t matrix;    /* XvSigMatrix; ignored for RGB */
    int32_t transfer;  /* XvSigTransfer */
    int32_t primaries; /* XvSigPrimaries */
    int32_t range;     /* XvSigRange */
    int32_t chroma_location; /* XvSigChromaLocation */
} XvSigColor;

/* ---- frames ------------------------------------------------------------ */

/* Describes a picture in memory of the caller. Set unused members to 0. Strides are in bytes and
 * may be negative. No alignment is necessary; multiples of 32 are faster. */
typedef struct XvSigFrame {
    int32_t width;
    int32_t height;
    int32_t format; /* XvSigPixelFormat */
    XvSigColor color;
    /* HDR only, in cd/m2, 0 if unknown. Source: the brightest pixel (MaxCLL) and the peak of the
     * mastering display. Destination: max_luminance is the peak of the display to map to. */
    float max_cll;
    float max_luminance;
    void *data[4];
    ptrdiff_t stride[4];
} XvSigFrame;

/* Planes of a format, 0 if it is unknown. */
XVSIG_API int32_t xvSigFormatPlanes(int32_t format);

/* Bytes in one row of a plane (without padding) and number of rows. */
XVSIG_API XvSigResult xvSigFormatPlaneSize(int32_t format, int32_t width, int32_t height, int32_t plane, size_t *row_bytes,
                                           int32_t *rows);

/* Points `data` and `stride` of a frame, whose size and format are set, into one buffer without
 * gaps between the planes. Rows start at multiples of `align` (1 for files, 64 for speed).
 * With buffer == NULL it only calculates `size`. */
XVSIG_API XvSigResult xvSigFrameLayout(XvSigFrame *frame, void *buffer, size_t align, size_t *size);

/* Allocates memory for a frame whose size and format are set. */
XVSIG_API XvSigResult xvSigFrameAlloc(XvSigFrame *frame);
XVSIG_API void xvSigFrameFree(XvSigFrame *frame); /* only for frames of xvSigFrameAlloc() */

/* ---- options ----------------------------------------------------------- */

typedef enum XvSigScaling {
    XVSIG_FILTER_POINT = 0,
    XVSIG_FILTER_BILINEAR = 1,
    XVSIG_FILTER_BICUBIC = 2, /* a, b: the parameters B and C, default 0, 0.5 (Catmull-Rom) */
    XVSIG_FILTER_SPLINE16 = 3,
    XVSIG_FILTER_SPLINE36 = 4,
    XVSIG_FILTER_LANCZOS = 5, /* a: taps, default 3 */
    XVSIG_FILTER_SPLINE64 = 6
} XvSigScaling;

typedef enum XvSigDither {
    XVSIG_DITHER_NONE = 0,
    XVSIG_DITHER_ORDERED = 1,        /* regular pattern, compresses best */
    XVSIG_DITHER_BLUE_NOISE = 2,     /* no visible pattern */
    XVSIG_DITHER_ERROR_DIFFUSION = 3 /* Floyd-Steinberg; the last step runs on one thread */
} XvSigDither;

/* HDR to less HDR or SDR. */
typedef enum XvSigToneMap {
    XVSIG_TONEMAP_BT2390 = 0, /* the curve of ITU-R BT.2390: exact up to a knee, then a soft roll-off */
    XVSIG_TONEMAP_BT2446A = 1, /* ITU-R BT.2446 method A: more contrast in the highlights */
    XVSIG_TONEMAP_HABLE = 2,   /* filmic */
    XVSIG_TONEMAP_REINHARD = 3,
    XVSIG_TONEMAP_MOBIUS = 4,
    XVSIG_TONEMAP_CLIP = 5 /* exact, but everything above the target is lost */
} XvSigToneMap;

/* SDR to HDR. */
typedef enum XvSigInverseToneMap {
    XVSIG_INVERSE_NONE = 0, /* looks the same as before: SDR white becomes sdr_white (ITU-R BT.2408) */
    XVSIG_INVERSE_BT2446A = 1 /* expands highlights to the peak of the destination */
} XvSigInverseToneMap;

/* Colours that the destination cannot show. */
typedef enum XvSigGamutMap {
    /* Less saturation, almost the same brightness and hue. Gradual, so that no edges appear in saturated
     * areas: the most saturated tenth of what the destination can show is also reduced a little. */
    XVSIG_GAMUT_COMPRESS = 0,
    /* The same, but only for colours outside. Exact for logos and graphics in SDR; together with HDR,
     * adjustments, a LUT or filters, colours next to the border may change a little. */
    XVSIG_GAMUT_DESATURATE = 1,
    XVSIG_GAMUT_CLIP = 2        /* cut off each component: may change the hue */
} XvSigGamutMap;

/* Sharpening and noise reduction are done by OpenCV: they need the plugin xvsig_opencv. */
typedef enum XvSigSharpen {
    XVSIG_SHARPEN_NONE = 0,
    XVSIG_SHARPEN_CAS = 1,    /* contrast adaptive (AMD FidelityFX): no halos. amount 0..1 */
    XVSIG_SHARPEN_UNSHARP = 2 /* unsharp mask. amount 0..5, negative blurs; radius 0.3..5 */
} XvSigSharpen;

typedef struct XvSigLut3D XvSigLut3D;

typedef struct XvSigVideoOptions {
    uint32_t struct_size;
    int32_t threads; /* 0: as many as useful */
    /* 1: prefer speed. Uses libyuv where it can do the whole job, which is several times faster for
     * 8 bit YUV to RGB, and bilinear scaling. The price: colours are up to 1% off, saturated blue
     * in BT.709 and BT.2020 up to 3% on PCs, and there is no dither. */
    int32_t fast;

    /* part of the source to use, in pixels and fractions of them; width 0: everything. It may reach
     * one pixel beyond the edges, to move a picture by a fraction. */
    double crop_x, crop_y, crop_width, crop_height;

    int32_t scale_filter;  /* XvSigScaling */
    int32_t chroma_filter; /* XvSigScaling */
    double filter_a, filter_b; /* parameters of scale_filter, NAN: default */
    int32_t dither; /* XvSigDither */

    int32_t tone_map;         /* XvSigToneMap */
    int32_t inverse_tone_map; /* XvSigInverseToneMap */
    int32_t gamut_map;        /* XvSigGamutMap */
    float sdr_white;          /* cd/m2 that SDR white corresponds to, default 203 */
    float highlight_desaturation; /* 0..1: how white the brightest highlights get, default 0.3 */

    /* on the converted picture; the defaults change nothing */
    float brightness; /* -1..1, 0 */
    float contrast;   /* 0..4, 1 */
    float saturation; /* 0..4, 1 */
    float hue;        /* degrees, 0 */
    float gamma;      /* 0.1..10, 1; more is brighter */

    const XvSigLut3D *lut; /* applied after the adjustments; has to outlive the XvSigVideo */
    float lut_strength;    /* 0..1, 1 */

    float denoise; /* 0..1, 0: edge-preserving noise reduction (bilateral filter), with the OpenCV plugin */

    int32_t sharpen; /* XvSigSharpen */
    float sharpen_amount;
    float sharpen_radius; /* unsharp mask: standard deviation in pixels, 1 */
} XvSigVideoOptions;

XVSIG_API void xvSigVideoOptionsInit(XvSigVideoOptions *options);

/* ---- processing -------------------------------------------------------- */

typedef struct XvSigVideo XvSigVideo;

/* options == NULL: defaults. */
XVSIG_API XvSigResult xvSigVideoCreate(const XvSigVideoOptions *options, XvSigVideo **video);
XVSIG_API void xvSigVideoDestroy(XvSigVideo *video);

/* Takes effect with the next picture. The number of threads cannot be changed. */
XVSIG_API XvSigResult xvSigVideoSetOptions(XvSigVideo *video, const XvSigVideoOptions *options);

/* Converts src to dst. They must not overlap. */
XVSIG_API XvSigResult xvSigVideoProcess(XvSigVideo *video, const XvSigFrame *src, const XvSigFrame *dst);

/* What the last xvSigVideoProcess() did, for logs: "zimg | tone map 1000 -> 203 | CAS | zimg". */
XVSIG_API const char *xvSigVideoDescribe(const XvSigVideo *video);

/* ---- 3D LUT ------------------------------------------------------------ */

/* size^3 entries of R, G, B; red changes fastest, as in .cube files. The data is copied. */
XVSIG_API XvSigResult xvSigLut3DCreate(int32_t size, const float *rgb, XvSigLut3D **lut);
/* The text of a .cube file (Adobe, Resolve). */
XVSIG_API XvSigResult xvSigLut3DParseCube(const char *text, size_t length, XvSigLut3D **lut);
XVSIG_API void xvSigLut3DDestroy(XvSigLut3D *lut);

/* ---- comparison -------------------------------------------------------- */

typedef struct XvSigQuality {
    /* per component (Y, U, V or R, G, B) and for all samples together; 100 if identical */
    double psnr[3];
    double psnr_all;
    double ssim[3]; /* 1 if identical */
} XvSigQuality;

/* Both frames need the same size and format. More than 8 bits need the OpenCV plugin. */
XVSIG_API XvSigResult xvSigCompare(const XvSigFrame *a, const XvSigFrame *b, XvSigQuality *quality);

#ifdef __cplusplus
}
#endif

#endif
