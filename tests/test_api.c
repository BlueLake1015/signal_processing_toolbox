/* The interface in plain C: compiles as C99, refuses wrong arguments, accepts older option structs */
#include <XvSignal/XvSignal.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures = 0;

static void expect(XvSigResult result, XvSigResult wanted, const char *what)
{
    const int ok = result == wanted && (wanted == XVSIG_OK || xvSigLastError()[0]);
    printf("%s %s: %d %s\n", ok ? "ok    " : "FAILED", what, (int)result, result == XVSIG_OK ? "" : xvSigLastError());
    failures += !ok;
}

int main(void)
{
    XvSigVideoOptions options;
    XvSigVideo *video = NULL;
    XvSigFrame a, b;
    size_t size = 0;
    memset(&a, 0, sizeof(a));
    a.width = 64, a.height = 32, a.format = XVSIG_PIX_NV12;
    b = a;
    b.format = XVSIG_PIX_BGRA;
    expect(xvSigFrameLayout(&a, NULL, 1, &size), XVSIG_OK, "layout");
    if (size != 64 * 32 * 3 / 2)
        ++failures, printf("FAILED size %d\n", (int)size);
    expect(xvSigFrameLayout(&a, NULL, 3, &size), XVSIG_ERR_INVALID, "alignment of 3");
    expect(xvSigFrameAlloc(&a), XVSIG_OK, "alloc");
    expect(xvSigFrameAlloc(&b), XVSIG_OK, "alloc");
    memset(a.data[0], 128, 64 * 32), memset(a.data[1], 128, 64 * 16);

    expect(xvSigVideoCreate(NULL, &video), XVSIG_OK, "create with defaults");
    expect(xvSigVideoProcess(video, &a, &b), XVSIG_OK, "process");
    expect(xvSigVideoProcess(video, &a, NULL), XVSIG_ERR_INVALID, "no destination");
    expect(xvSigVideoProcess(NULL, &a, &b), XVSIG_ERR_INVALID, "no object");
    b.stride[0] = 10;
    expect(xvSigVideoProcess(video, &a, &b), XVSIG_ERR_INVALID, "stride too small");
    b.stride[0] = 256;
    b.format = 999;
    expect(xvSigVideoProcess(video, &a, &b), XVSIG_ERR_INVALID, "unknown format");
    b.format = XVSIG_PIX_BGRA;

    xvSigVideoOptionsInit(&options);
    options.sharpen = XVSIG_SHARPEN_CAS;
    options.sharpen_amount = 7;
    expect(xvSigVideoSetOptions(video, &options), XVSIG_ERR_INVALID, "too sharp");
    options.sharpen_amount = 0.5f;
    options.gamma = NAN;
    expect(xvSigVideoSetOptions(video, &options), XVSIG_ERR_INVALID, "gamma is not a number");
    options.gamma = 1;
    options.crop_width = 1000, options.crop_height = 10;
    expect(xvSigVideoSetOptions(video, &options), XVSIG_OK, "options");
    expect(xvSigVideoProcess(video, &a, &b), XVSIG_ERR_INVALID, "crop outside");
    options.crop_width = options.crop_height = 0;
    options.struct_size = 0;
    expect(xvSigVideoSetOptions(video, &options), XVSIG_ERR_INVALID, "no initialization");
    options.struct_size = (uint32_t)offsetof(XvSigVideoOptions, denoise); /* a program made for an older version */
    options.denoise = 99;
    expect(xvSigVideoSetOptions(video, &options), XVSIG_OK, "shorter options");
    expect(xvSigVideoProcess(video, &a, &b), XVSIG_OK, "process again");
    xvSigVideoDestroy(video);
    xvSigVideoDestroy(NULL);
    xvSigFrameFree(&a);
    xvSigFrameFree(&b);
    xvSigFrameFree(&b);

    {
        XvSigAudioFormat in = {XVSIG_SAMPLE_S16, 44100, 2}, out = {XVSIG_SAMPLE_F32, 48000, 2};
        XvSigAudioConverter *converter = NULL;
        int16_t samples[200] = {0};
        float result[2000];
        const void *from = samples;
        void *to = result;
        int32_t made = 0;
        expect(xvSigAudioConverterCreate(&in, &out, NULL, &converter), XVSIG_OK, "audio converter");
        expect(xvSigAudioConverterProcess(converter, &from, 100, &to, 5, &made, 0), XVSIG_ERR_INVALID, "too little space");
        expect(xvSigAudioConverterProcess(converter, &from, 100, &to, 1000, &made, 1), XVSIG_OK, "audio");
        xvSigAudioConverterDestroy(converter);
        in.channels = 9;
        expect(xvSigAudioConverterCreate(&in, &out, NULL, &converter), XVSIG_ERR_INVALID, "9 channels");
    }
    printf("%d failed. %s\n", failures, xvSigBuildInfo());
    return failures != 0;
}
