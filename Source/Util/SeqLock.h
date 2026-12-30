// SeqLock — single-writer / multi-reader snapshot of a trivially copyable value.
// The writer never blocks. A reader retries if it observed a torn write.
#pragma once
#include <atomic>
#include <cstdint>

namespace vv
{
template <typename T>
class SeqLock
{
public:
    SeqLock() = default;
    explicit SeqLock (const T& initial) : value (initial) {}

    void store (const T& next) noexcept
    {
        const uint32_t s = seq.load (std::memory_order_relaxed);
        seq.store (s + 1, std::memory_order_release);          // odd: write in progress
        value = next;
        seq.store (s + 2, std::memory_order_release);          // even: stable
    }

    T load() const noexcept
    {
        T snap;
        for (;;)
        {
            const uint32_t a = seq.load (std::memory_order_acquire);
            if (a & 1u) continue;
            snap = value;
            const uint32_t b = seq.load (std::memory_order_acquire);
            if (a == b) return snap;
        }
    }

private:
    mutable std::atomic<uint32_t> seq { 0 };
    T value {};
};
}
