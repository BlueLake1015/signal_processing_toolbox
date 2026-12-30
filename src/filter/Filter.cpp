// XvSigFilter: lets the libraries work with whatever the caller has. Pictures and sound are converted
// to something that the library understands, with zimg and libsamplerate, and only if necessary.
#include "../common/Error.h"
#include "../video/Color.h"
#include "Registry.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <utility>

using namespace xvsig;

namespace {

// ---- helpers ---------------------------------------------------------------------------------

class OwnFrame {
public:
    OwnFrame() = default;
    OwnFrame(OwnFrame &&other) noexcept : frame(std::exchange(other.frame, XvSigFrame{})) { }
    OwnFrame &operator=(OwnFrame &&other) noexcept
    {
        std::swap(frame, other.frame);
        return *this;
    }
    ~OwnFrame() { xvSigFrameFree(&frame); }

    // Memory for a picture like this one
    void allocate(const XvSigFrame &like)
    {
        const bool fits = frame.data[0] && frame.width == like.width && frame.height == like.height && frame.format == like.format;
        if (!fits) {
            xvSigFrameFree(&frame);
            frame.width = like.width, frame.height = like.height, frame.format = like.format;
            if (xvSigFrameAlloc(&frame) != XVSIG_OK)
                throw std::bad_alloc();
        }
        frame.color = like.color, frame.max_cll = like.max_cll, frame.max_luminance = like.max_luminance;
    }

    XvSigFrame frame{};
};

struct DestroyVideo {
    void operator()(XvSigVideo *v) const { xvSigVideoDestroy(v); }
};
struct DestroyConverter {
    void operator()(XvSigAudioConverter *c) const { xvSigAudioConverterDestroy(c); }
};

// Something that failed, with the message already stored
struct Failure {
    XvSigResult result;
};
void require(XvSigResult result)
{
    if (result != XVSIG_OK)
        throw Failure{result};
}

class PictureConverter {
public:
    // shift: how far the picture has to go to the right and down, in its own pixels
    void convert(const XvSigFrame &src, const XvSigFrame &dst, double shift = 0)
    {
        if (!m_video) {
            XvSigVideo *video = nullptr;
            require(xvSigVideoCreate(nullptr, &video));
            m_video.reset(video);
        }
        if (shift != 0) {
            XvSigVideoOptions options;
            xvSigVideoOptionsInit(&options);
            options.crop_x = options.crop_y = -shift;
            options.crop_width = src.width, options.crop_height = src.height;
            require(xvSigVideoSetOptions(m_video.get(), &options));
        }
        require(xvSigVideoProcess(m_video.get(), &src, &dst));
    }

private:
    std::unique_ptr<XvSigVideo, DestroyVideo> m_video;
};

XvSigFrame withoutData(XvSigFrame frame)
{
    std::fill(std::begin(frame.data), std::end(frame.data), nullptr);
    std::fill(std::begin(frame.stride), std::end(frame.stride), ptrdiff_t(0));
    return frame;
}

bool sameKind(const XvSigFrame &a, const XvSigFrame &b)
{
    return a.width == b.width && a.height == b.height && a.format == b.format && !std::memcmp(&a.color, &b.color, sizeof(a.color))
        && a.max_cll == b.max_cll && a.max_luminance == b.max_luminance;
}

bool sameSound(const XvSigAudioFormat &a, const XvSigAudioFormat &b)
{
    return a.sample_format == b.sample_format && a.sample_rate == b.sample_rate && a.channels == b.channels;
}

// The format out of a list that loses least
int32_t bestFormat(int32_t wanted, const int32_t *formats)
{
    if (!formats || !formats[0])
        return wanted;
    const FormatInfo &from = *formatInfo(wanted);
    int32_t best = formats[0];
    double lowest = 1e9;
    for (int i = 0; formats[i]; ++i) {
        if (formats[i] == wanted)
            return wanted;
        const FormatInfo *to = formatInfo(formats[i]);
        if (!to)
            continue;
        const int depth = from.isFloat() ? 16 : from.depth, offered = to->isFloat() ? 24 : to->depth;
        double cost = i * 0.1 + (offered < depth ? (depth - offered) * 100 : (offered - depth) * 0.5);
        if (from.family != to->family)
            cost += to->family == Family::Gray ? 10000 : 40;
        if (from.family != Family::Gray)
            cost += 30 * (std::max(to->subW - from.subW, 0) + std::max(to->subH - from.subH, 0));
        if (from.alpha && !to->alpha)
            cost += 5;
        if (cost < lowest) {
            lowest = cost;
            best = formats[i];
        }
    }
    return best;
}

// The colours of a picture after it was changed to another pixel format
XvSigColor colorIn(const XvSigColor &color, int32_t from, int32_t to)
{
    XvSigFrame frame{};
    frame.format = to;
    frame.color.transfer = color.transfer;
    frame.color.primaries = color.primaries;
    return resolveDestination(frame, *formatInfo(to), color, *formatInfo(from));
}

} // namespace

