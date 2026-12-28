// B2: the competent hand-written baseline. A fixed bitmap ladder with intrusive queues, 32-byte
// orders and an 8-byte tagged id table. Written as one class, without the layout templates, so a
// generated winner is compared with an independent expert design rather than with itself.
#pragma once
#include <bit>

#include "bookforge/book/contract.hpp"
#include "bookforge/platform/arena.hpp"

namespace bf {

class HandLadder {
public:
    static std::uint64_t required_bytes(const BookConfig& c) noexcept;
    explicit HandLadder(const BookConfig& c, PagePolicy pages = PagePolicy::Ordinary);

    void reset() noexcept;
    inline Outcome apply(const Event& e) noexcept;
    // Same batch hints the generated layouts offer, so the baseline is not denied an option.
    void prefetch_id(const Event& e) const noexcept { __builtin_prefetch(&table_[home(tag_of(e.order_id.v))], 1, 3); }
    void prefetch_order(const Event& e) const noexcept {
        if (e.kind == EventKind::Add) {
            if (const std::uint32_t p = offset(e.price); p < span_) __builtin_prefetch(&levels_[index_of(e.side)][p], 1, 3);
        } else if (const std::uint32_t o = find(e.order_id.v); o != kNone) {
            __builtin_prefetch(&orders_[o], 1, 3);
        }
    }
    [[nodiscard]] std::optional<LevelView> top(Side s) const noexcept;
    std::size_t depth(Side s, std::span<LevelView> out) const noexcept;
    [[nodiscard]] TotalQuantity quantity_at(Side s, PriceTicks price) const noexcept;
    [[nodiscard]] bool contains(OrderId id) const noexcept { return find(id.v) != kNone; }
    [[nodiscard]] std::uint32_t live_orders() const noexcept { return live_; }
    [[nodiscard]] std::optional<QueuePosition> queue_ahead(OrderId id) const noexcept;
    [[nodiscard]] std::optional<OrderInfo> order(OrderId id) const noexcept;
    [[nodiscard]] CanonicalBook export_canonical() const;
    [[nodiscard]] std::string validate() const;
    [[nodiscard]] std::size_t bytes_used() const noexcept { return arena_.size(); }
    [[nodiscard]] const Arena& arena() const noexcept { return arena_; }

private:
    static constexpr std::uint32_t kNone = 0;  // index 0 is reserved in every table
    struct Order {
        std::uint64_t id;
        std::uint32_t quantity;
        std::uint32_t price;  // offset from price_lo
        std::uint32_t next, prev;
        std::uint32_t side;
        std::uint32_t original;
    };
    struct Arrival {
        std::uint64_t seq, ns;
    };
    struct Level {
        std::uint64_t total;
        std::uint32_t head, tail;
        std::uint32_t count;
    };
    struct Entry {
        std::uint32_t order;
        std::uint32_t tag;  // high hash bits: filters probes and gives the home bucket on erase
    };
    static_assert(sizeof(Order) == 32 && sizeof(Entry) == 8);

    static std::size_t buckets(const BookConfig& c) noexcept { return std::bit_ceil(std::size_t{c.max_orders} * 2); }
    static std::size_t words(const BookConfig& c, int tier) noexcept {
        std::size_t n = c.price_span();
        for (int t = 0; t <= tier; ++t) n = (n + 63) / 64;
        return n;
    }
    static std::uint32_t tag_of(std::uint64_t id) noexcept { return static_cast<std::uint32_t>((id * 0xD6E8FEB86659FD93ULL) >> 32U); }
    [[nodiscard]] std::size_t home(std::uint32_t tag) const noexcept { return tag >> shift_; }

