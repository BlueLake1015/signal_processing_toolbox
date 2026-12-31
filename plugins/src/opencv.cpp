#include <XvSignal/XvSigPlugin.hpp>

#include <opencv2/imgproc.hpp>
#include <opencv2/photo.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// Memory of a frame, or of one plane of RGBPF32, without copying it
static cv::Mat matrix(const XvSigFrame &f, int plane = 0)
{
    if (f.format == XVSIG_PIX_RGBPF32)
        return cv::Mat(f.height, f.width, CV_32FC1, f.data[plane], size_t(f.stride[plane]));
    const int type = f.format == XVSIG_PIX_GRAY8 ? CV_8UC1 : f.format == XVSIG_PIX_BGR24 || f.format == XVSIG_PIX_RGB24 ? CV_8UC3 : f.format == XVSIG_PIX_RGBA16 ? CV_16UC4 : f.format == XVSIG_PIX_RGBAF32 ? CV_32FC4 : CV_8UC4;
    return cv::Mat(f.height, f.width, type, f.data[0], size_t(f.stride[0]));
}

// Most filters of OpenCV use one thread. In strips they use all, and the data stays in the cache. A filter
// sees the rows around its strip.
template <class Function>
static void inStrips(const cv::Mat &in, cv::Mat &out, Function &&function)
{
    const int rows = 8;
    cv::parallel_for_({0, (in.rows + rows - 1) / rows}, [&](const cv::Range &range) {
        for (int i = range.start; i < range.end; ++i) {
            const cv::Range strip(i * rows, std::min((i + 1) * rows, in.rows));
            cv::Mat result = out.rowRange(strip);
            function(in.rowRange(strip), result);
        }
    });
}

// Contrast adaptive sharpening, the formula of ffx_cas.h of AMD FidelityFX (MIT licence) for pictures
// in float: less where the contrast already is high
static void cas(const cv::Mat &in, cv::Mat &out, double amount)
{
    const cv::Mat cross = cv::getStructuringElement(cv::MORPH_CROSS, {3, 3}), square = cv::getStructuringElement(cv::MORPH_RECT, {3, 3});
    cv::Mat low, high, more, room, weight, sum;
    // The neighbours above, below, left and right count twice, those in the corners once
    cv::erode(in, low, cross, {-1, -1}, 1, cv::BORDER_REPLICATE), cv::erode(in, more, square, {-1, -1}, 1, cv::BORDER_REPLICATE);
    low += more;
    cv::dilate(in, high, cross, {-1, -1}, 1, cv::BORDER_REPLICATE), cv::dilate(in, more, square, {-1, -1}, 1, cv::BORDER_REPLICATE);
    high += more;
    cv::subtract(cv::Scalar::all(2), high, room);
    cv::min(room, low, room);
    cv::max(high, 1e-6, high);
    cv::divide(room, high, weight);
    cv::max(weight, 0, weight);
    cv::min(weight, 1, weight);
    cv::sqrt(weight, weight);
    weight *= -amount / 5;
    static float neighbours[9] = {0, 1, 0, 1, 0, 1, 0, 1, 0};
    cv::filter2D(in, sum, -1, cv::Mat(3, 3, CV_32F, neighbours), {-1, -1}, 0, cv::BORDER_REPLICATE);
    cv::multiply(sum, weight, sum);
    sum += in;
    weight.convertTo(weight, -1, 4, 1);
    cv::divide(sum, weight, out);
}

