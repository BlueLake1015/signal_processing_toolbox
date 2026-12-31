#include "Color.h"

namespace xvsig {

bool isHdr(int transfer)
{
    return transfer == XVSIG_TRANSFER_PQ || transfer == XVSIG_TRANSFER_HLG;
}

bool isWideGamut(int primaries)
{
    return primaries == XVSIG_PRIMARIES_BT2020 || primaries == XVSIG_PRIMARIES_DCI_P3 || primaries == XVSIG_PRIMARIES_DISPLAY_P3
        || primaries == XVSIG_PRIMARIES_FILM || primaries == XVSIG_PRIMARIES_BT470M;
}

static bool unspecified(int value)
{
    return value == 0 || value == 2;
}

static int lightOf(int transfer)
{
    switch (transfer) { // all shown with the gamma of BT.1886
    case XVSIG_TRANSFER_BT601:
    case XVSIG_TRANSFER_SMPTE240M:
    case XVSIG_TRANSFER_BT2020_10:
    case XVSIG_TRANSFER_BT2020_12:
        return XVSIG_TRANSFER_BT709;
    default:
        return transfer;
    }
}

bool sameLight(const XvSigColor &a, const XvSigColor &b)
{
    const auto primaries = [](int p) { return p == XVSIG_PRIMARIES_SMPTE240M ? int(XVSIG_PRIMARIES_BT601) : p; };
    return lightOf(a.transfer) == lightOf(b.transfer) && primaries(a.primaries) == primaries(b.primaries);
}

static int matrixFor(int primaries)
{
    switch (primaries) {
    case XVSIG_PRIMARIES_BT2020:
        return XVSIG_MATRIX_BT2020;
    case XVSIG_PRIMARIES_BT470BG:
    case XVSIG_PRIMARIES_BT601:
        return XVSIG_MATRIX_BT601;
    default:
        return XVSIG_MATRIX_BT709;
    }
}

static int chromaLocation(const XvSigColor &color, const FormatInfo &format)
{
    if (color.chroma_location != XVSIG_CHROMA_UNSPECIFIED)
        return color.chroma_location;
    return color.primaries == XVSIG_PRIMARIES_BT2020 && format.subH ? XVSIG_CHROMA_TOP_LEFT : XVSIG_CHROMA_LEFT;
}

static int defaultRange(const FormatInfo &format)
{
    return format.family == Family::Yuv ? XVSIG_RANGE_LIMITED : XVSIG_RANGE_FULL;
}

XvSigColor resolveSource(const XvSigFrame &frame, const FormatInfo &format, const XvSigColor &destination)
{
    XvSigColor c = frame.color;
    const bool sd = frame.height <= 576;
    if (format.family == Family::Rgb) {
        // RGB of which nothing is known, for example from the screen, becomes SDR video unchanged
        if (unspecified(c.transfer) && unspecified(c.primaries) && !isHdr(destination.transfer)
            && destination.transfer != XVSIG_TRANSFER_LINEAR && !isWideGamut(destination.primaries)) {
            c.transfer = destination.transfer;
            c.primaries = destination.primaries;
        }
        if (unspecified(c.transfer))
            c.transfer = XVSIG_TRANSFER_SRGB;
        if (unspecified(c.primaries))
            c.primaries = isHdr(c.transfer) ? XVSIG_PRIMARIES_BT2020 : XVSIG_PRIMARIES_BT709;
        c.matrix = 0;
    } else {
        if (unspecified(c.primaries)) {
            if (isHdr(c.transfer) || c.matrix == XVSIG_MATRIX_BT2020 || c.matrix == XVSIG_MATRIX_ICTCP)
                c.primaries = XVSIG_PRIMARIES_BT2020;
            else if (c.matrix == XVSIG_MATRIX_BT709 || (unspecified(c.matrix) && !sd))
                c.primaries = XVSIG_PRIMARIES_BT709;
            else
                c.primaries = frame.height == 576 ? XVSIG_PRIMARIES_BT470BG : XVSIG_PRIMARIES_BT601;
        }
        if (unspecified(c.matrix))
            c.matrix = matrixFor(c.primaries);
        if (unspecified(c.transfer))
            c.transfer = XVSIG_TRANSFER_BT709;
    }
    if (c.range == XVSIG_RANGE_UNSPECIFIED)
        c.range = defaultRange(format);
    c.chroma_location = chromaLocation(c, format);
    return c;
}

XvSigColor resolveDestination(const XvSigFrame &frame, const FormatInfo &format, const XvSigColor &source,
                              const FormatInfo &sourceFormat)
{
    XvSigColor c = frame.color;
    if (unspecified(c.transfer)) {
        const bool simpleDisplay = format.family == Family::Rgb && format.depth == 8;
        c.transfer = isHdr(source.transfer) && simpleDisplay ? int(XVSIG_TRANSFER_BT709) : source.transfer;
    }
    if (unspecified(c.primaries)) {
        const bool sdr2020 = c.transfer == XVSIG_TRANSFER_BT2020_10 || c.transfer == XVSIG_TRANSFER_BT2020_12
            || c.matrix == XVSIG_MATRIX_BT2020;
        if (isHdr(c.transfer) && !isHdr(source.transfer))
            c.primaries = XVSIG_PRIMARIES_BT2020;
        else if (isHdr(source.transfer) && !isHdr(c.transfer) && c.transfer != XVSIG_TRANSFER_LINEAR)
            c.primaries = sdr2020 ? XVSIG_PRIMARIES_BT2020 : XVSIG_PRIMARIES_BT709;
        else
            c.primaries = source.primaries;
    }
    if (format.family == Family::Rgb) {
        c.matrix = 0;
    } else if (unspecified(c.matrix)) {
        const bool same = sourceFormat.family != Family::Rgb && c.primaries == source.primaries
            && (source.matrix != XVSIG_MATRIX_ICTCP || isHdr(c.transfer));
        c.matrix = same ? source.matrix : matrixFor(c.primaries);
    }
    if (c.range == XVSIG_RANGE_UNSPECIFIED)
        c.range = format.family == sourceFormat.family ? source.range : defaultRange(format);
    if (c.chroma_location == XVSIG_CHROMA_UNSPECIFIED && sourceFormat.subW && c.primaries == source.primaries)
        c.chroma_location = source.chroma_location;
    c.chroma_location = chromaLocation(c, format);
    return c;
}

} // namespace xvsig
