#include "decode/M4aDecoder.h"

#define MINIMP4_IMPLEMENTATION
#include <minimp4.h>

#include <aacdecoder_lib.h>

#include <algorithm>
#include <cstring>

namespace brickdjp {
namespace {

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return (static_cast<uint32_t>(static_cast<uint8_t>(a)) << 24) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 8) |
           static_cast<uint32_t>(static_cast<uint8_t>(d));
}

constexpr std::size_t kPcmSamples = 8192 * 2;
constexpr int kProbeUnits = 8;
constexpr unsigned kPrerollUnits = 3;
constexpr unsigned kMaxBoxes = 4096;
constexpr uint64_t kMaxMetadataBox = 64ull << 20;
constexpr uint64_t kMaxEditValue = 1ull << 48;

uint32_t be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | p[3];
}
uint64_t be64(const uint8_t* p) {
    return (static_cast<uint64_t>(be32(p)) << 32) | be32(p + 4);
}

uint64_t scaleValue(uint64_t value, uint64_t numerator, uint64_t denominator) {
    if (denominator == 0) return 0;
    return value / denominator * numerator + value % denominator * numerator / denominator;
}

class FileReader {
public:
    FileReader(std::FILE* file, uint64_t size) : file_(file), size_(size) {
        block_.resize(kBlock);
    }
    uint64_t size() const { return size_; }

    bool read(uint64_t position, void* destination, std::size_t bytes) {
        if (bytes == 0) return true;
        if (position > size_ || bytes > size_ - position) return false;
        if (bytes > kBlock) return rawRead(position, destination, bytes);
        if (position < blockStart_ || position + bytes > blockStart_ + blockLength_) {
            blockStart_ = position;
            blockLength_ = 0;
            const std::size_t want = static_cast<std::size_t>(
                std::min<uint64_t>(kBlock, size_ - position));
            if (!rawRead(position, block_.data(), want)) return false;
            blockLength_ = want;
        }
        std::memcpy(destination, block_.data() + (position - blockStart_), bytes);
        return true;
    }

private:
    static constexpr std::size_t kBlock = 64 * 1024;

    bool rawRead(uint64_t position, void* destination, std::size_t bytes) {
        if (fseeko(file_, static_cast<off_t>(position), SEEK_SET) != 0) return false;
        return std::fread(destination, 1, bytes, file_) == bytes;
    }

    std::FILE* file_;
    uint64_t size_;
    std::vector<uint8_t> block_;
    uint64_t blockStart_ = 0;
    std::size_t blockLength_ = 0;
};

enum class ParseResult { Ok, Invalid, Unsupported, TooLarge };

struct Parsed {
    std::vector<uint8_t> config;
    std::vector<uint64_t> offsets;
    std::vector<uint32_t> sizes;
    bool itunes = false;
    uint64_t itPriming = 0;
    uint64_t itPadding = 0;
    uint64_t itValid = 0;
    bool edit = false;
    uint64_t editMediaTime = 0;
    uint64_t editDuration = 0;
    uint64_t mediaTimescale = 0;
    uint64_t movieTimescale = 0;
    const char* error = nullptr;  // reason code shown to the user when parsing fails
};

struct Box {
    uint64_t start = 0;
    uint64_t size = 0;
    uint32_t header = 8;
    uint32_t type = 0;
    uint64_t payload() const { return start + header; }
    uint64_t end() const { return start + size; }
};

bool readBox(FileReader& reader, uint64_t position, uint64_t end, Box& box) {
    uint8_t h[16];
    if (position >= end || end - position < 8 || !reader.read(position, h, 8)) {
        return false;
    }
    uint64_t size = be32(h);
    box.type = be32(h + 4);
    box.header = 8;
    if (size == 1) {
        if (end - position < 16 || !reader.read(position + 8, h + 8, 8)) return false;
        size = be64(h + 8);
        box.header = 16;
    } else if (size == 0) {
        size = end - position;
    }
    if (size < box.header || size > end - position) return false;
    box.start = position;
    box.size = size;
    return true;
}