class Filter : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        const cv::Mat in = matrix(*src);
        cv::Mat out = matrix(dst);
        const std::string op = operation();
        const double strength = number("strength", 0.5);
        if (op == "resize") {
            const bool smaller = dst.width * dst.height < src->width * src->height;
            const int filter = choice<int>("filter", smaller ? "area" : "cubic", {{"nearest", cv::INTER_NEAREST}, {"linear", cv::INTER_LINEAR}, {"cubic", cv::INTER_CUBIC}, {"area", cv::INTER_AREA}, {"lanczos", cv::INTER_LANCZOS4}});
            cv::resize(in, out, out.size(), 0, 0, filter);
        } else if (op == "blur") {
            inStrips(in, out, [&](const cv::Mat &from, cv::Mat &to) { cv::GaussianBlur(from, to, {}, 0.3 + 5 * strength, 0, cv::BORDER_REPLICATE); });
        } else if (op == "sharpen") {
            const bool adaptive = choice<int>("method", "unsharp", {{"unsharp", 0}, {"cas", 1}}) != 0;
            const double amount = number("amount", strength * 2), radius = number("radius", 1);
            for (int p = 0; p < (src->format == XVSIG_PIX_RGBPF32 ? 3 : 1); ++p) {
                cv::Mat from = matrix(*src, p), to = matrix(dst, p);
                if (adaptive && from.depth() != CV_32F) {
                    from.convertTo(m_temp, CV_32F, 1 / white(from));
                    from = m_temp;
                }
                inStrips(from, to, [&](const cv::Mat &source, cv::Mat &result) {
                    cv::Mat work;
                    if (adaptive) {
                        cas(source, work, strength);
                        work.convertTo(result, result.type(), white(result));
                    } else {
                        cv::GaussianBlur(source, work, {}, radius, 0, cv::BORDER_REPLICATE);
                        cv::addWeighted(source, 1 + amount, work, -amount, 0, result);
                    }
                    if (result.depth() == CV_32F) // whole numbers have limits of their own
                        cv::max(result, 0, result), cv::min(result, 1, result);
                    if (result.channels() == 4 && result.depth() == source.depth()) // alpha stays as it is
                        cv::mixChannels({source}, {result}, {3, 3});
                });
            }
        } else if (op == "tonemap") {
            cv::cvtColor(in, m_temp, cv::COLOR_RGBA2BGR);
            const float saturation = float(number("saturation", 1));
            const int curve = choice<int>("curve", "reinhard", {{"reinhard", 0}, {"drago", 1}, {"mantiuk", 2}});
            cv::Mat result;
            if (curve == 0)
                cv::createTonemapReinhard(1, float(number("intensity", 0)), float(number("light", 0)), float(number("color", 0)))->process(m_temp, result);
            else if (curve == 1)
                cv::createTonemapDrago(1, saturation, float(number("bias", 0.85)))->process(m_temp, result);
            else
                cv::createTonemapMantiuk(1, float(number("scale", 0.7)), saturation)->process(m_temp, result);
            cv::cvtColor(result, out, cv::COLOR_BGR2RGBA);
        } else {
            const int method = choice<int>("method", "nlmeans", {{"nlmeans", 0}, {"bilateral", 1}, {"median", 2}});
            const bool fine = src->format == XVSIG_PIX_RGBPF32; // else BGR with 8 bits
            if (fine && method == 1) { // in strips from the beginning to the end
                const cv::Mat planes[3] = {matrix(*src, 0), matrix(*src, 1), matrix(*src, 2)};
                m_temp.create(src->height, src->width, CV_32FC3);
                inStrips(planes[0], m_temp, [&](const cv::Mat &from, cv::Mat &to) {
                    const cv::Range rows = rowsOf(from);
                    cv::merge(std::vector<cv::Mat>{from, planes[1].rowRange(rows), planes[2].rowRange(rows)}, to);
                });
                cv::Mat first = matrix(dst, 0), second = matrix(dst, 1), third = matrix(dst, 2);
                inStrips(m_temp, first, [&](const cv::Mat &from, cv::Mat &to) {
                    cv::Mat work;
                    cv::bilateralFilter(from, work, 5, (10 + strength * 80) / 255, 2, cv::BORDER_REPLICATE);
                    std::vector<cv::Mat> result = {to, second.rowRange(rowsOf(from)), third.rowRange(rowsOf(from))};
                    cv::split(work, result);
                });
                commit();
                return;
            }
            cv::Mat picture = in, result = out;
            if (fine) {
                cv::merge(std::vector<cv::Mat>{matrix(*src, 2), matrix(*src, 1), matrix(*src, 0)}, picture);
                if (method == 0) // which only works with 8 bits
                    picture.convertTo(picture, CV_8U, 255);
                result = cv::Mat();
            }
            if (method == 0)
                cv::fastNlMeansDenoisingColored(picture, result, float(1 + strength * 14), float(1 + strength * 14), 5, 15);
            else if (method == 1)
                cv::bilateralFilter(picture, result, 5, 10 + strength * 80, 2, cv::BORDER_REPLICATE);
            else
                cv::medianBlur(picture, result, strength > 0.5 ? 5 : 3);
            if (fine) {
                if (method == 0)
                    result.convertTo(result, CV_32F, 1 / 255.0);
                std::vector<cv::Mat> planes = {matrix(dst, 2), matrix(dst, 1), matrix(dst, 0)};
                cv::split(result, planes);
            }
        }
        if (out.data != dst.data[0])
            xvsig::fail("OpenCV changed the size or type of the result");
        commit();
    }

    // Where a strip is in its picture
    static cv::Range rowsOf(const cv::Mat &strip)
    {
        cv::Size whole;
        cv::Point offset;
        strip.locateROI(whole, offset);
        return {offset.y, offset.y + strip.rows};
    }
    static double white(const cv::Mat &m) { return m.depth() == CV_8U ? 255 : m.depth() == CV_16U ? 65535 : 1; }
    cv::Mat m_temp;
};

