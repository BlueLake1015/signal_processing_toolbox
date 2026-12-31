// XvSigPlugin.hpp - makes a plugin out of a few C++ functions. Header only.
//
//     class Blur : public xvsig::Instance {
//         void video(const XvSigFrame *src, const XvSigFrame *) override
//         {
//             if (!src)
//                 return;                                  // end of the stream
//             XvSigFrame dst = begin();                    // memory for the result
//             some_library_blur(src->data[0], dst.data[0], number("strength", 0.5));
//             commit();
//         }
//     };
//     XVSIG_PLUGIN("some_library", "1.2", "MIT", "What it is",
//                  {xvsig::videoOp<Blur>("blur", 50, "strength=0..1 (0.5)", {XVSIG_PIX_BGRA})})
#pragma once

#include "XvSigPlugin.h"

#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace xvsig {

// One filter that is in use. Reports errors with exceptions.
class Instance {
public:
    virtual ~Instance() = default;
    virtual void start() { } // before the first data; the functions below can be used from here on
    virtual void video(const XvSigFrame *, const XvSigFrame *) { }
    virtual void audio(const float *const *, int, const float *const *) { }
    virtual void decode(const void *, size_t) { }
    virtual void fft(const float *, float *, bool) { }

    const XvSigTask &task() const { return m_task; }
    std::string operation() const { return m_task.operation->name; }
    int channels() const { return m_task.in.channels; }

    // ---- parameters
    const char *param(const char *name) const { return m_host->param(m_context, name); } // NULL if it is not set
    bool has(const char *name) const { return param(name) != nullptr; }
    std::string text(const char *name, const char *fallback = "") const
    {
        const char *value = m_host->param(m_context, name);
        return value ? value : fallback;
    }
    double number(const char *name, double fallback) const
    {
        const char *value = m_host->param(m_context, name);
        if (!value)
            return fallback;
        char *end = nullptr;
        const double v = std::strtod(value, &end);
        if (end == value || *end)
            throw std::invalid_argument(std::string(name) + "=" + value + " is not a number");
        return v;
    }
    template <class T>
    T choice(const char *name, const char *fallback, std::initializer_list<std::pair<const char *, T>> values) const
    {
        const std::string value = text(name, fallback);
        std::string known;
        for (const auto &v : values) {
            if (value == v.first)
                return v.second;
            known += std::string(known.empty() ? "" : ", ") + v.first;
        }
        throw std::invalid_argument(std::string(name) + "=" + value + " is unknown; possible: " + known);
    }
    std::vector<std::pair<std::string, std::string>> params() const
    {
        std::vector<std::pair<std::string, std::string>> all;
        for (int32_t i = 0; const char *name = m_host->param_name(m_context, i); ++i)
            all.emplace_back(name, text(name));
        return all;
    }

    // A file that belongs to the plugin, for example a neural network
    std::string dataFile(const std::string &name) const
    {
        const char *path = m_host->file(m_context, name.c_str());
        if (!path)
            throw std::runtime_error(name + " is missing: it has to be next to the plugins or in a folder given to xvSigAddPluginFolder()");
        return path;
    }

    // ---- results
    XvSigFrame begin(XvSigFrame frame = {})
    {
        if (m_host->begin(m_context, &frame) != XVSIG_OK)
            throw std::runtime_error("no memory for the result");
        return frame;
    }
    void commit()
    {
        if (m_host->commit(m_context) != XVSIG_OK)
            throw std::runtime_error("the result cannot be converted");
    }
    void samples(const float *const *planes, int frames)
    {
        if (frames > 0 && m_host->samples(m_context, planes, frames) != XVSIG_OK)
            throw std::bad_alloc();
    }
    void samples(const std::vector<std::vector<float>> &planes, int frames)
    {
        const float *pointers[XVSIG_MAX_CHANNELS] = {};
        for (size_t c = 0; c < planes.size() && c < XVSIG_MAX_CHANNELS; ++c)
            pointers[c] = planes[c].data();
        samples(pointers, frames);
    }
    void bytes(const void *data, size_t size)
    {
        if (m_host->bytes(m_context, data, size) != XVSIG_OK)
            throw std::bad_alloc();
    }
    void value(const char *name, double v) { m_host->value(m_context, name, v); }

    // One buffer for each channel
    std::vector<std::vector<float>> planes(int frames) const
    {
        return std::vector<std::vector<float>>(size_t(channels()), std::vector<float>(size_t(frames)));
    }

    // ---- interleaved samples, for libraries that want them
    std::vector<float> interleaved(const float *const *from, int frames) const
    {
        const size_t n = size_t(channels());
        std::vector<float> all(size_t(frames) * n);
        for (size_t c = 0; c < n; ++c) {
            for (size_t i = 0; i < size_t(frames); ++i)
                all[i * n + c] = from[c][i];
        }
        return all;
    }
    void samplesInterleaved(const float *data, int frames)
    {
        const size_t n = size_t(channels());
        std::vector<std::vector<float>> all = planes(frames);
        for (size_t c = 0; c < n; ++c) {
            for (size_t i = 0; i < size_t(frames); ++i)
                all[c][i] = data[i * n + c];
        }
        samples(all, frames);
    }

    // For the functions below
    void attach(const XvSigHost *host, void *context, const XvSigTask *task)
    {
        m_host = host;
        m_context = context;
        m_task = *task;
    }

private:
    const XvSigHost *m_host = nullptr;
    void *m_context = nullptr;
    XvSigTask m_task{};
};

[[noreturn]] inline void fail(const std::string &message)
{
    throw std::runtime_error(message);
}

struct Operation {
    XvSigOperation info{};
    std::string name, params;
    std::vector<int32_t> formats;
    std::unique_ptr<Instance> (*make)() = nullptr;
};

