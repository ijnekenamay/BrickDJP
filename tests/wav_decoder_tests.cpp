#include "core/codec/WavDecoder.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using djplayer::codec::AudioStreamInfo;
using djplayer::codec::WavDecoder;

const char* gTestName = "startup";

void expect(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "wav_decoder test failed: %s\n", gTestName);
        std::abort();
    }
}

std::filesystem::path tempFilePath(const std::string& filename) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "djplayer_wav_tests";
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    return root / filename;
}

void writeU16LE(std::vector<std::uint8_t>& buf, std::uint16_t val) {
    buf.push_back(static_cast<std::uint8_t>(val & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((val >> 8) & 0xFF));
}

void writeU32LE(std::vector<std::uint8_t>& buf, std::uint32_t val) {
    buf.push_back(static_cast<std::uint8_t>(val & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((val >> 8) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((val >> 16) & 0xFF));
    buf.push_back(static_cast<std::uint8_t>((val >> 24) & 0xFF));
}

void writeBytes(std::vector<std::uint8_t>& buf, const char* str, std::size_t len) {
    for (std::size_t i = 0; i < len; ++i) {
        buf.push_back(static_cast<std::uint8_t>(str[i]));
    }
}

std::vector<std::uint8_t> generateWav(std::uint16_t format_tag,
                                      std::uint16_t channels,
                                      std::uint32_t sample_rate,
                                      std::uint16_t bits_per_sample,
                                      const std::vector<std::uint8_t>& pcm_data,
                                      bool extensible = false) {
    std::vector<std::uint8_t> out;
    writeBytes(out, "RIFF", 4);

    const std::uint16_t block_align = channels * (bits_per_sample / 8);
    const std::uint32_t avg_bytes_per_sec = sample_rate * block_align;
    const std::uint32_t fmt_size = extensible ? 40 : 16;
    const std::uint32_t total_riff_size = 4 + (8 + fmt_size) + (8 + static_cast<std::uint32_t>(pcm_data.size()));
    writeU32LE(out, total_riff_size);
    writeBytes(out, "WAVE", 4);

    // fmt chunk
    writeBytes(out, "fmt ", 4);
    writeU32LE(out, fmt_size);
    if (!extensible) {
        writeU16LE(out, format_tag);
        writeU16LE(out, channels);
        writeU32LE(out, sample_rate);
        writeU32LE(out, avg_bytes_per_sec);
        writeU16LE(out, block_align);
        writeU16LE(out, bits_per_sample);
    } else {
        writeU16LE(out, 0xFFFE);  // WAVE_FORMAT_EXTENSIBLE
        writeU16LE(out, channels);
        writeU32LE(out, sample_rate);
        writeU32LE(out, avg_bytes_per_sec);
        writeU16LE(out, block_align);
        writeU16LE(out, bits_per_sample);
        writeU16LE(out, 22);  // cbSize
        writeU16LE(out, bits_per_sample);  // wValidBitsPerSample
        writeU32LE(out, channels == 1 ? 0x04 : 0x03);  // dwChannelMask
        // SubFormat GUID
        if (format_tag == 1) {
            // PCM GUID
            const std::uint8_t guid[16] = {
                0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};
            out.insert(out.end(), guid, guid + 16);
        } else {
            // Float GUID
            const std::uint8_t guid[16] = {
                0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};
            out.insert(out.end(), guid, guid + 16);
        }
    }

    // data chunk
    writeBytes(out, "data", 4);
    writeU32LE(out, static_cast<std::uint32_t>(pcm_data.size()));
    out.insert(out.end(), pcm_data.begin(), pcm_data.end());

    return out;
}

void writeBinaryFile(const std::filesystem::path& path, const std::vector<std::uint8_t>& data) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    expect(static_cast<bool>(ofs));
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    ofs.flush();
    expect(static_cast<bool>(ofs));
}

void test16BitPcmStereo() {
    gTestName = "16-bit PCM Stereo 44.1kHz";
    const std::uint32_t rate = 44100;
    const std::uint16_t channels = 2;
    const std::size_t frame_count = 1000;

    std::vector<std::uint8_t> raw_pcm;
    raw_pcm.reserve(frame_count * channels * sizeof(std::int16_t));
    for (std::size_t i = 0; i < frame_count; ++i) {
        // Known pattern: Left = +0.5 (-16384), Right = -0.5 (-16384)
        const auto l = static_cast<std::int16_t>(16384);
        const auto r = static_cast<std::int16_t>(-16384);
        writeU16LE(raw_pcm, static_cast<std::uint16_t>(l));
        writeU16LE(raw_pcm, static_cast<std::uint16_t>(r));
    }

    const auto wav_data = generateWav(1, channels, rate, 16, raw_pcm);
    const auto file_path = tempFilePath("test_16bit_stereo.wav");
    writeBinaryFile(file_path, wav_data);

    WavDecoder decoder;
    expect(decoder.open(file_path.u8string()));
    expect(decoder.isOpen());

    const auto& info = decoder.info();
    expect(info.sample_rate == rate);
    expect(info.channel_count == channels);
    expect(info.bit_depth == 16);
    expect(info.total_frames == frame_count);
    expect(std::abs(info.durationSeconds() - (1000.0 / 44100.0)) < 1e-6);

    std::vector<float> decoded(frame_count * channels);
    const std::size_t read = decoder.readFrames(decoded.data(), frame_count);
    expect(read == frame_count);
    expect(decoder.currentFrame() == frame_count);

    for (std::size_t i = 0; i < frame_count; ++i) {
        expect(std::abs(decoded[i * 2 + 0] - 0.5f) < 1e-4f);
        expect(std::abs(decoded[i * 2 + 1] - (-0.5f)) < 1e-4f);
    }

    // Reading at EOF must return 0
    expect(decoder.readFrames(decoded.data(), 10) == 0);
    decoder.close();
    expect(!decoder.isOpen());
}

void test24BitPcmStereo() {
    gTestName = "24-bit PCM Stereo 48kHz";
    const std::uint32_t rate = 48000;
    const std::uint16_t channels = 2;
    const std::size_t frame_count = 500;

    std::vector<std::uint8_t> raw_pcm;
    raw_pcm.reserve(frame_count * channels * 3);
    for (std::size_t i = 0; i < frame_count; ++i) {
        // Left: +0.25 (2097152 = 0x200000)
        // Right: -0.25 (-2097152 = 0xFFE00000 in 24-bit: 0x00, 0x00, 0xE0)
        raw_pcm.push_back(0x00);
        raw_pcm.push_back(0x00);
        raw_pcm.push_back(0x20);

        raw_pcm.push_back(0x00);
        raw_pcm.push_back(0x00);
        raw_pcm.push_back(0xE0);
    }

    const auto wav_data = generateWav(1, channels, rate, 24, raw_pcm);
    const auto file_path = tempFilePath("test_24bit_stereo.wav");
    writeBinaryFile(file_path, wav_data);

    WavDecoder decoder;
    expect(decoder.open(file_path.u8string()));
    expect(decoder.isOpen());

    const auto& info = decoder.info();
    expect(info.sample_rate == rate);
    expect(info.channel_count == channels);
    expect(info.bit_depth == 24);
    expect(info.total_frames == frame_count);

    std::vector<float> decoded(frame_count * channels);
    const std::size_t read = decoder.readFrames(decoded.data(), frame_count);
    expect(read == frame_count);

    for (std::size_t i = 0; i < frame_count; ++i) {
        expect(std::abs(decoded[i * 2 + 0] - 0.25f) < 1e-6f);
        expect(std::abs(decoded[i * 2 + 1] - (-0.25f)) < 1e-6f);
    }
}

void test32BitFloatExtensible() {
    gTestName = "32-bit Float Extensible 96kHz";
    const std::uint32_t rate = 96000;
    const std::uint16_t channels = 2;
    const std::size_t frame_count = 300;

    std::vector<std::uint8_t> raw_pcm;
    raw_pcm.resize(frame_count * channels * sizeof(float));
    auto* float_ptr = reinterpret_cast<float*>(raw_pcm.data());
    for (std::size_t i = 0; i < frame_count; ++i) {
        float_ptr[i * 2 + 0] = 0.75f;
        float_ptr[i * 2 + 1] = -0.75f;
    }

    const auto wav_data = generateWav(3, channels, rate, 32, raw_pcm, true);
    const auto file_path = tempFilePath("test_32bit_extensible.wav");
    writeBinaryFile(file_path, wav_data);

    WavDecoder decoder;
    expect(decoder.open(file_path.u8string()));
    expect(decoder.isOpen());

    const auto& info = decoder.info();
    expect(info.sample_rate == rate);
    expect(info.channel_count == channels);
    expect(info.bit_depth == 32);
    expect(info.total_frames == frame_count);

    std::vector<float> decoded(frame_count * channels);
    const std::size_t read = decoder.readFrames(decoded.data(), frame_count);
    expect(read == frame_count);

    for (std::size_t i = 0; i < frame_count; ++i) {
        expect(decoded[i * 2 + 0] == 0.75f);
        expect(decoded[i * 2 + 1] == -0.75f);
    }
}

void testSeek() {
    gTestName = "WavDecoder seekFrame";
    const std::uint32_t rate = 48000;
    const std::uint16_t channels = 1;  // Mono
    const std::size_t frame_count = 1000;

    std::vector<std::uint8_t> raw_pcm;
    raw_pcm.reserve(frame_count * sizeof(std::int16_t));
    for (std::size_t i = 0; i < frame_count; ++i) {
        const auto val = static_cast<std::int16_t>(i);
        writeU16LE(raw_pcm, static_cast<std::uint16_t>(val));
    }

    const auto wav_data = generateWav(1, channels, rate, 16, raw_pcm);
    const auto file_path = tempFilePath("test_seek.wav");
    writeBinaryFile(file_path, wav_data);

    WavDecoder decoder;
    expect(decoder.open(file_path.u8string()));

    // Seek to middle
    expect(decoder.seekFrame(500));
    expect(decoder.currentFrame() == 500);

    float sample = 0.0f;
    expect(decoder.readFrames(&sample, 1) == 1);
    expect(decoder.currentFrame() == 501);
    expect(std::abs(sample - (500.0f / 32768.0f)) < 1e-4f);

    // Seek back to start
    expect(decoder.seekFrame(0));
    expect(decoder.currentFrame() == 0);
    expect(decoder.readFrames(&sample, 1) == 1);
    expect(std::abs(sample - 0.0f) < 1e-4f);

    // Seek to end
    expect(decoder.seekFrame(1000));
    expect(decoder.currentFrame() == 1000);
    expect(decoder.readFrames(&sample, 1) == 0);
}

void testCorruptAndInvalidFiles() {
    gTestName = "corrupted and invalid files";
    WavDecoder decoder;

    // Non-existent file
    expect(!decoder.open("non_existent_file.wav"));
    expect(std::string(decoder.lastError()).find("does not exist") != std::string::npos);

    // Empty file
    const auto empty_path = tempFilePath("empty.wav");
    writeBinaryFile(empty_path, {});
    expect(!decoder.open(empty_path.u8string()));
    expect(!decoder.isOpen());

    // Bad magic ("RIFX" instead of "RIFF")
    std::vector<std::uint8_t> bad_magic = {'R', 'I', 'F', 'X', 0, 0, 0, 0, 'W', 'A', 'V', 'E'};
    const auto bad_magic_path = tempFilePath("bad_magic.wav");
    writeBinaryFile(bad_magic_path, bad_magic);
    expect(!decoder.open(bad_magic_path.u8string()));

    // Bad format ("AVI " instead of "WAVE")
    std::vector<std::uint8_t> bad_wave = {'R', 'I', 'F', 'F', 4, 0, 0, 0, 'A', 'V', 'I', ' '};
    const auto bad_wave_path = tempFilePath("bad_wave.wav");
    writeBinaryFile(bad_wave_path, bad_wave);
    expect(!decoder.open(bad_wave_path.u8string()));

    // Missing data chunk
    std::vector<std::uint8_t> missing_data;
    writeBytes(missing_data, "RIFF", 4);
    writeU32LE(missing_data, 28);
    writeBytes(missing_data, "WAVE", 4);
    writeBytes(missing_data, "fmt ", 4);
    writeU32LE(missing_data, 16);
    writeU16LE(missing_data, 1);
    writeU16LE(missing_data, 2);
    writeU32LE(missing_data, 44100);
    writeU32LE(missing_data, 176400);
    writeU16LE(missing_data, 4);
    writeU16LE(missing_data, 16);
    const auto missing_data_path = tempFilePath("missing_data.wav");
    writeBinaryFile(missing_data_path, missing_data);
    expect(!decoder.open(missing_data_path.u8string()));
}

}  // namespace

int main() {
    test16BitPcmStereo();
    test24BitPcmStereo();
    test32BitFloatExtensible();
    testSeek();
    testCorruptAndInvalidFiles();

    std::error_code ec;
    std::filesystem::remove_all(tempFilePath("").parent_path(), ec);

    std::printf("wav_decoder_tests passed\n");
    return 0;
}
