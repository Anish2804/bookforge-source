// ID lookup policies: order id -> slot index.
#pragma once
#include "bookforge/book/layout/common.hpp"

namespace bf::layout {

// One 4-byte entry per legal id. O(1) worst case; memory is proportional to the declared id span.
class DirectIds {
public:
    static std::uint64_t bytes(const BookConfig& c) noexcept {
        const std::uint64_t last = c.id_hi.v - c.id_lo.v;
        return last >= (std::uint64_t{1} << 40U) ? kImpossible : array_bytes<std::uint32_t>(last + 1);
    }
    DirectIds(Arena& a, const BookConfig& c) : slots_(a.take<std::uint32_t>(c.id_hi.v - c.id_lo.v + 1)), lo_(c.id_lo.v), last_(c.id_hi.v - c.id_lo.v) {}

    [[nodiscard]] std::uint32_t find(std::uint64_t id) const noexcept {
        const std::uint64_t i = id - lo_;  // wraps above last_ when id < lo_
        return i > last_ ? kNil : slots_[i] - 1;  // 0 means absent and becomes kNil
    }
    void insert(std::uint64_t id, std::uint32_t slot) noexcept { slots_[id - lo_] = slot + 1; }
    void erase(std::uint64_t id) noexcept { slots_[id - lo_] = 0; }
    void prefetch_id(std::uint64_t id) const noexcept {
        if (id - lo_ <= last_) prefetch(&slots_[id - lo_]);
    }
    template <class F>
    void regions(F&& f) const { f("order id table", slots_, last_ + 1, "slot+1:4"); }
    template <class F>
    void probe(std::uint64_t id, F&& f) const {
        if (id - lo_ <= last_) f(&slots_[id - lo_]);
    }

private:
    std::uint32_t* slots_;
    std::uint64_t lo_, last_;
};

// Linear probing at no more than 50% load with backward-shift deletion, so there are no tombstones
// and probe lengths do not degrade with churn. Expected O(1); worst case O(cluster length).
class OpenIds {
    struct Entry {
        std::uint64_t id;
        std::uint32_t slot_plus_one;
        std::uint32_t unused;
    };
    static_assert(sizeof(Entry) == 16);
    static std::size_t capacity(const BookConfig& c) noexcept { return std::bit_ceil(std::size_t{c.max_orders} * 2); }

public:
    static std::uint64_t bytes(const BookConfig& c) noexcept { return array_bytes<Entry>(capacity(c)); }
    OpenIds(Arena& a, const BookConfig& c)
        : table_(a.take<Entry>(capacity(c))), mask_(capacity(c) - 1), shift_(static_cast<unsigned>(64 - std::countr_zero(capacity(c)))) {}

