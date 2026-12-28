// Price index policies: price offset -> Level, plus "next occupied level away from the touch".
//
// Shared interface:
//   Level* find(side, off)            nullptr or an occupied level (dense: possibly count == 0)
//   Level& open(side, off)            the level, creating it if absent; caller has checked capacity
//   void   opened(side, off)          called after the first order joins a level
//   void   closed(side, off)          called after the last order leaves a level
//   u32    next(side, off)            nearest occupied offset strictly worse than off, or kNil
//   u32    best(side)                 kNil when the side is empty
#pragma once
#include "bookforge/book/layout/common.hpp"

namespace bf::layout {

// ---- Occupancy maps: how the next level is found once the best one empties ----

// No separate map: walk the level array itself.
class LevelScan {
public:
    static std::uint64_t bytes(std::uint64_t) noexcept { return 0; }
    LevelScan(Arena&, std::size_t span) : span_(static_cast<std::uint32_t>(span)) {}
    template <class F>
    void regions(const char* const*, F&&) const {}
    void set(std::uint32_t) noexcept {}
    void clear(std::uint32_t) noexcept {}
    [[nodiscard]] std::uint32_t above(const Level* levels, std::uint32_t off) const noexcept {
        for (std::uint32_t i = off + 1; i < span_; ++i)
            if (levels[i].count != 0) return i;
        return kNil;
    }
    [[nodiscard]] std::uint32_t below(const Level* levels, std::uint32_t off) const noexcept {
        for (std::uint32_t i = off; i-- > 0;)
            if (levels[i].count != 0) return i;
        return kNil;
    }

private:
    std::uint32_t span_;
};

// One occupancy bit per price, scanned a 64-bit word at a time.
class FlatBits {
public:
    static std::uint64_t bytes(std::uint64_t span) noexcept { return array_bytes<std::uint64_t>((span + 63) / 64); }
    FlatBits(Arena& a, std::size_t span) : words_(a.take<std::uint64_t>((span + 63) / 64)), count_(static_cast<std::uint32_t>((span + 63) / 64)) {}
    template <class F>
    void regions(const char* const* names, F&& f) const { f(names[0], words_, count_, "bits:8"); }
    void set(std::uint32_t off) noexcept { words_[off / 64] |= std::uint64_t{1} << (off % 64); }
    void clear(std::uint32_t off) noexcept { words_[off / 64] &= ~(std::uint64_t{1} << (off % 64)); }
    [[nodiscard]] std::uint32_t above(const Level*, std::uint32_t off) const noexcept {
        std::uint32_t w = off / 64;
        std::uint64_t bits = words_[w] & (~std::uint64_t{1} << (off % 64));
        while (bits == 0)
            if (++w == count_) return kNil;
            else bits = words_[w];
        return w * 64 + static_cast<std::uint32_t>(std::countr_zero(bits));
    }
    [[nodiscard]] std::uint32_t below(const Level*, std::uint32_t off) const noexcept {
        std::uint32_t w = off / 64;
        std::uint64_t bits = words_[w] & ((std::uint64_t{1} << (off % 64)) - 1);
        while (bits == 0)
            if (w-- == 0) return kNil;
            else bits = words_[w];
        return w * 64 + 63 - static_cast<std::uint32_t>(std::countl_zero(bits));
    }

private:
    std::uint64_t* words_;
    std::uint32_t count_;
};

// 64-ary summary tree: bit i of a tier says word i of the tier below is non-zero. O(tiers).
class TreeBits {
    static constexpr int kMaxTiers = 6;  // 64^6 exceeds any 32-bit span

public:
    static std::uint64_t bytes(std::uint64_t span) noexcept {
        std::uint64_t total = 0;
        for (std::uint64_t n = span; n > 1 || total == 0;) {
            n = (n + 63) / 64;
            total += array_bytes<std::uint64_t>(n);
        }
        return total;
    }
    TreeBits(Arena& a, std::size_t span) {
        for (std::size_t n = span; n > 1 || tiers_ == 0;) {
            n = (n + 63) / 64;
            size_[tiers_] = static_cast<std::uint32_t>(n);
            tier_[tiers_++] = a.take<std::uint64_t>(n);
        }
    }
    template <class F>
    void regions(const char* const* names, F&& f) const {
        for (int t = 0; t < tiers_; ++t) f(names[t], tier_[t], size_[t], "bits:8");
    }
    void set(std::uint32_t off) noexcept {
        for (int t = 0; t < tiers_; ++t, off /= 64) {
            std::uint64_t& word = tier_[t][off / 64];
            const bool was_occupied = word != 0;
            word |= std::uint64_t{1} << (off % 64);
            if (was_occupied) return;  // the summaries above already say so
        }
    }
    void clear(std::uint32_t off) noexcept {
        for (int t = 0; t < tiers_; ++t, off /= 64) {
            std::uint64_t& word = tier_[t][off / 64];
            word &= ~(std::uint64_t{1} << (off % 64));
            if (word != 0) return;
        }
    }
    [[nodiscard]] std::uint32_t above(const Level*, std::uint32_t off) const noexcept {
        for (int t = 0; t < tiers_; ++t, off /= 64) {
            const std::uint64_t bits = tier_[t][off / 64] & (~std::uint64_t{1} << (off % 64));
            if (bits == 0) continue;
            std::uint32_t at = off / 64 * 64 + static_cast<std::uint32_t>(std::countr_zero(bits));
            while (t-- > 0) at = at * 64 + static_cast<std::uint32_t>(std::countr_zero(tier_[t][at]));
            return at;
        }
        return kNil;
    }
    [[nodiscard]] std::uint32_t below(const Level*, std::uint32_t off) const noexcept {
        for (int t = 0; t < tiers_; ++t, off /= 64) {
            const std::uint64_t bits = tier_[t][off / 64] & ((std::uint64_t{1} << (off % 64)) - 1);
            if (bits == 0) continue;
            std::uint32_t at = off / 64 * 64 + 63 - static_cast<std::uint32_t>(std::countl_zero(bits));
            while (t-- > 0) at = at * 64 + 63 - static_cast<std::uint32_t>(std::countl_zero(tier_[t][at]));
            return at;
        }
        return kNil;
    }

private:
    std::uint64_t* tier_[kMaxTiers] = {};
    std::uint32_t size_[kMaxTiers] = {};
    int tiers_ = 0;
};

inline constexpr const char* kOccupancyNames[2][6] = {
    {"bid occupancy", "bid summary 1", "bid summary 2", "bid summary 3", "bid summary 4", "bid summary 5"},
    {"ask occupancy", "ask summary 1", "ask summary 2", "ask summary 3", "ask summary 4", "ask summary 5"}};

// ---- Price indices ----

// Directly indexed levels across the whole declared range, per side, with a cached best price.
template <class Occupancy>
class LadderPrices {
public:
    static std::uint64_t bytes(const BookConfig& c) noexcept { return 2 * (array_bytes<Level>(c.price_span()) + Occupancy::bytes(c.price_span())); }
    LadderPrices(Arena& a, const BookConfig& c)
        : levels_{a.take<Level>(c.price_span()), a.take<Level>(c.price_span())}, occupancy_{{a, c.price_span()}, {a, c.price_span()}}, span_(c.price_span()) {}
    template <class F>
    void regions(F&& f) const {
        f("bid levels", levels_[0], span_, kLevelFields);
        f("ask levels", levels_[1], span_, kLevelFields);
        for (std::size_t k = 0; k < 2; ++k) occupancy_[k].regions(kOccupancyNames[k], f);
    }