// ---- the filter ------------------------------------------------------------------------------

struct XvSigFilter {
    ~XvSigFilter() { close(); }

    struct Channel { // what the host functions get as context
        XvSigFilter *filter;
        size_t index;
    };

    std::string operation, library;
    std::vector<std::pair<std::string, std::string>> params;
    std::map<std::string, double> values;
    std::string results, error, path;
    bool failed = false;

    Match match;
    int kind = 0;
    XvSigTask task{};
    std::vector<std::unique_ptr<Channel>> contexts;
    std::vector<void *> instances; // one, or one for each channel

    // ---- pictures
    XvSigFrame source{}, second{}, destination{}; // descriptions of what the caller uses
    PictureConverter toInput, toReference, toOutput;
    OwnFrame input, reference, output;
    std::deque<OwnFrame> ready;
    const XvSigFrame *target = nullptr; // where the next result goes, if it is not taken yet
    bool direct = false;

    // ---- sound
    XvSigAudioFormat inFormat{}, outFormat{};
    bool outputSet = false;
    std::unique_ptr<XvSigAudioConverter, DestroyConverter> fromInput, fromReference, fromPlugin;
    std::vector<std::vector<float>> pending, pendingReference, made;
    std::vector<uint8_t> finished[XVSIG_MAX_CHANNELS]; // in outFormat

    // ---- files and Fourier transform
    std::vector<uint8_t> *file = nullptr;

    void close()
    {
        for (void *instance : instances)
            match.plugin->close(instance);
        instances.clear();
        contexts.clear();
    }

    void find(int wantedKind);
    void open(size_t count);
    void run(const std::function<XvSigResult()> &call);

    bool prepareVideo(const XvSigFrame &src, const XvSigFrame *second, const XvSigFrame *dst);
    void deliver(OwnFrame &&frame);
    bool takeReady(const XvSigFrame &dst);

    void openAudio(const XvSigAudioFormat &format);
    void feed(bool withReference, bool end);
    void collect(bool end);

    static const XvSigHost host;
};

void XvSigFilter::find(int wantedKind)
{
    const std::vector<Match> matches = findOperation(wantedKind, operation, library);
    if (matches.empty()) {
        const char *const kinds[] = {"", "video", "audio", "image", "image", "audio"};
        const std::string others = xvSigLibrariesFor(kinds[wantedKind], operation.c_str());
        throw Failure{fail(XVSIG_ERR_UNSUPPORTED, "%s %s: %s; libraries that can do it: %s", kinds[wantedKind], operation.c_str(),
                           library.empty() ? "no library is present" : (library + " cannot do it or is not present").c_str(), others.empty() ? "none" : others.c_str())};
    }
    const XvSigOperation &o = *matches[0].operation;
    if (!(o.flags & XVSIG_OP_ANY_PARAM)) {
        const std::vector<std::string> known = parameterNames(o);
        for (const auto &param : params) {
            if (std::find(known.begin(), known.end(), param.first) == known.end())
                throw Failure{fail(XVSIG_ERR_INVALID, "%s of %s has no parameter %s. It has:\n%s", operation.c_str(), matches[0].plugin->name, param.first.c_str(), o.params)};
        }
    }
    match = matches[0];
    kind = wantedKind;
}

void XvSigFilter::open(size_t count)
{
    close();
    failed = false;
    task.struct_size = sizeof(task);
    task.operation = match.operation;
    for (size_t i = 0; i < count; ++i) {
        contexts.push_back(std::make_unique<Channel>(Channel{this, i}));
        void *instance = match.plugin->open(&host, contexts.back().get(), &task);
        if (!instance)
            throw Failure{fail(XVSIG_ERR_FAILED, "%s: %s", match.plugin->name, error.c_str())};
        instances.push_back(instance);
    }
}

void XvSigFilter::run(const std::function<XvSigResult()> &call)
{
    error.clear();
    const XvSigResult result = call();
    if (result < 0) {
        close(); // its state is unknown
        throw Failure{fail(result, "%s: %s", match.plugin->name, error.empty() ? "failed" : error.c_str())};
    }
}

