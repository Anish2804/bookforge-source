// Level queue policies. All preserve FIFO priority except TotalsOnly, which has no order identity
// at the level and therefore competes only in the aggregate league.
#pragma once
#include "bookforge/book/layout/slots.hpp"

namespace bf::layout {

// Doubly linked slot indices stored in the hot record. O(1) push and unlink.
class LinkedQueue {
public:
    static constexpr bool kOrdered = true;
    static std::uint64_t bytes(const BookConfig&) noexcept { return 0; }
    LinkedQueue(Arena&, const BookConfig&) {}
    template <class F>
    void regions(F&&) const {}  // links live in the order records

    template <class S>
    void push(S& slots, Level& level, std::uint32_t i) noexcept {
        Hot& h = slots.hot(i);
        h.link_a = kNil;
        if (level.count == 0) {
            h.link_b = kNil;
            level.head = i;
        } else {
            h.link_b = level.tail;
            slots.hot(level.tail).link_a = i;
        }
        level.tail = i;
    }
    template <class S>
    void unlink(S& slots, Level& level, std::uint32_t i) noexcept {
        const Hot& h = slots.hot(i);
        if (h.link_b == kNil) level.head = h.link_a;
        else slots.hot(h.link_b).link_a = h.link_a;
        if (h.link_a == kNil) level.tail = h.link_b;
        else slots.hot(h.link_a).link_b = h.link_b;
    }
    // Visits slots first-to-execute first until f returns false. Requires count > 0.
    template <class S, class F>
    void visit(const S& slots, const Level& level, F&& f) const {
        for (std::uint32_t i = level.head; i != kNil; i = slots.hot(i).link_a)
            if (!f(i)) return;
    }
};

// FIFO as a list of 64-byte chunks of slot indices. A removal leaves a hole; a chunk with no live
// entry is freed at once, so chunks never outnumber live orders and the pool cannot run out.
class ChunkedQueue {
    static constexpr std::uint16_t kEntries = 13;
    struct Chunk {
        std::uint32_t next;  // free list link when unused
        std::uint32_t prev;
        std::uint16_t live;
        std::uint16_t used;
        std::uint32_t slot[kEntries];
    };
    static_assert(sizeof(Chunk) == 64);

public:
    static constexpr bool kOrdered = true;
    static std::uint64_t bytes(const BookConfig& c) noexcept { return array_bytes<Chunk>(c.max_orders); }
    ChunkedQueue(Arena& a, const BookConfig& c) : chunks_(a.take<Chunk>(c.max_orders)), capacity_(c.max_orders) {}
    template <class F>
    void regions(F&& f) const {
        f("queue chunks", chunks_, capacity_, "next:4 previous:4 live:2 used:2 slot 0:4 slot 1:4 slot 2:4 slot 3:4 slot 4:4 slot 5:4 slot 6:4 slot 7:4 slot 8:4 slot 9:4 slot 10:4 slot 11:4 slot 12:4");
    }

    template <class S>
    void push(S& slots, Level& level, std::uint32_t i) noexcept {
        if (level.count == 0 || chunks_[level.tail].used == kEntries) append_chunk(level);
        Chunk& c = chunks_[level.tail];
        slots.hot(i).link_a = level.tail;
        slots.hot(i).link_b = c.used;
        c.slot[c.used++] = i;
        ++c.live;
    }
    template <class S>
    void unlink(S& slots, Level& level, std::uint32_t i) noexcept {
        const std::uint32_t index = slots.hot(i).link_a;
        Chunk& c = chunks_[index];
        c.slot[slots.hot(i).link_b] = kNil;
        if (--c.live != 0) return;
        if (c.prev == kNil) level.head = c.next;
        else chunks_[c.prev].next = c.next;
        if (c.next == kNil) level.tail = c.prev;
        else chunks_[c.next].prev = c.prev;
        c.next = free_;
        free_ = index;
    }
    template <class S, class F>
    void visit(const S&, const Level& level, F&& f) const {
        for (std::uint32_t c = level.head; c != kNil; c = chunks_[c].next)
            for (std::uint16_t k = 0; k < chunks_[c].used; ++k)
                if (chunks_[c].slot[k] != kNil && !f(chunks_[c].slot[k])) return;
    }

private:
    void append_chunk(Level& level) noexcept {
        std::uint32_t index = free_;
        if (index == kNil) index = fresh_++;
        else free_ = chunks_[index].next;
        Chunk& c = chunks_[index];
        c.next = kNil;
        c.live = c.used = 0;
        if (level.count == 0) {
            c.prev = kNil;
            level.head = index;
        } else {
            c.prev = level.tail;
            chunks_[level.tail].next = index;
        }
        level.tail = index;
    }
    Chunk* chunks_;
    std::uint32_t free_ = kNil;
    std::uint32_t fresh_ = 0;
    std::uint32_t capacity_;
};

class TotalsOnly {
public:
    static constexpr bool kOrdered = false;
    static std::uint64_t bytes(const BookConfig&) noexcept { return 0; }
    TotalsOnly(Arena&, const BookConfig&) {}
    template <class F>
    void regions(F&&) const {}
    template <class S>
    void push(S&, Level&, std::uint32_t) noexcept {}
    template <class S>
    void unlink(S&, Level&, std::uint32_t) noexcept {}
};

}  // namespace bf::layout
