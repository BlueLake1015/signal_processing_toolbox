#include <XvSignal/XvSigPlugin.hpp>

#include <fstream>

extern "C" { // libDF/src/capi.rs
struct DFState;
DFState *df_create(const char *path, float atten_lim, const char *log_level);
size_t df_get_frame_length(DFState *st);
void df_set_post_filter_beta(DFState *st, float beta);
float df_process_frame(DFState *st, float *input, float *output);
void df_free(DFState *model);
}

class Denoise : public xvsig::Instance {
public:
    ~Denoise() override
    {
        if (m_state)
            df_free(m_state);
    }
    void start() override
    {
        const std::string model = has("model") ? text("model") : dataFile("DeepFilterNet3_onnx.tar.gz");
        if (!std::ifstream(model)) // it would end the program
            throw std::invalid_argument("cannot open " + model);
        m_state = df_create(model.c_str(), float(number("noise_db", 100)), nullptr);
        if (!m_state || df_get_frame_length(m_state) != 480)
            xvsig::fail("DeepFilterNet cannot use this model");
        df_set_post_filter_beta(m_state, number("post_filter", 0) != 0 ? 0.02f : 0.f);
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (!in)
            return;
        std::vector<float> data(in[0], in[0] + frames), out(static_cast<size_t>(frames));
        value("snr", double(df_process_frame(m_state, data.data(), out.data())));
        const float *planes[1] = {out.data()};
        samples(planes, frames);
    }

private:
    DFState *m_state = nullptr;
};

XVSIG_PLUGIN("deepfilter", "0.5.7", "MIT OR Apache-2.0", "DeepFilterNet 3: voices without noise, better and slower than RNNoise",
             {xvsig::audioOp<Denoise>("denoise", 80, "noise_db=0..100 (100) at most this much less\npost_filter=0|1 (0) stronger\nmodel= another .tar.gz", XVSIG_OP_MONO, 48000, 480)})