const XvSigHost XvSigFilter::host = {
    sizeof(XvSigHost),
    [](void *context, const char *message) { static_cast<Channel *>(context)->filter->error = message ? message : ""; },
    [](void *context, const char *name) -> const char * {
        for (const auto &param : static_cast<Channel *>(context)->filter->params) {
            if (param.first == name)
                return param.second.c_str();
        }
        return nullptr;
    },
    [](void *context, int32_t index) -> const char * {
        const auto &all = static_cast<Channel *>(context)->filter->params;
        return index >= 0 && size_t(index) < all.size() ? all[size_t(index)].first.c_str() : nullptr;
    },
    [](void *context, XvSigFrame *frame) { // begin
        XvSigFilter &f = *static_cast<Channel *>(context)->filter;
        return guarded([&] {
            if (f.kind == XVSIG_KIND_DECODE) {
                f.output.allocate(*frame);
                *frame = f.output.frame;
                return XVSIG_OK;
            }
            if (!f.task.dst.format)
                return XVSIG_ERR_INVALID;
            XvSigFrame result = f.task.dst;
            if (frame->width > 0 && frame->height > 0) // the library makes another size; it is scaled afterwards
                result.width = frame->width, result.height = frame->height;
            if (frame->format)
                result.format = frame->format, result.color = colorIn(result.color, f.task.dst.format, frame->format);
            f.direct = !(f.match.operation->flags & XVSIG_OP_HALF_PIXEL) && f.target && f.ready.empty() && sameKind(withoutData(*f.target), result);
            if (f.direct) {
                *frame = *f.target;
            } else {
                f.output.allocate(result);
                *frame = f.output.frame;
            }
            return XVSIG_OK;
        });
    },
    [](void *context) { // commit
        XvSigFilter &f = *static_cast<Channel *>(context)->filter;
        if (f.kind == XVSIG_KIND_DECODE)
            return XVSIG_OK;
        try {
            if (f.direct)
                f.target = nullptr;
            else
                f.deliver(std::move(f.output));
            return XVSIG_OK;
        } catch (const Failure &failure) {
            f.error = xvSigLastError();
            return failure.result;
        } catch (const std::bad_alloc &) {
            return XVSIG_ERR_NOMEM;
        }
    },
    [](void *context, const float *const *planes, int32_t frames) { // samples
        const Channel &channel = *static_cast<Channel *>(context);
        XvSigFilter &f = *channel.filter;
        return guarded([&] {
            if (f.instances.size() > 1 || f.contexts.size() > 1) {
                f.made[channel.index].insert(f.made[channel.index].end(), planes[0], planes[0] + frames);
            } else {
                for (size_t c = 0; c < f.made.size(); ++c)
                    f.made[c].insert(f.made[c].end(), planes[c], planes[c] + frames);
            }
            return XVSIG_OK;
        });
    },
    [](void *context, const void *data, size_t size) { // bytes
        XvSigFilter &f = *static_cast<Channel *>(context)->filter;
        return guarded([&] {
            if (f.file)
                f.file->insert(f.file->end(), static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + size);
            return XVSIG_OK;
        });
    },
    [](void *context, const char *name, double value) { static_cast<Channel *>(context)->filter->values[name] = value; },
    [](void *context, const char *name) -> const char * {
        XvSigFilter &f = *static_cast<Channel *>(context)->filter;
        f.path = findData(name);
        return f.path.empty() ? nullptr : f.path.c_str();
    }};

// ---- pictures --------------------------------------------------------------------------------

