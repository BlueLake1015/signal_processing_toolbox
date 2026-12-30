// Runs programs in the Faust language
#include <XvSignal/XvSigPlugin.hpp>

#include <faust/dsp/interpreter-dsp.h>
#include <faust/gui/MapUI.h>

#include <algorithm>

#include "files.h"

class Graph : public xvsig::Instance {
public:
    ~Graph() override
    {
        m_dsp.reset();
        if (m_factory)
            deleteInterpreterDSPFactory(m_factory);
    }
    void start() override
    {
        const std::string program = has("file") ? readFile(text("file")) : text("graph");
        if (program.empty())
            throw std::invalid_argument("graph= is missing: a program such as process = *(0.5), *(0.5);");
        const std::string libraries = dataFile("faust");
        const char *arguments[] = {"-I", libraries.c_str()};
        std::string error;
        m_factory = createInterpreterDSPFactoryFromString("xvsignal", program, 2, arguments, error);
        if (!m_factory)
            throw std::invalid_argument("Faust: " + error);
        m_dsp.reset(m_factory->createDSPInstance());
        if (m_dsp->getNumInputs() > XVSIG_MAX_CHANNELS || m_dsp->getNumOutputs() > XVSIG_MAX_CHANNELS || m_dsp->getNumOutputs() < 1)
            throw std::invalid_argument("the program has " + std::to_string(m_dsp->getNumInputs()) + " inputs and " + std::to_string(m_dsp->getNumOutputs()) + " outputs");
        m_dsp->init(task().in.sample_rate);
        m_dsp->buildUserInterface(&m_controls);
        for (const auto &param : params()) { // set.<name>: sliders of the program
            if (param.first.rfind("set.", 0) == 0)
                m_controls.setParamValue(param.first.substr(4), float(number(param.first.c_str(), 0)));
            else if (param.first != "graph" && param.first != "file")
                throw std::invalid_argument("there is no parameter " + param.first + "; possible: graph, file, set.<name of a slider>");
        }
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (!in)
            return;
        // A program for one channel is used for the first; missing outputs repeat the last one
        std::vector<std::vector<float>> data(size_t(m_dsp->getNumInputs()) + size_t(m_dsp->getNumOutputs()), std::vector<float>(size_t(frames)));
        std::vector<float *> inputs, outputs;
        for (int i = 0; i < m_dsp->getNumInputs(); ++i) {
            std::copy_n(in[std::min(i, channels() - 1)], frames, data[size_t(i)].begin());
            inputs.push_back(data[size_t(i)].data());
        }
        for (int i = 0; i < m_dsp->getNumOutputs(); ++i)
            outputs.push_back(data[size_t(m_dsp->getNumInputs() + i)].data());
        m_dsp->compute(frames, inputs.data(), outputs.data());
        const float *result[XVSIG_MAX_CHANNELS];
        for (int c = 0; c < channels(); ++c)
            result[c] = outputs[size_t(std::min(c, int(outputs.size()) - 1))];
        samples(result, frames);
    }

private:
    interpreter_dsp_factory *m_factory = nullptr;
    std::unique_ptr<dsp> m_dsp;
    MapUI m_controls;
};

XVSIG_PLUGIN("faust", getCLibFaustVersion(), "GPL-2.0-or-later", "Programs in the Faust language for signal processing",
             {xvsig::audioOp<Graph>("graph", 30, "graph= a program: import(\"stdfaust.lib\"); process = fi.lowpass(3, 1000), fi.lowpass(3, 1000);\nfile= the same as a file\nset.<slider>= value of a slider", XVSIG_OP_ANY_PARAM)})