bool findChild(FileReader& reader, uint64_t from, uint64_t end, uint32_t type,
               unsigned nth, Box& found) {
    unsigned seen = 0;
    uint64_t position = from;
    for (unsigned i = 0; i < kMaxBoxes; ++i) {
        Box box;
        if (!readBox(reader, position, end, box)) return false;
        if (box.type == type && seen++ == nth) {
            found = box;
            return true;
        }
        position = box.end();
    }
    return false;
}

void parseEditList(FileReader& reader, const Box& moov, unsigned trackIndex,
                   Parsed& parsed) {
    Box trak, edts, elst;
    if (!findChild(reader, moov.payload(), moov.end(), fourcc('t', 'r', 'a', 'k'),
                   trackIndex, trak) ||
        !findChild(reader, trak.payload(), trak.end(), fourcc('e', 'd', 't', 's'), 0,
                   edts) ||
        !findChild(reader, edts.payload(), edts.end(), fourcc('e', 'l', 's', 't'), 0,
                   elst)) {
        return;
    }
    uint8_t h[8];
    if (!reader.read(elst.payload(), h, 8)) return;
    const unsigned version = h[0];
    const uint32_t count = std::min<uint32_t>(be32(h + 4), 8);
    const unsigned entrySize = version == 1 ? 20 : 12;
    uint64_t position = elst.payload() + 8;
    for (uint32_t i = 0; i < count; ++i, position += entrySize) {
        uint8_t e[20];
        if (position + entrySize > elst.end() || !reader.read(position, e, entrySize)) {
            return;
        }
        int64_t mediaTime;
        uint64_t duration;
        if (version == 1) {
            duration = be64(e);
            mediaTime = static_cast<int64_t>(be64(e + 8));
        } else {
            duration = be32(e);
            mediaTime = static_cast<int32_t>(be32(e + 4));
        }
        if (mediaTime < 0) continue;  // empty edit
        if (static_cast<uint64_t>(mediaTime) > kMaxEditValue || duration > kMaxEditValue) {
            return;
        }
        parsed.edit = true;
        parsed.editMediaTime = static_cast<uint64_t>(mediaTime);
        parsed.editDuration = duration;
        return;
    }
}

void parseItunesGapless(FileReader& reader, const Box& moov, Parsed& parsed) {
    if (moov.size > kMaxMetadataBox) return;
    static const char kTag[] = "iTunSMPB";
    constexpr std::size_t kTagLength = 8;
    constexpr std::size_t kChunk = 64 * 1024;
    std::vector<uint8_t> chunk(kChunk + kTagLength);
    uint64_t position = moov.payload();
    const uint64_t end = moov.end();
    while (position < end) {
        const std::size_t want = static_cast<std::size_t>(
            std::min<uint64_t>(kChunk + kTagLength, end - position));
        if (!reader.read(position, chunk.data(), want)) return;
        for (std::size_t i = 0; i + kTagLength <= want; ++i) {
            if (std::memcmp(chunk.data() + i, kTag, kTagLength) != 0) continue;
            uint8_t tail[96];
            const uint64_t at = position + i + kTagLength;
            const std::size_t n = static_cast<std::size_t>(
                std::min<uint64_t>(sizeof(tail) - 1, end - at));
            if (!reader.read(at, tail, n)) return;
            tail[n] = 0;
            std::size_t data = 0;
            while (data + 4 <= n && std::memcmp(tail + data, "data", 4) != 0) ++data;
            if (data + 12 >= n) return;
            const char* text = reinterpret_cast<const char*>(tail + data + 12);
            char* cursor = nullptr;
            std::strtoull(text, &cursor, 16);  // reserved
            if (cursor == text) return;
            const unsigned long long priming = std::strtoull(cursor, &cursor, 16);
            const unsigned long long padding = std::strtoull(cursor, &cursor, 16);
            const unsigned long long valid = std::strtoull(cursor, &cursor, 16);
            if (priming > kMaxEditValue || padding > kMaxEditValue ||
                valid > kMaxEditValue) {
                return;
            }
            parsed.itunes = true;
            parsed.itPriming = priming;
            parsed.itPadding = padding;
            parsed.itValid = valid;
            return;
        }
        if (want <= kTagLength) return;
        position += want - kTagLength;
    }
}

