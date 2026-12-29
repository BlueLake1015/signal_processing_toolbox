// Sound: compared with formulas
#include "check.h"

#include <complex>

static const double pi = 3.14159265358979323846;

static std::vector<float> sine(double frequency, int rate, int frames, int channels, double amplitude)
{
    std::vector<float> s;
    for (int i = 0; i < frames; ++i)
        s.insert(s.end(), size_t(channels), float(amplitude * std::sin(2 * pi * frequency * i / rate)));
    return s;
}

// The part of a signal that is a sine of this frequency, and everything else, in dB
struct Tone {
    double level, rest;
};
static Tone analyse(const std::vector<float> &s, size_t from, size_t to, size_t step, size_t channel, double frequency, double rate)
{
    // Least squares fit of a sine, cosine and offset
    double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0, n = 0;
    for (size_t i = from; i < to; ++i, ++n) {
        const double a = std::sin(2 * pi * frequency * double(i) / rate), b = std::cos(2 * pi * frequency * double(i) / rate), x = s[i * step + channel];
        ss += a * a, cc += b * b, sc += a * b, xs += x * a, xc += x * b;
    }
    const double det = ss * cc - sc * sc, p = (xs * cc - xc * sc) / det, q = (xc * ss - xs * sc) / det;
    double rest = 0;
    for (size_t i = from; i < to; ++i) {
        const double e = s[i * step + channel] - p * std::sin(2 * pi * frequency * double(i) / rate) - q * std::cos(2 * pi * frequency * double(i) / rate);
        rest += e * e;
    }
    return {10 * std::log10(p * p + q * q), 10 * std::log10(2 * rest / n + 1e-30)};
}

static std::vector<float> convert(const XvSigAudioFormat &in, const XvSigAudioFormat &out, const std::vector<float> &s, int piece, const XvSigAudioConverterOptions *options = nullptr)
{
    xvsig::AudioConverter converter(in, out, options);
    std::vector<float> result, buffer;
    const int frames = int(s.size()) / in.channels;
    for (int i = 0; i < frames; i += piece) {
        const int n = std::min(piece, frames - i);
        const bool end = i + n >= frames;
        buffer.resize(size_t(converter.maxOutput(n) * out.channels));
        const void *from = s.data() + i * in.channels;
        void *to = buffer.data();
        const int made = converter.process(&from, n, &to, converter.maxOutput(n), end);
        result.insert(result.end(), buffer.begin(), buffer.begin() + made * out.channels);
    }
    return result;
}