    [[nodiscard]] std::uint32_t find(std::uint64_t id) const noexcept {
        const std::uint32_t tag = tag_of(id);
        for (std::size_t i = home(tag);; i = (i + 1) & mask_) {
            const Entry e = table_[i];
            if (e.order == kNone) return kNone;
            if (e.tag == tag && orders_[e.order].id == id) return e.order;
        }
    }
    void index(std::uint64_t id, std::uint32_t order) noexcept {
        const std::uint32_t tag = tag_of(id);
        std::size_t i = home(tag);
        while (table_[i].order != kNone) i = (i + 1) & mask_;
        table_[i] = {order, tag};
    }
    void unindex(std::uint64_t id, std::uint32_t order) noexcept {
        std::size_t hole = home(tag_of(id));
        while (table_[hole].order != order) hole = (hole + 1) & mask_;
        for (std::size_t i = (hole + 1) & mask_; table_[i].order != kNone; i = (i + 1) & mask_) {
            if (((i - home(table_[i].tag)) & mask_) >= ((i - hole) & mask_)) {
                table_[hole] = table_[i];
                hole = i;
            }
        }
        table_[hole].order = kNone;
    }

    void mark(std::size_t s, std::uint32_t p) noexcept {
        for (auto* tier : bits_[s]) {
            tier[p / 64] |= std::uint64_t{1} << (p % 64);
            p /= 64;
        }
    }
    void unmark(std::size_t s, std::uint32_t p) noexcept {
        for (auto* tier : bits_[s]) {
            std::uint64_t& word = tier[p / 64];
            word &= ~(std::uint64_t{1} << (p % 64));
            if (word != 0) return;
            p /= 64;
        }
    }
    // Extreme occupied price of a non-empty side.
    [[nodiscard]] std::uint32_t extreme(std::size_t s) const noexcept {
        std::size_t w = s == 0 ? top_words_ - 1 : 0;
        while (bits_[s][2][w] == 0) s == 0 ? --w : ++w;
        auto at = static_cast<std::uint32_t>(w);
        for (int t = 2; t >= 0; --t) {
            const std::uint64_t word = bits_[s][t][at];
            at = at * 64 + static_cast<std::uint32_t>(s == 0 ? 63 - std::countl_zero(word) : std::countr_zero(word));
        }
        return at;
    }
    [[nodiscard]] std::size_t words_end() const noexcept { return words(config_, 0); }
    [[nodiscard]] std::uint32_t worse(std::size_t s, std::uint32_t p) const noexcept;

    std::uint8_t link(std::uint32_t side, std::uint32_t price, std::uint64_t id, const Event& e) noexcept {
        std::uint32_t o = free_;
        if (o != kNone) free_ = orders_[o].next;
        else o = ++fresh_;
        Level& level = levels_[side][price];
        orders_[o] = {id, e.quantity.v, price, kNone, level.count == 0 ? kNone : level.tail, side, e.quantity.v};
        arrivals_[o] = {e.seq.v, e.exchange_ns.v};
        index(id, o);
        ++live_;
        level.total += e.quantity.v;
        if (level.count++ != 0) {
            orders_[level.tail].next = o;
            level.tail = o;
            return 0;
        }
        level.head = level.tail = o;
        mark(side, price);
        if (level_count_[side]++ == 0 || (side == 0 ? price > best_[side] : price < best_[side])) best_[side] = price;
        return kLevelCreated;
    }
    std::uint8_t unlink(std::uint32_t o) noexcept {
        Order& x = orders_[o];
        const std::uint32_t side = x.side;
        const std::uint32_t price = x.price;
        Level& level = levels_[side][price];
        if (x.prev == kNone) level.head = x.next;
        else orders_[x.prev].next = x.next;
        if (x.next == kNone) level.tail = x.prev;
        else orders_[x.next].prev = x.prev;
        level.total -= x.quantity;
        unindex(x.id, o);
        x.quantity = 0;
        x.next = free_;
        free_ = o;
        --live_;
        if (--level.count != 0) return 0;
        unmark(side, price);
        if (--level_count_[side] == 0) best_[side] = kEmpty;
        else if (best_[side] == price) best_[side] = extreme(side);
        return kLevelRemoved;
    }
    Outcome erase(std::uint32_t o) noexcept {
        const std::uint32_t side = orders_[o].side;
        const std::uint32_t before = best_[side];
        const std::uint8_t changed = unlink(o) | kOrderRemoved;
        return applied(changed, side, before);
    }
    [[nodiscard]] Outcome applied(std::uint8_t changed, std::uint32_t side, std::uint32_t before) const noexcept {
        return {OutcomeCode::Applied, best_[side] == before ? changed : static_cast<std::uint8_t>(changed | kBestChanged)};
    }
    [[nodiscard]] LevelView view(std::size_t s, std::uint32_t p) const noexcept {
        return {{static_cast<std::int32_t>(std::int64_t{config_.price_lo.v} + p)}, {levels_[s][p].total}, levels_[s][p].count};
    }
    [[nodiscard]] std::uint32_t offset(PriceTicks p) const noexcept { return static_cast<std::uint32_t>(std::int64_t{p.v} - config_.price_lo.v); }

