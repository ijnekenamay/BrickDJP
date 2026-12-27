#include "decode/AudioDecoder.h"

#include "decode/AiffDecoder.h"
#include "decode/FlacDecoder.h"
#include "decode/M4aDecoder.h"
#include "decode/Mp3Decoder.h"
#include "decode/WavDecoder.h"

#include <algorithm>
#include <cctype>

namespace brickdjp {
namespace {

std::string extensionOf(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

} // namespace

std::unique_ptr<AudioDecoder> createAudioDecoder(const std::filesystem::path& path) {
    const std::string extension = extensionOf(path);
    if (extension == ".wav") return std::make_unique<WavDecoder>();
    if (extension == ".aif" || extension == ".aiff")
        return std::make_unique<AiffDecoder>();
    if (extension == ".mp3") return std::make_unique<Mp3Decoder>();
    if (extension == ".flac") return std::make_unique<FlacDecoder>();
    if (extension == ".m4a" || extension == ".aac") return std::make_unique<M4aDecoder>();
    return {};
}

const char* audioFormatName(const std::filesystem::path& path) {
    const std::string extension = extensionOf(path);
    if (extension == ".wav") return "WAV";
    if (extension == ".aif" || extension == ".aiff") return "AIFF";
    if (extension == ".mp3") return "MP3";
    if (extension == ".flac") return "FLAC";
    if (extension == ".m4a") return "M4A";
    if (extension == ".aac") return "AAC";
    return "AUDIO";
}

} // namespace brickdjp
