#include "core/audio/AudioResampler.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

using djplayer::audio::AudioResampler;

const char* gTestName = "startup";

void expect(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "audio_resampler test failed: %s\n", gTestName);
        std::abort();
    }
}

void testPassThroughStereo() {
    gTestName = "PassThrough 48kHz Stereo";
    AudioResampler resampler;
    resampler.configure(48000, 2, 48000, 2);

    const std::size_t frames = 256;
    std::vector<float> in(frames * 2);
    for (std::size_t i = 0; i < frames; ++i) {
        in[i * 2 + 0] = static_cast<float>(i) * 0.01f;
        in[i * 2 + 1] = -static_cast<float>(i) * 0.01f;
    }

    std::vector<float> out(frames * 2);
    std::size_t consumed = 0;
    const std::size_t out_frames =
        resampler.process(in.data(), frames, consumed, out.data(), frames);

    expect(consumed == frames);
    expect(out_frames == frames);
    for (std::size_t i = 0; i < frames * 2; ++i) {
        expect(out[i] == in[i]);
    }
}

void testMonoToStereo() {
    gTestName = "Mono to Stereo 48kHz";
    AudioResampler resampler;
    resampler.configure(48000, 1, 48000, 2);

    const std::size_t frames = 128;
    std::vector<float> in(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        in[i] = 0.42f;
    }

    std::vector<float> out(frames * 2);
    std::size_t consumed = 0;
    const std::size_t out_frames =
        resampler.process(in.data(), frames, consumed, out.data(), frames);

    expect(consumed == frames);
    expect(out_frames == frames);
    for (std::size_t i = 0; i < frames; ++i) {
        expect(out[i * 2 + 0] == 0.42f);
        expect(out[i * 2 + 1] == 0.42f);
    }
}

void testResample44kTo48k() {
    gTestName = "44.1kHz to 48kHz Resampling (Sine wave preservation)";
    AudioResampler resampler;
    resampler.configure(44100, 2, 48000, 2);

    // 440 Hz test tone at 44.1kHz
    constexpr double kPi = 3.14159265358979323846;
    constexpr double kFreq = 440.0;
    const std::size_t in_frames = 4410;  // 100ms
    std::vector<float> in(in_frames * 2);

    for (std::size_t i = 0; i < in_frames; ++i) {
        const double t = static_cast<double>(i) / 44100.0;
        const auto val = static_cast<float>(std::sin(2.0 * kPi * kFreq * t));
        in[i * 2 + 0] = val;
        in[i * 2 + 1] = val;
    }

    const std::size_t max_out = resampler.estimateOutputFrames(in_frames);
    std::vector<float> out(max_out * 2);

    std::size_t consumed = 0;
    const std::size_t out_frames =
        resampler.process(in.data(), in_frames, consumed, out.data(), max_out);

    // 100ms at 48kHz should be around 4800 frames
    expect(out_frames >= 4780 && out_frames <= 4810);

    // Check that samples are bounded and smooth
    for (std::size_t i = 10; i < out_frames - 10; ++i) {
        const float val = out[i * 2 + 0];
        expect(val >= -1.05f && val <= 1.05f);
        expect(std::abs(val - out[i * 2 + 1]) < 1e-5f);  // L and R identical

        // Compare against expected 440Hz sine wave at 48kHz
        const double t = static_cast<double>(i) / 48000.0;
        const auto expected = static_cast<float>(std::sin(2.0 * kPi * kFreq * t));
        // Catmull-Rom cubic on 440Hz at 44.1k/48k has very low error (< 0.05)
        expect(std::abs(val - expected) < 0.05f);
    }
}

void testStreamingChunkContinuity() {
    gTestName = "Streaming chunk continuity";
    AudioResampler resampler;
    resampler.configure(44100, 2, 48000, 2);

    constexpr double kPi = 3.14159265358979323846;
    constexpr double kFreq = 220.0;
    const std::size_t total_in_frames = 2000;
    std::vector<float> in(total_in_frames * 2);

    for (std::size_t i = 0; i < total_in_frames; ++i) {
        const double t = static_cast<double>(i) / 44100.0;
        const auto val = static_cast<float>(std::sin(2.0 * kPi * kFreq * t));
        in[i * 2 + 0] = val;
        in[i * 2 + 1] = val;
    }

    // Process in small chunks (e.g. 100 frames each)
    std::vector<float> streaming_out;
    std::size_t in_offset = 0;

    while (in_offset < total_in_frames) {
        const std::size_t chunk_in = std::min(static_cast<std::size_t>(100), total_in_frames - in_offset);
        std::vector<float> chunk_out(200 * 2);
        std::size_t consumed = 0;

        const std::size_t produced = resampler.process(
            in.data() + (in_offset * 2), chunk_in, consumed,
            chunk_out.data(), 200);

        streaming_out.insert(streaming_out.end(),
                             chunk_out.begin(),
                             chunk_out.begin() + (produced * 2));
        in_offset += consumed;
        if (consumed == 0) {
            break;
        }
    }

    // Verify there are no NaN or abrupt discontinuities in streaming_out
    const std::size_t total_out_frames = streaming_out.size() / 2;
    expect(total_out_frames > 1500);

    for (std::size_t i = 1; i < total_out_frames; ++i) {
        const float diff = std::abs(streaming_out[i * 2] - streaming_out[(i - 1) * 2]);
        // Adjacent samples of 220Hz at 48kHz should have very small delta (< 0.05)
        expect(diff < 0.05f);
    }
}

}  // namespace

int main() {
    testPassThroughStereo();
    testMonoToStereo();
    testResample44kTo48k();
    testStreamingChunkContinuity();

    std::printf("audio_resampler_tests passed\n");
    return 0;
}