// Opens the library for these pictures if it is not open yet
bool XvSigFilter::prepareVideo(const XvSigFrame &src, const XvSigFrame *ref, const XvSigFrame *dst)
{
    const XvSigFrame a = withoutData(src), b = ref ? withoutData(*ref) : XvSigFrame{}, c = dst ? withoutData(*dst) : XvSigFrame{};
    if (!instances.empty() && kind == XVSIG_KIND_VIDEO && sameKind(a, source) && sameKind(b, second) && sameKind(c, destination))
        return false;
    find(XVSIG_KIND_VIDEO);
    const XvSigOperation &o = *match.operation;
    if (!dst && !(o.flags & XVSIG_OP_NO_OUTPUT))
        throw Failure{fail(XVSIG_ERR_INVALID, "%s needs a destination", operation.c_str())};
    if (!ref && (o.flags & XVSIG_OP_REFERENCE))
        throw Failure{fail(XVSIG_ERR_INVALID, "%s needs a reference", operation.c_str())};

    const FormatInfo &from = *formatInfo(src.format);
    task = {};
    task.src = a;
    task.src.color = resolveSource(src, from, dst ? dst->color : XvSigColor{});
    const XvSigColor original = task.src.color;
    task.src.format = bestFormat(src.format, o.formats);
    task.src.color = colorIn(original, src.format, task.src.format);
    if (dst && !(o.flags & XVSIG_OP_NO_OUTPUT)) {
        const FormatInfo &to = *formatInfo(dst->format);
        XvSigFrame wanted = c;
        wanted.color = resolveDestination(*dst, to, original, from);
        if (!(o.flags & XVSIG_OP_RESIZES) && (int64_t(dst->width) * dst->height < int64_t(src.width) * src.height))
            task.src.width = dst->width, task.src.height = dst->height; // fewer pixels to work on
        if (o.flags & XVSIG_OP_LINEAR)
            task.src.color = {0, XVSIG_TRANSFER_LINEAR, wanted.color.primaries, XVSIG_RANGE_FULL, XVSIG_CHROMA_LEFT};
        task.dst = task.src;
        if (o.flags & XVSIG_OP_LINEAR)
            task.dst.max_cll = task.dst.max_luminance = 0; // SDR from now on
        if (o.flags & XVSIG_OP_RESIZES)
            task.dst.width = dst->width, task.dst.height = dst->height;
        if (o.flags & XVSIG_OP_COLORS) {
            task.dst.format = bestFormat(dst->format, o.formats);
            task.dst.color = colorIn(wanted.color, dst->format, task.dst.format);
            task.dst.max_cll = 0;
            task.dst.max_luminance = dst->max_luminance;
        }
    }
    source = a, second = b, destination = c;
    ready.clear();
    open(1);
    return true;
}

// A result that is not in the memory of the caller yet
void XvSigFilter::deliver(OwnFrame &&frame)
{
    if (target && ready.empty()) {
        XvSigFrame dst = *target;
        target = nullptr;
        dst.color = resolveDestination(dst, *formatInfo(dst.format), frame.frame.color, *formatInfo(frame.frame.format));
        toOutput.convert(frame.frame, dst, match.operation->flags & XVSIG_OP_HALF_PIXEL ? 0.5 : 0);
        output = std::move(frame);
    } else {
        ready.push_back(std::move(frame));
    }
}

bool XvSigFilter::takeReady(const XvSigFrame &dst)
{
    if (ready.empty())
        return false;
    OwnFrame frame = std::move(ready.front());
    ready.pop_front();
    toOutput.convert(frame.frame, dst, match.operation->flags & XVSIG_OP_HALF_PIXEL ? 0.5 : 0);
    return true;
}

// ---- sound -----------------------------------------------------------------------------------

static std::unique_ptr<XvSigAudioConverter, DestroyConverter> converter(const XvSigAudioFormat &in, const XvSigAudioFormat &out)
{
    XvSigAudioConverter *c = nullptr;
    require(xvSigAudioConverterCreate(&in, &out, nullptr, &c));
    return std::unique_ptr<XvSigAudioConverter, DestroyConverter>(c);
}

static void append(XvSigAudioConverter &c, const void *const *in, int frames, bool end, std::vector<std::vector<float>> &to)
{
    const int most = xvSigAudioConverterMaxOutput(&c, frames);
    if (most == 0)
        return;
    float *planes[XVSIG_MAX_CHANNELS];
    const size_t old = to[0].size();
    for (size_t i = 0; i < to.size(); ++i) {
        to[i].resize(old + size_t(most));
        planes[i] = to[i].data() + old;
    }
    int32_t made = 0;
    require(xvSigAudioConverterProcess(&c, in, frames, reinterpret_cast<void *const *>(planes), most, &made, end));
    for (std::vector<float> &plane : to)
        plane.resize(old + size_t(made));
}

void XvSigFilter::openAudio(const XvSigAudioFormat &format)
{
    if (!instances.empty() && kind == XVSIG_KIND_AUDIO && sameSound(format, inFormat))
        return;
    find(XVSIG_KIND_AUDIO);
    const XvSigOperation &o = *match.operation;
    inFormat = format;
    if (!outputSet)
        outFormat = format;
    task = {};
    task.in = {XVSIG_SAMPLE_F32P, o.sample_rate ? o.sample_rate : format.sample_rate, format.channels};
    task.out = task.in;
    if (o.flags & XVSIG_OP_RESAMPLES)
        task.out.sample_rate = outFormat.sample_rate;
    fromInput = converter(format, task.in);
    fromReference = converter(format, task.in);
    fromPlugin = converter(task.out, outFormat);
    const size_t channels = size_t(format.channels);
    pending.assign(channels, {});
    pendingReference.assign(channels, {});
    made.assign(channels, {});
    const bool mono = o.flags & XVSIG_OP_MONO;
    if (mono)
        task.in.channels = task.out.channels = 1;
    open(mono ? channels : 1);
}

