#include <XvSignal/XvSigPlugin.hpp>

#include <OpenColorIO/OpenColorIO.h>

#include <cstring>

namespace OCIO = OCIO_NAMESPACE;

class Color : public xvsig::Instance {
    void start() override
    {
        const std::string file = text("config", "ocio://default");
        const OCIO::ConstConfigRcPtr config = OCIO::Config::CreateFromFile(file.c_str());
        OCIO::ConstProcessorRcPtr processor;
        try {
            if (has("table")) { // XvSignal calls the plugin directly for its own tables, see ColorMap.cpp
                processor = config->getProcessor(ownTable());
            } else if (operation() == "lut") {
                const OCIO::FileTransformRcPtr lut = OCIO::FileTransform::Create();
                lut->setSrc(text("file").c_str());
                lut->setInterpolation(OCIO::INTERP_BEST);
                processor = config->getProcessor(lut);
            } else if (has("view")) {
                const OCIO::DisplayViewTransformRcPtr view = OCIO::DisplayViewTransform::Create();
                view->setSrc(text("from").c_str());
                view->setDisplay(text("display", config->getDefaultDisplay()).c_str());
                view->setView(text("view").c_str());
                processor = config->getProcessor(view);
            } else {
                const OCIO::LookTransformRcPtr look = OCIO::LookTransform::Create();
                look->setSrc(text("from").c_str());
                look->setDst(text("to").c_str());
                look->setLooks(text("look").c_str());
                processor = has("look") ? config->getProcessor(look) : config->getProcessor(text("from").c_str(), text("to").c_str());
            }
        } catch (const OCIO::Exception &e) {
            throw std::invalid_argument(std::string(e.what()) + (operation() == "lut" ? "" : ". The colour spaces of this configuration: " + spaces(config)));
        }
        m_processor = processor->getDefaultCPUProcessor();
    }
    // table: size^3 * 3 floats in memory, of which blue changes fastest. highest: the input of the last step
    OCIO::ConstTransformRcPtr ownTable() const
    {
        const auto size = static_cast<unsigned long>(number("size", 0));
        const double scale = 1 / number("highest", 1), matrix[16] = {scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, 1};
        const OCIO::MatrixTransformRcPtr input = OCIO::MatrixTransform::Create();
        input->setMatrix(matrix);
        const OCIO::Lut3DTransformRcPtr lut = OCIO::Lut3DTransform::Create(size);
        lut->setInterpolation(OCIO::INTERP_TETRAHEDRAL);
        const float *v = static_cast<const float *>(static_cast<const void *>(param("table")));
        for (unsigned long r = 0; r < size; ++r) {
            for (unsigned long g = 0; g < size; ++g) {
                for (unsigned long b = 0; b < size; ++b, v += 3)
                    lut->setValue(r, g, b, v[0], v[1], v[2]);
            }
        }
        const OCIO::GroupTransformRcPtr both = OCIO::GroupTransform::Create();
        both->appendTransform(input);
        both->appendTransform(lut);
        return both;
    }
    static std::string spaces(const OCIO::ConstConfigRcPtr &config)
    {
        std::string all;
        for (int i = 0; i < config->getNumColorSpaces(); ++i)
            all += (i ? ", " : "") + std::string(config->getColorSpaceNameByIndex(i));
        for (int i = 0; i < config->getNumDisplays(); ++i) {
            const char *display = config->getDisplay(i);
            for (int k = 0; k < config->getNumViews(display); ++k)
                all += std::string("; display=") + display + " view=" + config->getView(display, k);
        }
        return all;
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        const XvSigFrame dst = begin();
        if (src->format == XVSIG_PIX_RGBPF32) {
            const auto planes = [](const XvSigFrame &f) {
                return OCIO::PlanarImageDesc(f.data[0], f.data[1], f.data[2], nullptr, f.width, f.height, OCIO::BIT_DEPTH_F32, 4, f.stride[0]);
            };
            const OCIO::PlanarImageDesc in = planes(*src);
            OCIO::PlanarImageDesc out = planes(dst);
            m_processor->apply(in, out);
            commit();
            return;
        }
        const OCIO::PackedImageDesc in(src->data[0], src->width, src->height, OCIO::CHANNEL_ORDERING_RGBA, OCIO::BIT_DEPTH_F32, 4, 16, src->stride[0]);
        OCIO::PackedImageDesc out(dst.data[0], dst.width, dst.height, OCIO::CHANNEL_ORDERING_RGBA, OCIO::BIT_DEPTH_F32, 4, 16, dst.stride[0]);
        m_processor->apply(in, out);
        commit();
    }
    OCIO::ConstCPUProcessorRcPtr m_processor;
};

XVSIG_PLUGIN("opencolorio", OCIO_VERSION, "BSD-3-Clause", "Colour management of film production, with ACES",
             {xvsig::videoOp<Color>("color", 60, "from= colour space, such as sRGB - Texture\nto= colour space, such as ACEScg\nlook= name of a look\ndisplay= with view=, such as sRGB - Display\nview= such as ACES 2.0 - SDR 100 nits (Rec.709)\nconfig= .ocio file or built-in one (ocio://default)", {XVSIG_PIX_RGBAF32}, XVSIG_OP_COLORS),
              xvsig::videoOp<Color>("lut", 50, "file= any format that OpenColorIO reads: .cube, .3dl, .clf, .csp, .spi3d ...", {XVSIG_PIX_RGBAF32, XVSIG_PIX_RGBPF32})})
