#pragma once

#include <cstddef>
#include <cstdint>

namespace djplayer::audio {

inline constexpr std::uint32_t kEngineSampleRate = 48'000;
inline constexpr std::size_t kChannelCount = 2;
inline constexpr std::size_t kBytesPerFloatFrame =
    kChannelCount * sizeof(float);

struct AudioFormat {
    std::uint32_t sample_rate{kEngineSampleRate};
    std::size_t channel_count{kChannelCount};
    std::size_t sample_bytes{sizeof(float)};

    [[nodiscard]] std::size_t bytesPerFrame() const noexcept;
    [[nodiscard]] std::size_t bytesPerSecond() const noexcept;
};

}  // namespace djplayer::audio