// Passes on what has arrived, in blocks of the size that the library wants
void XvSigFilter::feed(bool withReference, bool end)
{
    const XvSigOperation &o = *match.operation;
    const size_t block = o.block < 0 ? size_t(task.in.sample_rate / 100) : size_t(o.block);
    if (end && block && pending[0].size() % block) {
        const size_t size = (pending[0].size() / block + 1) * block;
        for (std::vector<float> &plane : pending)
            plane.resize(size);
    }
    const size_t frames = pending[0].size(), step = block ? block : std::max<size_t>(frames, 1);
    for (std::vector<float> &plane : pendingReference)
        plane.resize(std::max(plane.size(), frames)); // silence if there is no reference
    size_t at = 0;
    for (; at + step <= frames; at += step) {
        const float *in[XVSIG_MAX_CHANNELS], *ref[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < pending.size(); ++c)
            in[c] = pending[c].data() + at, ref[c] = pendingReference[c].data() + at;
        for (size_t i = 0; i < instances.size(); ++i)
            run([&] { return match.plugin->audio(instances[i], in + i, int32_t(step), withReference ? ref + i : nullptr); });
    }
    for (std::vector<float> &plane : pending)
        plane.erase(plane.begin(), plane.begin() + ptrdiff_t(at));
    for (std::vector<float> &plane : pendingReference)
        plane.erase(plane.begin(), plane.begin() + ptrdiff_t(at));
    if (end) {
        for (size_t i = 0; i < instances.size(); ++i)
            run([&] { return match.plugin->audio(instances[i], nullptr, 0, nullptr); });
    }
}

// Converts the results to the format of the caller
void XvSigFilter::collect(bool end)
{
    size_t frames = SIZE_MAX;
    for (const std::vector<float> &plane : made)
        frames = std::min(frames, plane.size());
    const int most = xvSigAudioConverterMaxOutput(fromPlugin.get(), int32_t(frames));
    if (most > 0) {
        const bool planar = outFormat.sample_format >= 12;
        static const int sizes[] = {0, 1, 2, 3, 4, 4, 8, 0, 0, 0, 0, 0, 2, 0, 4, 4, 8};
        const size_t bytes = size_t(sizes[outFormat.sample_format]) * size_t(planar ? 1 : outFormat.channels);
        const size_t planes = planar ? size_t(outFormat.channels) : 1;
        const void *in[XVSIG_MAX_CHANNELS];
        void *out[XVSIG_MAX_CHANNELS];
        for (size_t c = 0; c < made.size(); ++c)
            in[c] = made[c].data();
        const size_t old = finished[0].size();
        for (size_t p = 0; p < planes; ++p) {
            finished[p].resize(old + size_t(most) * bytes);
            out[p] = finished[p].data() + old;
        }
        int32_t count = 0;
        require(xvSigAudioConverterProcess(fromPlugin.get(), in, int32_t(frames), out, most, &count, end));
        for (size_t p = 0; p < planes; ++p)
            finished[p].resize(old + size_t(count) * bytes);
    }
    for (std::vector<float> &plane : made)
        plane.erase(plane.begin(), plane.begin() + ptrdiff_t(frames));
}

// ---- interface -------------------------------------------------------------------------------

template <class Function>
static XvSigResult attempt(Function &&function)
{
    try {
        return function();
    } catch (const Failure &failure) {
        return failure.result;
    } catch (const std::bad_alloc &) {
        return fail(XVSIG_ERR_NOMEM, "out of memory");
    } catch (const std::exception &e) {
        return fail(XVSIG_ERR_FAILED, "%s", e.what());
    }
}

static XvSigResult setParam(XvSigFilter &f, const std::string &name, const char *value)
{
    if (name.empty())
        return fail(XVSIG_ERR_INVALID, "parameters look like name=value");
    f.params.erase(std::remove_if(f.params.begin(), f.params.end(), [&](const auto &p) { return p.first == name; }), f.params.end());
    if (value)
        f.params.emplace_back(name, value);
    return XVSIG_OK;
}

static XvSigResult setParams(XvSigFilter &f, const char *const *params)
{
    for (; params && *params; ++params) {
        const char *equals = std::strchr(*params, '=');
        if (!equals)
            return fail(XVSIG_ERR_INVALID, "%s: parameters look like name=value", *params);
        if (const XvSigResult result = setParam(f, std::string(*params, equals), equals + 1))
            return result;
    }
    return XVSIG_OK;
}

