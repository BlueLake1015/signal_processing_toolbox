// Many filters at the same time, in several threads, starting with the very first call of the library:
// each has to give the same result as alone. Libraries with hidden global state would not.
#include "pictures.h"

#include <atomic>
#include <map>
#include <thread>

struct Job {
    std::string kind, operation, library;
    std::string title() const { return kind + " " + operation + " by " + library; }
};

static std::vector<Job> jobs()
{
    static const std::vector<std::pair<const char *, std::vector<const char *>>> operations = {
        {"video", {"resize", "sharpen", "blur", "denoise", "deband", "tonemap"}}, {"audio", {"resample", "denoise", "stretch"}}};
    std::vector<Job> list;
    for (const auto &kind : operations) {
        for (const char *operation : kind.second) {
            const std::string names = xvSigLibrariesFor(kind.first, operation);
            for (size_t from = 0; from < names.size();) {
                const size_t to = std::min(names.find(',', from), names.size());
                list.push_back({kind.first, operation, names.substr(from, to - from)});
                from = to + 1;
            }
        }
    }
    return list;
}

static std::vector<float> work(const Job &job)
{
    std::vector<float> result;
    xvsig::Filter filter(job.operation, job.library);
    if (job.kind == "video") {
        const bool hdr = job.operation == "tonemap", smaller = job.operation == "resize";
        xvsig::Frame src(160, 96, hdr ? XVSIG_PIX_P010 : XVSIG_PIX_NV12), dst(smaller ? 100 : 160, smaller ? 60 : 96, XVSIG_PIX_NV12);
        if (hdr)
            src->color.transfer = XVSIG_TRANSFER_PQ, src->color.primaries = XVSIG_PRIMARIES_BT2020, src->color.matrix = XVSIG_MATRIX_BT2020;
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 160; ++x)
                for (int c = 0; c < (x % 2 || y % 2 ? 1 : 3); ++c)
                    put(src, c, c ? x / 2 : x, c ? y / 2 : y, float(0.45 + 0.1 * std::sin(0.13 * x + 0.05 * y + c)));
        for (int i = 0; i < 3; ++i)
            filter.process(src, dst);
        for (int y = 0; y < dst->height; ++y)
            for (int x = 0; x < dst->width; ++x)
                result.push_back(float(get(dst, 0, x, y)));
    } else {
        const XvSigAudioFormat in = {XVSIG_SAMPLE_F32, 48000, 1}, out = {XVSIG_SAMPLE_F32, job.operation == "resample" ? 44100 : 48000, 1};
        filter.setOutput(out);
        if (job.operation == "stretch")
            filter.set("speed", "1.25");
        std::vector<float> samples(24000);
        for (size_t i = 0; i < samples.size(); ++i)
            samples[i] = float(0.3 * std::sin(0.05 * double(i)) + 0.1 * std::sin(0.31 * double(i)));
        for (size_t i = 0; i < samples.size(); i += 1000) {
            const void *data = samples.data() + i;
            filter.audio(in, &data, 1000);
        }
        filter.end();
        result = filter.read(1);
    }
    return result;
}

int main()
{
    run("filters in 6 threads", [] {
        const int threads = 6;
        std::vector<std::map<std::string, std::vector<float>>> results(threads);
        std::vector<std::string> errors(threads);
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back([&, t] {
                try {
                    const std::vector<Job> list = jobs(); // the plugins are loaded by whoever comes first
                    for (size_t i = 0; i < list.size(); ++i) { // pairs of threads work on the same library
                        const Job &job = list[(i + size_t(t / 2) * list.size() / 3) % list.size()];
                        errors[size_t(t)] = job.title();
                        results[size_t(t)][job.title()] = work(job);
                    }
                    errors[size_t(t)].clear();
                } catch (const std::exception &e) {
                    errors[size_t(t)] += std::string(": ") + e.what();
                }
            });
        for (std::thread &thread : pool)
            thread.join();
        for (const std::string &error : errors)
            check(error.empty(), "%s", error.c_str());

        const std::vector<Job> list = jobs();
        std::printf("       %d filters\n", int(list.size()) * threads);
        for (const Job &job : list) {
            const std::vector<float> alone = work(job);
            check(!alone.empty(), "%s: no result", job.title().c_str());
            for (const auto &all : results) {
                const auto found = all.find(job.title());
                if (found == all.end())
                    continue; // reported above
                double worst = found->second.size() == alone.size() ? 0 : 1e9;
                for (size_t i = 0; worst < 1e9 && i < alone.size(); ++i)
                    worst = std::max(worst, std::abs(double(found->second[i]) - alone[i]));
                check(worst <= (job.kind == "video" ? 1 : 1e-4), "%s: %g different from alone (%d and %d values)", job.title().c_str(), worst, int(found->second.size()), int(alone.size()));
            }
        }
    });
    return finish();
}
