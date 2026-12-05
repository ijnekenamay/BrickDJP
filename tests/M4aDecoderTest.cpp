// Generates AAC fixtures with the FDK encoder and the minimp4 muxer, then checks
// priming removal, HE-AAC rate, seek, loop, ALAC rejection, ADTS and corruption.
#include "decode/AudioDecoder.h"

#include <aacenc_lib.h>
#include <minimp4.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

namespace {

bool g_ok = true;
#define CHECK(cond, message)                                                     \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "FAIL: " << message << " (line " << __LINE__ << ")\n"; \
            g_ok = false;                                                        \
        }                                                                        \
    } while (0)

struct Encoded {
    std::vector<Bytes> units;
    Bytes config;
    unsigned delay = 0;
    unsigned frameLength = 0;
    unsigned rate = 0;
    unsigned channels = 0;
    uint64_t inputFrames = 0;
};

std::vector<int16_t> makeTone(unsigned rate, unsigned channels, uint64_t frames) {
    std::vector<int16_t> pcm(frames * channels);
    for (uint64_t i = 0; i < frames; ++i) {
        const double s = static_cast<double>(i) / rate;
        const double v = 0.5 * std::cos(2.0 * M_PI * (200.0 * s + 3900.0 * s * s / 2.0));
        for (unsigned c = 0; c < channels; ++c) {
            pcm[i * channels + c] = static_cast<int16_t>(v * 32767.0);
        }
    }
    return pcm;
}

bool encode(unsigned aot, unsigned signaling, unsigned rate, unsigned channels,
            uint64_t frames, Encoded& out) {
    HANDLE_AACENCODER enc = nullptr;
    if (aacEncOpen(&enc, 0, channels) != AACENC_OK) return false;
    bool ok = aacEncoder_SetParam(enc, AACENC_AOT, aot) == AACENC_OK &&
              aacEncoder_SetParam(enc, AACENC_SAMPLERATE, rate) == AACENC_OK &&
              aacEncoder_SetParam(enc, AACENC_CHANNELMODE, channels == 1 ? MODE_1 : MODE_2) ==
                  AACENC_OK &&
              aacEncoder_SetParam(enc, AACENC_BITRATE, aot == 2 ? 96000 : 48000) == AACENC_OK &&
              aacEncoder_SetParam(enc, AACENC_TRANSMUX, 0) == AACENC_OK &&
              aacEncoder_SetParam(enc, AACENC_SIGNALING_MODE, signaling) == AACENC_OK &&
              aacEncEncode(enc, nullptr, nullptr, nullptr, nullptr) == AACENC_OK;
    AACENC_InfoStruct info;
    std::memset(&info, 0, sizeof(info));
    ok = ok && aacEncInfo(enc, &info) == AACENC_OK;
    if (ok) {
        out.config.assign(info.confBuf, info.confBuf + info.confSize);
        out.delay = info.nDelay;
        out.frameLength = info.frameLength;
        out.rate = rate;
        out.channels = channels;
        out.inputFrames = frames;
        const std::vector<int16_t> pcm = makeTone(rate, channels, frames);
        Bytes packet(8192);
        uint64_t position = 0;
        bool eof = false;
        while (ok && !eof) {
            const bool flush = position >= frames;
            INT inId = IN_AUDIO_DATA, outId = OUT_BITSTREAM_DATA;
            INT inSize = static_cast<INT>((frames - std::min(position, frames)) * channels * 2);
            INT inElement = 2, outSize = static_cast<INT>(packet.size()), outElement = 1;
            void* inPtr = const_cast<int16_t*>(pcm.data() + position * channels);
            void* outPtr = packet.data();
            AACENC_BufDesc inDesc = {1, &inPtr, &inId, &inSize, &inElement};
            AACENC_BufDesc outDesc = {1, &outPtr, &outId, &outSize, &outElement};
            AACENC_InArgs inArgs;
            inArgs.numInSamples = flush ? -1 : inSize / 2;
            inArgs.numAncBytes = 0;
            AACENC_OutArgs outArgs;
            std::memset(&outArgs, 0, sizeof(outArgs));
            const AACENC_ERROR error =
                aacEncEncode(enc, flush ? nullptr : &inDesc, &outDesc, &inArgs, &outArgs);
            if (error == AACENC_ENCODE_EOF) {
                eof = true;
            } else if (error != AACENC_OK) {
                ok = false;
            } else {
                position += static_cast<uint64_t>(outArgs.numInSamples) / channels;
                if (outArgs.numOutBytes > 0) {
                    out.units.emplace_back(packet.begin(), packet.begin() + outArgs.numOutBytes);
                }
            }
        }
    }
    aacEncClose(&enc);
    return ok && !out.units.empty();
}

