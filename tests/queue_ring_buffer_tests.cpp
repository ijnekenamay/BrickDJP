#include "core/audio/PcmRingBuffer.h"
#include "core/concurrency/AtomicSnapshot.h"
#include "core/concurrency/SpscQueue.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {

void expect(bool condition) {
    if (!condition) {
        std::abort();
    }
}

struct Command {
    std::uint32_t sequence;
    std::uint32_t action;
};

struct DeckSnapshot {
    std::uint32_t position_ms;
    std::uint32_t sequence;
};

static_assert(
    std::atomic<DeckSnapshot>::is_always_lock_free,
    "The stress-test snapshot must be always lock-free");

void testQueueStress() {
    djplayer::concurrency::SpscQueue<Command, 64> queue;
    constexpr std::uint32_t kItemCount = 1'000'000;
    std::atomic<bool> producer_done{false};

    std::thread producer([&queue, &producer_done] {
        std::uint32_t sequence = 0;
        while (sequence < kItemCount) {
            if (queue.tryPush(Command{sequence, sequence % 7})) {
                ++sequence;
            } else {
                std::this_thread::yield();
            }
        }
        producer_done.store(true, std::memory_order_release);
    });

    std::uint32_t expected = 0;
    while (!producer_done.load(std::memory_order_acquire) || !queue.empty()) {
        Command command{};
        if (queue.tryPop(command)) {
            expect(command.sequence == expected);
            expect(command.action == expected % 7);
            ++expected;
        } else {
            std::this_thread::yield();
        }
    }

    producer.join();
    expect(expected == kItemCount);
}

void testRingWraparound() {
    djplayer::audio::PcmRingBuffer ring(5);
    const float first[] = {
        0.0F, 100.0F, 1.0F, 101.0F, 2.0F, 102.0F,
        3.0F, 103.0F, 4.0F, 104.0F,
    };
    expect(ring.write(first, 5) == 5);
    expect(ring.writableFrames() == 0);

    float output[10]{};
    expect(ring.read(output, 3) == 3);
    const float second[] = {
        5.0F, 105.0F, 6.0F, 106.0F, 7.0F, 107.0F,
    };
    expect(ring.write(second, 3) == 3);
    expect(ring.read(output, 5) == 5);
    for (std::size_t index = 0; index < 5; ++index) {
        expect(output[index * 2] == static_cast<float>(index + 3));
        expect(output[index * 2 + 1] ==
               static_cast<float>(index + 103));
    }
    expect(ring.readableFrames() == 0);
}

void testRingStress() {
    djplayer::audio::PcmRingBuffer ring(257);
    constexpr std::size_t kFrameCount = 1'000'000;
    std::atomic<bool> producer_done{false};

    std::thread producer([&ring, &producer_done] {
        std::size_t produced = 0;
        while (produced < kFrameCount) {
            const std::size_t batch_size =
                std::min<std::size_t>(31, kFrameCount - produced);
            std::vector<float> frames(batch_size * 2);
            for (std::size_t index = 0; index < batch_size; ++index) {
                frames[index * 2] = static_cast<float>(produced + index);
                frames[index * 2 + 1] =
                    -static_cast<float>(produced + index);
            }

            const std::size_t written = ring.write(
                frames.data(), batch_size);
            produced += written;
            if (written == 0) {
                std::this_thread::yield();
            }
        }
        producer_done.store(true, std::memory_order_release);
    });

    std::size_t consumed = 0;
    std::vector<float> output(23 * 2);
    while (!producer_done.load(std::memory_order_acquire) ||
           consumed < kFrameCount) {
        const std::size_t frames_to_read =
            std::min<std::size_t>(23, kFrameCount - consumed);
        const std::size_t read =
            ring.read(output.data(), frames_to_read);
        for (std::size_t index = 0; index < read; ++index) {
            expect(output[index * 2] ==
                   static_cast<float>(consumed + index));
            expect(output[index * 2 + 1] ==
                   -static_cast<float>(consumed + index));
        }
        consumed += read;
        if (read == 0) {
            std::this_thread::yield();
        }
    }

    producer.join();
    expect(consumed == kFrameCount);
}

void testSnapshotStress() {
    djplayer::concurrency::AtomicSnapshot<DeckSnapshot> snapshot;
    constexpr std::uint32_t kPublicationCount = 1'000'000;
    std::atomic<bool> writer_done{false};

    std::thread writer([&snapshot, &writer_done] {
        for (std::uint32_t sequence = 0;
             sequence < kPublicationCount;
             ++sequence) {
            snapshot.publish(DeckSnapshot{sequence, sequence});
        }
        writer_done.store(true, std::memory_order_release);
    });

    while (!writer_done.load(std::memory_order_acquire)) {
        const DeckSnapshot value = snapshot.load();
        expect(value.position_ms == value.sequence);
    }
    const DeckSnapshot final_value = snapshot.load();
    expect(final_value.position_ms == kPublicationCount - 1);
    expect(final_value.sequence == kPublicationCount - 1);

    writer.join();
}

}  // namespace

int main() {
    testQueueStress();
    testRingWraparound();
    testRingStress();
    testSnapshotStress();
    return 0;
}
