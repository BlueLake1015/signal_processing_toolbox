/*
 * XvSigAudio.h - sound: conversion of format, sample rate and channels, and effects.
 *
 * A "frame" is one sample of every channel. The converter handles all sample formats; the effects
 * work on interleaved 32 bit float, where full scale is -1..1.
 */
#ifndef XVSIG_AUDIO_H
#define XVSIG_AUDIO_H

#include "XvSigCommon.h"

#ifdef __cplusplus
extern "C" {
#endif

#define XVSIG_MAX_CHANNELS 8

/* ---- converter --------------------------------------------------------- */

typedef enum XvSigSampleFormat {
    XVSIG_SAMPLE_NONE = 0,
    XVSIG_SAMPLE_U8 = 1, /* interleaved */
    XVSIG_SAMPLE_S16 = 2,
    XVSIG_SAMPLE_S24 = 3, /* 3 bytes, little-endian */
    XVSIG_SAMPLE_S32 = 4,
    XVSIG_SAMPLE_F32 = 5,
    XVSIG_SAMPLE_F64 = 6,
    XVSIG_SAMPLE_S16P = 12, /* one plane per channel */
    XVSIG_SAMPLE_S32P = 14,
    XVSIG_SAMPLE_F32P = 15,
    XVSIG_SAMPLE_F64P = 16
} XvSigSampleFormat;

typedef struct XvSigAudioFormat {
    int32_t sample_format; /* XvSigSampleFormat */
    int32_t sample_rate;
    /* 1 mono, 2 stereo, 3 L R C, 4 L R BL BR, 5 L R C BL BR, 6 L R C LFE BL BR (5.1),
     * 7 L R C LFE BC SL SR, 8 L R C LFE BL BR SL SR (7.1): the order of WAV and FFmpeg */
    int32_t channels;
} XvSigAudioFormat;

typedef enum XvSigResample {
    XVSIG_RESAMPLE_BEST = 0, /* 144 dB signal to noise */
    XVSIG_RESAMPLE_MEDIUM = 1, /* 121 dB, four times faster: for playback */
    XVSIG_RESAMPLE_FAST = 2,   /* 97 dB */
    XVSIG_RESAMPLE_LINEAR = 4  /* very fast, audible errors */
} XvSigResample;

typedef enum XvSigAudioDither {
    XVSIG_AUDIO_DITHER_NONE = 0,
    XVSIG_AUDIO_DITHER_TPDF = 1,       /* the usual choice for 16 bit */
    XVSIG_AUDIO_DITHER_NOISE_SHAPED = 2 /* moves the noise to high frequencies; for the final result */
} XvSigAudioDither;

typedef struct XvSigAudioConverterOptions {
    uint32_t struct_size;
    int32_t resample; /* XvSigResample, default medium */
    int32_t dither;   /* XvSigAudioDither when the output has fewer bits, default TPDF */
    /* NULL: the coefficients of ITU-R BS.775. Else output channels * input channels gains, one row
     * for each output channel. Copied. */
    const float *mix_matrix;
} XvSigAudioConverterOptions;

typedef struct XvSigAudioConverter XvSigAudioConverter;

XVSIG_API void xvSigAudioConverterOptionsInit(XvSigAudioConverterOptions *options);
XVSIG_API XvSigResult xvSigAudioConverterCreate(const XvSigAudioFormat *in, const XvSigAudioFormat *out,
                                                const XvSigAudioConverterOptions *options, XvSigAudioConverter **converter);
XVSIG_API void xvSigAudioConverterDestroy(XvSigAudioConverter *converter);

/* The most frames that the next call can produce from in_frames. */
XVSIG_API int32_t xvSigAudioConverterMaxOutput(const XvSigAudioConverter *converter, int32_t in_frames);

/* Converts a piece of a stream. in and out: one pointer for interleaved formats, else one for each
 * channel. All input is used; out needs space for xvSigAudioConverterMaxOutput() frames. Changing the
 * sample rate delays the sound a little: call with end = 1, with the last piece or without input, to
 * get the rest. After that a new stream can begin. */
XVSIG_API XvSigResult xvSigAudioConverterProcess(XvSigAudioConverter *converter, const void *const *in, int32_t in_frames,
                                                 void *const *out, int32_t out_capacity, int32_t *out_frames, int32_t end);

/* After a seek: forgets everything. */
XVSIG_API void xvSigAudioConverterReset(XvSigAudioConverter *converter);

/* ---- equalizer --------------------------------------------------------- */

typedef enum XvSigEqType {
    XVSIG_EQ_PEAK = 0,
    XVSIG_EQ_LOW_SHELF = 1,
    XVSIG_EQ_HIGH_SHELF = 2,
    XVSIG_EQ_LOW_PASS = 3, /* the pass and notch types ignore gain_db */
    XVSIG_EQ_HIGH_PASS = 4,
    XVSIG_EQ_BAND_PASS = 5,
    XVSIG_EQ_NOTCH = 6
} XvSigEqType;

typedef struct XvSigEqBand {
    int32_t type;    /* XvSigEqType */
    float frequency; /* Hz, below half the sample rate */
    float gain_db;
    float q; /* 0: 0.7071 */
} XvSigEqBand;

typedef struct XvSigEq XvSigEq;

XVSIG_API XvSigResult xvSigEqCreate(int32_t sample_rate, int32_t channels, XvSigEq **eq);
XVSIG_API void xvSigEqDestroy(XvSigEq *eq);
/* Can be called while sound is playing: does not click when the number of bands stays the same. */
XVSIG_API XvSigResult xvSigEqSetBands(XvSigEq *eq, const XvSigEqBand *bands, int32_t count);
XVSIG_API void xvSigEqProcess(XvSigEq *eq, float *samples, int32_t frames);
XVSIG_API void xvSigEqReset(XvSigEq *eq);
/* Gain at one frequency in dB, to draw the curve. */
XVSIG_API double xvSigEqResponse(const XvSigEq *eq, double frequency);

/* ---- loudness ---------------------------------------------------------- */

/* Measurement after EBU R 128 / ITU-R BS.1770. -HUGE_VAL stands for silence. */
typedef struct XvSigLoudnessInfo {
    double integrated;  /* LUFS, everything so far */
    double momentary;   /* LUFS, last 400 ms */
    double short_term;  /* LUFS, last 3 s */
    double range;       /* LU */
    double true_peak;   /* dBTP, highest of all channels */
} XvSigLoudnessInfo;

typedef struct XvSigLoudness XvSigLoudness;

XVSIG_API XvSigResult xvSigLoudnessCreate(int32_t sample_rate, int32_t channels, XvSigLoudness **loudness);
XVSIG_API void xvSigLoudnessDestroy(XvSigLoudness *loudness);
XVSIG_API XvSigResult xvSigLoudnessAdd(XvSigLoudness *loudness, const float *samples, int32_t frames);
XVSIG_API XvSigResult xvSigLoudnessGet(XvSigLoudness *loudness, XvSigLoudnessInfo *info);

/* ---- limiter ----------------------------------------------------------- */

/* Applies a gain and keeps every sample below a ceiling without distortion, by looking 5 ms ahead.
 * The true peak between samples can be up to about 0.5 dB higher: leave that much room for it. */
typedef struct XvSigLimiter XvSigLimiter;

/* ceiling_db: for example -1. release_ms: 0 for the default of 100. */
XVSIG_API XvSigResult xvSigLimiterCreate(int32_t sample_rate, int32_t channels, float ceiling_db, float release_ms,
                                         XvSigLimiter **limiter);
XVSIG_API void xvSigLimiterDestroy(XvSigLimiter *limiter);
XVSIG_API void xvSigLimiterSetGain(XvSigLimiter *limiter, float gain_db); /* changes gradually */
/* In place. The output is delayed by xvSigLimiterLatency() frames; feed silence to get the end. */
XVSIG_API void xvSigLimiterProcess(XvSigLimiter *limiter, float *samples, int32_t frames);
XVSIG_API int32_t xvSigLimiterLatency(const XvSigLimiter *limiter);
XVSIG_API void xvSigLimiterReset(XvSigLimiter *limiter);

/* ---- speed and pitch --------------------------------------------------- */

typedef struct XvSigStretch XvSigStretch;

XVSIG_API XvSigResult xvSigStretchCreate(int32_t sample_rate, int32_t channels, XvSigStretch **stretch);
XVSIG_API void xvSigStretchDestroy(XvSigStretch *stretch);
XVSIG_API void xvSigStretchSetPitch(XvSigStretch *stretch, float semitones);
/* The speed is in_frames / out_frames, which can be different in every call. Works between about
 * half and twice the speed. The output is late by xvSigStretchLatency() frames. */
XVSIG_API XvSigResult xvSigStretchProcess(XvSigStretch *stretch, const float *in, int32_t in_frames, float *out,
                                          int32_t out_frames);
XVSIG_API int32_t xvSigStretchLatency(const XvSigStretch *stretch);
XVSIG_API void xvSigStretchReset(XvSigStretch *stretch);

/* ---- voice ------------------------------------------------------------- */

/* Cleans up a microphone signal: 16 bit mono, 8 to 48 kHz. */
typedef struct XvSigVoiceOptions {
    uint32_t struct_size;
    int32_t frame_size;       /* samples in every call, default 20 ms */
    float noise_reduction_db; /* default 15, 0: off */
    float agc_level;          /* automatic gain: level to reach, 0..1, default 0: off */
    float echo_tail_ms;       /* echo cancellation: longest echo, for example 200; default 0: off */
} XvSigVoiceOptions;

typedef struct XvSigVoice XvSigVoice;

XVSIG_API void xvSigVoiceOptionsInit(XvSigVoiceOptions *options, int32_t sample_rate);
XVSIG_API XvSigResult xvSigVoiceCreate(int32_t sample_rate, const XvSigVoiceOptions *options, XvSigVoice **voice);
XVSIG_API void xvSigVoiceDestroy(XvSigVoice *voice);
/* frame_size samples of the microphone, in place. playback: what the loudspeaker played at that
 * time; only for echo cancellation, else NULL. */
XVSIG_API XvSigResult xvSigVoiceProcess(XvSigVoice *voice, int16_t *samples, const int16_t *playback);

/* ---- Fourier transform ------------------------------------------------- */

/* Of `size` real samples: a multiple of 32 without prime factors above 5. */
typedef struct XvSigFft XvSigFft;

XVSIG_API XvSigResult xvSigFftCreate(int32_t size, XvSigFft **fft);
XVSIG_API void xvSigFftDestroy(XvSigFft *fft);
/* spectrum: size / 2 + 1 complex numbers (re, im), from 0 Hz to half the sample rate. */
XVSIG_API void xvSigFftForward(XvSigFft *fft, const float *samples, float *spectrum);
/* The reverse, including the division by `size`. */
XVSIG_API void xvSigFftInverse(XvSigFft *fft, const float *spectrum, float *samples);

#ifdef __cplusplus
}
#endif

#endif