template <class T>
Operation makeOperation(const char *name, int kind, int rank, const char *params, std::vector<int32_t> formats, int flags, int rate, int block)
{
    Operation o;
    o.name = name;
    o.params = params;
    formats.push_back(0);
    o.formats = std::move(formats);
    o.info.kind = kind, o.info.rank = rank, o.info.flags = flags, o.info.sample_rate = rate, o.info.block = block;
    o.make = [] { return std::unique_ptr<Instance>(new T); };
    return o;
}
template <class T>
Operation videoOp(const char *name, int rank, const char *params, std::vector<int32_t> formats, int flags = 0)
{
    return makeOperation<T>(name, XVSIG_KIND_VIDEO, rank, params, std::move(formats), flags, 0, 0);
}
template <class T>
Operation audioOp(const char *name, int rank, const char *params, int flags = 0, int rate = 0, int block = 0)
{
    return makeOperation<T>(name, XVSIG_KIND_AUDIO, rank, params, {}, flags, rate, block);
}
template <class T>
Operation decodeOp(int rank)
{
    return makeOperation<T>("decode", XVSIG_KIND_DECODE, rank, "", {}, 0, 0, 0);
}
// types: the file types, as value of the parameter `type`
template <class T>
Operation encodeOp(int rank, const char *params, std::vector<int32_t> formats)
{
    return makeOperation<T>("encode", XVSIG_KIND_ENCODE, rank, params, std::move(formats), 0, 0, 0);
}
template <class T>
Operation fftOp(int rank)
{
    return makeOperation<T>("fft", XVSIG_KIND_FFT, rank, "", {}, 0, 0, 0);
}

// The C functions around a list of operations
class PluginTable {
public:
    PluginTable(const char *name, const char *version, const char *license, const char *description, std::vector<Operation> operations,
                int32_t (*available)() = nullptr)
        : m_operations(std::move(operations))
    {
        for (Operation &o : m_operations) {
            o.info.name = o.name.c_str();
            o.info.params = o.params.c_str();
            o.info.formats = o.formats.data();
            m_infos.push_back(o.info);
        }
        m_plugin.abi = XVSIG_PLUGIN_ABI;
        m_plugin.struct_size = sizeof(m_plugin);
        m_plugin.name = name;
        m_plugin.version = version;
        m_plugin.license = license;
        m_plugin.description = description;
        m_plugin.operations = m_infos.data();
        m_plugin.operation_count = int32_t(m_infos.size());
        m_plugin.available = available;
        m_plugin.close = [](void *instance) { delete static_cast<Handle *>(instance); };
        m_plugin.video = [](void *h, const XvSigFrame *src, const XvSigFrame *reference) {
            return static_cast<Handle *>(h)->call([&](Instance &i) { i.video(src, reference); });
        };
        m_plugin.audio = [](void *h, const float *const *in, int32_t frames, const float *const *reference) {
            return static_cast<Handle *>(h)->call([&](Instance &i) { i.audio(in, frames, reference); });
        };
        m_plugin.decode = [](void *h, const void *data, size_t size) {
            return static_cast<Handle *>(h)->call([&](Instance &i) { i.decode(data, size); });
        };
        m_plugin.fft = [](void *h, const float *in, float *out, int32_t inverse) {
            return static_cast<Handle *>(h)->call([&](Instance &i) { i.fft(in, out, inverse != 0); });
        };
    }
    PluginTable(const PluginTable &) = delete;

    const XvSigPlugin *plugin(decltype(XvSigPlugin::open) open)
    {
        m_plugin.open = open;
        return &m_plugin;
    }

    void *open(const XvSigHost *host, void *context, const XvSigTask *task) const
    {
        auto handle = std::make_unique<Handle>();
        handle->host = host;
        handle->context = context;
        const XvSigResult result = handle->call([&](Instance &) { }, [&] {
            handle->instance = m_operations.at(size_t(task->operation - m_infos.data())).make();
            handle->instance->attach(host, context, task);
            handle->instance->start();
        });
        return result == XVSIG_OK ? handle.release() : nullptr;
    }

private:
    struct Handle {
        const XvSigHost *host = nullptr;
        void *context = nullptr;
        std::unique_ptr<Instance> instance;

        template <class Function>
        XvSigResult call(Function &&function)
        {
            return call(function, [] { });
        }
        template <class Function, class Before>
        XvSigResult call(Function &&function, Before &&before)
        {
            try {
                before();
                function(*instance);
                return XVSIG_OK;
            } catch (const std::invalid_argument &e) {
                host->error(context, e.what());
                return XVSIG_ERR_INVALID;
            } catch (const std::bad_alloc &) {
                host->error(context, "out of memory");
                return XVSIG_ERR_NOMEM;
            } catch (const std::exception &e) {
                host->error(context, e.what());
                return XVSIG_ERR_FAILED;
            } catch (...) {
                host->error(context, "unknown exception");
                return XVSIG_ERR_FAILED;
            }
        }
    };

    std::vector<Operation> m_operations;
    std::vector<XvSigOperation> m_infos;
    XvSigPlugin m_plugin{};
};

} // namespace xvsig

// name, version, license, description, {operations}[, available]
#define XVSIG_PLUGIN_TABLE(function, ...) \
    const XvSigPlugin *function() \
    { \
        static xvsig::PluginTable table(__VA_ARGS__); \
        return table.plugin([](const XvSigHost *host, void *context, const XvSigTask *task) { return table.open(host, context, task); }); \
    }
#define XVSIG_PLUGIN(...) \
    extern "C" XVSIG_PLUGIN_EXPORT const XvSigPlugin *xvsig_plugin(); \
    XVSIG_PLUGIN_TABLE(xvsig_plugin, __VA_ARGS__)
