#include "decode/AudioDecoder.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <string>

namespace {

bool writeCorruptFile(const std::filesystem::path& path, uint32_t seed) {
    std::mt19937 generator(seed);
    std::uniform_int_distribution<int> byteDistribution(0, 255);
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;
    for (int i = 0; i < 8192; ++i) {
        file.put(static_cast<char>(byteDistribution(generator)));
    }
    return file.good();
}

bool verifyCorruptDecoderInputs() {
    constexpr std::array<const char*, 3> extensions{{".wav", ".mp3", ".flac"}};
    std::array<int16_t, 4096 * 8> samples{};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory = std::filesystem::temp_directory_path();
    for (std::size_t codec = 0; codec < extensions.size(); ++codec) {
        for (uint32_t iteration = 0; iteration < 16; ++iteration) {
            const auto path = directory /
                ("brickdjp-corrupt-" + std::to_string(stamp) + "-" +
                 std::to_string(codec) + "-" + std::to_string(iteration) +
                 extensions[codec]);
            if (!writeCorruptFile(path, static_cast<uint32_t>(stamp) + iteration)) {
                std::cerr << "Could not create corrupt decoder fixture\n";
                return false;
            }

            auto decoder = brickdjp::createAudioDecoder(path);
            std::string error;
            if (decoder && decoder->open(path, error)) {
                const auto& format = decoder->format();
                if (format.channels == 0 || format.channels > 8 ||
                    format.sampleRate == 0 || format.sampleRate > 384000) {
                    std::cerr << "Corrupt decoder reported an invalid audio format\n";
                    return false;
                }
                for (int read = 0; read < 4; ++read) {
                    error.clear();
                    const uint64_t frames =
                        decoder->readFrames(samples.data(), 4096, error);
                    if (frames > 4096) {
                        std::cerr << "Corrupt decoder returned too many frames\n";
                        return false;
                    }
                    if (!error.empty() || frames == 0) break;
                }
                if (format.frames > 0 && !decoder->seek(format.frames / 2)) {
                    std::cerr << "Corrupt decoder seek failed after a successful open\n";
                    return false;
                }
            }

            std::error_code removeError;
            std::filesystem::remove(path, removeError);
            if (removeError) {
                std::cerr << "Could not remove corrupt decoder fixture: "
                          << removeError.message() << '\n';
                return false;
            }
        }
    }
    return true;
}

} // namespace

int main() {
    return verifyCorruptDecoderInputs() ? 0 : 1;
}