int readCallback(int64_t offset, void* buffer, size_t size, void* token) {
    auto* reader = static_cast<FileReader*>(token);
    if (offset < 0) return 1;
    return reader->read(static_cast<uint64_t>(offset), buffer, size) ? 0 : 1;
}

bool moovHasTag(FileReader& reader, const char* tag) {
    Box moov;
    if (!findChild(reader, 0, reader.size(), fourcc('m', 'o', 'o', 'v'), 0, moov) ||
        moov.size > kMaxMetadataBox) {
        return false;
    }
    constexpr std::size_t kChunk = 64 * 1024;
    std::vector<uint8_t> chunk(kChunk + 4);
    uint64_t position = moov.payload();
    while (position < moov.end()) {
        const std::size_t want = static_cast<std::size_t>(
            std::min<uint64_t>(kChunk + 4, moov.end() - position));
        if (!reader.read(position, chunk.data(), want)) return false;
        for (std::size_t i = 0; i + 4 <= want; ++i) {
            if (std::memcmp(chunk.data() + i, tag, 4) == 0) return true;
        }
        if (want <= 4) return false;
        position += want - 3;
    }
    return false;
}

ParseResult parseMp4(FileReader& reader, Parsed& parsed) {
    MP4D_demux_t mp4;
    std::memset(&mp4, 0, sizeof(mp4));
    if (!MP4D_open(&mp4, readCallback, &reader, static_cast<int64_t>(reader.size()))) {
        Box moov;
        if (moovHasTag(reader, "alac")) {
            parsed.error = "M4A: UNSUPPORTED CODEC";
            return ParseResult::Unsupported;
        }
        const bool hasMoov = findChild(reader, 0, reader.size(),
                                       fourcc('m', 'o', 'o', 'v'), 0, moov);
        parsed.error = hasMoov ? "M4A: BAD MOOV" : "M4A: NO MOOV";
        return ParseResult::Invalid;
    }
    ParseResult result = ParseResult::Unsupported;
    parsed.error = "M4A: NO AUDIO TRACK";
    const unsigned tracks = std::min(mp4.track_count, 64u);
    for (unsigned t = 0; t < tracks; ++t) {
        const MP4D_track_t& track = mp4.track[t];
        if (track.handler_type != MP4D_HANDLER_TYPE_SOUN) continue;
        const bool aac = track.sample_entry == fourcc('m', 'p', '4', 'a') &&
                         (track.object_type_indication == 0x40 ||
                          (track.object_type_indication >= 0x66 &&
                           track.object_type_indication <= 0x68));
        if (!aac) {
            parsed.error = "M4A: UNSUPPORTED CODEC";
            result = ParseResult::Unsupported;
            break;
        }
        if (track.dsi == nullptr || track.dsi_bytes == 0 || track.dsi_bytes > 256) {
            parsed.error = "M4A: BAD CODEC CONFIG";
            result = ParseResult::Invalid;
            break;
        }
        if (track.sample_count == 0) {
            parsed.error = "M4A: NO SAMPLES";
            result = ParseResult::Invalid;
            break;
        }
        if (track.sample_count > kMaxAacUnits) {
            result = ParseResult::TooLarge;
            break;
        }
        parsed.config.assign(track.dsi, track.dsi + track.dsi_bytes);
        parsed.mediaTimescale = track.timescale;
        parsed.movieTimescale = mp4.timescale;
        parsed.offsets.reserve(track.sample_count);
        parsed.sizes.reserve(track.sample_count);
        std::size_t badUnits = 0;
        for (unsigned i = 0; i < track.sample_count; ++i) {
            unsigned bytes = 0, dts = 0, pts = 0, duration = 0;
            int sync = 0;
            const MP4D_file_offset_t offset =
                MP4D_frame_offset(&mp4, t, i, &bytes, &dts, &pts, &duration, &sync);
            const bool valid = bytes > 0 && bytes <= kMaxAacUnitBytes &&
                               static_cast<uint64_t>(offset) <= reader.size() &&
                               bytes <= reader.size() - static_cast<uint64_t>(offset);
            parsed.offsets.push_back(valid ? static_cast<uint64_t>(offset) : 0);
            parsed.sizes.push_back(valid ? bytes : 0);
            if (!valid) ++badUnits;
        }
        MP4D_close(&mp4);
        if (badUnits > parsed.offsets.size() / 2) {
            // The sample table points outside the file: an incomplete download or copy.
            parsed.error = "M4A: FILE TRUNCATED";
            return ParseResult::Invalid;
        }
        parsed.error = nullptr;
        result = ParseResult::Ok;

        Box moov;
        if (findChild(reader, 0, reader.size(), fourcc('m', 'o', 'o', 'v'), 0, moov)) {
            parseItunesGapless(reader, moov, parsed);
            parseEditList(reader, moov, t, parsed);
        }
        return result;
    }
    MP4D_close(&mp4);
    return result;
}