XvSigResult xvSigFilterCreate(const char *operation, const char *library, const char *const *params, XvSigFilter **filter)
{
    if (!operation || !filter)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    *filter = nullptr;
    return attempt([&] {
        auto f = std::make_unique<XvSigFilter>();
        f->operation = operation;
        f->library = library && std::strcmp(library, "auto") ? library : "";
        if (const XvSigResult result = setParams(*f, params))
            return result;
        // Whether it is for pictures or for sound turns out later; a mistake should turn up now
        const bool video = !findOperation(XVSIG_KIND_VIDEO, operation, f->library).empty();
        const bool audio = !findOperation(XVSIG_KIND_AUDIO, operation, f->library).empty();
        if (!video || !audio)
            f->find(video || !audio ? XVSIG_KIND_VIDEO : XVSIG_KIND_AUDIO);
        *filter = f.release();
        return XVSIG_OK;
    });
}

void xvSigFilterDestroy(XvSigFilter *filter)
{
    delete filter;
}

XvSigResult xvSigFilterSet(XvSigFilter *filter, const char *name, const char *value)
{
    if (!filter || !name)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    return attempt([&] {
        filter->close();
        return setParam(*filter, name, value);
    });
}

const char *xvSigFilterLibrary(const XvSigFilter *filter)
{
    return filter && filter->match.plugin ? filter->match.plugin->name : nullptr;
}

XvSigResult xvSigFilterValue(const XvSigFilter *filter, const char *name, double *value)
{
    if (!filter || !name || !value)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    const auto it = filter->values.find(name);
    if (it == filter->values.end())
        return fail(XVSIG_ERR_INVALID, "there is no result %s", name);
    *value = it->second;
    return XVSIG_OK;
}

const char *xvSigFilterResults(XvSigFilter *filter)
{
    if (!filter)
        return "";
    filter->results.clear();
    for (const auto &v : filter->values) {
        char text[64];
        std::snprintf(text, sizeof(text), "=%.10g\n", v.second);
        filter->results += v.first + text;
    }
    return filter->results.c_str();
}

XvSigResult xvSigFilterVideo(XvSigFilter *f, const XvSigFrame *src, const XvSigFrame *reference, const XvSigFrame *dst)
{
    if (!f)
        return fail(XVSIG_ERR_INVALID, "filter is NULL");
    if (const XvSigResult result = checkFrame(src, "src"))
        return result;
    if (reference) {
        if (const XvSigResult result = checkFrame(reference, "reference"))
            return result;
    }
    if (dst) {
        if (const XvSigResult result = checkFrame(dst, "dst"))
            return result;
    }
    return attempt([&] {
        f->prepareVideo(*src, reference, dst);
        XvSigFrame in = *src, ref{};
        in.color = f->task.src.color;
        if ((f->match.operation->flags & XVSIG_OP_LINEAR) || f->task.src.format != src->format || f->task.src.width != src->width || f->task.src.height != src->height) {
            f->input.allocate(f->task.src);
            f->toInput.convert(*src, f->input.frame);
            in = f->input.frame;
        }
        if (reference) {
            ref = *reference;
            ref.color = f->task.src.color;
            if (ref.format != in.format || ref.width != in.width || ref.height != in.height) {
                f->reference.allocate(f->task.src);
                f->toReference.convert(*reference, f->reference.frame);
                ref = f->reference.frame;
            }
        }
        f->target = dst && f->task.dst.format ? dst : nullptr;
        try {
            f->run([&] { return f->match.plugin->video(f->instances[0], &in, reference ? &ref : nullptr); });
        } catch (...) {
            f->target = nullptr;
            throw;
        }
        const bool waiting = f->target != nullptr;
        f->target = nullptr;
        if (waiting && !f->takeReady(*dst))
            return XVSIG_AGAIN;
        return XVSIG_OK;
    });
}

XvSigResult xvSigFilterNext(XvSigFilter *f, const XvSigFrame *dst)
{
    if (!f)
        return fail(XVSIG_ERR_INVALID, "filter is NULL");
    if (const XvSigResult result = checkFrame(dst, "dst"))
        return result;
    return attempt([&] { return f->takeReady(*dst) ? XVSIG_OK : XVSIG_AGAIN; });
}