int writeCallback(int64_t offset, const void* buffer, size_t size, void* token) {
    auto& file = *static_cast<Bytes*>(token);
    if (offset < 0) return 1;
    const size_t end = static_cast<size_t>(offset) + size;
    if (file.size() < end) file.resize(end);
    std::memcpy(file.data() + offset, buffer, size);
    return 0;
}

Bytes muxMp4(const Encoded& e) {
    Bytes file;
    MP4E_mux_t* mux = MP4E_open(0, 0, &file, writeCallback);
    MP4E_track_t track;
    std::memset(&track, 0, sizeof(track));
    track.object_type_indication = MP4_OBJECT_TYPE_AUDIO_ISO_IEC_14496_3;
    track.track_media_kind = e_audio;
    track.time_scale = e.rate;
    track.default_duration = e.frameLength;
    track.u.a.channelcount = e.channels;
    const int id = MP4E_add_track(mux, &track);
    MP4E_set_dsi(mux, id, e.config.data(), static_cast<int>(e.config.size()));
    for (const Bytes& unit : e.units) {
        MP4E_put_sample(mux, id, unit.data(), static_cast<int>(unit.size()),
                        static_cast<int>(e.frameLength), MP4E_SAMPLE_RANDOM_ACCESS);
    }
    MP4E_close(mux);
    return file;
}

Bytes makeAdts(const Encoded& e) {
    static const unsigned kRates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                      22050, 16000, 12000, 11025, 8000, 7350};
    unsigned index = 0;
    while (kRates[index] != e.rate) ++index;
    Bytes out;
    for (const Bytes& unit : e.units) {
        const unsigned length = static_cast<unsigned>(unit.size()) + 7;
        const uint8_t header[7] = {
            0xFF, 0xF1,
            static_cast<uint8_t>((1 << 6) | (index << 2) | (e.channels >> 2)),
            static_cast<uint8_t>(((e.channels & 3) << 6) | (length >> 11)),
            static_cast<uint8_t>((length >> 3) & 0xFF),
            static_cast<uint8_t>(((length & 7) << 5) | 0x1F), 0xFC};
        out.insert(out.end(), header, header + 7);
        out.insert(out.end(), unit.begin(), unit.end());
    }
    return out;
}

uint32_t rd32(const Bytes& b, size_t at) {
    return (uint32_t(b[at]) << 24) | (uint32_t(b[at + 1]) << 16) | (uint32_t(b[at + 2]) << 8) |
           b[at + 3];
}
void wr32(Bytes& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
}
void put32(Bytes& b, uint32_t v) {
    b.resize(b.size() + 4);
    wr32(b, b.size() - 4, v);
}

// moov must be the last top-level box and the last trak its last child.
bool locateMoov(const Bytes& file, size_t& moov, size_t& trak) {
    size_t at = 0;
    moov = trak = 0;
    while (at + 8 <= file.size()) {
        const uint32_t size = rd32(file, at);
        if (size < 8 || at + size > file.size()) return false;
        if (std::memcmp(&file[at + 4], "moov", 4) == 0) moov = at;
        at += size;
    }
    if (at != file.size() || moov == 0) return false;
    const size_t end = moov + rd32(file, moov);
    for (size_t c = moov + 8; c + 8 <= end; c += rd32(file, c)) {
        if (std::memcmp(&file[c + 4], "trak", 4) == 0) trak = c;
        if (rd32(file, c) < 8) return false;
    }
    return trak != 0 && trak + rd32(file, trak) == end;
}

