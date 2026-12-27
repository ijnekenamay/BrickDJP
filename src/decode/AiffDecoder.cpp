#include "decode/AiffDecoder.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <system_error>

namespace brickdjp {
namespace {

uint16_t be16(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

uint32_t be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

bool tagEquals(const uint8_t* p, const char* tag) {
    return std::memcmp(p, tag, 4) == 0;
}

double extended80(const uint8_t* p) {
    const int sign = (p[0] & 0x80) ? -1 : 1;
    const int exponent = ((p[0] & 0x7F) << 8) | p[1];
    uint64_t mantissa = 0;
    for (int i = 0; i < 8; ++i) mantissa = (mantissa << 8) | p[2 + i];
    if (exponent == 0 || mantissa == 0) return 0.0;
    if (exponent == 0x7FFF) return std::numeric_limits<double>::infinity();
    return sign * std::ldexp(static_cast<double>(mantissa),
                             exponent - 16383 - 63);
}

bool readAt(std::FILE* file, uint64_t offset, uint8_t* output, std::size_t size) {
#if defined(_WIN32)
    if (_fseeki64(file, static_cast<long long>(offset), SEEK_SET) != 0)
        return false;
#else
    if (fseeko(file, static_cast<off_t>(offset), SEEK_SET) != 0) return false;
#endif
    return size == 0 || std::fread(output, 1, size, file) == size;
}

int16_t clampSample(double value) {
    if (!std::isfinite(value)) return 0;
    return static_cast<int16_t>(std::clamp(
        std::round(value), -32768.0, 32767.0));
}

} // namespace

AiffDecoder::~AiffDecoder() {
    if (file_) std::fclose(file_);
}

bool AiffDecoder::open(const std::filesystem::path& path, std::string& error) {
    if (file_) {
        std::fclose(file_);
        file_ = nullptr;
    }
    format_ = {};
    position_ = 0;
    compression_ = "NONE";

    std::error_code ec;
    const uint64_t fileSize = std::filesystem::file_size(path, ec);
    if (ec || fileSize < 12) {
        error = "AIFF LOAD FAILED";
        return false;
    }
#if defined(_WIN32)
    file_ = _wfopen(path.c_str(), L"rb");
#else
    file_ = std::fopen(path.c_str(), "rb");
#endif
    if (!file_) {
        error = "AIFF LOAD FAILED";
        return false;
    }

    uint8_t header[12]{};
    if (!readAt(file_, 0, header, sizeof(header)) ||
        !tagEquals(header, "FORM") ||
        !(tagEquals(header + 8, "AIFF") || tagEquals(header + 8, "AIFC"))) {
        error = "AIFF LOAD FAILED";
        return false;
    }
    const bool aifc = tagEquals(header + 8, "AIFC");
    const uint64_t formEnd = std::min<uint64_t>(
        fileSize, 8ull + be32(header + 4));

    bool haveCommon = false;
    bool haveSound = false;
    uint64_t declaredFrames = 0;
    uint64_t soundBytes = 0;
    uint64_t offset = 12;
    while (offset + 8 <= formEnd) {
        uint8_t chunkHeader[8]{};
        if (!readAt(file_, offset, chunkHeader, sizeof(chunkHeader))) break;
        const uint32_t chunkSize = be32(chunkHeader + 4);
        const uint64_t chunkData = offset + 8;
        if (chunkData > formEnd || chunkSize > formEnd - chunkData) {
            error = "AIFF: TRUNCATED CHUNK";
            return false;
        }
        if (tagEquals(chunkHeader, "COMM")) {
            if (chunkSize < 18) {
                error = "AIFF: BAD COMM";
                return false;
            }
            std::vector<uint8_t> comm(chunkSize);
            if (!readAt(file_, chunkData, comm.data(), comm.size())) {
                error = "AIFF LOAD FAILED";
                return false;
            }
            format_.channels = be16(comm.data());
            declaredFrames = be32(comm.data() + 2);
            bitsPerSample_ = be16(comm.data() + 6);
            const double rate = extended80(comm.data() + 8);
            if (!std::isfinite(rate) || rate <= 0.0 ||
                rate > static_cast<double>(std::numeric_limits<uint32_t>::max())) {
                error = "TRACK INVALID";
                return false;
            }
            format_.sampleRate = static_cast<uint32_t>(std::round(rate));
            if (aifc) {
                if (chunkSize < 22) {
                    error = "AIFF: BAD COMM";
                    return false;
                }
                compression_.assign(reinterpret_cast<const char*>(comm.data() + 18), 4);
            }
            haveCommon = true;
        } else if (tagEquals(chunkHeader, "SSND")) {
            if (chunkSize < 8) {
                error = "AIFF: BAD SSND";
                return false;
            }
            uint8_t soundHeader[8]{};
            if (!readAt(file_, chunkData, soundHeader, sizeof(soundHeader))) {
                error = "AIFF LOAD FAILED";
                return false;
            }
            const uint32_t soundOffset = be32(soundHeader);
            if (soundOffset > chunkSize - 8) {
                error = "AIFF: BAD SSND";
                return false;
            }
            dataOffset_ = chunkData + 8 + soundOffset;
            soundBytes = chunkSize - 8 - soundOffset;
            haveSound = true;
        }
        offset = chunkData + chunkSize + (chunkSize & 1U);
    }

    if (!haveCommon || !haveSound) {
        error = "AIFF LOAD FAILED";
        return false;
    }

    if (compression_ == "NONE" || compression_ == "in24" ||
        compression_ == "in32") {
        sampleKind_ = SampleKind::IntegerBigEndian;
    } else if (compression_ == "sowt") {
        sampleKind_ = SampleKind::IntegerLittleEndian;
    } else if (compression_ == "fl32" || compression_ == "fl64") {
        sampleKind_ = SampleKind::FloatBigEndian;
    } else {
        error = "AIFF: UNSUPPORTED CODEC";
        return false;
    }

    if (compression_ == "fl32") bitsPerSample_ = 32;
    if (compression_ == "fl64") bitsPerSample_ = 64;
    if (compression_ == "in24") bitsPerSample_ = 24;
    if (compression_ == "in32") bitsPerSample_ = 32;
    if (bitsPerSample_ != 8 && bitsPerSample_ != 16 &&
        bitsPerSample_ != 24 && bitsPerSample_ != 32 &&
        bitsPerSample_ != 64) {
        error = "AIFF: UNSUPPORTED BIT DEPTH";
        return false;
    }
    if (sampleKind_ == SampleKind::FloatBigEndian &&
        bitsPerSample_ != 32 && bitsPerSample_ != 64) {
        error = "AIFF: UNSUPPORTED BIT DEPTH";
        return false;
    }
    bytesPerSample_ = (bitsPerSample_ + 7) / 8;
    if (format_.channels == 0) {
        error = "TRACK INVALID";
        return false;
    }
    const uint64_t bytesPerFrame =
        static_cast<uint64_t>(format_.channels) * bytesPerSample_;
    const uint64_t availableFrames = soundBytes / bytesPerFrame;
    format_.frames = std::min(declaredFrames, availableFrames);
    if (!isValidAudioFormat(format_.sampleRate, format_.channels,
                            format_.frames)) {
        error = "TRACK INVALID";
        return false;
    }
    return seek(0);
}

uint64_t AiffDecoder::readFrames(int16_t* output, uint64_t frames,
                                 std::string& error) {
    if (!file_ || !output || frames == 0 || position_ >= format_.frames)
        return 0;
    const uint64_t wanted = std::min(frames, format_.frames - position_);
    const std::size_t samples =
        static_cast<std::size_t>(wanted * format_.channels);
    buffer_.resize(samples * bytesPerSample_);
    if (std::fread(buffer_.data(), 1, buffer_.size(), file_) != buffer_.size()) {
        error = "AIFF READ FAILED";
        return 0;
    }

    for (std::size_t i = 0; i < samples; ++i) {
        const uint8_t* p = buffer_.data() + i * bytesPerSample_;
        if (sampleKind_ == SampleKind::FloatBigEndian) {
            double value = 0.0;
            if (bitsPerSample_ == 32) {
                const uint32_t bits = be32(p);
                float f = 0.0f;
                std::memcpy(&f, &bits, sizeof(f));
                value = f;
            } else {
                const uint64_t bits =
                    (static_cast<uint64_t>(be32(p)) << 32) | be32(p + 4);
                std::memcpy(&value, &bits, sizeof(value));
            }
            output[i] = clampSample(value * 32767.0);
            continue;
        }
        int64_t value = 0;
        if (sampleKind_ == SampleKind::IntegerLittleEndian) {
            for (uint32_t byte = bytesPerSample_; byte-- > 0;)
                value = (value << 8) | p[byte];
        } else {
            for (uint32_t byte = 0; byte < bytesPerSample_; ++byte)
                value = (value << 8) | p[byte];
        }
        const int shift = static_cast<int>(64 - bitsPerSample_);
        value = (value << shift) >> shift;  // sign-extend
        if (bitsPerSample_ > 16) value >>= (bitsPerSample_ - 16);
        else if (bitsPerSample_ < 16) value <<= (16 - bitsPerSample_);
        output[i] = clampSample(static_cast<double>(value));
    }
    position_ += wanted;
    return wanted;
}

bool AiffDecoder::seek(uint64_t frame) {
    if (!file_ || frame > format_.frames) return false;
    const uint64_t offset = dataOffset_ +
        frame * format_.channels * bytesPerSample_;
    uint8_t dummy = 0;
    if (!readAt(file_, offset, &dummy, 0)) return false;
    position_ = frame;
    return true;
}

const AudioFormat& AiffDecoder::format() const noexcept {
    return format_;
}

std::string AiffDecoder::describe() const {
    return compression_ + " " + std::to_string(bitsPerSample_) + "-bit";
}

} // namespace brickdjp
