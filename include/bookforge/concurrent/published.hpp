// Latest value of T, written by one thread and read by any number.
//
// The writer never waits and cannot be delayed by a reader. A reader that overlaps a write gets
// nothing and may try again. The payload is stored as atomic words, so an overlap is well defined.
#pragma once
#include <array>
#include <atomic>
#include <cstring>
#include <type_traits>

#include "bookforge/concurrent/spsc_ring.hpp"

namespace bf {

template <class T>
class alignas(kCacheLine) Published {
    static_assert(std::is_trivially_copyable_v<T> && std::is_default_constructible_v<T>);
    using Words = std::array<std::uint64_t, (sizeof(T) + 7) / 8>;

public:
    void store(const T& value) noexcept {
        Words w{};
        std::memcpy(w.data(), &value, sizeof(T));
        const std::uint64_t v = version_.load(std::memory_order_relaxed);
        version_.store(v + 1, std::memory_order_relaxed);
        // Release on every word: a reader that sees any new word also sees the odd version.
        for (std::size_t i = 0; i < w.size(); ++i) words_[i].store(w[i], std::memory_order_release);
        version_.store(v + 2, std::memory_order_release);
    }
    // False when nothing was stored yet or a write overlapped.
    [[nodiscard]] bool try_load(T& out) const noexcept {
        const std::uint64_t before = version_.load(std::memory_order_acquire);
        if (before == 0 || (before & 1U) != 0) return false;
        Words w;
        for (std::size_t i = 0; i < w.size(); ++i) w[i] = words_[i].load(std::memory_order_acquire);
        if (version_.load(std::memory_order_relaxed) != before) return false;
        std::memcpy(static_cast<void*>(&out), w.data(), sizeof(T));
        return true;
    }

private:
    std::atomic<std::uint64_t> version_{0};
    std::array<std::atomic<std::uint64_t>, std::tuple_size_v<Words>> words_{};
};

}  // namespace bf
