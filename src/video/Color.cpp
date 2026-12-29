#include "Color.h"

#include <algorithm>
#include <cmath>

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

// ---- transfer functions ----------------------------------------------------------------------

static constexpr double pqM1 = 2610.0 / 16384, pqM2 = 2523.0 / 4096 * 128;
static constexpr double pqC1 = 3424.0 / 4096, pqC2 = 2413.0 / 4096 * 32, pqC3 = 2392.0 / 4096 * 32;

double pqToNits(double value)
{
    const double p = std::pow(std::max(value, 0.0), 1 / pqM2);
    return 10000 * std::pow(std::max(p - pqC1, 0.0) / (pqC2 - pqC3 * p), 1 / pqM1);
}

double nitsToPq(double nits)
{
    const double p = std::pow(std::max(nits, 0.0) / 10000, pqM1);
    return std::pow((pqC1 + pqC2 * p) / (1 + pqC3 * p), pqM2);
}

double encodeTransfer(int transfer, double light)
{
    light = std::max(light, 0.0);
    switch (transfer) {
    case XVSIG_TRANSFER_LINEAR:
        return light;
    case XVSIG_TRANSFER_SRGB:
        return light <= 0.0031308 ? light * 12.92 : 1.055 * std::pow(light, 1 / 2.4) - 0.055;
    case XVSIG_TRANSFER_GAMMA22:
        return std::pow(light, 1 / 2.2);
    case XVSIG_TRANSFER_GAMMA28:
        return std::pow(light, 1 / 2.8);
    case XVSIG_TRANSFER_HLG: { // BT.2100 OETF of scene light
        const double a = 0.17883277, b = 1 - 4 * a, c = 0.5 - a * std::log(4 * a);
        return light <= 1.0 / 12 ? std::sqrt(3 * light) : a * std::log(12 * light - b) + c;
    }
    default: // BT.1886
        return std::pow(light, 1 / 2.4);
    }
}

double decodeTransfer(int transfer, double value)
{
    value = std::max(value, 0.0);
    switch (transfer) {
    case XVSIG_TRANSFER_LINEAR:
        return value;
    case XVSIG_TRANSFER_SRGB:
        return value <= 0.0031308 * 12.92 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    case XVSIG_TRANSFER_GAMMA22:
        return std::pow(value, 2.2);
    case XVSIG_TRANSFER_GAMMA28:
        return std::pow(value, 2.8);
    case XVSIG_TRANSFER_PQ:
        return pqToNits(value) / 10000;
    case XVSIG_TRANSFER_HLG: {
        const double a = 0.17883277, b = 1 - 4 * a, c = 0.5 - a * std::log(4 * a);
        return value <= 0.5 ? value * value / 3 : (std::exp((value - c) / a) + b) / 12;
    }
    default:
        return std::pow(value, 2.4);
    }
}

// ---- primaries -------------------------------------------------------------------------------

struct Chromaticities {
    double rx, ry, gx, gy, bx, by, wx, wy;
};

static Chromaticities chromaticities(int primaries)
{
    switch (primaries) {
    case XVSIG_PRIMARIES_BT470M:
        return {0.67, 0.33, 0.21, 0.71, 0.14, 0.08, 0.31, 0.316};
    case XVSIG_PRIMARIES_BT470BG:
        return {0.64, 0.33, 0.29, 0.60, 0.15, 0.06, 0.3127, 0.3290};
    case XVSIG_PRIMARIES_BT601:
    case XVSIG_PRIMARIES_SMPTE240M:
        return {0.630, 0.340, 0.310, 0.595, 0.155, 0.070, 0.3127, 0.3290};
    case XVSIG_PRIMARIES_FILM:
        return {0.681, 0.319, 0.243, 0.692, 0.145, 0.049, 0.31, 0.316};
    case XVSIG_PRIMARIES_BT2020:
        return {0.708, 0.292, 0.170, 0.797, 0.131, 0.046, 0.3127, 0.3290};
    case XVSIG_PRIMARIES_DCI_P3:
        return {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.314, 0.351};
    case XVSIG_PRIMARIES_DISPLAY_P3:
        return {0.680, 0.320, 0.265, 0.690, 0.150, 0.060, 0.3127, 0.3290};
    case XVSIG_PRIMARIES_EBU3213:
        return {0.630, 0.340, 0.295, 0.605, 0.155, 0.077, 0.3127, 0.3290};
    default:
        return {0.640, 0.330, 0.300, 0.600, 0.150, 0.060, 0.3127, 0.3290};
    }
}

Matrix3 multiply(const Matrix3 &a, const Matrix3 &b)
{
    Matrix3 r{};
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 3; ++j)
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
    }
    return r;
}

static Matrix3 inverse(const Matrix3 &m)
{
    Matrix3 r{};
    const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
        + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    for (size_t i = 0; i < 3; ++i) {
        for (size_t j = 0; j < 3; ++j) {
            const size_t a = (j + 1) % 3, b = (j + 2) % 3, c = (i + 1) % 3, d = (i + 2) % 3;
            r[i][j] = (m[a][c] * m[b][d] - m[a][d] * m[b][c]) / det;
        }
    }
    return r;
}