// PSNR and SSIM of every plane, and PSNR of all samples together
class Compare : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *reference) override
    {
        if (!src)
            return;
        const int f = src->format;
        const bool gray = f >= XVSIG_PIX_GRAY8 && f <= XVSIG_PIX_GRAY16, yuv = f <= XVSIG_PIX_I444P16;
        const int halfWidth = yuv && (f - XVSIG_PIX_I420) % 3 < 2, halfHeight = yuv && (f - XVSIG_PIX_I420) % 3 == 0;
        const bool isFloat = f == XVSIG_PIX_RGBPF32, bytes = f == XVSIG_PIX_GRAY8 || f <= XVSIG_PIX_I444 || f == XVSIG_PIX_RGBP;
        const int step = yuv ? (f - XVSIG_PIX_I420) / 3 : gray ? f - XVSIG_PIX_GRAY8 : f - XVSIG_PIX_RGBP; // 8, 10, 12 and 16 bits
        const double peak = isFloat ? 1 : double((1 << (step == 3 ? 16 : 8 + 2 * step)) - 1);
        double squares = 0, samples = 0;
        for (int p = 0; p < (gray ? 1 : 3); ++p) {
            const int w = p ? (src->width + halfWidth) >> halfWidth : src->width, h = p ? (src->height + halfHeight) >> halfHeight : src->height;
            const auto plane = [&](const XvSigFrame &frame) { return cv::Mat(h, w, isFloat ? CV_32F : bytes ? CV_8U : CV_16U, frame.data[p], size_t(frame.stride[p])); };
            const cv::Mat a = plane(*src), b = plane(*reference);
            const double error = cv::norm(a, b, cv::NORM_L2SQR), count = double(w) * h;
            squares += error, samples += count;
            const double noise = psnr(error, count, peak), similar = ssim(a, b, peak);
            value(("psnr_" + std::to_string(p)).c_str(), noise);
            value(("ssim_" + std::to_string(p)).c_str(), similar);
            if (p == 0)
                value("psnr_y", noise), value("ssim", similar);
        }
        value("psnr", psnr(squares, samples, peak));
    }
    static double psnr(double squares, double samples, double peak) { return squares == 0 ? 100 : std::min(100.0, 10 * std::log10(peak * peak * samples / squares)); }
    // Of windows of 8x8 samples, as in libyuv and FFmpeg
    static double ssim(const cv::Mat &first, const cv::Mat &second, double peak)
    {
        if (first.cols <= 8 || first.rows <= 8)
            return 1;
        cv::Mat a, b, aa, bb, ab;
        first.convertTo(a, CV_64F, 1 / peak), second.convertTo(b, CV_64F, 1 / peak);
        const cv::Rect inside(4, 4, first.cols - 7, first.rows - 7); // windows that are completely in the picture
        const auto mean = [&](const cv::Mat &m) {
            cv::Mat result;
            cv::boxFilter(m, result, -1, {8, 8});
            return cv::Mat(result, inside);
        };
        cv::multiply(a, a, aa), cv::multiply(b, b, bb), cv::multiply(a, b, ab);
        const cv::Mat ma = mean(a), mb = mean(b);
        const cv::Mat product = ma.mul(mb), squares = ma.mul(ma) + mb.mul(mb);
        const cv::Mat both = 2 * (mean(ab) - product) + 0.0009, each = mean(aa) + mean(bb) - squares + 0.0009;
        cv::Mat result;
        cv::divide(cv::Mat(2 * product + 0.0001).mul(both), cv::Mat(squares + 0.0001).mul(each), result);
        return cv::mean(result)[0];
    }
};