int main(int argc, char **argv)
{
    selectGroup(argc, argv);
    run("sample formats", [] {
        const int formats[] = {XVSIG_SAMPLE_U8, XVSIG_SAMPLE_S16, XVSIG_SAMPLE_S24, XVSIG_SAMPLE_S32, XVSIG_SAMPLE_F32, XVSIG_SAMPLE_F64,
                               XVSIG_SAMPLE_S16P, XVSIG_SAMPLE_S32P, XVSIG_SAMPLE_F32P, XVSIG_SAMPLE_F64P};
        const std::vector<float> s = {0.f, 1.f, -1.f, 0.5f, -0.5f, 0.25f, 0.75f, -0.125f, 2.f, -2.f, -0.75f, 0.0078125f};
        for (int format : formats) {
            const XvSigAudioFormat f32 = {XVSIG_SAMPLE_F32, 48000, 2}, other = {format, 48000, 2};
            XvSigAudioConverterOptions o;
            xvSigAudioConverterOptionsInit(&o);
            o.dither = XVSIG_AUDIO_DITHER_NONE;
            xvsig::AudioConverter there(f32, other, &o), back(other, f32, &o);
            std::vector<double> a(8), b(8);
            std::vector<float> result(12);
            const void *in = s.data();
            void *planes[2] = {a.data(), b.data()};
            const bool planar = format >= 12;
            std::vector<double> interleaved(16);
            void *one = interleaved.data();
            check(there.process(&in, 6, planar ? planes : &one, 6) == 6, "wrong number of frames");
            void *out = result.data();
            const void *constPlanes[2] = {a.data(), b.data()};
            const void *constOne = interleaved.data();
            back.process(planar ? constPlanes : &constOne, 6, &out, 6);
            const bool isFloat = format == XVSIG_SAMPLE_F32 || format == XVSIG_SAMPLE_F64 || format >= 15;
            const double step = format == XVSIG_SAMPLE_U8 ? 1 / 128.0 : format == XVSIG_SAMPLE_S16 || format == XVSIG_SAMPLE_S16P ? 1 / 32768.0 : 1e-6;
            for (size_t i = 0; i < 12; ++i) {
                const double wanted = isFloat ? double(s[i]) : std::min(std::max(double(s[i]), -1.0), 1 - (step > 1e-5 ? step : 0));
                near(result[i], wanted, 1e-6, "sample");
            }
        }
        // Exact values of the integers
        const XvSigAudioFormat f32 = {XVSIG_SAMPLE_F32, 48000, 1}, s24 = {XVSIG_SAMPLE_S24, 48000, 1};
        XvSigAudioConverterOptions o;
        xvSigAudioConverterOptionsInit(&o);
        o.dither = XVSIG_AUDIO_DITHER_NONE;
        xvsig::AudioConverter c(f32, s24, &o);
        const float v[2] = {-1.f, 0.5f};
        uint8_t bytes[6];
        const void *in = v;
        void *out = bytes;
        c.process(&in, 2, &out, 2);
        const uint8_t wanted[6] = {0, 0, 0x80, 0, 0, 0x40};
        check(!std::memcmp(bytes, wanted, 6), "24 bit byte order");
    });

    run("sample rate", [] {
        struct Quality {
            int resample;
            double rest;
        };
        for (const Quality &q : {Quality{XVSIG_RESAMPLE_BEST, -120}, Quality{XVSIG_RESAMPLE_MEDIUM, -110}, Quality{XVSIG_RESAMPLE_FAST, -90}, Quality{XVSIG_RESAMPLE_LINEAR, -30}}) {
            for (auto [from, to] : std::vector<std::pair<int, int>>{{44100, 48000}, {48000, 44100}, {48000, 16000}, {8000, 48000}, {96000, 48000}}) {
                XvSigAudioConverterOptions o;
                xvSigAudioConverterOptionsInit(&o);
                o.resample = q.resample;
                const std::vector<float> s = sine(1000, from, from, 2, 0.5);
                const std::vector<float> whole = convert({XVSIG_SAMPLE_F32, from, 2}, {XVSIG_SAMPLE_F32, to, 2}, s, from, &o);
                const std::vector<float> pieces = convert({XVSIG_SAMPLE_F32, from, 2}, {XVSIG_SAMPLE_F32, to, 2}, s, 441, &o);
                near(double(whole.size() / 2), to, 2, "length of one second");
                check(whole.size() == pieces.size(), "pieces: %zu instead of %zu", pieces.size(), whole.size());
                double worst = 0;
                for (size_t i = 0; i < std::min(whole.size(), pieces.size()); ++i)
                    worst = std::max(worst, std::abs(double(whole[i]) - pieces[i]));
                check(worst < 1e-5, "pieces differ by %g", worst);
                const Tone t = analyse(whole, size_t(to) / 10, size_t(to) * 9 / 10, 2, 1, 1000, to);
                check(std::abs(t.level + 6.02) < (q.resample == XVSIG_RESAMPLE_LINEAR ? 0.5 : 0.02) && t.rest < q.rest, "quality %d %d -> %d: %g dB, rest %g dB", q.resample, from, to, t.level, t.rest);
            }
        }
    });

    run("channels", [] {
        const auto mix = [](int from, int to, const std::vector<float> &frame) {
            return convert({XVSIG_SAMPLE_F32, 48000, from}, {XVSIG_SAMPLE_F32, 48000, to}, frame, 1);
        };
        std::vector<float> r = mix(1, 2, {0.5f});
        check(r[0] == 0.5f && r[1] == 0.5f, "mono to stereo: %g %g", r[0], r[1]);
        r = mix(2, 1, {0.5f, 0.5f});
        near(r[0], 0.5, 1e-6, "stereo to mono");
        // 5.1 to stereo: L + 0.707 C + 0.707 BL, divided by the sum so that it cannot overdrive
        const double sum = 1 + 2 * std::sqrt(0.5);
        r = mix(6, 2, {0.1f, 0.2f, 0.3f, 0.9f, 0.4f, 0.5f});
        near(r[0], (0.1 + std::sqrt(0.5) * (0.3 + 0.4)) / sum, 1e-6, "5.1 left");
        near(r[1], (0.2 + std::sqrt(0.5) * (0.3 + 0.5)) / sum, 1e-6, "5.1 right");
        r = mix(2, 6, {0.1f, 0.2f});
        check(r[0] == 0.1f && r[1] == 0.2f && r[2] == 0 && r[3] == 0 && r[4] == 0 && r[5] == 0, "stereo to 5.1");
        r = mix(8, 6, {0.1f, 0.2f, 0.3f, 0.4f, 0.1f, 0.2f, 0.3f, 0.4f});
        near(r[4], (0.1 + 0.3) / 2, 1e-6, "7.1 to 5.1, back left");
        for (int from = 1; from <= 8; ++from) {
            for (int to = 1; to <= 8; ++to) {
                for (float v : mix(from, to, std::vector<float>(size_t(from), 1.f)))
                    check(v <= 1.00001f && v >= 0, "%d to %d channels: %g", from, to, v);
            }
        }
        XvSigAudioConverterOptions o;
        xvSigAudioConverterOptionsInit(&o);
        const float swap[4] = {0, 1, 1, 0};
        o.mix_matrix = swap;
        r = convert({XVSIG_SAMPLE_F32, 48000, 2}, {XVSIG_SAMPLE_F32, 48000, 2}, {0.1f, 0.2f}, 1, &o);
        check(r[0] == 0.2f && r[1] == 0.1f, "own matrix");
    });

    run("dither", [] {
        // Half of the smallest step disappears without dither, and survives with it
        const int n = 48000;
        const std::vector<float> quiet = sine(1000, 48000, n, 1, 0.45 / 32768);
        for (int dither : {XVSIG_AUDIO_DITHER_NONE, XVSIG_AUDIO_DITHER_TPDF, XVSIG_AUDIO_DITHER_NOISE_SHAPED}) {
            XvSigAudioConverterOptions o;
            xvSigAudioConverterOptionsInit(&o);
            o.dither = dither;
            xvsig::AudioConverter c({XVSIG_SAMPLE_F32, 48000, 1}, {XVSIG_SAMPLE_S16, 48000, 1}, &o);
            std::vector<int16_t> out(static_cast<size_t>(n));
            const void *in = quiet.data();
            void *to = out.data();
            c.process(&in, n, &to, n);
            std::vector<float> f;
            for (int16_t v : out)
                f.push_back(float(v) / 0.45f);
            const Tone t = analyse(f, 0, f.size(), 1, 0, 1000, 48000);
            check(dither ? std::abs(t.level) < 0.6 : t.level < -100, "dither %d: %g dB", dither, t.level);
        }
    });

    run("equalizer", [] {
        const std::vector<XvSigEqBand> bands = {{XVSIG_EQ_PEAK, 1000, 6, 1}, {XVSIG_EQ_LOW_SHELF, 100, -9, 0}, {XVSIG_EQ_HIGH_SHELF, 8000, 4, 0}};
        for (double frequency : {30.0, 100.0, 500.0, 1000.0, 3000.0, 8000.0, 15000.0}) {
            xvsig::Equalizer eq(48000, 2);
            eq.setBands(bands);
            std::vector<float> s = sine(frequency, 48000, 48000, 2, 0.1);
            for (int i = 0; i < 48000; i += 480)
                eq.process(s.data() + i * 2, 480);
            const Tone t = analyse(s, 24000, 48000, 2, 1, frequency, 48000);
            near(t.level + 20, eq.response(frequency), 0.05, "gain measured and calculated");
        }
        xvsig::Equalizer eq(48000, 1);
        eq.setBands({{XVSIG_EQ_PEAK, 1000, 6, 1}});
        near(eq.response(1000), 6, 1e-6, "peak");
        eq.setBands({{XVSIG_EQ_LOW_PASS, 1000, 0, 0}});
        near(eq.response(1000), -3.01, 0.01, "low pass at its frequency");
        near(eq.response(10000), -43, 2, "low pass far above");
        eq.setBands({{XVSIG_EQ_NOTCH, 1000, 0, 5}});
        check(eq.response(1000) < -100, "notch");
    });

    run("loudness", [] {
        // EBU Tech 3341: a stereo sine of 1000 Hz with -23 dBFS has -23 LUFS
        for (double level : {-23.0, -33.0}) {
            xvsig::Loudness l(48000, 2);
            const std::vector<float> s = sine(1000, 48000, 48000 * 5, 2, std::pow(10, level / 20));
            l.add(s.data(), 48000 * 5);
            const XvSigLoudnessInfo info = l.get();
            near(info.integrated, level, 0.1, "integrated");
            near(info.momentary, level, 0.1, "momentary");
            near(info.short_term, level, 0.1, "short term");
            near(info.true_peak, level, 0.2, "true peak");
            near(info.range, 0, 0.1, "range");
        }
        xvsig::Loudness silence(48000, 2);
        check(std::isinf(silence.get().integrated), "silence");
    });

    run("limiter", [] {
        std::mt19937 random(5);
        xvsig::Limiter limiter(48000, 2, -1);
        const double ceiling = std::pow(10, -1 / 20.0);
        std::vector<float> s;
        for (int i = 0; i < 96000; ++i) {
            const double burst = i % 9000 < 300 ? 2.5 : 0.3;
            s.push_back(float(burst * std::sin(i * 0.05)));
            s.push_back(float(burst * (random() / 2147483648.0 - 1)));
        }
        const std::vector<float> before = s;
        for (int i = 0; i < 96000; i += 100)
            limiter.process(s.data() + i * 2, 100);
        double highest = 0;
        for (float v : s)
            highest = std::max(highest, double(std::abs(v)));
        check(highest <= ceiling + 1e-6 && highest > ceiling * 0.8, "peak %g", highest);

        // Quiet sound only gets delayed
        xvsig::Limiter quiet(48000, 1, -1);
        const std::vector<float> in = sine(300, 48000, 4800, 1, 0.5);
        std::vector<float> out = in;
        quiet.process(out.data(), 4800);
        double worst = 0;
        for (size_t i = size_t(quiet.latency()); i < out.size(); ++i)
            worst = std::max(worst, double(std::abs(out[i] - in[i - size_t(quiet.latency())])));
        check(quiet.latency() == 240 && worst < 1e-6, "quiet sound changed by %g", worst);

        // Gain
        quiet.reset();
        quiet.setGain(6.0206f);
        out = sine(300, 48000, 48000, 1, 0.2);
        quiet.process(out.data(), 48000);
        near(analyse(out, 24000, 48000, 1, 0, 300, 48000).level, 20 * std::log10(0.4), 0.01, "gain");
    });

    run("speed and pitch", [] {
        for (double speed : {0.75, 1.0, 1.5}) {
            for (float pitch : {0.f, 5.f}) {
                xvsig::Stretch stretch(48000, 2);
                stretch.setPitch(pitch);
                const std::vector<float> s = sine(500, 48000, 48000 * 3, 2, 0.5);
                std::vector<float> out, piece;
                const int in = 960, made = int(std::lround(in / speed));
                piece.resize(size_t(made) * 2);
                for (int i = 0; i + in <= 48000 * 3; i += in) {
                    stretch.process(s.data() + i * 2, in, piece.data(), made);
                    out.insert(out.end(), piece.begin(), piece.end());
                }
                const size_t from = out.size() / 2 / 3, to = out.size() / 2 * 2 / 3;
                const double frequency = 500 * std::pow(2, pitch / 12.0);
                // Counting zero crossings gives the frequency
                double crossings = 0;
                for (size_t i = from + 1; i < to; ++i)
                    crossings += (out[i * 2] >= 0) != (out[i * 2 - 2] >= 0);
                near(crossings / 2 / (double(to - from) / 48000), frequency, 3, "frequency");
                double sum = 0;
                for (size_t i = from; i < to; ++i)
                    sum += double(out[i * 2]) * out[i * 2];
                near(10 * std::log10(2 * sum / double(to - from)), -6, 1.5, "level");
            }
        }
    });

    run("voice", [] {
        std::mt19937 random(6);
        std::normal_distribution<double> grain(0, 300);
        const auto level = [](const std::vector<int16_t> &s, size_t from) {
            double sum = 0;
            for (size_t i = from; i < s.size(); ++i)
                sum += double(s[i]) * s[i];
            return 10 * std::log10(sum / double(s.size() - from) + 1e-9);
        };
        std::vector<int16_t> noise;
        for (int i = 0; i < 16000 * 4; ++i)
            noise.push_back(int16_t(grain(random)));
        std::vector<int16_t> clean = noise;
        xvsig::Voice voice(16000);
        for (size_t i = 0; i + 320 <= clean.size(); i += 320)
            voice.process(clean.data() + i);
        check(level(clean, 48000) < level(noise, 48000) - 10, "noise: %g dB after %g", level(clean, 48000), level(noise, 48000));

        // The microphone only hears the loudspeaker, a little later
        XvSigVoiceOptions o;
        xvSigVoiceOptionsInit(&o, 16000);
        o.echo_tail_ms = 100;
        o.noise_reduction_db = 0;
        xvsig::Voice canceller(16000, &o);
        std::vector<int16_t> echo(noise.size());
        for (size_t i = 200; i < noise.size(); ++i)
            echo[i] = int16_t(noise[i - 200] / 2);
        const double before = level(echo, 48000);
        for (size_t i = 0; i + 320 <= echo.size(); i += 320)
            canceller.process(echo.data() + i, noise.data() + i);
        check(level(echo, 48000) < before - 15, "echo: %g dB after %g", level(echo, 48000), before);
    });

    run("Fourier transform", [] {
        std::mt19937 random(8);
        for (int n : {32, 96, 160, 1024, 1920, 48000 / 25}) {
            if (n % 32)
                continue;
            std::vector<float> s, spectrum(size_t(n) + 2), back(static_cast<size_t>(n));
            for (int i = 0; i < n; ++i)
                s.push_back(float(random() / 2147483648.0 - 1));
            xvsig::Fft fft(n);
            fft.forward(s.data(), spectrum.data());
            double worst = 0;
            for (int k = 0; k <= n / 2; k += std::max(n / 64, 1)) {
                std::complex<double> sum;
                for (int i = 0; i < n; ++i)
                    sum += double(s[size_t(i)]) * std::polar(1.0, -2 * pi * double((long long)i * k % n) / n);
                worst = std::max(worst, std::abs(sum - std::complex<double>(spectrum[size_t(k) * 2], spectrum[size_t(k) * 2 + 1])));
            }
            check(worst < 1e-3, "size %d: off by %g", n, worst);
            fft.inverse(spectrum.data(), back.data());
            worst = 0;
            for (size_t i = 0; i < s.size(); ++i)
                worst = std::max(worst, double(std::abs(s[i] - back[i])));
            check(worst < 1e-5, "size %d and back: off by %g", n, worst);
        }
        XvSigFft *bad = nullptr;
        for (int n : {0, -32, 16, 100, 224})
            check(xvSigFftCreate(n, &bad) != XVSIG_OK && !bad, "size %d", n);
    });
    return finish();
}
