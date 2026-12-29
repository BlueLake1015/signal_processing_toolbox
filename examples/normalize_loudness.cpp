// Brings sound to -16 LUFS without clipping: measure, then apply the gain through the limiter.
// The sound is 44.1 kHz, 16 bit, and becomes 48 kHz float on the way.
#include <XvSignal/XvSignal.hpp>

#include <cmath>
#include <cstdio>

int main()
try {
    std::vector<int16_t> input(44100 * 5 * 2); // 5 seconds, stereo
    for (size_t i = 0; i < input.size() / 2; ++i)
        input[i * 2] = input[i * 2 + 1] = int16_t(1500 * std::sin(double(i) * 0.06) + (i % 22050 < 200 ? 9000 : 0));

    xvsig::AudioConverter converter({XVSIG_SAMPLE_S16, 44100, 2}, {XVSIG_SAMPLE_F32, 48000, 2});
    std::vector<float> sound(size_t(converter.maxOutput(44100 * 5)) * 2);
    const void *in = input.data();
    void *out = sound.data();
    const int frames = converter.process(&in, 44100 * 5, &out, int(sound.size() / 2), true);

    xvsig::Loudness before(48000, 2), after(48000, 2);
    before.add(sound.data(), frames);

    xvsig::Limiter limiter(48000, 2, -1.5f);
    limiter.setGain(float(-16 - before.get().integrated));
    limiter.reset(); // starts with this gain instead of fading to it
    limiter.process(sound.data(), frames);
    after.add(sound.data(), frames);

    std::printf("before: %.1f LUFS, peak %.1f dBTP\nafter:  %.1f LUFS, peak %.1f dBTP\n", before.get().integrated, before.get().true_peak,
                after.get().integrated, after.get().true_peak);
    return 0;
} catch (const std::exception &e) {
    std::fprintf(stderr, "XvSignal: %s\n", e.what());
    return 1;
}