using xvsig::videoOp;
XVSIG_PLUGIN("opencv", CV_VERSION, "Apache-2.0", "Computer vision library",
             {videoOp<Filter>("resize", 45, "filter=nearest|linear|cubic|area|lanczos (area if smaller, else cubic)", {XVSIG_PIX_BGR24, XVSIG_PIX_RGB24, XVSIG_PIX_BGRA, XVSIG_PIX_RGBA, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32}, XVSIG_OP_RESIZES),
              videoOp<Filter>("sharpen", 50, "strength=0..1 (0.5)\nmethod=unsharp|cas (unsharp)\nradius=0.3..10 (1) unsharp\namount=-1..5 (2 * strength) unsharp; -1 blurs", {XVSIG_PIX_BGR24, XVSIG_PIX_RGB24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32, XVSIG_PIX_RGBPF32}),
              videoOp<Filter>("blur", 50, "strength=0..1 (0.5)", {XVSIG_PIX_BGR24, XVSIG_PIX_RGB24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32}),
              videoOp<Filter>("denoise", 50, "strength=0..1 (0.5)\nmethod=nlmeans|bilateral|median (nlmeans)", {XVSIG_PIX_BGR24, XVSIG_PIX_RGBPF32}),
              videoOp<Compare>("compare", 30, "", {XVSIG_PIX_I420, XVSIG_PIX_I422, XVSIG_PIX_I444, XVSIG_PIX_I420P10, XVSIG_PIX_I422P10, XVSIG_PIX_I444P10, XVSIG_PIX_I420P12, XVSIG_PIX_I422P12, XVSIG_PIX_I444P12,
                                                   XVSIG_PIX_I420P16, XVSIG_PIX_I422P16, XVSIG_PIX_I444P16, XVSIG_PIX_GRAY8, XVSIG_PIX_GRAY10, XVSIG_PIX_GRAY12, XVSIG_PIX_GRAY16,
                                                   XVSIG_PIX_RGBP, XVSIG_PIX_RGBP10, XVSIG_PIX_RGBP12, XVSIG_PIX_RGBP16, XVSIG_PIX_RGBPF32}, XVSIG_OP_REFERENCE | XVSIG_OP_NO_OUTPUT),
              videoOp<Filter>("tonemap", 25, "curve=reinhard|drago|mantiuk (reinhard)\nsaturation=0..2 (1)\nintensity=-8..8 (0) reinhard\nlight=0..1 (0) reinhard: adapts to each pixel\ncolor=0..1 (0) reinhard\nbias=0.7..0.9 (0.85) drago\nscale=0.6..0.9 (0.7) mantiuk", {XVSIG_PIX_RGBAF32}, XVSIG_OP_LINEAR)})
