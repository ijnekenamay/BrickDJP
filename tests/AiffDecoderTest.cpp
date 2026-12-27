#include "decode/AudioDecoder.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace brickdjp;
namespace fs = std::filesystem;
namespace {
int failures = 0;
void check(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

void put16(std::ofstream& out, uint16_t value) {
    const char bytes[2] = {static_cast<char>(value >> 8),
                           static_cast<char>(value)};
    out.write(bytes, 2);
}
void put32(std::ofstream& out, uint32_t value) {
    const char bytes[4] = {static_cast<char>(value >> 24),
                           static_cast<char>(value >> 16),
                           static_cast<char>(value >> 8),
                           static_cast<char>(value)};
    out.write(bytes, 4);
}
void putRate(std::ofstream& out) {
    // 48000 Hz as an 80-bit IEEE extended float.
    const uint8_t rate[10] = {0x40, 0x0E, 0xBB, 0x80, 0, 0, 0, 0, 0, 0};
    out.write(reinterpret_cast<const char*>(rate), sizeof(rate));
}

void writeAiff(const fs::path& path, bool aifc, const char* compression,
               uint16_t bits, const std::vector<uint8_t>& samples) {
    std::ofstream out(path, std::ios::binary);
    const uint32_t commSize = aifc ? 24 : 18;
    const uint32_t ssndSize = 8 + static_cast<uint32_t>(samples.size());
    const uint32_t formSize = 4 + 8 + commSize + 8 + ssndSize +
        (ssndSize & 1U);
    out.write("FORM", 4);
    put32(out, formSize);
    out.write(aifc ? "AIFC" : "AIFF", 4);
    out.write("COMM", 4);
    put32(out, commSize);
    put16(out, 2);       // channels
    put32(out, 2);       // frames
    put16(out, bits);
    putRate(out);
    if (aifc) {
        out.write(compression, 4);
        put16(out, 0);   // empty compression name (padded to even)
    }
    out.write("SSND", 4);
    put32(out, ssndSize);
    put32(out, 0);       // offset
    put32(out, 0);       // block size
    out.write(reinterpret_cast<const char*>(samples.data()),
              static_cast<std::streamsize>(samples.size()));
    if (ssndSize & 1U) out.put(0);
}
} // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "brickdjp-aiff-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    std::string error;
    std::array<int16_t, 4> output{};

    // 16-bit big-endian PCM: 1000, -1000, 32767, -32768.
    writeAiff(root / "pcm16.aiff", false, "NONE", 16,
              {0x03, 0xE8, 0xFC, 0x18, 0x7F, 0xFF, 0x80, 0x00});
    auto decoder = createAudioDecoder(root / "pcm16.aiff");
    check(decoder && decoder->open(root / "pcm16.aiff", error), "open AIFF");
    check(decoder->format().sampleRate == 48000 &&
          decoder->format().channels == 2 && decoder->format().frames == 2,
          "AIFF format");
    check(decoder->readFrames(output.data(), 2, error) == 2 &&
          output[0] == 1000 && output[1] == -1000 &&
          output[2] == 32767 && output[3] == -32768, "AIFF PCM16 samples");
    check(decoder->seek(1) &&
          decoder->readFrames(output.data(), 1, error) == 1 &&
          output[0] == 32767, "AIFF seek");

    // 24-bit big-endian PCM.
    writeAiff(root / "pcm24.aif", false, "NONE", 24,
              {0x40, 0x00, 0x00, 0xC0, 0x00, 0x00,
               0x7F, 0xFF, 0xFF, 0x80, 0x00, 0x00});
    decoder = createAudioDecoder(root / "pcm24.aif");
    check(decoder && decoder->open(root / "pcm24.aif", error), "open AIFF24");
    check(decoder->readFrames(output.data(), 2, error) == 2 &&
          output[0] == 16384 && output[1] == -16384 &&
          output[2] == 32767 && output[3] == -32768, "AIFF PCM24 samples");

    // AIFF-C sowt: little-endian 16-bit PCM.
    writeAiff(root / "sowt.aiff", true, "sowt", 16,
              {0xE8, 0x03, 0x18, 0xFC, 0xFF, 0x7F, 0x00, 0x80});
    decoder = createAudioDecoder(root / "sowt.aiff");
    check(decoder && decoder->open(root / "sowt.aiff", error), "open AIFC sowt");
    check(decoder->readFrames(output.data(), 2, error) == 2 &&
          output[0] == 1000 && output[1] == -1000, "AIFC sowt samples");

    // AIFF-C fl32.
    std::vector<uint8_t> floats;
    for (float value : {0.5f, -0.5f, 1.0f, -1.0f}) {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        floats.push_back(static_cast<uint8_t>(bits >> 24));
        floats.push_back(static_cast<uint8_t>(bits >> 16));
        floats.push_back(static_cast<uint8_t>(bits >> 8));
        floats.push_back(static_cast<uint8_t>(bits));
    }
    writeAiff(root / "float.aiff", true, "fl32", 32, floats);
    decoder = createAudioDecoder(root / "float.aiff");
    check(decoder && decoder->open(root / "float.aiff", error), "open AIFC fl32");
    check(decoder->readFrames(output.data(), 2, error) == 2 &&
          std::abs(output[0] - 16384) <= 1 && output[2] == 32767,
          "AIFC float samples");

    writeAiff(root / "ima.aiff", true, "ima4", 16,
              {0, 0, 0, 0, 0, 0, 0, 0});
    decoder = createAudioDecoder(root / "ima.aiff");
    check(decoder && !decoder->open(root / "ima.aiff", error) &&
          error == "AIFF: UNSUPPORTED CODEC", "unsupported AIFC rejected");

    check(std::string(audioFormatName(root / "x.aif")) == "AIFF",
          "AIFF format name");
    fs::remove_all(root, ec);
    return failures ? 1 : 0;
}