    [[nodiscard]] Level* find(Side s, std::uint32_t off) const noexcept { return &levels_[index_of(s)][off]; }
    [[nodiscard]] Level& open(Side s, std::uint32_t off) noexcept { return levels_[index_of(s)][off]; }
    void opened(Side s, std::uint32_t off) noexcept {
        occupancy_[index_of(s)].set(off);
        std::uint32_t& best = best_[index_of(s)];
        if (count_[index_of(s)]++ == 0 || better(s, off, best)) best = off;
    }
    void closed(Side s, std::uint32_t off) noexcept {
        const std::size_t k = index_of(s);
        occupancy_[k].clear(off);
        if (--count_[k] == 0) best_[k] = kNil;
        else if (best_[k] == off) best_[k] = next(s, off);
    }
    [[nodiscard]] std::uint32_t best(Side s) const noexcept { return best_[index_of(s)]; }
    [[nodiscard]] std::uint32_t next(Side s, std::uint32_t off) const noexcept {
        const std::size_t k = index_of(s);
        return s == Side::Bid ? occupancy_[k].below(levels_[k], off) : occupancy_[k].above(levels_[k], off);
    }
    [[nodiscard]] std::uint32_t level_count(Side s) const noexcept { return count_[index_of(s)]; }
    void prefetch_level(Side s, std::uint32_t off) const noexcept { prefetch(&levels_[index_of(s)][off]); }

private:
    Level* levels_[2];
    Occupancy occupancy_[2];
    std::uint32_t best_[2] = {kNil, kNil};
    std::uint32_t count_[2] = {0, 0};
    std::uint32_t span_;  // diagnostics only, so it stays behind the hot fields
};

// Sorted contiguous price keys with the best price at the back, so touch activity moves little
// memory. Levels live in a stable pool. Insert and erase are O(levels away from the touch).
class SortedPrices {
    static std::size_t capacity(const BookConfig& c) noexcept { return std::min(c.max_orders, c.price_span()); }

public:
    static std::uint64_t bytes(const BookConfig& c) noexcept {
        return 2 * (2 * array_bytes<std::uint32_t>(capacity(c)) + array_bytes<Level>(capacity(c)) + array_bytes<std::uint32_t>(capacity(c)));
    }
    template <class F>
    void regions(F&& f) const {
        static constexpr const char* kNames[2][4] = {{"bid price keys", "bid level positions", "bid levels", "free bid levels"}, {"ask price keys", "ask level positions", "ask levels", "free ask levels"}};
        for (std::size_t k = 0; k < 2; ++k) {
            f(kNames[k][0], sides_[k].rank, capacity_, "price key:4");
            f(kNames[k][1], sides_[k].where, capacity_, "level:4");
            f(kNames[k][2], sides_[k].pool, capacity_, kLevelFields);
            f(kNames[k][3], sides_[k].free, capacity_, "level:4");
        }
    }
    SortedPrices(Arena& a, const BookConfig& c) : capacity_(capacity(c)) {
        for (auto& side : sides_) {
            side.rank = a.take<std::uint32_t>(capacity(c));
            side.where = a.take<std::uint32_t>(capacity(c));
            side.pool = a.take<Level>(capacity(c));
            side.free = a.take<std::uint32_t>(capacity(c));
        }
    }
    [[nodiscard]] Level* find(Side s, std::uint32_t off) const noexcept {
        const Half& h = sides_[index_of(s)];
        const std::uint32_t r = rank_of(s, off);
        const std::uint32_t i = lower_bound(h, r);
        return i < h.count && h.rank[i] == r ? &h.pool[h.where[i]] : nullptr;
    }
    [[nodiscard]] Level& open(Side s, std::uint32_t off) noexcept {
        Half& h = sides_[index_of(s)];
        const std::uint32_t r = rank_of(s, off);
        const std::uint32_t i = lower_bound(h, r);
        if (i < h.count && h.rank[i] == r) return h.pool[h.where[i]];
        const std::size_t tail = (h.count - i) * sizeof(std::uint32_t);
        std::memmove(h.rank + i + 1, h.rank + i, tail);
        std::memmove(h.where + i + 1, h.where + i, tail);
        const std::uint32_t level = h.free_count != 0 ? h.free[--h.free_count] : h.fresh++;
        h.rank[i] = r;
        h.where[i] = level;
        ++h.count;
        h.pool[level] = {};
        return h.pool[level];
    }
    void opened(Side, std::uint32_t) noexcept {}
    void closed(Side s, std::uint32_t off) noexcept {
        Half& h = sides_[index_of(s)];
        const std::uint32_t i = lower_bound(h, rank_of(s, off));
        h.free[h.free_count++] = h.where[i];
        const std::size_t tail = (h.count - i - 1) * sizeof(std::uint32_t);
        std::memmove(h.rank + i, h.rank + i + 1, tail);
        std::memmove(h.where + i, h.where + i + 1, tail);
        --h.count;
    }
    [[nodiscard]] std::uint32_t best(Side s) const noexcept {
        const Half& h = sides_[index_of(s)];
        return h.count == 0 ? kNil : rank_of(s, h.rank[h.count - 1]);
    }
    [[nodiscard]] std::uint32_t next(Side s, std::uint32_t off) const noexcept {
        const Half& h = sides_[index_of(s)];
        const std::uint32_t i = lower_bound(h, rank_of(s, off));
        return i == 0 ? kNil : rank_of(s, h.rank[i - 1]);
    }
    [[nodiscard]] std::uint32_t level_count(Side s) const noexcept { return sides_[index_of(s)].count; }
    void prefetch_level(Side, std::uint32_t) const noexcept {}  // the address needs a search first

private:
    struct Half {
        std::uint32_t* rank = nullptr;   // ascending; larger is a better price
        std::uint32_t* where = nullptr;  // pool index of the level at the same position
        Level* pool = nullptr;
        std::uint32_t* free = nullptr;
        std::uint32_t count = 0, free_count = 0, fresh = 0;
    };
    // Self-inverse mapping that makes "better" mean "larger" on both sides.
    static constexpr std::uint32_t rank_of(Side s, std::uint32_t off) noexcept { return s == Side::Bid ? off : ~off; }
    static std::uint32_t lower_bound(const Half& h, std::uint32_t r) noexcept {
        std::uint32_t i = h.count;  // most activity is near the touch: try a few steps first
        for (int step = 0; step < 8; ++step, --i)
            if (i == 0 || h.rank[i - 1] < r) return i;
        return static_cast<std::uint32_t>(std::lower_bound(h.rank, h.rank + i, r) - h.rank);
    }
    Half sides_[2];
    std::size_t capacity_;
};

// A directly indexed window around the touch plus sorted tails for every other legal price.
// The window follows the touch; recentring migrates levels and is counted, since one rare
// recentre can dominate an extreme tail quantile.
template <class Occupancy>
class CentredPrices {
    static constexpr std::uint32_t kWindow = 4096;
    struct Parked {
        Level level;
        std::uint32_t off;
        std::uint32_t side;
    };

public:
    static std::uint64_t bytes(const BookConfig& c) noexcept {
        return 2 * (array_bytes<Level>(kWindow) + Occupancy::bytes(kWindow)) + SortedPrices::bytes(c) + array_bytes<Parked>(2 * kWindow);
    }
    CentredPrices(Arena& a, const BookConfig& c)
        : centre_{a.take<Level>(kWindow), a.take<Level>(kWindow)}, occupancy_{{a, kWindow}, {a, kWindow}}, tails_(a, c),
          parked_(a.take<Parked>(2 * kWindow)), span_(c.price_span()) {}
    template <class F>
    void regions(F&& f) const {
        f("central bid levels", centre_[0], kWindow, kLevelFields);
        f("central ask levels", centre_[1], kWindow, kLevelFields);
        for (std::size_t k = 0; k < 2; ++k) occupancy_[k].regions(kOccupancyNames[k], f);
        tails_.regions([&](const char* name, const auto* first, std::uint64_t n, const char* fields) { f(name, first, n, fields); });
        f("levels being moved", parked_, 2 * kWindow, "total:8 head:4 tail:4 orders:4 unused:4 price:4 side:4");
    }