struct AdtsHeader {
    unsigned profile = 0;
    unsigned rateIndex = 0;
    unsigned channelConfig = 0;
    unsigned frameLength = 0;
    unsigned headerLength = 0;
};

bool readAdts(FileReader& reader, uint64_t position, AdtsHeader& header) {
    uint8_t b[7];
    if (!reader.read(position, b, 7)) return false;
    if (b[0] != 0xFF || (b[1] & 0xF6) != 0xF0) return false;
    header.profile = (b[2] >> 6) & 3;
    header.rateIndex = (b[2] >> 2) & 15;
    header.channelConfig = ((b[2] & 1) << 2) | (b[3] >> 6);
    header.frameLength = ((b[3] & 3) << 11) | (b[4] << 3) | (b[5] >> 5);
    header.headerLength = (b[1] & 1) ? 7 : 9;
    if (header.rateIndex > 12 || (b[6] & 3) != 0) return false;
    return header.frameLength > header.headerLength &&
           position + header.frameLength <= reader.size();
}

ParseResult parseAdts(FileReader& reader, Parsed& parsed) {
    AdtsHeader first;
    bool locked = false;
    uint64_t position = 0;
    const uint64_t size = reader.size();
    while (position < size && parsed.offsets.size() < kMaxAacUnits) {
        AdtsHeader h;
        bool ok = readAdts(reader, position, h);
        if (ok && locked) {
            ok = h.rateIndex == first.rateIndex && h.channelConfig == first.channelConfig;
        } else if (ok) {
            // Require three consecutive matching frames before trusting a sync.
            uint64_t next = position + h.frameLength;
            for (int i = 0; i < 2 && ok; ++i) {
                AdtsHeader n;
                ok = readAdts(reader, next, n) && n.rateIndex == h.rateIndex &&
                     n.channelConfig == h.channelConfig;
                next += ok ? n.frameLength : 0;
            }
            if (ok) {
                first = h;
                locked = true;
            }
        }
        if (!ok) {
            locked = locked && false;
            ++position;
            continue;
        }
        parsed.offsets.push_back(position + h.headerLength);
        parsed.sizes.push_back(h.frameLength - h.headerLength);
        position += h.frameLength;
    }
    if (parsed.offsets.empty()) {
        parsed.error = "AAC: NO FRAMES";
        return ParseResult::Invalid;
    }
    if (parsed.offsets.size() >= kMaxAacUnits && position < size) {
        return ParseResult::TooLarge;
    }
    if (first.channelConfig == 0) {
        parsed.error = "AAC: UNSUPPORTED CHANNELS";
        return ParseResult::Unsupported;
    }
    static const uint8_t kObject[] = {1, 2, 3, 4};
    // AudioSpecificConfig: objectType(5) samplingIndex(4) channelConfig(4)
    const unsigned config = (kObject[first.profile] << 11) | (first.rateIndex << 7) |
                            (first.channelConfig << 3);
    parsed.config = {static_cast<uint8_t>(config >> 8), static_cast<uint8_t>(config)};
    return ParseResult::Ok;
}

