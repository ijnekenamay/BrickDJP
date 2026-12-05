#include "core/BpmStore.h"

#include "core/BpmGrid.h"
#include "decode/DetailAnalyzer.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace brickdjp {
namespace fs = std::filesystem;
namespace {

constexpr char kMagic[4] = {'B', 'D', 'J', 'B'};
constexpr uint32_t kVersion = 1;
constexpr std::size_t kFileBytes = 32;
constexpr int64_t kMaxPhaseFrames = int64_t{6} * 3600 * 48000 * 4;

uint32_t checksum(const unsigned char* data, std::size_t size) {
    uint32_t hash = 2166136261u;
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}

void putU32(unsigned char* out, uint32_t value) {
    for (int i = 0; i < 4; ++i) out[i] = static_cast<unsigned char>(value >> (8 * i));
}
void putU64(unsigned char* out, uint64_t value) {
    for (int i = 0; i < 8; ++i) out[i] = static_cast<unsigned char>(value >> (8 * i));
}
uint32_t getU32(const unsigned char* in) {
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) value |= static_cast<uint32_t>(in[i]) << (8 * i);
    return value;
}
uint64_t getU64(const unsigned char* in) {
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) value |= static_cast<uint64_t>(in[i]) << (8 * i);
    return value;
}

} // namespace

fs::path bpmCachePath(const fs::path& cacheDirectory, const fs::path& track) {
    fs::path path = detailCachePath(cacheDirectory, track);
    path.replace_extension(".bpm");
    return path;
}

bool readBpmRecord(const fs::path& file, BpmRecord& record) {
    record = BpmRecord{};
    std::FILE* in = std::fopen(file.string().c_str(), "rb");
    if (!in) return false;
    unsigned char buffer[kFileBytes + 1];
    const std::size_t got = std::fread(buffer, 1, sizeof(buffer), in);
    std::fclose(in);
    if (got != kFileBytes) return false;
    if (std::memcmp(buffer, kMagic, 4) != 0) return false;
    if (getU32(buffer + 4) != kVersion) return false;
    if (getU32(buffer + 28) != checksum(buffer, 28)) return false;
    const uint32_t flags = getU32(buffer + 8);
    const uint64_t bits = getU64(buffer + 12);
    double bpm = 0.0;
    std::memcpy(&bpm, &bits, sizeof(bpm));
    const int64_t phase = static_cast<int64_t>(getU64(buffer + 20));
    if (!std::isfinite(bpm) || bpm < kBpmMin || bpm > kBpmMax) return false;
    if (phase < 0 || phase > kMaxPhaseFrames) return false;
    record.saved = (flags & 1u) != 0;
    record.bpm = bpm;
    record.phaseFrames = phase;
    return record.saved;
}

bool writeBpmRecord(const fs::path& file, const BpmRecord& record, std::string& error) {
    if (!std::isfinite(record.bpm) || record.bpm < kBpmMin || record.bpm > kBpmMax ||
        record.phaseFrames < 0 || record.phaseFrames > kMaxPhaseFrames) {
        error = "BPM CACHE VALUE INVALID";
        return false;
    }
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    unsigned char buffer[kFileBytes]{};
    std::memcpy(buffer, kMagic, 4);
    putU32(buffer + 4, kVersion);
    putU32(buffer + 8, record.saved ? 1u : 0u);
    uint64_t bits = 0;
    std::memcpy(&bits, &record.bpm, sizeof(bits));
    putU64(buffer + 12, bits);
    putU64(buffer + 20, static_cast<uint64_t>(record.phaseFrames));
    putU32(buffer + 28, checksum(buffer, 28));

    fs::path temporary = file;
    temporary += ".tmp";
    std::FILE* out = std::fopen(temporary.string().c_str(), "wb");
    if (!out) {
        error = "BPM CACHE WRITE FAILED";
        return false;
    }
    const bool ok = std::fwrite(buffer, 1, kFileBytes, out) == kFileBytes;
    const bool closed = std::fclose(out) == 0;
    if (!ok || !closed) {
        std::error_code removeError;
        fs::remove(temporary, removeError);
        error = "BPM CACHE WRITE FAILED";
        return false;
    }
#if defined(_WIN32)
    if (!MoveFileExW(temporary.c_str(), file.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "BPM CACHE REPLACE FAILED";
        return false;
    }
#else
    std::error_code renameError;
    fs::rename(temporary, file, renameError);
    if (renameError) {
        error = "BPM CACHE REPLACE FAILED";
        return false;
    }
#endif
    error.clear();
    return true;
}

} // namespace brickdjp
