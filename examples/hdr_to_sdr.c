/* Converts an HDR10 picture, as a decoder delivers it, to a smaller SDR picture for the screen.
 * Plain C; the picture here is a gray ramp from black to 1000 cd/m2. */
#include <XvSignal/XvSignal.h>

#include <stdio.h>

static int check(XvSigResult result)
{
    if (result != XVSIG_OK)
        fprintf(stderr, "XvSignal: %s\n", xvSigLastError());
    return result == XVSIG_OK;
}

int main(void)
{
    XvSigFrame hdr = {0}, sdr = {0};
    XvSigVideoOptions options;
    XvSigVideo *video = NULL;
    int x, y, ok;

    hdr.width = 3840, hdr.height = 2160, hdr.format = XVSIG_PIX_P010;
    hdr.color.transfer = XVSIG_TRANSFER_PQ; /* BT.2020 follows from that */
    hdr.max_cll = 1000;
    sdr.width = 1920, sdr.height = 1080, sdr.format = XVSIG_PIX_BGRA;

    /* With a real decoder set data and stride to its memory instead */
    if (!check(xvSigFrameAlloc(&hdr)) || !check(xvSigFrameAlloc(&sdr)))
        return 1;
    for (y = 0; y < hdr.height; ++y) {
        uint16_t *row = (uint16_t *)((uint8_t *)hdr.data[0] + y * hdr.stride[0]);
        for (x = 0; x < hdr.width; ++x)
            row[x] = (uint16_t)((64 + 659 * x / hdr.width) << 6); /* 75% PQ */
    }
    for (y = 0; y < hdr.height / 2; ++y) {
        uint16_t *row = (uint16_t *)((uint8_t *)hdr.data[1] + y * hdr.stride[1]);
        for (x = 0; x < hdr.width; ++x)
            row[x] = 512 << 6;
    }

    xvSigVideoOptionsInit(&options);
    options.sharpen = XVSIG_SHARPEN_CAS;
    options.sharpen_amount = 0.3f;
    ok = check(xvSigVideoCreate(&options, &video)) && check(xvSigVideoProcess(video, &hdr, &sdr));
    if (ok) {
        const uint8_t *row = (const uint8_t *)sdr.data[0] + 540 * sdr.stride[0];
        printf("%s\nblack %d, 25%% %d, middle %d, 75%% %d, white %d\n", xvSigVideoDescribe(video), row[0], row[480 * 4], row[960 * 4],
               row[1440 * 4], row[1919 * 4]);
    }
    xvSigVideoDestroy(video);
    xvSigFrameFree(&hdr);
    xvSigFrameFree(&sdr);
    return ok ? 0 : 1;
}