bool isMp4Header(const uint8_t* head) {
    const uint32_t type = be32(head + 4);
    return type == fourcc('f', 't', 'y', 'p') || type == fourcc('m', 'o', 'o', 'v') ||
           type == fourcc('m', 'd', 'a', 't') || type == fourcc('f', 'r', 'e', 'e') ||
           type == fourcc('w', 'i', 'd', 'e') || type == fourcc('s', 'k', 'i', 'p');
}

// "ftyp@0+32 moov@32+3143 mdat@3175+90210": where moov sits explains slow or failed loads.
std::string describeLayout(FileReader& reader) {
    std::string text;
    uint64_t position = 0;
    for (int i = 0; i < 12; ++i) {
        Box box;
        if (!readBox(reader, position, reader.size(), box)) break;
        char name[5] = {static_cast<char>(box.type >> 24), static_cast<char>(box.type >> 16),
                        static_cast<char>(box.type >> 8), static_cast<char>(box.type), 0};
        for (char& c : name) {
            if (c != 0 && (c < 32 || c > 126)) c = '?';
        }
        char part[64];
        std::snprintf(part, sizeof(part), "%s@%llu+%llu ", name,
                      static_cast<unsigned long long>(box.start),
                      static_cast<unsigned long long>(box.size));
        text += part;
        position = box.end();
    }
    return text.empty() ? "no boxes" : text;
}

} // namespace

M4aDecoder::~M4aDecoder() {
    closeDecoder();
    if (file_) std::fclose(file_);
}

void M4aDecoder::closeDecoder() {
    if (decoder_) {
        aacDecoder_Close(decoder_);
        decoder_ = nullptr;
    }
}

bool M4aDecoder::resetDecoder() {
    closeDecoder();
    decoder_ = aacDecoder_Open(TT_MP4_RAW, 1);
    if (!decoder_) return false;
    UCHAR* config[1] = {config_.data()};
    UINT configSize[1] = {static_cast<UINT>(config_.size())};
    if (aacDecoder_ConfigRaw(decoder_, config, configSize) != AAC_DEC_OK) {
        closeDecoder();
        return false;
    }
    aacDecoder_SetParam(decoder_, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);
    // The limiter only adds latency; samples are saturated on conversion anyway.
    aacDecoder_SetParam(decoder_, AAC_PCM_LIMITER_ENABLE, 0);
    needReset_ = false;
    return true;
}