    [[nodiscard]] Level* find(Side s, std::uint32_t off) const noexcept {
        return central(off) ? &centre_[index_of(s)][off - base_] : tails_.find(s, off);
    }
    [[nodiscard]] Level& open(Side s, std::uint32_t off) noexcept {
        // Following the touch happens before the level is resolved, so the reference stays valid.
        if (count(Side::Bid) + count(Side::Ask) == 0 || better(s, off, best(s) == kNil ? off : best(s))) follow(off);
        return central(off) ? centre_[index_of(s)][off - base_] : tails_.open(s, off);
    }
    void opened(Side s, std::uint32_t off) noexcept {
        const std::size_t k = index_of(s);
        if (central(off)) {
            occupancy_[k].set(off - base_);
            ++central_count_[k];
        }
        if (best_[k] == kNil || better(s, off, best_[k])) best_[k] = off;
    }
    void closed(Side s, std::uint32_t off) noexcept {
        const std::size_t k = index_of(s);
        if (central(off)) {
            occupancy_[k].clear(off - base_);
            --central_count_[k];
        } else {
            tails_.closed(s, off);
        }
        if (best_[k] != off) return;
        best_[k] = next(s, off);
        if (best_[k] != kNil) follow(best_[k]);
    }
    [[nodiscard]] std::uint32_t best(Side s) const noexcept { return best_[index_of(s)]; }
    [[nodiscard]] std::uint32_t next(Side s, std::uint32_t off) const noexcept {
        const std::uint32_t tail = tails_.next(s, off);
        const std::uint32_t centre = next_central(s, off);
        if (tail == kNil) return centre;
        return centre == kNil || better(s, tail, centre) ? tail : centre;
    }
    [[nodiscard]] std::uint32_t level_count(Side s) const noexcept { return count(s); }
    void prefetch_level(Side s, std::uint32_t off) const noexcept {
        if (central(off)) prefetch(&centre_[index_of(s)][off - base_]);
    }
    [[nodiscard]] std::uint64_t recentres() const noexcept { return recentres_; }

private:
    [[nodiscard]] bool central(std::uint32_t off) const noexcept { return off - base_ < kWindow; }
    [[nodiscard]] std::uint32_t count(Side s) const noexcept { return central_count_[index_of(s)] + tails_.level_count(s); }
    [[nodiscard]] std::uint32_t next_central(Side s, std::uint32_t off) const noexcept {
        const std::size_t k = index_of(s);
        if (central_count_[k] == 0) return kNil;
        std::uint32_t found = kNil;
        if (s == Side::Bid) {
            if (off <= base_) return kNil;
            const std::uint32_t from = std::min(off - base_, kWindow);
            // `from` may be one past the window, which below() must not index.
            if (from == kWindow) found = centre_[k][kWindow - 1].count != 0 ? kWindow - 1 : occupancy_[k].below(centre_[k], kWindow - 1);
            else found = occupancy_[k].below(centre_[k], from);
        } else {
            if (off >= base_ && off - base_ >= kWindow) return kNil;
            if (off < base_) found = centre_[k][0].count != 0 ? 0 : occupancy_[k].above(centre_[k], 0);
            else found = occupancy_[k].above(centre_[k], off - base_);
        }
        return found == kNil ? kNil : base_ + found;
    }
    // Recentres only when the touch enters the outer eighth of the window, which leaves hysteresis.
    void follow(std::uint32_t touch) noexcept {
        const std::uint32_t top = span_ > kWindow ? span_ - kWindow : 0;
        const std::uint32_t wanted = std::min(touch > kWindow / 2 ? touch - kWindow / 2 : 0, top);
        if (wanted == base_) return;
        if (central(touch)) {
            const std::uint32_t at = touch - base_;
            const bool low = at < kWindow / 8 && base_ > 0;
            const bool high = at >= kWindow - kWindow / 8 && base_ < top;
            if (!low && !high) return;
        }
        recentre(wanted);
    }
    void recentre(std::uint32_t new_base) noexcept {
        ++recentres_;
        std::uint32_t n = 0;
        for (const Side s : {Side::Bid, Side::Ask}) {
            const std::size_t k = index_of(s);
            for (std::uint32_t i = 0; central_count_[k] != 0; ++i) {
                if (centre_[k][i].count == 0) continue;
                parked_[n++] = {centre_[k][i], base_ + i, static_cast<std::uint32_t>(k)};
                centre_[k][i] = {};
                occupancy_[k].clear(i);
                --central_count_[k];
            }
        }
        base_ = new_base;
        for (const Side s : {Side::Bid, Side::Ask}) {  // tails that now fall inside the window
            std::uint32_t off = first_from(s, s == Side::Bid ? new_base + kWindow - 1 : new_base);
            while (off != kNil && central(off)) {
                const std::uint32_t following = tails_.next(s, off);
                place(s, off, *tails_.find(s, off));
                tails_.closed(s, off);
                off = following;
            }
        }
        for (std::uint32_t i = 0; i < n; ++i) {
            const Side s = static_cast<Side>(parked_[i].side);
            if (central(parked_[i].off)) place(s, parked_[i].off, parked_[i].level);
            else tails_.open(s, parked_[i].off) = parked_[i].level;
        }
    }
    void place(Side s, std::uint32_t off, const Level& level) noexcept {
        const std::size_t k = index_of(s);
        centre_[k][off - base_] = level;
        occupancy_[k].set(off - base_);
        ++central_count_[k];
    }
    // Best tail level of the side that is not better than the bound.
    [[nodiscard]] std::uint32_t first_from(Side s, std::uint32_t bound) const noexcept {
        return tails_.find(s, bound) != nullptr ? bound : tails_.next(s, bound);
    }

    Level* centre_[2];
    Occupancy occupancy_[2];
    SortedPrices tails_;
    Parked* parked_;
    std::uint32_t span_;
    std::uint32_t base_ = 0;
    std::uint32_t central_count_[2] = {0, 0};
    std::uint32_t best_[2] = {kNil, kNil};
    std::uint64_t recentres_ = 0;
};

using DenseScan = LadderPrices<LevelScan>;
using BitmapScan = LadderPrices<FlatBits>;
using BitmapTree = LadderPrices<TreeBits>;  // also the dense array with a hierarchical best index
using CentredScan = CentredPrices<FlatBits>;
using CentredTree = CentredPrices<TreeBits>;

}  // namespace bf::layout
