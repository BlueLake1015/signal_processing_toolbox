/*
 * XvSigPlugin.h - binary interface between XvSignal and its plugins. Use the C++ classes in
 * XvSigPlugin.hpp to write one; docs/PLUGINS.md explains how.
 */
#ifndef XVSIG_PLUGIN_H
#define XVSIG_PLUGIN_H

#include "XvSigAudio.h"
#include "XvSigVideo.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Changes only when old plugins stop working. */
#define XVSIG_PLUGIN_ABI 1u

enum { XVSIG_KIND_VIDEO = 1, XVSIG_KIND_AUDIO = 2, XVSIG_KIND_DECODE = 3, XVSIG_KIND_ENCODE = 4, XVSIG_KIND_FFT = 5 };

enum {
    /* video: the result can have another size. Without it XvSignal scales. */
    XVSIG_OP_RESIZES = 1,
    /* video: handles the colour description of source and destination. Without it, the result has the
     * colours of the source, and XvSignal converts. */
    XVSIG_OP_COLORS = 2,
    XVSIG_OP_REFERENCE = 4, /* needs a second input */
    XVSIG_OP_NO_OUTPUT = 8, /* only returns values */
    XVSIG_OP_MONO = 16,     /* audio: one instance for each channel */
    XVSIG_OP_RESAMPLES = 32, /* audio: the result has the sample rate of the output */
    XVSIG_OP_ANY_PARAM = 64, /* passes on parameters that are not in the list */
    /* video, for tone mapping: source and result are linear light in the primaries of the destination.
     * 1.0 is the white of SDR; the source can be brighter, the result should not. */
    XVSIG_OP_LINEAR = 128,
    /* video: the result is half a pixel too far to the left and top, as with all filters that double
     * a picture by adding rows between the others; XvSignal moves it back */
    XVSIG_OP_HALF_PIXEL = 256
};

typedef struct XvSigOperation {
    const char *name;
    int32_t kind; /* XVSIG_KIND_* */
    int32_t rank; /* the highest one is chosen automatically; 0: never */
    /* One line for each parameter: "strength=0..1 (0.5) more is stronger" */
    const char *params;
    const int32_t *formats; /* video: pixel formats that are understood, with a 0 at the end */
    int32_t flags;          /* XVSIG_OP_* */
    int32_t sample_rate;    /* audio: the only one that works, or 0 */
    int32_t block;          /* audio: frames in every call, or 0; -1: 10 ms */
} XvSigOperation;

/* What an instance has to do. The frames have no data yet. Sound is always 32 bit float with one
 * plane per channel (XVSIG_SAMPLE_F32P). */
typedef struct XvSigTask {
    uint32_t struct_size;
    const XvSigOperation *operation;
    XvSigFrame src, dst;
    XvSigAudioFormat in, out;
    int32_t size;     /* FFT */
    const char *type; /* encode: "png" */
} XvSigTask;

/* Functions that a plugin can call. context: what open() received. */
typedef struct XvSigHost {
    uint32_t struct_size;
    void (*error)(void *context, const char *message);
    const char *(*param)(void *context, const char *name); /* NULL if it is not set */
    /* All parameters: index 0, 1, ... until it returns NULL */
    const char *(*param_name)(void *context, int32_t index);
    /* Provides memory for a result, in the size and format of task->dst, or in those of *frame if they
     * are set: XvSignal then scales and converts it. */
    XvSigResult (*begin)(void *context, XvSigFrame *frame);
    XvSigResult (*commit)(void *context); /* the frame is complete */
    XvSigResult (*samples)(void *context, const float *const *planes, int32_t frames);
    XvSigResult (*bytes)(void *context, const void *data, size_t size);
    void (*value)(void *context, const char *name, double value);
    /* Path of a file or folder with data of the plugin, or NULL if it is missing. Valid until the next call. */
    const char *(*file)(void *context, const char *name);
} XvSigHost;

typedef struct XvSigPlugin {
    uint32_t abi; /* XVSIG_PLUGIN_ABI */
    uint32_t struct_size;
    const char *name;
    const char *version;
    const char *license;
    const char *description;
    const XvSigOperation *operations;
    int32_t operation_count;
    /* NULL, or returns 0 if the library cannot work on this computer */
    int32_t (*available)(void);
    /* Returns NULL after host->error() */
    void *(*open)(const XvSigHost *host, void *context, const XvSigTask *task);
    void (*close)(void *instance);
    /* src == NULL: end of the stream */
    XvSigResult (*video)(void *instance, const XvSigFrame *src, const XvSigFrame *reference);
    XvSigResult (*audio)(void *instance, const float *const *in, int32_t frames, const float *const *reference);
    XvSigResult (*decode)(void *instance, const void *data, size_t size);
    /* As xvSigFftForward() and xvSigFftInverse(), but the inverse without the division by the size */
    XvSigResult (*fft)(void *instance, const float *in, float *out, int32_t inverse);
} XvSigPlugin;

#if defined(_WIN32)
#define XVSIG_PLUGIN_EXPORT __declspec(dllexport)
#else
#define XVSIG_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

/* The only function that a plugin exports. */
typedef const XvSigPlugin *(*XvSigPluginEntry)(void);
#define XVSIG_PLUGIN_ENTRY "xvsig_plugin"

#ifdef __cplusplus
}
#endif

#endif