bool M4aDecoder::open(const std::filesystem::path& path, std::string& error) {
    closeDecoder();
    if (file_) {
        std::fclose(file_);
        file_ = nullptr;
    }
    format_ = {};
    info_.clear();
    config_.clear();
    unitOffset_.clear();
    unitSize_.clear();
    frameSize_ = channels_ = 0;
    nextUnit_ = pcmFrames_ = pcmPos_ = skip_ = outPos_ = priming_ = 0;

    file_ = std::fopen(path.string().c_str(), "rb");
    if (!file_ || fseeko(file_, 0, SEEK_END) != 0) {
        error = "M4A: CANNOT OPEN FILE";
        return false;
    }
    const off_t end = ftello(file_);
    if (end < 16) {
        error = "M4A: FILE TOO SMALL";
        return false;
    }
    fileSize_ = static_cast<uint64_t>(end);

    FileReader reader(file_, fileSize_);
    Parsed parsed;
    uint8_t head[12];
    ParseResult parse = ParseResult::Invalid;
    if (reader.read(0, head, 12)) {
        const bool mp4 = isMp4Header(head);
        info_ = "size=" + std::to_string(fileSize_) +
                (mp4 ? " layout: " + describeLayout(reader) : std::string(" adts "));
        parse = mp4 ? parseMp4(reader, parsed) : parseAdts(reader, parsed);
    }
    if (parse == ParseResult::TooLarge) {
        error = "TRACK INVALID";
        return false;
    }
    if (parse != ParseResult::Ok || parsed.offsets.empty()) {
        error = parsed.error ? parsed.error : "M4A: UNRECOGNIZED FILE";
        return false;
    }
    config_ = std::move(parsed.config);
    unitOffset_ = std::move(parsed.offsets);
    unitSize_ = std::move(parsed.sizes);
    unitBuffer_.assign(kMaxAacUnitBytes, 0);
    pcm_.assign(kPcmSamples, 0);

    if (!resetDecoder()) {
        error = "M4A: DECODER INIT FAILED";
        return false;
    }
    uint32_t outputRate = 0;
    uint32_t outputDelay = 0;
    const uint64_t probeUnits = std::min<uint64_t>(unitOffset_.size(), kProbeUnits);
    for (uint64_t i = 0; i < probeUnits; ++i) {
        nextUnit_ = i;
        if (!decodeNextUnit() || needReset_) continue;
        // Implicit SBR doubles the output rate only after the first frames,
        // so the last successful probe decides the format.
        CStreamInfo* info = aacDecoder_GetStreamInfo(decoder_);
        if (info && info->sampleRate > 0 && info->frameSize > 0 && info->numChannels > 0) {
            outputRate = static_cast<uint32_t>(info->sampleRate);
            outputDelay = std::min<uint32_t>(info->outputDelay, 1u << 16);
            frameSize_ = static_cast<uint32_t>(info->frameSize);
            channels_ = static_cast<uint32_t>(info->numChannels);
        }
    }
    if (frameSize_ == 0 || channels_ > 2 ||
        static_cast<std::size_t>(frameSize_) * channels_ > kPcmSamples) {
        error = frameSize_ == 0 ? "M4A: DECODE FAILED" : "M4A: UNSUPPORTED CHANNELS";
        return false;
    }

    const uint64_t total = static_cast<uint64_t>(unitOffset_.size()) * frameSize_;
    uint64_t length = 0;
    if (parsed.itunes) {
        priming_ = parsed.itPriming;
        length = parsed.itValid;
        if (length == 0 && total > priming_ + parsed.itPadding) {
            length = total - priming_ - parsed.itPadding;
        }
    } else if (parsed.edit && parsed.mediaTimescale > 0) {
        priming_ = scaleValue(parsed.editMediaTime, outputRate, parsed.mediaTimescale);
        if (parsed.editDuration > 0 && parsed.movieTimescale > 0) {
            length = scaleValue(parsed.editDuration, outputRate, parsed.movieTimescale);
        }
    }
    priming_ += outputDelay;
    if (priming_ >= total) {
        error = "TRACK INVALID";
        return false;
    }
    if (length == 0 || length > total - priming_) length = total - priming_;
    format_ = {outputRate, channels_, length};
    {
        char config[16] = {};
        for (std::size_t i = 0; i < 4 && i < config_.size(); ++i) {
            std::snprintf(config + i * 2, 3, "%02X", config_[i]);
        }
        info_ += "units=" + std::to_string(unitOffset_.size()) +
                 " frameSize=" + std::to_string(frameSize_) +
                 " channels=" + std::to_string(channels_) +
                 " rate=" + std::to_string(outputRate) +
                 " priming=" + std::to_string(priming_) +
                 " frames=" + std::to_string(length) +
                 " gapless=" + (parsed.itunes ? "iTunSMPB" : parsed.edit ? "elst" : "none") +
                 " dsi=" + config;
    }
    if (!isValidAudioFormat(format_.sampleRate, format_.channels, format_.frames)) {
        error = "TRACK INVALID";
        format_ = {};
        return false;
    }

    if (!resetDecoder()) {
        error = "M4A: DECODER INIT FAILED";
        return false;
    }
    nextUnit_ = 0;
    pcmFrames_ = pcmPos_ = 0;
    skip_ = priming_;
    outPos_ = 0;
    return true;
}

