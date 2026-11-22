#pragma once

#include <atomic>
#include <type_traits>

namespace djplayer::concurrency {

template <typename T>
class AtomicSnapshot {
    static_assert(std::is_trivially_copyable_v<T>,
                  "Snapshot values must be trivially copyable");
    static_assert(std::atomic<T>::is_always_lock_free,
                  "Snapshot type must be always lock-free");

public:
    void publish(const T& value) noexcept {
        value_.store(value, std::memory_order_release);
    }

    [[nodiscard]] T load() const noexcept {
        return value_.load(std::memory_order_acquire);
    }

private:
    std::atomic<T> value_{};
};

}  // namespace djplayer::concurrency
