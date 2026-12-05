// File-derived values (rate, channels, frames) of 0 / UINT64_MAX / huge must be rejected.
#include "decode/AudioDecoder.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

void put(std::ofstream& f, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) f.put(static_cast<char>((v >> (8 * i)) & 0xFF));
}

bool wavOpens(uint32_t rate, uint16_t channels, uint32_t dataBytes) {
    const auto path = std::filesystem::temp_directory_path() / "brickdjp-abnormal.wav";
    {
        std::ofstream f(path, std::ios::binary);
        f.write("RIFF", 4); put(f, 36 + 64, 4); f.write("WAVEfmt ", 8);
        put(f, 16, 4); put(f, 1, 2); put(f, channels, 2); put(f, rate, 4);
        put(f, static_cast<uint64_t>(rate) * channels * 2, 4);
        put(f, static_cast<uint64_t>(channels) * 2, 2); put(f, 16, 2);
        f.write("data", 4); put(f, dataBytes, 4);
        for (int i = 0; i < 64; ++i) f.put(0);
    }
    auto decoder = brickdjp::createAudioDecoder(path);
    std::string error;
    const bool ok = decoder && decoder->open(path, error);
    if (!ok && error != "TRACK INVALID" && error != "WAV LOAD FAILED") {
        std::cerr << "unexpected error: " << error << '\n';
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return ok;
}

} // namespace

int main() {
    using brickdjp::isValidAudioFormat;
    int failures = 0;
    const auto expect = [&](bool actual, bool wanted, const char* what) {
        if (actual != wanted) { std::cerr << "FAIL: " << what << '\n'; ++failures; }
    };
    constexpr uint64_t kMax = UINT64_MAX;
    expect(isValidAudioFormat(44100, 2, 44100), true, "normal");
    expect(isValidAudioFormat(0, 2, 100), false, "rate 0");
    expect(isValidAudioFormat(kMax, 2, 100), false, "rate max");
    expect(isValidAudioFormat(44100, 0, 100), false, "channels 0");
    expect(isValidAudioFormat(44100, 65535, 100), false, "channels huge");
    expect(isValidAudioFormat(44100, 2, 0), false, "frames 0");
    expect(isValidAudioFormat(44100, 2, kMax), false, "frames unknown");
    expect(isValidAudioFormat(44100, 2, 44100ull * 3600 * 24), false, "frames 24h");
    expect(isValidAudioFormat(static_cast<uint64_t>(-1), 2, 100), false, "rate negative");

    expect(wavOpens(44100, 2, 64), true, "valid wav");
    expect(wavOpens(0, 2, 64), false, "wav rate 0");
    expect(wavOpens(0xFFFFFFFFu, 2, 64), false, "wav rate max");
    expect(wavOpens(44100, 0, 64), false, "wav channels 0");
    expect(wavOpens(44100, 65535, 64), false, "wav channels huge");
    expect(wavOpens(44100, 2, 0), false, "wav empty data");
    // dr_wav clamps the declared size to the real file size, so this is a small valid file.
    expect(wavOpens(8000, 1, 0xFFFFFFFFu), true, "wav huge declared size clamped");
    return failures == 0 ? 0 : 1;
}