bool M4aDecoder::decodeNextUnit() {
    if (nextUnit_ >= unitOffset_.size()) return false;
    const uint64_t index = nextUnit_++;
    pcmPos_ = 0;
    pcmFrames_ = 0;

    bool ok = false;
    const uint32_t size = unitSize_[index];
    if (size > 0 && size <= kMaxAacUnitBytes && (!needReset_ || resetDecoder()) &&
        decoder_ && fseeko(file_, static_cast<off_t>(unitOffset_[index]), SEEK_SET) == 0 &&
        std::fread(unitBuffer_.data(), 1, size, file_) == size) {
        UCHAR* in[1] = {unitBuffer_.data()};
        UINT inSize[1] = {size};
        UINT valid = size;
        if (aacDecoder_Fill(decoder_, in, inSize, &valid) == AAC_DEC_OK &&
            aacDecoder_DecodeFrame(decoder_, reinterpret_cast<INT_PCM*>(pcm_.data()),
                                   static_cast<INT>(pcm_.size()), 0) == AAC_DEC_OK) {
            CStreamInfo* info = aacDecoder_GetStreamInfo(decoder_);
            if (info && info->frameSize > 0 && info->numChannels > 0 &&
                (channels_ == 0 || static_cast<uint32_t>(info->numChannels) == channels_) &&
                static_cast<std::size_t>(info->frameSize) * info->numChannels <=
                    pcm_.size()) {
                pcmFrames_ = static_cast<uint64_t>(info->frameSize);
                ok = true;
            }
        }
    }
    if (!ok) {
        // Skip a damaged unit with silence of the expected length.
        needReset_ = true;
        pcmFrames_ = frameSize_ ? frameSize_ : 1024;
        const uint32_t channels = channels_ ? channels_ : 2;
        std::fill_n(pcm_.begin(),
                    static_cast<std::ptrdiff_t>(
                        std::min<std::size_t>(pcm_.size(), pcmFrames_ * channels)),
                    int16_t{0});
    }
    return true;
}

uint64_t M4aDecoder::readFrames(int16_t* output, uint64_t frames, std::string&) {
    if (!file_ || !output || frames == 0 || channels_ == 0) return 0;
    uint64_t done = 0;
    while (done < frames && outPos_ < format_.frames) {
        if (pcmPos_ >= pcmFrames_) {
            if (!decodeNextUnit()) break;
            continue;
        }
        const uint64_t available = pcmFrames_ - pcmPos_;
        if (skip_ > 0) {
            const uint64_t drop = std::min(skip_, available);
            pcmPos_ += drop;
            skip_ -= drop;
            continue;
        }
        const uint64_t count =
            std::min({available, frames - done, format_.frames - outPos_});
        std::memcpy(output + done * channels_, pcm_.data() + pcmPos_ * channels_,
                    static_cast<std::size_t>(count * channels_ * sizeof(int16_t)));
        pcmPos_ += count;
        outPos_ += count;
        done += count;
    }
    return done;
}

bool M4aDecoder::seek(uint64_t frame) {
    if (!file_ || frame > format_.frames || frameSize_ == 0) return false;
    const uint64_t target = frame + priming_;
    const uint64_t unit = target / frameSize_;
    const uint64_t start = unit > kPrerollUnits ? unit - kPrerollUnits : 0;
    if (!resetDecoder()) return false;
    nextUnit_ = start;
    pcmFrames_ = pcmPos_ = 0;
    skip_ = target - start * frameSize_;
    outPos_ = frame;
    return true;
}

const AudioFormat& M4aDecoder::format() const noexcept {
    return format_;
}

} // namespace brickdjp