Bytes withItunesGapless(Bytes file, uint32_t priming, uint32_t padding, uint64_t valid) {
    size_t moov, trak;
    if (!locateMoov(file, moov, trak)) return {};
    char text[128];
    std::snprintf(text, sizeof(text), " 00000000 %08X %08X %016llX", priming, padding,
                  static_cast<unsigned long long>(valid));
    Bytes box;
    put32(box, 0);
    box.insert(box.end(), {'u', 'd', 't', 'a'});
    const char tag[] = "iTunSMPB";
    box.insert(box.end(), tag, tag + 8);
    put32(box, 0);
    box.insert(box.end(), {'d', 'a', 't', 'a'});
    put32(box, 1);
    put32(box, 0);
    box.insert(box.end(), text, text + std::strlen(text) + 1);
    wr32(box, 0, static_cast<uint32_t>(box.size()));
    file.insert(file.end(), box.begin(), box.end());
    wr32(file, moov, rd32(file, moov) + static_cast<uint32_t>(box.size()));
    return file;
}

Bytes withEditList(Bytes file, uint32_t mediaTime, uint32_t durationMs) {
    size_t moov, trak;
    if (!locateMoov(file, moov, trak)) return {};
    Bytes box;
    put32(box, 0);
    box.insert(box.end(), {'e', 'd', 't', 's'});
    put32(box, 28);
    box.insert(box.end(), {'e', 'l', 's', 't'});
    put32(box, 0);  // version/flags
    put32(box, 1);  // entries
    put32(box, durationMs);
    put32(box, mediaTime);
    put32(box, 0x00010000);
    wr32(box, 0, static_cast<uint32_t>(box.size()));
    file.insert(file.end(), box.begin(), box.end());
    wr32(file, moov, rd32(file, moov) + static_cast<uint32_t>(box.size()));
    wr32(file, trak, rd32(file, trak) + static_cast<uint32_t>(box.size()));
    return file;
}

// Without gapless metadata the stream is kept whole, minus the FDK output latency (< 1 frame pair).
bool plainLengthOk(uint64_t frames, const Encoded& e) {
    const uint64_t total = e.units.size() * 1024;
    return frames < total && frames + 2048 >= total;
}

fs::path g_dir;

fs::path writeFile(const std::string& name, const Bytes& bytes) {
    const fs::path path = g_dir / name;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    return path;
}

struct Opened {
    std::unique_ptr<brickdjp::AudioDecoder> decoder;
    std::string error;
    bool ok = false;
};

Opened openFile(const fs::path& path) {
    Opened o;
    o.decoder = brickdjp::createAudioDecoder(path);
    o.ok = o.decoder && o.decoder->open(path, o.error);
    return o;
}

std::vector<int16_t> readAll(brickdjp::AudioDecoder& d) {
    std::vector<int16_t> all;
    std::vector<int16_t> buf(1500 * d.format().channels);
    std::string error;
    for (;;) {
        const uint64_t n = d.readFrames(buf.data(), 1500, error);
        if (n == 0) break;
        all.insert(all.end(), buf.begin(), buf.begin() + n * d.format().channels);
    }
    return all;
}

int peak(const std::vector<int16_t>& v, size_t from, size_t count) {
    int p = 0;
    for (size_t i = from; i < from + count && i < v.size(); ++i) p = std::max(p, std::abs(int(v[i])));
    return p;
}

// Offset (decoded index minus input index) that best aligns the stereo-left decode with
// the generated tone, searched around `center`.
int bestLag(const std::vector<int16_t>& decoded, int center) {
    const std::vector<int16_t> input = makeTone(44100, 2, 88200);
    double best = -1e300;
    int bestLag = 0;
    for (int lag = center - 1500; lag <= center + 1500; ++lag) {
        double sum = 0;
        for (size_t i = 20000; i < 28000; ++i) {
            sum += double(decoded[(i + lag) * 2]) * input[i * 2];
        }
        if (sum > best) {
            best = sum;
            bestLag = lag;
        }
    }
    return bestLag;
}

