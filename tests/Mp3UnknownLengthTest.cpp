// An MP3 without a Xing/Info header must report a finite, correct length
// instead of "unknown" (which previously overflowed duration maths in the UI).
#include "decode/AudioDecoder.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<char> data((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    for (const char* tag : {"Xing", "Info", "VBRI"}) {
        auto it = std::search(data.begin(), data.end(), tag, tag + 4);
        if (it != data.end()) std::copy_n("XXXX", 4, it);
    }
    const auto path = std::filesystem::temp_directory_path() / "brickdjp-noxing.mp3";
    {
        std::ofstream out(path, std::ios::binary);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    auto decoder = brickdjp::createAudioDecoder(path);
    std::string error;
    const bool opened = decoder && decoder->open(path, error);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    if (!opened) {
        std::cerr << "open failed: " << error << '\n';
        return 1;
    }
    const uint64_t frames = decoder->format().frames;
    const uint64_t rate = decoder->format().sampleRate;
    if (frames == 0 || frames > 3600 * rate) {
        std::cerr << "implausible frame count " << frames << '\n';
        return 1;
    }
    return 0;
}
