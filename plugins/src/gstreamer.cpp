// Any chain of GStreamer elements
#include <XvSignal/XvSigPlugin.hpp>

#include <gst/gst.h>

#include <cstring>

struct Unref {
    void operator()(GstElement *e) const { gst_object_unref(e); }
};
using Element = std::unique_ptr<GstElement, Unref>;

static int32_t available()
{
    return gst_init_check(nullptr, nullptr, nullptr);
}

class Graph : public xvsig::Instance {
public:
    ~Graph() override
    {
        if (m_pipeline)
            gst_element_set_state(m_pipeline.get(), GST_STATE_NULL);
    }
    void start() override
    {
        const std::string graph = text("graph");
        if (graph.empty())
            throw std::invalid_argument("graph= is missing");
        m_video = task().operation->kind == XVSIG_KIND_VIDEO;
        std::string caps, tail;
        if (m_video) {
            const XvSigFrame &a = task().src, &b = task().dst;
            const std::string color = a.color.matrix == XVSIG_MATRIX_BT709 ? "bt709" : a.color.matrix == XVSIG_MATRIX_BT2020 ? "bt2020" : "bt601";
            const auto describe = [&](const XvSigFrame &f) { return "video/x-raw,format=I420,width=" + std::to_string(f.width) + ",height=" + std::to_string(f.height); };
            caps = describe(a) + ",framerate=" + text("fps", "25") + "/1,colorimetry=" + color;
            tail = "videoconvert ! videoscale ! " + describe(b);
        } else {
            caps = "audio/x-raw,format=F32LE,layout=interleaved,rate=" + std::to_string(task().in.sample_rate) + ",channels=" + std::to_string(channels());
            tail = "audioconvert ! audioresample ! " + caps;
        }
        const std::string convert = m_video ? "videoconvert" : "audioconvert";
        const std::string all = "appsrc name=xvin format=time caps=\"" + caps + "\" ! " + convert + " ! " + graph + " ! " + tail + " ! appsink name=xvout sync=false max-buffers=0";
        GError *error = nullptr;
        m_pipeline.reset(gst_parse_launch(all.c_str(), &error));
        if (error) {
            const std::string message = error->message;
            g_error_free(error);
            throw std::invalid_argument("GStreamer: " + message);
        }
        m_in.reset(gst_bin_get_by_name(GST_BIN(m_pipeline.get()), "xvin"));
        m_out.reset(gst_bin_get_by_name(GST_BIN(m_pipeline.get()), "xvout"));
        if (!m_in || !m_out)
            xvsig::fail("GStreamer needs its base plugins (gst-plugins-base)");
        if (gst_element_set_state(m_pipeline.get(), GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
            failed();
    }
    void push(const std::vector<uint8_t> &data, GstClockTime time, GstClockTime duration)
    {
        GstBuffer *buffer = gst_buffer_new_allocate(nullptr, data.size(), nullptr);
        gst_buffer_fill(buffer, 0, data.data(), data.size());
        GST_BUFFER_PTS(buffer) = time;
        GST_BUFFER_DURATION(buffer) = duration;
        GstFlowReturn result = GST_FLOW_OK;
        g_signal_emit_by_name(m_in.get(), "push-buffer", buffer, &result);
        gst_buffer_unref(buffer);
        if (result != GST_FLOW_OK)
            failed();
    }
    void end()
    {
        GstFlowReturn result;
        g_signal_emit_by_name(m_in.get(), "end-of-stream", &result);
    }
    // Waits for a result, but not forever: elements may need more input first
    bool pull(std::vector<uint8_t> &data, GstClockTime patience)
    {
        GstSample *sample = nullptr;
        g_signal_emit_by_name(m_out.get(), "try-pull-sample", patience, &sample);
        if (!sample) {
            const std::unique_ptr<GstBus, void (*)(void *)> bus(gst_element_get_bus(m_pipeline.get()), gst_object_unref);
            if (GstMessage *message = gst_bus_pop_filtered(bus.get(), GST_MESSAGE_ERROR)) {
                gst_message_unref(message);
                failed();
            }
            return false;
        }
        GstBuffer *buffer = gst_sample_get_buffer(sample);
        data.resize(gst_buffer_get_size(buffer));
        gst_buffer_extract(buffer, 0, data.data(), data.size());
        gst_sample_unref(sample);
        return true;
    }
    [[noreturn]] void failed() { xvsig::fail("the GStreamer pipeline \"" + text("graph") + "\" stopped with an error"); }

    // I420 as GStreamer lays it out: rows are multiples of 4 bytes, planes have an even number of rows
    template <class Function>
    static void rows(const XvSigFrame &f, Function &&function)
    {
        size_t at = 0;
        for (int p = 0; p < 3; ++p) {
            const int w = p ? (f.width + 1) / 2 : f.width, h = p ? (f.height + 1) / 2 : f.height;
            const size_t stride = p ? size_t(((f.width + 1) / 2 + 3) / 4 * 4) : size_t((f.width + 3) / 4 * 4);
            for (int y = 0; y < h; ++y)
                function(static_cast<uint8_t *>(f.data[p]) + y * f.stride[p], at + size_t(y) * stride, size_t(w));
            at += stride * size_t(p ? h : (h + 1) / 2 * 2);
        }
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (src) {
            std::vector<uint8_t> data(size_t((src->width + 3) / 4 * 4) * size_t((src->height + 1) / 2 * 2) + 2 * size_t(((src->width + 1) / 2 + 3) / 4 * 4) * size_t((src->height + 1) / 2));
            rows(*src, [&](const uint8_t *row, size_t at, size_t n) { std::memcpy(data.data() + at, row, n); });
            const auto duration = GstClockTime(GST_SECOND / number("fps", 25));
            push(data, GstClockTime(m_count++) * duration, duration);
        } else {
            end();
        }
        std::vector<uint8_t> data;
        while (pull(data, src ? GstClockTime(200 * GST_MSECOND) : GstClockTime(5 * GST_SECOND))) {
            const XvSigFrame dst = begin();
            rows(dst, [&](uint8_t *row, size_t at, size_t n) {
                if (at + n <= data.size())
                    std::memcpy(row, data.data() + at, n);
            });
            commit();
            if (src)
                return;
        }
    }
    void audio(const float *const *in, int frames, const float *const *) override
    {
        if (in) {
            const std::vector<float> data = interleaved(in, frames);
            std::vector<uint8_t> raw(data.size() * sizeof(float));
            std::memcpy(raw.data(), data.data(), raw.size());
            const auto time = [&](int64_t frame) { return GstClockTime(gst_util_uint64_scale(guint64(frame), GST_SECOND, guint64(task().in.sample_rate))); };
            push(raw, time(m_count), time(frames));
            m_count += frames;
        } else {
            end();
        }
        std::vector<uint8_t> data;
        while (pull(data, in ? 0 : GstClockTime(5 * GST_SECOND))) {
            std::vector<float> made(data.size() / sizeof(float));
            std::memcpy(made.data(), data.data(), made.size() * sizeof(float));
            samplesInterleaved(made.data(), int(made.size()) / channels());
        }
    }

private:
    Element m_pipeline, m_in, m_out;
    int64_t m_count = 0;
    bool m_video = true;
};

XVSIG_PLUGIN("gstreamer", "1.x", "LGPL-2.1-or-later", "Elements of the GStreamer that is installed on the system",
             {xvsig::videoOp<Graph>("graph", 40, "graph= elements as for gst-launch-1.0: videobalance saturation=0 ! gaussianblur\nfps= of the source (25)", {XVSIG_PIX_I420}, XVSIG_OP_RESIZES),
              xvsig::audioOp<Graph>("graph", 40, "graph= elements as for gst-launch-1.0: audioecho delay=500000000 intensity=0.4")},
             available)