XvSigResult xvSigFilterEnd(XvSigFilter *f)
{
    if (!f)
        return fail(XVSIG_ERR_INVALID, "filter is NULL");
    if (f->instances.empty())
        return XVSIG_OK;
    return attempt([&] {
        if (f->kind == XVSIG_KIND_AUDIO) {
            const void *none[XVSIG_MAX_CHANNELS] = {};
            append(*f->fromInput, none, 0, true, f->pending);
            f->feed(false, true);
            f->collect(true);
        } else {
            f->run([&] { return f->match.plugin->video(f->instances[0], nullptr, nullptr); });
        }
        f->close();
        return XVSIG_OK;
    });
}

XvSigResult xvSigFilterSetOutput(XvSigFilter *f, const XvSigAudioFormat *out)
{
    if (!f || !out)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    f->close();
    f->outFormat = *out;
    f->outputSet = true;
    return XVSIG_OK;
}

XvSigResult xvSigFilterAudio(XvSigFilter *f, const XvSigAudioFormat *format, const void *const *data, int32_t frames, const void *const *reference)
{
    if (!f || !format || frames < 0 || (frames && !data))
        return fail(XVSIG_ERR_INVALID, "bad argument");
    if (frames == 0)
        return XVSIG_OK;
    return attempt([&] {
        f->openAudio(*format);
        if ((f->match.operation->flags & XVSIG_OP_REFERENCE) && !reference)
            return fail(XVSIG_ERR_INVALID, "%s needs a reference", f->operation.c_str());
        append(*f->fromInput, data, frames, false, f->pending);
        if (reference)
            append(*f->fromReference, reference, frames, false, f->pendingReference);
        f->feed(reference != nullptr, false);
        f->collect(false);
        return XVSIG_OK;
    });
}

static size_t frameBytes(const XvSigAudioFormat &format)
{
    static const size_t sizes[] = {0, 1, 2, 3, 4, 4, 8, 0, 0, 0, 0, 0, 2, 0, 4, 4, 8};
    return format.sample_format < 1 || format.sample_format > 16 ? 0 : sizes[format.sample_format] * size_t(format.sample_format >= 12 ? 1 : format.channels);
}

int32_t xvSigFilterAvailable(const XvSigFilter *f)
{
    const size_t bytes = f ? frameBytes(f->outFormat) : 0;
    return bytes ? int32_t(f->finished[0].size() / bytes) : 0;
}

XvSigResult xvSigFilterRead(XvSigFilter *f, void *const *out, int32_t capacity, int32_t *frames)
{
    if (!f || !frames || capacity < 0 || (capacity && !out))
        return fail(XVSIG_ERR_INVALID, "bad argument");
    const int32_t count = std::min(xvSigFilterAvailable(f), capacity);
    const size_t size = size_t(count) * frameBytes(f->outFormat);
    const int planes = f->outFormat.sample_format >= 12 ? f->outFormat.channels : 1;
    for (int p = 0; p < planes && count; ++p) {
        std::memcpy(out[p], f->finished[p].data(), size);
        f->finished[p].erase(f->finished[p].begin(), f->finished[p].begin() + ptrdiff_t(size));
    }
    *frames = count;
    return XVSIG_OK;
}

// ---- image files -----------------------------------------------------------------------------

XvSigResult xvSigImageDecode(const char *library, const void *data, size_t size, XvSigFrame *frame)
{
    if (!data || !size || !frame)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    const int32_t wanted = frame->format;
    if (wanted && !formatInfo(wanted))
        return fail(XVSIG_ERR_INVALID, "unknown pixel format %d", int(wanted));
    return attempt([&] {
        const std::string name = library ? library : "";
        std::string errors;
        for (const Match &match : findOperation(XVSIG_KIND_DECODE, "decode", name)) {
            XvSigFilter f; // the next library may know a type of file that this one does not
            f.operation = "decode";
            f.library = match.plugin->name;
            try {
                f.find(XVSIG_KIND_DECODE);
                f.open(1);
                f.run([&] { return f.match.plugin->decode(f.instances[0], data, size); });
            } catch (const Failure &) {
                errors += std::string(errors.empty() ? "" : "; ") + xvSigLastError();
                continue;
            }
            if (!f.output.frame.data[0])
                continue;
            if (wanted && wanted != f.output.frame.format) {
                XvSigFrame converted = withoutData(f.output.frame);
                converted.format = wanted;
                converted.color = {};
                require(xvSigFrameAlloc(&converted));
                OwnFrame owner;
                owner.frame = converted;
                f.toOutput.convert(f.output.frame, converted);
                converted.color = colorIn(f.output.frame.color, f.output.frame.format, wanted);
                owner.frame = {};
                *frame = converted;
            } else {
                *frame = std::exchange(f.output.frame, XvSigFrame{});
            }
            return XVSIG_OK;
        }
        return fail(XVSIG_ERR_UNSUPPORTED, "no library can read this picture: %s", errors.empty() ? "none is present" : errors.c_str());
    });
}

