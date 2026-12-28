// Bounded queue between exactly one producer thread and one consumer thread.
//
// Slots are used in place: the producer fills the slot from claim() and then publish()es it; the
// consumer reads front() and then pop()s it. A full ring refuses. What to do then, wait or drop and
// count, is the producer's decision, because only it knows whether the data is authoritative.
#pragma once
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace bf {

inline constexpr std::size_t kCacheLine = 64;

template <class T>
class SpscRing {
public:
    explicit SpscRing(std::size_t capacity) : slots_(std::bit_ceil(capacity < 1 ? std::size_t{1} : capacity)), mask_(slots_.size() - 1) {}
    SpscRing(const SpscRing&) = delete;
    SpscRing& operator=(const SpscRing&) = delete;

    // Producer. nullptr when full.
    [[nodiscard]] T* claim() noexcept {
        const std::uint64_t at = tail_.load(std::memory_order_relaxed);
        if (at - seen_head_ == slots_.size()) {
            seen_head_ = head_.load(std::memory_order_acquire);  // pairs with pop(): the slot is free to reuse
            if (at - seen_head_ == slots_.size()) return nullptr;
        }
        return &slots_[at & mask_];
    }
    void publish() noexcept { tail_.store(tail_.load(std::memory_order_relaxed) + 1, std::memory_order_release); }

    // Consumer. nullptr when empty.
    [[nodiscard]] const T* front() noexcept {
        const std::uint64_t at = head_.load(std::memory_order_relaxed);
        if (at == seen_tail_) {
            seen_tail_ = tail_.load(std::memory_order_acquire);  // pairs with publish(): the slot is filled
            if (at == seen_tail_) return nullptr;
        }
        return &slots_[at & mask_];
    }
    void pop() noexcept { head_.store(head_.load(std::memory_order_relaxed) + 1, std::memory_order_release); }

    [[nodiscard]] std::size_t capacity() const noexcept { return slots_.size(); }

private:
    std::vector<T> slots_;
    std::uint64_t mask_;
    // Each side keeps its index and its last view of the other's on its own line, so the lines only
    // move between cores when a side runs out of known work.
    alignas(kCacheLine) std::atomic<std::uint64_t> tail_{0};
    std::uint64_t seen_head_ = 0;
    alignas(kCacheLine) std::atomic<std::uint64_t> head_{0};
    std::uint64_t seen_tail_ = 0;
};

}  // namespace bf
