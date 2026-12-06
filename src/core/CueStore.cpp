#include "core/CueStore.h"

#include "decode/DetailAnalyzer.h"

#include <cstdio>
#include <cstring>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace brickdjp {
namespace fs = std::filesystem;
namespace {

constexpr char kMagic[4] = {'B', 'D', 'J', 'C'};
constexpr uint32_t kVersion = 1;
constexpr std::size_t kFileBytes = 100;
constexpr uint32_t kFlagSaved = 1u;
constexpr uint64_t kMaxFrame = uint64_t{6} * 3600 * 48000 * 4;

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

bool validRecord(const CueRecord& record) {
    for (int64_t cue : record.hotCues) {
        if (cue < -1 || (cue >= 0 && static_cast<uint64_t>(cue) > kMaxFrame)) {
            return false;
        }
    }
    if (record.loopIn > kMaxFrame || record.loopOut > kMaxFrame) return false;
    switch (record.loopStage) {
        case LoopStage::None:
            return record.loopIn == 0 && record.loopOut == 0;
        case LoopStage::InSet:
            return record.loopIn <= kMaxFrame;
        case LoopStage::Active:
        case LoopStage::Exited:
            return record.loopOut > record.loopIn && record.loopIn <= kMaxFrame &&
                   record.loopOut <= kMaxFrame;
    }
    return false;
}

} // namespace

fs::path cueCachePath(const fs::path& cacheDirectory, const fs::path& track) {
    fs::path path = detailCachePath(cacheDirectory, track);
    path.replace_extension(".cues");
    return path;
}

bool readCueRecord(const fs::path& file, CueRecord& record) {
    record = CueRecord{};
    std::FILE* in = std::fopen(file.string().c_str(), "rb");
    if (!in) return false;
    unsigned char buffer[kFileBytes + 1];
    const std::size_t got = std::fread(buffer, 1, sizeof(buffer), in);
    std::fclose(in);
    if (got != kFileBytes) return false;
    if (std::memcmp(buffer, kMagic, 4) != 0) return false;
    if (getU32(buffer + 4) != kVersion) return false;
    if (getU32(buffer + 96) != checksum(buffer, 96)) return false;

    CueRecord loaded;
    loaded.saved = (getU32(buffer + 8) & kFlagSaved) != 0;
    const uint32_t stage = getU32(buffer + 12);
    if (stage > static_cast<uint32_t>(LoopStage::Exited)) return false;
    loaded.loopStage = static_cast<LoopStage>(stage);
    loaded.loopIn = getU64(buffer + 16);
    loaded.loopOut = getU64(buffer + 24);
    for (std::size_t i = 0; i < loaded.hotCues.size(); ++i) {
        loaded.hotCues[i] = static_cast<int64_t>(getU64(buffer + 32 + i * 8));
    }
    if (!loaded.saved || !validRecord(loaded)) return false;
    record = loaded;
    return true;
}

bool writeCueRecord(const fs::path& file, const CueRecord& record, std::string& error) {
    if (!record.saved || !validRecord(record)) {
        error = "CUE CACHE VALUE INVALID";
        return false;
    }
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) {
        error = "CUE CACHE DIRECTORY CREATE FAILED: " + ec.message();
        return false;
    }

    unsigned char buffer[kFileBytes]{};
    std::memcpy(buffer, kMagic, 4);
    putU32(buffer + 4, kVersion);
    putU32(buffer + 8, kFlagSaved);
    putU32(buffer + 12, static_cast<uint32_t>(record.loopStage));
    putU64(buffer + 16, record.loopIn);
    putU64(buffer + 24, record.loopOut);
    for (std::size_t i = 0; i < record.hotCues.size(); ++i) {
        putU64(buffer + 32 + i * 8, static_cast<uint64_t>(record.hotCues[i]));
    }
    putU32(buffer + 96, checksum(buffer, 96));

    fs::path temporary = file;
    temporary += ".tmp";
    std::FILE* out = std::fopen(temporary.string().c_str(), "wb");
    if (!out) {
        error = "CUE CACHE WRITE FAILED";
        return false;
    }
    const bool ok = std::fwrite(buffer, 1, kFileBytes, out) == kFileBytes;
    const bool closed = std::fclose(out) == 0;
    if (!ok || !closed) {
        std::error_code removeError;
        fs::remove(temporary, removeError);
        error = "CUE CACHE WRITE FAILED";
        return false;
    }
#if defined(_WIN32)
    if (!MoveFileExW(temporary.c_str(), file.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "CUE CACHE REPLACE FAILED";
        return false;
    }
#else
    std::error_code renameError;
    fs::rename(temporary, file, renameError);
    if (renameError) {
        error = "CUE CACHE REPLACE FAILED";
        return false;
    }
#endif
    error.clear();
    return true;
}

} // namespace brickdjp
