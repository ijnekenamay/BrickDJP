#include "core/codec/WavDecoder.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <limits>

namespace djplayer::codec {
namespace {

std::filesystem::path pathFromUtf8(std::string_view text) {
    return std::filesystem::u8path(text.begin(), text.end());
}

std::uint16_t readU16LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}

std::uint32_t readU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

constexpr std::uint8_t kPcmGuidSubformat[16] = {
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};

constexpr std::uint8_t kFloatGuidSubformat[16] = {
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71};

}  // namespace

WavDecoder::WavDecoder() = default;

WavDecoder::~WavDecoder() {
    close();
}

WavDecoder::WavDecoder(WavDecoder&& other) noexcept
    : file_(std::move(other.file_)),
      info_(other.info_),
      current_frame_(other.current_frame_),
      data_chunk_offset_(other.data_chunk_offset_),
      data_chunk_size_(other.data_chunk_size_),
      bytes_per_frame_(other.bytes_per_frame_),
      format_type_(other.format_type_),
      error_(std::move(other.error_)),
      read_buffer_(std::move(other.read_buffer_)) {
    other.close();
}

WavDecoder& WavDecoder::operator=(WavDecoder&& other) noexcept {
    if (this != &other) {
        close();
        file_ = std::move(other.file_);
        info_ = other.info_;
        current_frame_ = other.current_frame_;
        data_chunk_offset_ = other.data_chunk_offset_;
        data_chunk_size_ = other.data_chunk_size_;
        bytes_per_frame_ = other.bytes_per_frame_;
        format_type_ = other.format_type_;
        error_ = std::move(other.error_);
        read_buffer_ = std::move(other.read_buffer_);
        other.close();
    }
    return *this;
}

void WavDecoder::setError(std::string message) {
    error_ = std::move(message);
}

const char* WavDecoder::lastError() const noexcept {
    return error_.c_str();
}

bool WavDecoder::isOpen() const noexcept {
    return file_.is_open() && bytes_per_frame_ > 0;
}

const AudioStreamInfo& WavDecoder::info() const noexcept {
    return info_;
}

std::uint64_t WavDecoder::currentFrame() const noexcept {
    return current_frame_;
}

void WavDecoder::close() noexcept {
    if (file_.is_open()) {
        file_.close();
    }
    info_ = {};
    current_frame_ = 0;
    data_chunk_offset_ = 0;
    data_chunk_size_ = 0;
    bytes_per_frame_ = 0;
    format_type_ = WavFormatType::Unknown;
    read_buffer_.clear();
}

bool WavDecoder::open(const std::string& utf8_path) {
    close();
    error_.clear();

    const std::filesystem::path path = pathFromUtf8(utf8_path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        setError("file does not exist or is not a regular file: " + utf8_path);
        return false;
    }

    file_.open(path, std::ios::binary);
    if (!file_) {
        setError("failed to open file: " + utf8_path);
        return false;
    }

    if (!parseHeader()) {
        close();
        return false;
    }

    return true;
}

