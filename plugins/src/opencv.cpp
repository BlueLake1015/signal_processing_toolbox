#include <XvSignal/XvSigPlugin.hpp>

#include <opencv2/imgproc.hpp>
#include <opencv2/photo.hpp>

#include <cmath>

// Memory of a frame, without copying it
static cv::Mat matrix(const XvSigFrame &f)
{
    const int type = f.format == XVSIG_PIX_GRAY8 ? CV_8UC1 : f.format == XVSIG_PIX_BGR24 || f.format == XVSIG_PIX_RGB24 ? CV_8UC3 : f.format == XVSIG_PIX_RGBA16 ? CV_16UC4 : f.format == XVSIG_PIX_RGBAF32 ? CV_32FC4 : CV_8UC4;
    return cv::Mat(f.height, f.width, type, f.data[0], size_t(f.stride[0]));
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
            cv::GaussianBlur(in, out, {}, 0.3 + 5 * strength, 0, cv::BORDER_REPLICATE);
        } else if (op == "sharpen") {
            cv::GaussianBlur(in, m_temp, {}, number("radius", 1), 0, cv::BORDER_REPLICATE);
            cv::addWeighted(in, 1 + strength * 2, m_temp, -strength * 2, 0, out);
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
            switch (choice<int>("method", "nlmeans", {{"nlmeans", 0}, {"bilateral", 1}, {"median", 2}})) {
            case 0:
                cv::fastNlMeansDenoisingColored(in, out, float(1 + strength * 14), float(1 + strength * 14), 5, 15);
                break;
            case 1:
                cv::bilateralFilter(in, out, 7, 10 + strength * 80, 3);
                break;
            default:
                cv::medianBlur(in, out, strength > 0.5 ? 5 : 3);
            }
        }
        if (out.data != dst.data[0])
            xvsig::fail("OpenCV changed the size or type of the result");
        commit();
    }
    cv::Mat m_temp;
};

using xvsig::videoOp;
XVSIG_PLUGIN("opencv", CV_VERSION, "Apache-2.0", "Computer vision library",
             {videoOp<Filter>("resize", 45, "filter=nearest|linear|cubic|area|lanczos (area if smaller, else cubic)", {XVSIG_PIX_BGR24, XVSIG_PIX_RGB24, XVSIG_PIX_BGRA, XVSIG_PIX_RGBA, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32}, XVSIG_OP_RESIZES),
              videoOp<Filter>("sharpen", 50, "strength=0..1 (0.5)\nradius=0.3..10 (1)", {XVSIG_PIX_BGR24, XVSIG_PIX_RGB24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32}),
              videoOp<Filter>("blur", 50, "strength=0..1 (0.5)", {XVSIG_PIX_BGR24, XVSIG_PIX_RGB24, XVSIG_PIX_GRAY8, XVSIG_PIX_RGBA16, XVSIG_PIX_RGBAF32}),
              videoOp<Filter>("denoise", 50, "strength=0..1 (0.5)\nmethod=nlmeans|bilateral|median (nlmeans)", {XVSIG_PIX_BGR24}),
              videoOp<Filter>("tonemap", 25, "curve=reinhard|drago|mantiuk (reinhard)\nsaturation=0..2 (1)\nintensity=-8..8 (0) reinhard\nlight=0..1 (0) reinhard: adapts to each pixel\ncolor=0..1 (0) reinhard\nbias=0.7..0.9 (0.85) drago\nscale=0.6..0.9 (0.7) mantiuk", {XVSIG_PIX_RGBAF32}, XVSIG_OP_LINEAR)})
