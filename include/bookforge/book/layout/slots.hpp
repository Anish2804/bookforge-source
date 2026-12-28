// Order record layouts and the generation-checked slot allocator.
#pragma once
#include "bookforge/book/layout/common.hpp"

namespace bf::layout {

// Fields touched by every reduction and unlink.
struct Hot {
    std::uint32_t key;  // price offset << 1 | side
    std::uint32_t quantity;  // 0 marks a free slot
    std::uint32_t link_a;    // queue policy: next slot or chunk; free list: next free slot
    std::uint32_t link_b;    // queue policy: previous slot or position in chunk
};
struct Cold {
    std::uint64_t order_id;
    std::uint64_t added_seq;
    std::uint64_t added_ns;
    std::uint32_t original;
    std::uint32_t generation;
};
static_assert(sizeof(Hot) == 16 && sizeof(Cold) == 32);

struct alignas(64) JoinedSlot {
    Hot hot;
    Cold cold;
};
static_assert(sizeof(JoinedSlot) == 64);

class JoinedRecords {  // all fields of an order share one cache line
public:
    static std::uint64_t bytes(std::uint32_t n) noexcept { return array_bytes<JoinedSlot>(n); }
    JoinedRecords(Arena& a, std::uint32_t n) : slots_(a.take<JoinedSlot>(n)) {}
    [[nodiscard]] Hot& hot(std::uint32_t i) noexcept { return slots_[i].hot; }
    [[nodiscard]] const Hot& hot(std::uint32_t i) const noexcept { return slots_[i].hot; }
    [[nodiscard]] Cold& cold(std::uint32_t i) noexcept { return slots_[i].cold; }
    [[nodiscard]] const Cold& cold(std::uint32_t i) const noexcept { return slots_[i].cold; }

    template <class F>
    void regions(std::uint32_t n, F&& f) const {
        f("order records", slots_, n, "price and side:4 quantity:4 next:4 previous:4 order id:8 added seq:8 added ns:8 original:4 generation:4 unused:16");
    }

private:
    JoinedSlot* slots_;
};

class SplitRecords {  // four hot records per cache line, cold fields elsewhere
public:
    static std::uint64_t bytes(std::uint32_t n) noexcept { return array_bytes<Hot>(n) + array_bytes<Cold>(n); }
    SplitRecords(Arena& a, std::uint32_t n) : hot_(a.take<Hot>(n)), cold_(a.take<Cold>(n)) {}
    [[nodiscard]] Hot& hot(std::uint32_t i) noexcept { return hot_[i]; }
    [[nodiscard]] const Hot& hot(std::uint32_t i) const noexcept { return hot_[i]; }
    [[nodiscard]] Cold& cold(std::uint32_t i) noexcept { return cold_[i]; }
    [[nodiscard]] const Cold& cold(std::uint32_t i) const noexcept { return cold_[i]; }

    template <class F>
    void regions(std::uint32_t n, F&& f) const {
        f("hot order records", hot_, n, "price and side:4 quantity:4 next:4 previous:4");
        f("cold order records", cold_, n, "order id:8 added seq:8 added ns:8 original:4 generation:4");
    }

private:
    Hot* hot_;
    Cold* cold_;
};

// LIFO free list, so a recently released (cache-warm) slot is reused first. Releasing a slot bumps
// its generation; a slot whose generation is exhausted is retired rather than allowed to wrap.
template <class Records>
class Slots : public Records {
public:
    static std::uint64_t bytes(const BookConfig& c) noexcept { return Records::bytes(c.max_orders); }
    Slots(Arena& a, const BookConfig& c) : Records(a, c.max_orders), capacity_(c.max_orders), generation_limit_(c.generation_limit) {}

    [[nodiscard]] bool available() const noexcept { return free_ != kNil || fresh_ < capacity_; }
    [[nodiscard]] bool reusable(std::uint32_t i) const noexcept { return this->cold(i).generation < generation_limit_; }
    [[nodiscard]] std::uint32_t allocate() noexcept {  // requires available()
        if (free_ == kNil) return fresh_++;
        const std::uint32_t i = free_;
        free_ = this->hot(i).link_a;
        return i;
    }
    void release(std::uint32_t i) noexcept {
        this->hot(i).quantity = 0;
        if (!reusable(i)) {
            ++retired_;
            return;
        }
        ++this->cold(i).generation;
        this->hot(i).link_a = free_;
        free_ = i;
    }
    template <class F>
    void regions(F&& f) const { Records::regions(capacity_, f); }
    [[nodiscard]] std::uint32_t high_water() const noexcept { return fresh_; }
    [[nodiscard]] std::uint32_t retired() const noexcept { return retired_; }
    [[nodiscard]] std::uint32_t free_count() const noexcept {
        std::uint32_t n = 0;
        for (std::uint32_t i = free_; i != kNil && n <= capacity_; i = this->hot(i).link_a) ++n;
        return n;
    }

private:
    std::uint32_t capacity_;
    std::uint32_t generation_limit_;
    std::uint32_t free_ = kNil;
    std::uint32_t fresh_ = 0;  // slots never used so far start here
    std::uint32_t retired_ = 0;
};

}  // namespace bf::layout