bool WavDecoder::parseHeader() {
    // 1. RIFF Header: 12 bytes
    std::uint8_t riff_header[12];
    file_.read(reinterpret_cast<char*>(riff_header), sizeof(riff_header));
    if (file_.gcount() != sizeof(riff_header)) {
        setError("file is too short for a RIFF header");
        return false;
    }

    if (std::memcmp(riff_header, "RIFF", 4) != 0) {
        setError("not a RIFF file (invalid magic)");
        return false;
    }

    if (std::memcmp(riff_header + 8, "WAVE", 4) != 0) {
        setError("not a WAVE file (missing WAVE signature)");
        return false;
    }

    bool has_fmt = false;
    bool has_data = false;

    // 2. Iterate chunks
    while (file_) {
        std::uint8_t chunk_header[8];
        file_.read(reinterpret_cast<char*>(chunk_header), sizeof(chunk_header));
        if (file_.gcount() < 8) {
            break;  // Reached end of file
        }

        const char* chunk_id = reinterpret_cast<const char*>(chunk_header);
        const std::uint32_t chunk_size = readU32LE(chunk_header + 4);
        const std::streampos chunk_data_pos = file_.tellg();

        if (std::memcmp(chunk_id, "fmt ", 4) == 0) {
            if (chunk_size < 16) {
                setError("invalid fmt chunk size (too small)");
                return false;
            }

            std::vector<std::uint8_t> fmt_data(chunk_size);
            file_.read(reinterpret_cast<char*>(fmt_data.data()), chunk_size);
            if (static_cast<std::size_t>(file_.gcount()) != chunk_size) {
                setError("corrupted fmt chunk data");
                return false;
            }

            const std::uint16_t wFormatTag = readU16LE(fmt_data.data());
            const std::uint16_t nChannels = readU16LE(fmt_data.data() + 2);
            const std::uint32_t nSamplesPerSec = readU32LE(fmt_data.data() + 4);
            const std::uint16_t nBlockAlign = readU16LE(fmt_data.data() + 12);
            const std::uint16_t wBitsPerSample = readU16LE(fmt_data.data() + 14);

            if (nChannels == 0 || nChannels > 2) {
                setError("unsupported channel count (must be mono or stereo): " +
                         std::to_string(nChannels));
                return false;
            }

            if (nSamplesPerSec == 0 || nSamplesPerSec > 384'000) {
                setError("unsupported sample rate: " + std::to_string(nSamplesPerSec));
                return false;
            }

            if (wFormatTag == static_cast<std::uint16_t>(WavFormatType::Pcm)) {
                if (wBitsPerSample != 8 && wBitsPerSample != 16 &&
                    wBitsPerSample != 24 && wBitsPerSample != 32) {
                    setError("unsupported PCM bit depth: " + std::to_string(wBitsPerSample));
                    return false;
                }
                format_type_ = WavFormatType::Pcm;
            } else if (wFormatTag == static_cast<std::uint16_t>(WavFormatType::IeeeFloat)) {
                if (wBitsPerSample != 32) {
                    setError("unsupported IEEE float bit depth: " + std::to_string(wBitsPerSample));
                    return false;
                }
                format_type_ = WavFormatType::IeeeFloat;
            } else if (wFormatTag == static_cast<std::uint16_t>(WavFormatType::Extensible)) {
                if (chunk_size < 40) {
                    setError("fmt chunk too small for WAVEFORMATEXTENSIBLE");
                    return false;
                }
                const std::uint8_t* subformat = fmt_data.data() + 24;
                if (std::memcmp(subformat, kPcmGuidSubformat, 16) == 0) {
                    if (wBitsPerSample != 16 && wBitsPerSample != 24 && wBitsPerSample != 32) {
                        setError("unsupported extensible PCM bit depth: " + std::to_string(wBitsPerSample));
                        return false;
                    }
                    format_type_ = WavFormatType::Pcm;
                } else if (std::memcmp(subformat, kFloatGuidSubformat, 16) == 0) {
                    if (wBitsPerSample != 32) {
                        setError("unsupported extensible float bit depth: " + std::to_string(wBitsPerSample));
                        return false;
                    }
                    format_type_ = WavFormatType::IeeeFloat;
                } else {
                    setError("unsupported extensible subformat GUID");
                    return false;
                }
            } else {
                setError("unsupported WAVE format tag: " + std::to_string(wFormatTag));
                return false;
            }

            const std::uint16_t expected_block_align =
                static_cast<std::uint16_t>(nChannels * (wBitsPerSample / 8));
            if (nBlockAlign != expected_block_align) {
                setError("mismatched block align");
                return false;
            }

            info_.sample_rate = nSamplesPerSec;
            info_.channel_count = nChannels;
            info_.bit_depth = wBitsPerSample;
            bytes_per_frame_ = expected_block_align;
            has_fmt = true;
        } else if (std::memcmp(chunk_id, "data", 4) == 0) {
            data_chunk_offset_ = static_cast<std::uint64_t>(chunk_data_pos);
            data_chunk_size_ = chunk_size;
            has_data = true;

            // Stop search if we already have fmt chunk
            if (has_fmt) {
                break;
            }
        }

        // Seek to next chunk, accounting for word-alignment padding
        const std::uint64_t padded_size = chunk_size + (chunk_size & 1);
        file_.seekg(static_cast<std::streamoff>(chunk_data_pos + static_cast<std::streamoff>(padded_size)),
                    std::ios::beg);
    }

    if (!has_fmt) {
        setError("missing 'fmt ' chunk in WAVE file");
        return false;
    }

    if (!has_data) {
        setError("missing 'data' chunk in WAVE file");
        return false;
    }

    if (bytes_per_frame_ == 0) {
        setError("invalid audio frame configuration");
        return false;
    }

    info_.total_frames = data_chunk_size_ / bytes_per_frame_;
    current_frame_ = 0;

    // Seek to the start of data chunk
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(data_chunk_offset_), std::ios::beg);
    if (!file_) {
        setError("failed to seek to audio data");
        return false;
    }

    return true;
}