Matrix3 rgbToXyz(int primaries)
{
    const Chromaticities c = chromaticities(primaries);
    const Matrix3 xyz = {{{c.rx / c.ry, c.gx / c.gy, c.bx / c.by},
                          {1, 1, 1},
                          {(1 - c.rx - c.ry) / c.ry, (1 - c.gx - c.gy) / c.gy, (1 - c.bx - c.by) / c.by}}};
    const Matrix3 inv = inverse(xyz);
    const double white[3] = {c.wx / c.wy, 1, (1 - c.wx - c.wy) / c.wy};
    Matrix3 r = xyz;
    for (size_t j = 0; j < 3; ++j) {
        const double s = inv[j][0] * white[0] + inv[j][1] * white[1] + inv[j][2] * white[2];
        for (size_t i = 0; i < 3; ++i)
            r[i][j] *= s;
    }
    return r;
}

Matrix3 primariesMatrix(int from, int to)
{
    // Different white points are adapted with the Bradford matrix, as zimg does
    const Matrix3 bradford = {{{0.8951, 0.2664, -0.1614}, {-0.7502, 1.7135, 0.0367}, {0.0389, -0.0685, 1.0296}}};
    const Chromaticities a = chromaticities(from), b = chromaticities(to);
    Matrix3 adapt = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    if (a.wx != b.wx || a.wy != b.wy) {
        const auto cone = [&](const Chromaticities &c, size_t i) {
            return bradford[i][0] * c.wx / c.wy + bradford[i][1] + bradford[i][2] * (1 - c.wx - c.wy) / c.wy;
        };
        Matrix3 scale{};
        for (size_t i = 0; i < 3; ++i)
            scale[i][i] = cone(b, i) / cone(a, i);
        adapt = multiply(inverse(bradford), multiply(scale, bradford));
    }
    return multiply(inverse(rgbToXyz(to)), multiply(adapt, rgbToXyz(from)));
}

std::array<double, 3> lumaWeights(int primaries)
{
    return rgbToXyz(primaries)[1];
}

// ---- tone curves -----------------------------------------------------------------------------

static double bt2390(double nits, double sourcePeak, double targetPeak)
{
    const double peak = nitsToPq(sourcePeak);
    const double e = std::min(nitsToPq(nits) / peak, 1.0), maxLum = nitsToPq(targetPeak) / peak;
    const double knee = std::max(1.5 * maxLum - 0.5, 0.0);
    if (e < knee)
        return nits;
    const double t = (e - knee) / (1 - knee), t2 = t * t, t3 = t2 * t;
    const double p = (2 * t3 - 3 * t2 + 1) * knee + (t3 - 2 * t2 + t) * (1 - knee) + (3 * t2 - 2 * t3) * maxLum;
    return pqToNits(p * peak);
}

static double bt2446a(double nits, double sourcePeak, double targetPeak)
{
    const double rhoHdr = 1 + 32 * std::pow(sourcePeak / 10000, 1 / 2.4), rhoSdr = 1 + 32 * std::pow(targetPeak / 10000, 1 / 2.4);
    const double y = std::pow(std::clamp(nits / sourcePeak, 0.0, 1.0), 1 / 2.4);
    const double p = std::log(1 + (rhoHdr - 1) * y) / std::log(rhoHdr);
    double c;
    if (p <= 0.7399)
        c = 1.0770 * p;
    else if (p < 0.9909)
        c = -1.1510 * p * p + 2.7811 * p - 0.6302;
    else
        c = 0.5 * p + 0.5;
    return std::pow((std::pow(rhoSdr, c) - 1) / (rhoSdr - 1), 2.4) * targetPeak;
}

static double hable(double x)
{
    const double a = 0.15, b = 0.50, c = 0.10, d = 0.20, e = 0.02, f = 0.30;
    return (x * (a * x + c * b) + d * e) / (x * (a * x + b) + d * f) - e / f;
}

double toneCurve(int method, double nits, double sourcePeak, double targetPeak)
{
    nits = std::clamp(nits, 0.0, sourcePeak);
    const double x = nits / targetPeak, peak = sourcePeak / targetPeak;
    double y;
    switch (method) {
    case XVSIG_TONEMAP_BT2390:
        y = bt2390(nits, sourcePeak, targetPeak) / targetPeak;
        break;
    case XVSIG_TONEMAP_BT2446A:
        y = bt2446a(nits, sourcePeak, targetPeak) / targetPeak;
        break;
    case XVSIG_TONEMAP_HABLE:
        y = hable(x) / hable(peak);
        break;
    case XVSIG_TONEMAP_REINHARD:
        y = x / (x + 1) * (peak + 1) / peak;
        break;
    case XVSIG_TONEMAP_MOBIUS: {
        const double j = 0.3, a = -j * j * (peak - 1) / (j * j - 2 * j + peak);
        const double b = (j * j - 2 * j * peak + peak) / std::max(peak - 1, 1e-6);
        y = x <= j ? x : (b * b + 2 * b * j + j * j) / (b - a) * (x + a) / (x + b);
        break;
    }
    default:
        y = x;
    }
    return std::min(y, 1.0) * targetPeak;
}

double inverseToneCurve(int method, double nits, double sourcePeak, double targetPeak)
{
    if (method == XVSIG_INVERSE_NONE)
        return nits;
    // The curve only grows, so that halving the interval finds its inverse
    double low = 0, high = targetPeak;
    for (int i = 0; i < 60; ++i) {
        const double mid = (low + high) / 2;
        (bt2446a(mid, targetPeak, sourcePeak) < nits ? low : high) = mid;
    }
    return (low + high) / 2;
}

} // namespace xvsig
