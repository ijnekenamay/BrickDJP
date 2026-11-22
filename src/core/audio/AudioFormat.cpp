#include "core/audio/AudioFormat.h"

#include <limits>

namespace djplayer::audio {

std::size_t AudioFormat::bytesPerFrame() const noexcept {
    if (channel_count != 0 &&
        sample_bytes > std::numeric_limits<std::size_t>::max() /
                           channel_count) {
        return 0;
    }
    return channel_count * sample_bytes;
}

std::size_t AudioFormat::bytesPerSecond() const noexcept {
    const std::size_t bytes_per_frame = bytesPerFrame();
    if (sample_rate != 0 &&
        bytes_per_frame >
            std::numeric_limits<std::size_t>::max() / sample_rate) {
        return 0;
    }
    return bytes_per_frame * sample_rate;
}

}  // namespace djplayer::audio