    [[nodiscard]] std::uint32_t find(std::uint64_t id) const noexcept {
        for (std::size_t i = home(id);; i = (i + 1) & mask_) {
            const Entry& e = table_[i];
            if (e.slot_plus_one == 0) return kNil;
            if (e.id == id) return e.slot_plus_one - 1;
        }
    }
    void insert(std::uint64_t id, std::uint32_t slot) noexcept {
        std::size_t i = home(id);
        while (table_[i].slot_plus_one != 0) i = (i + 1) & mask_;
        table_[i] = {id, slot + 1, 0};
    }
    void erase(std::uint64_t id) noexcept {
        std::size_t hole = home(id);
        while (table_[hole].id != id || table_[hole].slot_plus_one == 0) hole = (hole + 1) & mask_;
        for (std::size_t i = (hole + 1) & mask_; table_[i].slot_plus_one != 0; i = (i + 1) & mask_) {
            // Move an entry back only if the hole lies on its probe path.
            if (((i - home(table_[i].id)) & mask_) >= ((i - hole) & mask_)) {
                table_[hole] = table_[i];
                hole = i;
            }
        }
        table_[hole].slot_plus_one = 0;
    }
    void prefetch_id(std::uint64_t id) const noexcept { prefetch(&table_[home(id)]); }
    template <class F>
    void regions(F&& f) const { f("order id hash table", table_, mask_ + 1, "order id:8 slot+1:4 unused:4"); }
    template <class F>
    void probe(std::uint64_t id, F&& f) const {
        for (std::size_t i = home(id);; i = (i + 1) & mask_) {
            f(&table_[i]);
            if (table_[i].slot_plus_one == 0 || table_[i].id == id) return;
        }
    }

private:
    [[nodiscard]] std::size_t home(std::uint64_t id) const noexcept { return static_cast<std::size_t>((id * 0x9E3779B97F4A7C15ULL) >> shift_); }
    Entry* table_;
    std::size_t mask_;
    unsigned shift_;
};

// Two-level table: a directory over the id span and 64-entry pages drawn from a fixed pool.
// Worst case O(1). The pool covers one order per page, so it cannot run out before the slots do.
class PagedIds {
    static constexpr unsigned kBits = 6;
    struct Page {
        std::uint32_t slot_plus_one[1U << kBits];
    };
    static std::uint64_t directory(const BookConfig& c) noexcept { return ((c.id_hi.v - c.id_lo.v) >> kBits) + 1; }
    static std::size_t pool(const BookConfig& c) noexcept { return static_cast<std::size_t>(std::min<std::uint64_t>(c.max_orders, directory(c))); }

public:
    static std::uint64_t bytes(const BookConfig& c) noexcept {
        if (directory(c) >= (std::uint64_t{1} << 40U)) return kImpossible;
        return array_bytes<std::uint32_t>(directory(c)) + array_bytes<Page>(pool(c)) + array_bytes<std::uint32_t>(pool(c)) * 2;
    }
    PagedIds(Arena& a, const BookConfig& c)
        : directory_(a.take<std::uint32_t>(directory(c))), pages_(a.take<Page>(pool(c))), live_(a.take<std::uint32_t>(pool(c))),
          free_(a.take<std::uint32_t>(pool(c))), lo_(c.id_lo.v), last_(c.id_hi.v - c.id_lo.v), free_count_(static_cast<std::uint32_t>(pool(c))), pool_(free_count_) {
        for (std::uint32_t i = 0; i < free_count_; ++i) free_[i] = free_count_ - 1 - i;
    }
    [[nodiscard]] std::uint32_t find(std::uint64_t id) const noexcept {
        const std::uint64_t i = id - lo_;
        if (i > last_) return kNil;
        const std::uint32_t page = directory_[i >> kBits];
        return page == 0 ? kNil : pages_[page - 1].slot_plus_one[i & 63U] - 1;
    }
    void insert(std::uint64_t id, std::uint32_t slot) noexcept {
        const std::uint64_t i = id - lo_;
        std::uint32_t& entry = directory_[i >> kBits];
        if (entry == 0) entry = free_[--free_count_] + 1;
        pages_[entry - 1].slot_plus_one[i & 63U] = slot + 1;
        ++live_[entry - 1];
    }
    void erase(std::uint64_t id) noexcept {
        const std::uint64_t i = id - lo_;
        std::uint32_t& entry = directory_[i >> kBits];
        const std::uint32_t page = entry - 1;
        pages_[page].slot_plus_one[i & 63U] = 0;
        if (--live_[page] == 0) {
            free_[free_count_++] = page;
            entry = 0;
        }
    }
    void prefetch_id(std::uint64_t id) const noexcept {
        if (id - lo_ <= last_) prefetch(&directory_[(id - lo_) >> kBits]);
    }
    template <class F>
    void regions(F&& f) const {
        const std::uint64_t pages = std::min<std::uint64_t>(pool_, (last_ >> kBits) + 1);
        f("id page directory", directory_, (last_ >> kBits) + 1, "page+1:4");
        f("id pages", pages_[0].slot_plus_one, pages << kBits, "slot+1:4");
        f("live ids per page", live_, pages, "count:4");
        f("free id pages", free_, pages, "page:4");
    }
    template <class F>
    void probe(std::uint64_t id, F&& f) const {
        const std::uint64_t i = id - lo_;
        if (i > last_) return;
        f(&directory_[i >> kBits]);
        if (const std::uint32_t page = directory_[i >> kBits]; page != 0) f(&pages_[page - 1].slot_plus_one[i & 63U]);
    }

private:
    std::uint32_t* directory_;
    Page* pages_;
    std::uint32_t* live_;
    std::uint32_t* free_;
    std::uint64_t lo_, last_;
    std::uint32_t free_count_;
    std::uint32_t pool_;
};

}  // namespace bf::layout