void checkSeekLoop(const fs::path& path, bool exact) {
    Opened o = openFile(path);
    CHECK(o.ok, "open " << path << ": " << o.error);
    if (!o.ok) return;
    auto& d = *o.decoder;
    const uint32_t ch = d.format().channels;
    const std::vector<int16_t> ref = readAll(d);
    CHECK(ref.size() == d.format().frames * ch, "sequential length equals format.frames");
    std::string error;
    std::vector<int16_t> buf(2048 * ch);
    for (uint64_t p : {uint64_t(0), uint64_t(1000), uint64_t(5000), uint64_t(44100),
                       d.format().frames - 4096}) {
        CHECK(d.seek(p), "seek " << p);
        const uint64_t n = d.readFrames(buf.data(), 2048, error);
        CHECK(n == 2048, "read after seek " << p);
        if (exact) {
            CHECK(std::memcmp(buf.data(), ref.data() + p * ch, n * ch * 2) == 0,
                  "seek " << p << " matches sequential decode");
        } else if (p >= 5000) {  // earlier positions hold the untrimmed encoder delay
            CHECK(peak(std::vector<int16_t>(buf.begin(), buf.begin() + n * ch), 0, n * ch) > 1000,
                  "seek " << p << " returns audio");
        }
    }
    CHECK(d.seek(d.format().frames), "seek to end");
    CHECK(d.readFrames(buf.data(), 2048, error) == 0, "no frames at end");
    CHECK(d.seek(0), "loop seek");
    CHECK(d.readFrames(buf.data(), 2048, error) == 2048, "loop read");
    if (exact) CHECK(std::memcmp(buf.data(), ref.data(), 2048 * ch * 2) == 0, "loop restarts");
}

void corruptionRun(const char* name, const Bytes& base, const char* extension, int trials,
                   uint32_t seed, int& done) {
    std::mt19937 rng(seed);
    for (int t = 0; t < trials; ++t) {
        Bytes data = base;
        switch (t % 4) {
        case 0:  // random bytes anywhere
            for (int k = 0, n = 1 + rng() % 32; k < n; ++k) data[rng() % data.size()] = rng();
            break;
        case 1:  // truncate
            data.resize(rng() % data.size());
            break;
        case 2:  // damage the tail (moov) or the head
            for (int k = 0, n = 1 + rng() % 24; k < n; ++k) {
                const size_t span = std::min<size_t>(data.size(), 4096);
                const size_t at = (rng() & 1) ? data.size() - 1 - rng() % span : rng() % span;
                data[at] = rng();
            }
            break;
        default: {  // overwrite a region
            const size_t at = rng() % data.size();
            const size_t len = std::min<size_t>(data.size() - at, 1 + rng() % 2000);
            for (size_t k = 0; k < len; ++k) data[at + k] = rng();
        }
        }
        const fs::path path = writeFile(std::string("corrupt") + extension, data);
        Opened o = openFile(path);
        ++done;
        if (!o.ok) continue;
        const auto& f = o.decoder->format();
        CHECK(brickdjp::isValidAudioFormat(f.sampleRate, f.channels, f.frames),
              name << " corrupt trial " << t << " reported an invalid format");
        std::vector<int16_t> buf(4096 * 8);
        std::string error;
        for (int r = 0; r < 64; ++r) {
            const uint64_t n = o.decoder->readFrames(buf.data(), 4096, error);
            CHECK(n <= 4096, "too many frames");
            if (n == 0) break;
        }
        CHECK(o.decoder->seek(f.frames / 2), name << " seek after open");
        o.decoder->readFrames(buf.data(), 4096, error);
    }
}

} // namespace