static bool knowsType(const XvSigOperation &operation, const std::string &type)
{
    const std::string params = std::string("\n") + operation.params + "\n";
    const size_t from = params.find("\ntype=");
    if (from == std::string::npos)
        return false;
    std::string list = params.substr(from + 6, params.find('\n', from + 1) - from - 6);
    list = "|" + list.substr(0, list.find(' ')) + "|";
    return list.find("|" + type + "|") != std::string::npos;
}

XvSigResult xvSigImageEncode(const char *library, const char *type, const char *const *params, const XvSigFrame *frame, void **data, size_t *size)
{
    if (!type || !data || !size)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    *data = nullptr;
    *size = 0;
    if (const XvSigResult result = checkFrame(frame, "frame"))
        return result;
    return attempt([&] {
        for (const Match &match : findOperation(XVSIG_KIND_ENCODE, "encode", library ? library : "")) {
            if (!knowsType(*match.operation, type))
                continue;
            XvSigFilter f;
            f.operation = "encode";
            f.library = match.plugin->name;
            if (const XvSigResult result = setParams(f, params))
                return result;
            f.find(XVSIG_KIND_ENCODE);
            f.task = {};
            f.task.type = type;
            f.task.src = withoutData(*frame);
            const XvSigColor color = resolveSource(*frame, *formatInfo(frame->format), {});
            f.task.src.format = bestFormat(frame->format, match.operation->formats);
            f.task.src.color = colorIn(color, frame->format, f.task.src.format);
            XvSigFrame in = *frame;
            if (f.task.src.format != frame->format) {
                f.input.allocate(f.task.src);
                f.toInput.convert(*frame, f.input.frame);
                in = f.input.frame;
            }
            in.color = f.task.src.color;
            std::vector<uint8_t> file;
            f.file = &file;
            f.open(1);
            f.run([&] { return f.match.plugin->video(f.instances[0], &in, nullptr); });
            if (file.empty())
                return fail(XVSIG_ERR_FAILED, "%s made no file", match.plugin->name);
            *data = std::malloc(file.size());
            if (!*data)
                return fail(XVSIG_ERR_NOMEM, "out of memory");
            std::memcpy(*data, file.data(), file.size());
            *size = file.size();
            return XVSIG_OK;
        }
        return fail(XVSIG_ERR_UNSUPPORTED, "%s cannot write %s files", library ? library : "none of the libraries that are present", type);
    });
}

void xvSigFree(void *data)
{
    std::free(data);
}

// ---- Fourier transform -----------------------------------------------------------------------

struct XvSigFft {
    XvSigFilter filter;
    int size = 0;
};

XvSigResult xvSigFftCreateWith(const char *library, int32_t size, XvSigFft **fft)
{
    if (!fft)
        return fail(XVSIG_ERR_INVALID, "fft is NULL");
    *fft = nullptr;
    if (size < 2 || size > (1 << 26) || size % 2)
        return fail(XVSIG_ERR_INVALID, "bad size %d", int(size));
    return attempt([&] {
        auto created = std::make_unique<XvSigFft>();
        created->size = size;
        created->filter.operation = "fft";
        created->filter.library = library && std::strcmp(library, "auto") ? library : "";
        created->filter.find(XVSIG_KIND_FFT);
        created->filter.task = {};
        created->filter.task.size = size;
        created->filter.open(1);
        *fft = created.release();
        return XVSIG_OK;
    });
}

XvSigResult xvSigFftCreate(int32_t size, XvSigFft **fft)
{
    return xvSigFftCreateWith("pffft", size, fft);
}

void xvSigFftDestroy(XvSigFft *fft)
{
    delete fft;
}

void xvSigFftForward(XvSigFft *fft, const float *samples, float *spectrum)
{
    if (fft && samples && spectrum)
        fft->filter.match.plugin->fft(fft->filter.instances[0], samples, spectrum, 0);
}

void xvSigFftInverse(XvSigFft *fft, const float *spectrum, float *samples)
{
    if (!fft || !spectrum || !samples)
        return;
    fft->filter.match.plugin->fft(fft->filter.instances[0], spectrum, samples, 1);
    const float scale = 1 / float(fft->size);
    for (int i = 0; i < fft->size; ++i)
        samples[i] *= scale;
}