bool WavDecoder::seekFrame(std::uint64_t target_frame) {
    if (!isOpen()) {
        setError("decoder is not open");
        return false;
    }

    if (target_frame > info_.total_frames) {
        target_frame = info_.total_frames;
    }

    file_.clear();
    const std::uint64_t byte_offset =
        data_chunk_offset_ + (target_frame * bytes_per_frame_);
    file_.seekg(static_cast<std::streamoff>(byte_offset), std::ios::beg);
    if (!file_) {
        setError("failed to seek within file");
        return false;
    }

    current_frame_ = target_frame;
    return true;
}

std::size_t WavDecoder::readFrames(float* interleaved_out,
                                   std::size_t max_frames) {
    if (!isOpen() || interleaved_out == nullptr || max_frames == 0) {
        return 0;
    }

    if (current_frame_ >= info_.total_frames) {
        return 0;  // EOF
    }

    const std::size_t remaining_frames =
        static_cast<std::size_t>(info_.total_frames - current_frame_);
    const std::size_t frames_to_read = std::min(max_frames, remaining_frames);
    const std::size_t bytes_to_read = frames_to_read * bytes_per_frame_;

    if (read_buffer_.size() < bytes_to_read) {
        read_buffer_.resize(bytes_to_read);
    }

    file_.read(reinterpret_cast<char*>(read_buffer_.data()),
               static_cast<std::streamsize>(bytes_to_read));
    const std::size_t bytes_read = static_cast<std::size_t>(file_.gcount());
    const std::size_t actual_frames = bytes_read / bytes_per_frame_;

    if (actual_frames == 0) {
        return 0;
    }

    const std::size_t total_samples = actual_frames * info_.channel_count;

    if (format_type_ == WavFormatType::IeeeFloat) {
        const auto* src = reinterpret_cast<const float*>(read_buffer_.data());
        for (std::size_t i = 0; i < total_samples; ++i) {
            interleaved_out[i] = src[i];
        }
    } else if (format_type_ == WavFormatType::Pcm) {
        if (info_.bit_depth == 16) {
            const auto* src =
                reinterpret_cast<const std::int16_t*>(read_buffer_.data());
            constexpr float kScale16 = 1.0f / 32768.0f;
            for (std::size_t i = 0; i < total_samples; ++i) {
                interleaved_out[i] = static_cast<float>(src[i]) * kScale16;
            }
        } else if (info_.bit_depth == 24) {
            const std::uint8_t* src = read_buffer_.data();
            constexpr float kScale24 = 1.0f / 8388608.0f;
            for (std::size_t i = 0; i < total_samples; ++i) {
                const std::int32_t val =
                    static_cast<std::int32_t>(src[0]) |
                    (static_cast<std::int32_t>(src[1]) << 8) |
                    (static_cast<std::int32_t>(static_cast<std::int8_t>(src[2])) << 16);
                src += 3;
                interleaved_out[i] = static_cast<float>(val) * kScale24;
            }
        } else if (info_.bit_depth == 32) {
            const auto* src =
                reinterpret_cast<const std::int32_t*>(read_buffer_.data());
            constexpr float kScale32 = 1.0f / 2147483648.0f;
            for (std::size_t i = 0; i < total_samples; ++i) {
                interleaved_out[i] = static_cast<float>(src[i]) * kScale32;
            }
        } else if (info_.bit_depth == 8) {
            const std::uint8_t* src = read_buffer_.data();
            constexpr float kScale8 = 1.0f / 128.0f;
            for (std::size_t i = 0; i < total_samples; ++i) {
                interleaved_out[i] =
                    static_cast<float>(static_cast<int>(src[i]) - 128) * kScale8;
            }
        }
    }

    current_frame_ += actual_frames;
    return actual_frames;
}

}  // namespace djplayer::codec
