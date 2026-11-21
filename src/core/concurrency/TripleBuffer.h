#pragma once

#include <atomic>
#include <cstdint>
#include <utility>

namespace djplayer::concurrency {

// Lock-free, wait-free triple buffer with explicit ownership transfer (TECHNICAL_ARCHITECTURE §4.3).
// Guarantees zero data races and zero torn reads between real-time Audio writer
// and UI reader threads for state snapshots of arbitrary size.
template <typename T>
class TripleBuffer {
public:
    TripleBuffer()
        : shared_index_{1},
          read_index_{0},
          write_index_{2},
          has_new_{false} {}

    explicit TripleBuffer(const T& initial)
        : buffers_{initial, initial, initial},
          shared_index_{1},
          read_index_{0},
          write_index_{2},
          has_new_{false} {}

    TripleBuffer(const TripleBuffer&) = delete;
    TripleBuffer& operator=(const TripleBuffer&) = delete;

    // Called by writer (Audio thread): non-blocking, zero allocation.
    void write(const T& value) noexcept {
        buffers_[write_index_] = value;
        write_index_ = shared_index_.exchange(write_index_, std::memory_order_acq_rel);
        has_new_.store(true, std::memory_order_release);
    }

    // Called by reader (UI thread): updates internal read buffer if a newer snapshot exists.
    // Returns a reference to the latest safely published value.
    const T& read() noexcept {
        if (has_new_.exchange(false, std::memory_order_acquire)) {
            read_index_ = shared_index_.exchange(read_index_, std::memory_order_acq_rel);
        }
        return buffers_[read_index_];
    }

    // Direct access to the current read buffer without checking for updates.
    [[nodiscard]] const T& current() const noexcept {
        return buffers_[read_index_];
    }

private:
    T buffers_[3]{};
    std::atomic<std::uint8_t> shared_index_{1};
    std::uint8_t read_index_{0};
    std::uint8_t write_index_{2};
    std::atomic<bool> has_new_{false};
};

}  // namespace djplayer::concurrency
