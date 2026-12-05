#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace brickdjp {

template <typename T, std::size_t Capacity>
class SpscQueue {
    static_assert(Capacity >= 2 && (Capacity & (Capacity - 1)) == 0,
                  "SPSC queue capacity must be a power of two");
    static_assert(std::is_trivially_copyable<T>::value,
                  "SPSC queue items must be trivially copyable");

public:
    bool tryPush(const T& item) noexcept {
        const std::size_t write = write_.load(std::memory_order_relaxed);
        const std::size_t next = (write + 1) & (Capacity - 1);
        if (next == read_.load(std::memory_order_acquire)) return false;
        items_[write] = item;
        write_.store(next, std::memory_order_release);
        return true;
    }

    bool tryPop(T& item) noexcept {
        const std::size_t read = read_.load(std::memory_order_relaxed);
        if (read == write_.load(std::memory_order_acquire)) return false;
        item = items_[read];
        read_.store((read + 1) & (Capacity - 1), std::memory_order_release);
        return true;
    }

    void discardPending() noexcept {
        read_.store(write_.load(std::memory_order_acquire), std::memory_order_release);
    }

private:
    std::array<T, Capacity> items_{};
    alignas(64) std::atomic<std::size_t> read_{0};
    alignas(64) std::atomic<std::size_t> write_{0};
};

} // namespace brickdjp
