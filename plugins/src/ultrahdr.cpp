#include <XvSignal/XvSigPlugin.hpp>

#include <ultrahdr_api.h>

#include <cstring>

static void check(const uhdr_error_info_t &e)
{
    if (e.error_code != UHDR_CODEC_OK)
        xvsig::fail(e.has_detail ? e.detail : "error " + std::to_string(int(e.error_code)));
}

class Encode : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        const std::unique_ptr<uhdr_codec_private_t, void (*)(uhdr_codec_private_t *)> encoder(uhdr_create_encoder(), uhdr_release_encoder);
        if ((src->width | src->height) & 1)
            throw std::invalid_argument("width and height have to be even");
        uhdr_raw_image_t image{};
        const bool half = src->format == XVSIG_PIX_RGBAF16;
        image.fmt = half ? UHDR_IMG_FMT_64bppRGBAHalfFloat : UHDR_IMG_FMT_32bppRGBA1010102;
        image.cg = src->color.primaries == XVSIG_PRIMARIES_BT2020 ? UHDR_CG_BT_2100 : src->color.primaries == XVSIG_PRIMARIES_DISPLAY_P3 ? UHDR_CG_DISPLAY_P3 : UHDR_CG_BT_709;
        image.ct = src->color.transfer == XVSIG_TRANSFER_PQ ? UHDR_CT_PQ : src->color.transfer == XVSIG_TRANSFER_HLG ? UHDR_CT_HLG : UHDR_CT_LINEAR;
        if (image.ct == UHDR_CT_LINEAR && src->color.transfer != XVSIG_TRANSFER_LINEAR)
            throw std::invalid_argument("Ultra HDR needs an HDR picture: PQ, HLG, or linear RGBAF16");
        image.range = UHDR_CR_FULL_RANGE;
        image.w = unsigned(src->width), image.h = unsigned(src->height);
        image.planes[0] = src->data[0];
        image.stride[0] = unsigned(src->stride[0] / (half ? 8 : 4));
        check(uhdr_enc_set_raw_image(encoder.get(), &image, UHDR_HDR_IMG));
        check(uhdr_enc_set_quality(encoder.get(), int(number("quality", 95)), UHDR_BASE_IMG));
        check(uhdr_enc_set_quality(encoder.get(), int(number("gain_quality", 95)), UHDR_GAIN_MAP_IMG));
        check(uhdr_encode(encoder.get()));
        const uhdr_compressed_image_t *file = uhdr_get_encoded_stream(encoder.get());
        if (!file)
            xvsig::fail("no result");
        bytes(file->data, file->data_sz);
    }
};

class Decode : public xvsig::Instance {
    void decode(const void *data, size_t size) override
    {
        if (!is_uhdr_image(const_cast<void *>(data), int(size)))
            xvsig::fail("not an Ultra HDR file");
        const std::unique_ptr<uhdr_codec_private_t, void (*)(uhdr_codec_private_t *)> decoder(uhdr_create_decoder(), uhdr_release_decoder);
        uhdr_compressed_image_t file{const_cast<void *>(data), size, size, UHDR_CG_UNSPECIFIED, UHDR_CT_UNSPECIFIED, UHDR_CR_UNSPECIFIED};
        check(uhdr_dec_set_image(decoder.get(), &file));
        check(uhdr_dec_set_out_img_format(decoder.get(), UHDR_IMG_FMT_32bppRGBA1010102));
        check(uhdr_dec_set_out_color_transfer(decoder.get(), UHDR_CT_PQ));
        check(uhdr_decode(decoder.get()));
        const uhdr_raw_image_t *image = uhdr_get_decoded_image(decoder.get());
        if (!image)
            xvsig::fail("the file is damaged");
        XvSigFrame frame{};
        frame.width = int(image->w), frame.height = int(image->h), frame.format = XVSIG_PIX_RGB10A2;
        frame.color.transfer = XVSIG_TRANSFER_PQ;
        frame.color.primaries = image->cg == UHDR_CG_BT_2100 ? XVSIG_PRIMARIES_BT2020 : image->cg == UHDR_CG_DISPLAY_P3 ? XVSIG_PRIMARIES_DISPLAY_P3 : XVSIG_PRIMARIES_BT709;
        frame = begin(frame);
        for (unsigned y = 0; y < image->h; ++y)
            std::memcpy(static_cast<uint8_t *>(frame.data[0]) + ptrdiff_t(y) * frame.stride[0], static_cast<const uint8_t *>(image->planes[0]) + size_t(y) * image->stride[0] * 4, size_t(image->w) * 4);
        commit();
    }
};

XVSIG_PLUGIN("ultrahdr", "2.0.2", "Apache-2.0", "JPEG files that are HDR on new screens and SDR on old ones",
             {xvsig::decodeOp<Decode>(90), xvsig::encodeOp<Encode>(90, "type=ultrahdr\nquality=0..100 (95)\ngain_quality=0..100 (95) of the brightness map", {XVSIG_PIX_RGB10A2, XVSIG_PIX_RGBAF16})})