    static constexpr std::uint32_t kEmpty = 0xFFFFFFFFU;
    BookConfig config_;
    std::uint32_t span_;
    std::uint32_t live_ = 0, free_ = kNone, fresh_ = 0;
    std::uint32_t best_[2] = {kEmpty, kEmpty};
    std::uint32_t level_count_[2] = {0, 0};
    unsigned shift_;
    std::size_t mask_, top_words_;
    Arena arena_;
    Entry* table_;
    Order* orders_;
    Arrival* arrivals_;
    Level* levels_[2];
    std::uint64_t* bits_[2][3];
};

inline Outcome HandLadder::apply(const Event& e) noexcept {
    const std::uint32_t price = offset(e.price);
    switch (e.kind) {
        case EventKind::Add: {
            if (e.quantity.v == 0) return {OutcomeCode::ZeroQuantity, 0};
            if (price >= span_) return {OutcomeCode::PriceOutOfRange, 0};
            if (e.order_id < config_.id_lo || e.order_id > config_.id_hi) return {OutcomeCode::IdOutOfRange, 0};
            if (find(e.order_id.v) != kNone) return {OutcomeCode::DuplicateOrderId, 0};
            if (live_ >= config_.max_orders) return {OutcomeCode::CapacityExhausted, 0};
            const auto side = static_cast<std::uint32_t>(e.side);
            const std::uint32_t before = best_[side];
            const std::uint8_t changed = link(side, price, e.order_id.v, e);
            return applied(changed, side, before);
        }
        case EventKind::Reduce: {
            if (e.quantity.v == 0) return {OutcomeCode::ZeroQuantity, 0};
            const std::uint32_t o = find(e.order_id.v);
            if (o == kNone) return {OutcomeCode::UnknownOrderId, 0};
            Order& x = orders_[o];
            if (e.quantity.v > x.quantity) return {OutcomeCode::OverReduction, 0};
            if (e.quantity.v == x.quantity) return erase(o);
            x.quantity -= e.quantity.v;
            levels_[x.side][x.price].total -= e.quantity.v;
            return {OutcomeCode::Applied, 0};
        }
        case EventKind::Delete: {
            const std::uint32_t o = find(e.order_id.v);
            return o == kNone ? Outcome{OutcomeCode::UnknownOrderId, 0} : erase(o);
        }
        case EventKind::Replace: {
            if (e.quantity.v == 0) return {OutcomeCode::ZeroQuantity, 0};
            if (price >= span_) return {OutcomeCode::PriceOutOfRange, 0};
            if (e.new_order_id < config_.id_lo || e.new_order_id > config_.id_hi) return {OutcomeCode::IdOutOfRange, 0};
            const std::uint32_t o = find(e.order_id.v);
            if (o == kNone) return {OutcomeCode::UnknownOrderId, 0};
            if (e.new_order_id != e.order_id && find(e.new_order_id.v) != kNone) return {OutcomeCode::DuplicateOrderId, 0};
            const std::uint32_t side = orders_[o].side;
            const std::uint32_t before = best_[side];
            std::uint8_t changed = unlink(o);
            changed |= link(side, price, e.new_order_id.v, e);
            return applied(changed, side, before);
        }
        case EventKind::Clear: {
            const bool any = live_ != 0;
            reset();
            return {OutcomeCode::Applied, any ? std::uint8_t{kLevelRemoved | kOrderRemoved | kBestChanged} : std::uint8_t{0}};
        }
        default: return {OutcomeCode::NoBookChange, 0};
    }
}

}  // namespace bf
