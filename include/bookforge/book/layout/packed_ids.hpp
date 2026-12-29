// Direct id lookup with three bytes per legal id instead of four, for the engine's memory budget.
// It is not an axis of the layout registry: the search was judged without it.
#pragma once
#include <cstring>

#include "bookforge/book/layout/common.hpp"

namespace bf::layout {

class PackedIds {
    static_assert(std::endian::native == std::endian::little);
    static constexpr std::uint32_t kEntry = 0xFFFFFF;

public:
    static std::uint64_t bytes(const BookConfig& c) noexcept {
        const std::uint64_t last = c.id_hi.v - c.id_lo.v;
        return last >= (std::uint64_t{1} << 40U) || c.max_orders >= kEntry ? kImpossible : array_bytes<std::uint8_t>(3 * (last + 1) + 1);  // the last entry is read as four bytes
    }
    PackedIds(Arena& a, const BookConfig& c)
        : entries_(a.take<std::uint8_t>(3 * (c.id_hi.v - c.id_lo.v + 1) + 1)), lo_(c.id_lo.v), last_(c.id_hi.v - c.id_lo.v) {}

    [[nodiscard]] std::uint32_t find(std::uint64_t id) const noexcept {
        const std::uint64_t i = id - lo_;  // wraps above last_ when id < lo_
        return i > last_ ? kNil : (load(i) & kEntry) - 1;  // 0 means absent and becomes kNil
    }
    void insert(std::uint64_t id, std::uint32_t slot) noexcept { store(id - lo_, slot + 1); }
    void erase(std::uint64_t id) noexcept { store(id - lo_, 0); }
    void prefetch_id(std::uint64_t id) const noexcept {
        if (id - lo_ <= last_) prefetch(entries_ + 3 * (id - lo_));
    }
    template <class F>
    void regions(F&& f) const { f("order id table", entries_, 3 * (last_ + 1), "slot+1, one of three bytes:1"); }
    template <class F>
    void probe(std::uint64_t id, F&& f) const {
        if (id - lo_ <= last_) f(entries_ + 3 * (id - lo_));
    }

private:
    [[nodiscard]] std::uint32_t load(std::uint64_t i) const noexcept {
        std::uint32_t word;
        std::memcpy(&word, entries_ + 3 * i, sizeof word);
        return word;
    }
    // Four bytes are written, the last one unchanged: a narrower store would stall the next load of this entry.
    void store(std::uint64_t i, std::uint32_t value) noexcept {
        const std::uint32_t word = (load(i) & ~kEntry) | value;
        std::memcpy(entries_ + 3 * i, &word, sizeof word);
    }
    std::uint8_t* entries_;
    std::uint64_t lo_, last_;
};

}  // namespace bf::layout