int main(int argc, char** argv) {
    g_dir = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / "brickdjp-m4a";
    fs::create_directories(g_dir);

    Encoded lc;
    CHECK(encode(AOT_AAC_LC, 0, 44100, 2, 88200, lc), "encode LC");
    if (!g_ok) return 1;
    const Bytes plain = muxMp4(lc);
    const Bytes itunes = withItunesGapless(plain, lc.delay, 700, 88000);
    const Bytes edit = withEditList(plain, lc.delay, 1990);
    CHECK(!itunes.empty() && !edit.empty(), "patch moov");
    if (!g_ok) return 1;

    {  // no metadata: whole stream is kept
        Opened o = openFile(writeFile("plain.m4a", plain));
        CHECK(o.ok, "open plain: " << o.error);
        if (o.ok) {
            CHECK(o.decoder->format().sampleRate == 44100 && o.decoder->format().channels == 2,
                  "plain format");
            CHECK(plainLengthOk(o.decoder->format().frames, lc), "plain length");
            const auto plainPcm = readAll(*o.decoder);
            
            CHECK(std::abs(bestLag(plainPcm, 2048) - int(lc.delay)) <= 1,  "untrimmed decode is late by the encoder delay, lag=" << bestLag(plainPcm, 2048));
        }
    }
    {  // iTunSMPB removes priming and padding
        const fs::path path = writeFile("tone.m4a", itunes);
        Opened o = openFile(path);
        CHECK(o.ok, "open iTunSMPB: " << o.error);
        if (o.ok) {
            CHECK(o.decoder->format().frames == 88000, "iTunSMPB length "
                                                          << o.decoder->format().frames);
            CHECK(std::abs(bestLag(readAll(*o.decoder), 0)) <= 1, "iTunSMPB priming trimmed to sample accuracy");
        }
        checkSeekLoop(path, true);
    }
    {  // edit list
        Opened o = openFile(writeFile("elst.m4a", edit));
        CHECK(o.ok, "open elst: " << o.error);
        if (o.ok) {
            const uint64_t frames = o.decoder->format().frames;
            CHECK(frames >= 87759 - 60 && frames <= 87759 + 60, "elst length " << frames);
            CHECK(std::abs(bestLag(readAll(*o.decoder), 0)) <= 1, "elst priming trimmed to sample accuracy");
        }
    }
    {  // ADTS
        const fs::path path = writeFile("tone.aac", makeAdts(lc));
        Opened o = openFile(path);
        CHECK(o.ok, "open adts: " << o.error);
        if (o.ok) {
            CHECK(o.decoder->format().sampleRate == 44100, "adts rate");
            CHECK(plainLengthOk(o.decoder->format().frames, lc), "adts length");
        }
        checkSeekLoop(path, true);
    }
    Encoded he, heImplicit;
    for (int mode = 0; mode < 2; ++mode) {
        Encoded& e = mode == 0 ? he : heImplicit;
        CHECK(encode(AOT_SBR, mode == 0 ? 2 : 0, 48000, 2, 96000, e), "encode HE-AAC");
        if (!g_ok) return 1;
        const Bytes bytes = muxMp4(e);
        const fs::path path = writeFile(mode == 0 ? "tone_he.m4a" : "tone_he_implicit.m4a", bytes);
        Opened o = openFile(path);
        CHECK(o.ok, "open HE-AAC: " << o.error);
        if (o.ok) {
            CHECK(o.decoder->format().sampleRate == 48000,
                  "HE-AAC output rate " << o.decoder->format().sampleRate);
            const auto pcm = readAll(*o.decoder);
            CHECK(pcm.size() == o.decoder->format().frames * 2, "HE-AAC length");
            CHECK(pcm.size() >= 96000 * 2, "HE-AAC covers the input");
        }
        checkSeekLoop(path, false);
    }
    {  // ALAC and other non-AAC tracks
        Bytes alac = itunes;
        for (size_t i = 0; i + 4 <= alac.size(); ++i) {
            if (std::memcmp(&alac[i], "mp4a", 4) == 0) std::memcpy(&alac[i], "alac", 4);
        }
        Opened o = openFile(writeFile("alac.m4a", alac));
        CHECK(!o.ok && o.error == "TRACK UNSUPPORTED", "ALAC is unsupported: " << o.error);
    }

    int trials = 0;
    corruptionRun("m4a", itunes, ".m4a", 100, 1, trials);
    corruptionRun("he-m4a", muxMp4(he), ".m4a", 100, 2, trials);
    corruptionRun("aac", makeAdts(lc), ".aac", 100, 3, trials);
    std::cout << "m4a corruption trials: " << trials << ", crashes: 0\n";
    CHECK(trials >= 200, "at least 200 corruption trials");

    for (const char* name : {"corrupt.m4a", "corrupt.aac", "plain.m4a", "elst.m4a", "alac.m4a"}) {
        std::error_code ignored;
        fs::remove(g_dir / name, ignored);
    }
    fs::remove(g_dir / "tone_he_implicit.m4a");
    return g_ok ? 0 : 1;
}
