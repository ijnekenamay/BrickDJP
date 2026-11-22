#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <type_traits>

namespace djplayer::concurrency {

template <typename T, std::size_t Capacity>
class SpscQueue {
    static_assert(Capacity > 0, "SPSC queue capacity must be non-zero");
    static_assert(std::is_trivially_copyable_v<T>,
                  "SPSC queue elements must be trivially copyable");
    static_assert(std::is_default_constructible_v<T>,
                  "SPSC queue elements must be default constructible");

public:
    bool tryPush(const T& value) noexcept {
        const std::size_t write_position = write_position_.load(
            std::memory_order_relaxed);
        const std::size_t read_position =
            read_position_.load(std::memory_order_acquire);

        if (write_position - read_position == Capacity) {
            return false;
        }

        storage_[write_position % Capacity] = value;
        write_position_.store(write_position + 1,
                              std::memory_order_release);
        return true;
    }

    bool tryPop(T& value) noexcept {
        const std::size_t read_position =
            read_position_.load(std::memory_order_relaxed);
        const std::size_t write_position = write_position_.load(
            std::memory_order_acquire);

        if (read_position == write_position) {
            return false;
        }

        value = storage_[read_position % Capacity];
        read_position_.store(read_position + 1, std::memory_order_release);
        return true;
    }

    [[nodiscard]] std::size_t size() const noexcept {
        const std::size_t write_position =
            write_position_.load(std::memory_order_acquire);
        const std::size_t read_position =
            read_position_.load(std::memory_order_acquire);
        return write_position - read_position;
    }

    [[nodiscard]] bool empty() const noexcept {
        return size() == 0;
    }

    [[nodiscard]] bool full() const noexcept {
        return size() == Capacity;
    }

private:
    std::array<T, Capacity> storage_{};
    std::atomic<std::size_t> write_position_{0};
    std::atomic<std::size_t> read_position_{0};
};

}  // namespace djplayer::concurrency
