/*
 * XvSigFilter.h - one interface for many signal processing libraries.
 *
 * A filter is an operation done by a library:
 *
 *     const char *params[] = {"strength=0.6", NULL};
 *     XvSigFilter *filter;
 *     xvSigFilterCreate("denoise", "opencv", params, &filter);
 *     xvSigFilterVideo(filter, &source, NULL, &destination);
 *     xvSigFilterDestroy(filter);
 *
 * To use another library, change its name; with NULL XvSignal chooses the best one that is present.
 * Every library accepts every pixel format, size, sample format and sample rate: XvSignal converts
 * where that is necessary.
 *
 * Operations and what they need:
 *
 *     video   convert      format, size, colour space and dynamic range follow from the frames
 *             resize       filter=
 *             tonemap      HDR to SDR
 *             color        color management with profiles and looks: from=, to=, look=
 *             lut          3D LUT: file=
 *             sharpen, blur, denoise, deband       strength=
 *             deinterlace, stabilize               strength=
 *             upscale      with a neural network or shader
 *             interpolate  more pictures per second: factor=
 *             effect       other effects of the library: name=
 *             graph        a description in the language of the library: graph=
 *             compare      quality compared with a reference; no picture, but values
 *     image   decode, encode     files in memory; see xvSigImageDecode()
 *     audio   resample     to the sample rate of the output
 *             stretch      speed=, pitch= (semitones)
 *             denoise      voice without background noise
 *             voice        echo cancellation (with a reference), noise, gain
 *             effect       name=
 *             graph        graph=
 *             analyze      loudness, tempo, pitch and so on, as values
 *
 * xvSigCatalog() lists the libraries that are present, their operations and all parameters.
 *
 * The libraries are in plugins: files with names such as xvsig_opencv in the folder "xvsignal" next
 * to the XvSignal library. A program only has to ship those that it uses.
 */
#ifndef XVSIG_FILTER_H
#define XVSIG_FILTER_H

#include "XvSigAudio.h"
#include "XvSigVideo.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- libraries --------------------------------------------------------- */

typedef struct XvSigLibrary {
    const char *name; /* for xvSigFilterCreate() */
    const char *version;
    const char *license; /* SPDX, for example "LGPL-2.1-or-later" */
    const char *description;
    const char *operations; /* "resize,sharpen" */
    int32_t gpl;            /* 1: GPL or AGPL. Such a library is only used when it is asked for by name. */
} XvSigLibrary;

/* Where to look for plugins and their data, such as neural networks, besides the folder "xvsignal"
 * next to the XvSignal library. Can be called several times. The environment variable XVSIG_PLUGINS
 * has the same effect. Android finds plugins by itself, but apps have to copy the data out of their
 * assets and name that folder here. */
XVSIG_API XvSigResult xvSigAddPluginFolder(const char *folder);

/* The libraries that are present. */
XVSIG_API int32_t xvSigLibraryCount(void);
XVSIG_API XvSigResult xvSigLibraryGet(int32_t index, XvSigLibrary *library);

/* The names of the libraries that can do an operation, best first: "libplacebo,ffmpeg,zimg".
 * kind: "video", "image" or "audio". */
XVSIG_API const char *xvSigLibrariesFor(const char *kind, const char *operation);

/* Everything as text: libraries, licences, operations and parameters. */
XVSIG_API const char *xvSigCatalog(void);

/* ---- filters ----------------------------------------------------------- */

typedef struct XvSigFilter XvSigFilter;

/* library: a name, or NULL or "auto" for the best one. params: "name=value" strings with a NULL at the
 * end, or NULL. An unknown parameter is an error that lists the known ones. */
XVSIG_API XvSigResult xvSigFilterCreate(const char *operation, const char *library, const char *const *params, XvSigFilter **filter);
XVSIG_API void xvSigFilterDestroy(XvSigFilter *filter);

/* Changes a parameter. The filter starts anew with the next picture or piece of sound. */
XVSIG_API XvSigResult xvSigFilterSet(XvSigFilter *filter, const char *name, const char *value);

/* The library that is in use, for "auto". NULL before the first call that processes something. */
XVSIG_API const char *xvSigFilterLibrary(const XvSigFilter *filter);

/* Results of operations such as compare and analyze, for example "vmaf" or "tempo". */
XVSIG_API XvSigResult xvSigFilterValue(const XvSigFilter *filter, const char *name, double *value);
/* All results: "psnr=41.2\nssim=0.98\n" */
XVSIG_API const char *xvSigFilterResults(XvSigFilter *filter);

/* ---- pictures ---------------------------------------------------------- */

/* Processes one picture. reference: for operations that need a second picture, else NULL. dst may be
 * NULL for operations that only return values.
 *
 * Most filters return XVSIG_OK, and the result is in dst. Those that look at several pictures
 * (deinterlace, stabilize, interpolate, graph) can return XVSIG_AGAIN because they need more, and can
 * have more than one result: call xvSigFilterNext() until it returns XVSIG_AGAIN. */
XVSIG_API XvSigResult xvSigFilterVideo(XvSigFilter *filter, const XvSigFrame *src, const XvSigFrame *reference, const XvSigFrame *dst);
XVSIG_API XvSigResult xvSigFilterNext(XvSigFilter *filter, const XvSigFrame *dst);

/* After the last picture or sample. What the filter still held back can then be fetched with
 * xvSigFilterNext() or xvSigFilterRead(). Afterwards a new stream can begin. */
XVSIG_API XvSigResult xvSigFilterEnd(XvSigFilter *filter);

/* ---- sound ------------------------------------------------------------- */

/* The format of the result. Without this call it is that of the input. */
XVSIG_API XvSigResult xvSigFilterSetOutput(XvSigFilter *filter, const XvSigAudioFormat *out);

/* Processes a piece of sound of any length. data and reference: one pointer for interleaved formats,
 * else one for each channel. reference: for echo cancellation, what the loudspeaker played. */
XVSIG_API XvSigResult xvSigFilterAudio(XvSigFilter *filter, const XvSigAudioFormat *format, const void *const *data, int32_t frames,
                                       const void *const *reference);

/* Frames that are ready. */
XVSIG_API int32_t xvSigFilterAvailable(const XvSigFilter *filter);
XVSIG_API XvSigResult xvSigFilterRead(XvSigFilter *filter, void *const *out, int32_t capacity, int32_t *frames);

/* ---- image files ------------------------------------------------------- */

/* Reads a picture from the content of a file. If frame->format is set, the picture gets that format,
 * else the one that suits it best. Free it with xvSigFrameFree(). */
XVSIG_API XvSigResult xvSigImageDecode(const char *library, const void *data, size_t size, XvSigFrame *frame);
/* type: "png", "jpg", "webp", "tif", "exr", ... params as above, for example "quality=90".
 * Free the result with xvSigFree(). */
XVSIG_API XvSigResult xvSigImageEncode(const char *library, const char *type, const char *const *params, const XvSigFrame *frame,
                                       void **data, size_t *size);
XVSIG_API void xvSigFree(void *data);

/* ---- Fourier transform ------------------------------------------------- */

/* Like xvSigFftCreate(), with a library of your choice; sizes that it does not support are an error. */
XVSIG_API XvSigResult xvSigFftCreateWith(const char *library, int32_t size, XvSigFft **fft);

#ifdef __cplusplus
}
#endif

#endif
