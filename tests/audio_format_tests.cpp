#include "core/audio/AudioFormat.h"

#include <cstddef>
#include <cstdlib>
#include <limits>

namespace {

void expect(bool condition) {
    if (!condition) {
        std::abort();
    }
}

}  // namespace

int main() {
    using djplayer::audio::AudioFormat;

    const AudioFormat standard;
    expect(standard.sample_rate == 48'000);
    expect(standard.channel_count == 2);
    expect(standard.sample_bytes == sizeof(float));
    expect(standard.bytesPerFrame() == 8);
    expect(standard.bytesPerSecond() == 384'000);

    const AudioFormat overflowing_channel_count{
        48'000,
        std::numeric_limits<std::size_t>::max(),
        2,
    };
    expect(overflowing_channel_count.bytesPerFrame() == 0);

    const AudioFormat overflowing_rate{
        std::numeric_limits<std::uint32_t>::max(),
        2,
        std::numeric_limits<std::size_t>::max(),
    };
    expect(overflowing_rate.bytesPerSecond() == 0);

    return 0;
}
