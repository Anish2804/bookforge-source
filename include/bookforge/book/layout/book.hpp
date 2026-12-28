// Book assembled from compile-time layout policies. No virtual dispatch and no allocation after
// construction. One book holds one instrument and has a single writer.
#pragma once
#include <array>

#include "bookforge/book/layout/ids.hpp"
#include "bookforge/book/layout/prices.hpp"
#include "bookforge/book/layout/queues.hpp"

namespace bf {

struct OrderHandle {
    std::uint32_t slot;
    std::uint32_t generation;
};

namespace layout {

template <class Ids, class Prices, class Queue, class Records>
class Book {
    using SlotPool = Slots<Records>;

public:
    static constexpr bool kOrdered = Queue::kOrdered;

    // Ids, prices, queue and records, in that order.
    static std::array<std::uint64_t, 4> component_bytes(const BookConfig& c) noexcept { return {Ids::bytes(c), Prices::bytes(c), Queue::bytes(c), SlotPool::bytes(c)}; }
    static std::uint64_t required_bytes(const BookConfig& c) noexcept {
        const auto b = component_bytes(c);
        return b[0] + b[1] + b[2] + b[3];
    }
    explicit Book(const BookConfig& c, PagePolicy pages = PagePolicy::Ordinary)
        : config_(c), span_(c.price_span()), arena_(required_bytes(c), pages), ids_(arena_, c), prices_(arena_, c), queue_(arena_, c), slots_(arena_, c) {}

    // O(1) for direct ids, linked queue and ladder prices, plus finding the next best level when
    // the touch empties. Sorted prices cost O(levels from the touch). Clear is O(slots ever used).
    Outcome apply(const Event& e) noexcept {
        switch (e.kind) {
            case EventKind::Add: return add(e);
            case EventKind::Reduce: return reduce(e);
            case EventKind::Delete: {
                const std::uint32_t i = ids_.find(e.order_id.v);
                return i == kNil ? Outcome{OutcomeCode::UnknownOrderId, 0} : remove_order(e.order_id.v, i);
            }
            case EventKind::Replace: return replace(e);
            case EventKind::Clear: {
                const bool any = live_ != 0;
                reset();
                return {OutcomeCode::Applied, any ? std::uint8_t{kLevelRemoved | kOrderRemoved | kBestChanged} : std::uint8_t{0}};
            }
            default: return {OutcomeCode::NoBookChange, 0};
        }
    }

    // Empties the book and invalidates every outstanding handle.
    void reset() noexcept {
        for (std::uint32_t i = 0; i < slots_.high_water() && live_ != 0; ++i)
            if (slots_.hot(i).quantity != 0) remove_order(slots_.cold(i).order_id, i);
    }

    // Hints for an event already present in the current batch. They never change state.
    void prefetch_id(const Event& e) const noexcept { ids_.prefetch_id(e.order_id.v); }
    void prefetch_order(const Event& e) const noexcept {
        if (e.kind == EventKind::Add) {
            const std::uint32_t off = offset(e.price);
            if (off < span_) prices_.prefetch_level(e.side, off);
        } else if (const std::uint32_t i = ids_.find(e.order_id.v); i != kNil) {
            prefetch(&slots_.hot(i));
        }
    }

    [[nodiscard]] std::optional<LevelView> top(Side s) const noexcept {
        const std::uint32_t off = prices_.best(s);
        if (off == kNil) return std::nullopt;
        return view(s, off);
    }
    std::size_t depth(Side s, std::span<LevelView> out) const noexcept {
        const std::size_t n = std::min<std::size_t>(out.size(), prices_.level_count(s));
        std::uint32_t off = prices_.best(s);
        for (std::size_t i = 0; i < n; ++i) {
            out[i] = view(s, off);
            if (i + 1 < n) off = prices_.next(s, off);
        }
        return n;
    }
    [[nodiscard]] TotalQuantity quantity_at(Side s, PriceTicks price) const noexcept {
        const std::uint32_t off = offset(price);
        const Level* level = off < span_ ? prices_.find(s, off) : nullptr;
        return {level != nullptr && level->count != 0 ? level->total : 0};
    }
    [[nodiscard]] bool contains(OrderId id) const noexcept { return ids_.find(id.v) != kNil; }
    [[nodiscard]] std::uint32_t live_orders() const noexcept { return live_; }
    [[nodiscard]] std::size_t bytes_used() const noexcept { return arena_.size(); }
    [[nodiscard]] const Arena& arena() const noexcept { return arena_; }
    // Diagnostic only: every array in the arena as (name, first element, count, "field:bytes ...").
    template <class F>
    void regions(F&& f) const {
        ids_.regions(f);
        prices_.regions(f);
        queue_.regions(f);
        slots_.regions(f);
    }
    // Diagnostic only: addresses an update resolves before it changes anything, as (role, element).
    // Searches among prices, and for the next best level, are not included.
    template <class F>
    void lookups(const Event& e, F&& f) const {
        ids_.probe(e.order_id.v, [&](const auto* p) { f("order id lookup", p); });
        if (e.kind == EventKind::Replace) ids_.probe(e.new_order_id.v, [&](const auto* p) { f("new order id lookup", p); });
        const auto level = [&](const char* role, Side s, std::uint32_t off) {
            if (off < span_)
                if (const Level* l = prices_.find(s, off); l != nullptr) f(role, l);
        };
        if (e.kind == EventKind::Add) level("price level", e.side, offset(e.price));
        const std::uint32_t i = e.kind == EventKind::Add ? kNil : ids_.find(e.order_id.v);
        if (i == kNil) return;
        f("order record", &slots_.hot(i));
        level("price level", side_of(slots_.hot(i)), slots_.hot(i).key >> 1U);
        if (e.kind == EventKind::Replace) level("new price level", side_of(slots_.hot(i)), offset(e.price));
    }
    [[nodiscard]] std::uint32_t retired_slots() const noexcept { return slots_.retired(); }
    [[nodiscard]] std::uint64_t recentres() const noexcept {
        if constexpr (requires { prices_.recentres(); }) return prices_.recentres();
        else return 0;
    }

    [[nodiscard]] std::optional<QueuePosition> queue_ahead(OrderId id) const noexcept
        requires kOrdered
    {
        const std::uint32_t target = ids_.find(id.v);
        if (target == kNil) return std::nullopt;
        QueuePosition pos;
        queue_.visit(slots_, *level_of(target), [&](std::uint32_t i) {
            if (i == target) return false;
            ++pos.orders_ahead;
            pos.quantity_ahead.v += slots_.hot(i).quantity;
            return true;
        });
        return pos;
    }
    [[nodiscard]] std::optional<OrderInfo> order(OrderId id) const noexcept {
        const std::uint32_t i = ids_.find(id.v);
        if (i == kNil) return std::nullopt;
        const Hot& h = slots_.hot(i);
        const Cold& c = slots_.cold(i);
        return OrderInfo{side_of(h), price(h.key >> 1U), {h.quantity}, {c.original}, {c.added_seq}, {c.added_ns}};
    }
    [[nodiscard]] std::optional<OrderHandle> handle(OrderId id) const noexcept {
        const std::uint32_t i = ids_.find(id.v);
        if (i == kNil) return std::nullopt;
        return OrderHandle{i, slots_.cold(i).generation};
    }
    // A handle stops resolving once its order leaves, even if the slot is reused.
    [[nodiscard]] std::optional<OrderId> resolve(OrderHandle h) const noexcept {
        if (h.slot >= slots_.high_water() || slots_.hot(h.slot).quantity == 0 || slots_.cold(h.slot).generation != h.generation) return std::nullopt;
        return OrderId{slots_.cold(h.slot).order_id};
    }

    // For the aggregate league the per-level order lists are empty.
    [[nodiscard]] CanonicalBook export_canonical() const {
        CanonicalBook out;
        for (const Side s : {Side::Bid, Side::Ask}) {
            auto& levels = s == Side::Bid ? out.bids : out.asks;
            // Bounded by the level count: a ladder would otherwise scan its empty remainder.
            std::uint32_t off = prices_.best(s);
            for (std::uint32_t n = prices_.level_count(s); n != 0; off = --n != 0 ? prices_.next(s, off) : kNil) {
                const Level& level = *prices_.find(s, off);
                levels.push_back({price(off), {level.total}, {}});
                if constexpr (kOrdered)
                    queue_.visit(slots_, level, [&](std::uint32_t i) {
                        levels.back().orders.push_back({{slots_.cold(i).order_id}, {slots_.hot(i).quantity}});
                        return true;
                    });
            }
        }
        return out;
    }

    // Full structural audit, independent of the incremental bookkeeping. Diagnostic only.
    [[nodiscard]] std::string validate() const {
        std::uint64_t listed = 0;
        std::uint64_t level_quantity = 0;
        for (const Side s : {Side::Bid, Side::Ask}) {
            std::uint32_t levels = 0;
            std::uint32_t previous = kNil;
            for (std::uint32_t off = prices_.best(s); off != kNil; previous = off, off = prices_.next(s, off)) {
                const Level* level = off < span_ ? prices_.find(s, off) : nullptr;
                if (level == nullptr || level->count == 0) return "price index names an empty level";
                if (previous != kNil && !better(s, previous, off)) return "levels are out of order";
                if (++levels > prices_.level_count(s)) return "price index has more levels than counted";
                listed += level->count;
                level_quantity += level->total;
                if constexpr (kOrdered) {
                    std::uint64_t total = 0;
                    std::uint32_t count = 0;
                    std::string problem;
                    queue_.visit(slots_, *level, [&](std::uint32_t i) {
                        const Hot& h = slots_.hot(i);
                        if (h.quantity == 0) problem = "free slot is queued";
                        else if (h.key != (off << 1U | static_cast<std::uint32_t>(s))) problem = "order is queued at the wrong level";
                        else if (ids_.find(slots_.cold(i).order_id) != i) problem = "id index does not map back to the slot";
                        total += h.quantity;
                        return problem.empty() && ++count <= level->count;
                    });
                    if (!problem.empty()) return problem;
                    if (count != level->count || total != level->total) return "level aggregate disagrees with its queue";
                }
            }
            if (levels != prices_.level_count(s)) return "price index lost a level";
        }
        std::uint64_t occupied = 0;
        std::uint64_t quantity = 0;
        for (std::uint32_t i = 0; i < slots_.high_water(); ++i) {
            occupied += slots_.hot(i).quantity != 0;
            quantity += slots_.hot(i).quantity;
        }
        if (quantity != level_quantity) return "order quantities disagree with level totals";
        if (listed != live_ || occupied != live_) return "live order count mismatch";
        if (slots_.free_count() + slots_.retired() + live_ != slots_.high_water()) return "slot leaked";
        return {};
    }

private:
    [[nodiscard]] std::uint32_t offset(PriceTicks p) const noexcept { return static_cast<std::uint32_t>(std::int64_t{p.v} - config_.price_lo.v); }
    [[nodiscard]] PriceTicks price(std::uint32_t off) const noexcept { return {static_cast<std::int32_t>(std::int64_t{config_.price_lo.v} + off)}; }
    static Side side_of(const Hot& h) noexcept { return static_cast<Side>(h.key & 1U); }
    [[nodiscard]] Level* level_of(std::uint32_t i) const noexcept { return prices_.find(side_of(slots_.hot(i)), slots_.hot(i).key >> 1U); }
    [[nodiscard]] LevelView view(Side s, std::uint32_t off) const noexcept {
        const Level& level = *prices_.find(s, off);
        return {price(off), {level.total}, level.count};
    }
    [[nodiscard]] bool legal_id(OrderId id) const noexcept { return id >= config_.id_lo && id <= config_.id_hi; }

    // Appends an order at the tail of its level. All preconditions are already checked.
    std::uint8_t join(Side side, std::uint32_t off, std::uint64_t id, const Event& e) noexcept {
        const std::uint32_t i = slots_.allocate();
        Hot& h = slots_.hot(i);
        h.key = off << 1U | static_cast<std::uint32_t>(side);
        h.quantity = e.quantity.v;
        Cold& c = slots_.cold(i);
        c.order_id = id;
        c.added_seq = e.seq.v;
        c.added_ns = e.exchange_ns.v;
        c.original = e.quantity.v;
        ids_.insert(id, i);
        Level& level = prices_.open(side, off);
        queue_.push(slots_, level, i);
        level.total += e.quantity.v;
        ++live_;
        if (level.count++ != 0) return 0;
        prices_.opened(side, off);
        return kLevelCreated;
    }
    // Detaches an order and releases its slot. Returns kLevelRemoved when its level emptied.
    std::uint8_t leave(std::uint64_t id, std::uint32_t i) noexcept {
        const Hot& h = slots_.hot(i);
        const Side side = side_of(h);
        const std::uint32_t off = h.key >> 1U;
        Level& level = *prices_.find(side, off);
        level.total -= h.quantity;
        queue_.unlink(slots_, level, i);
        const bool emptied = --level.count == 0;
        ids_.erase(id);
        slots_.release(i);
        --live_;
        if (!emptied) return 0;
        prices_.closed(side, off);
        return kLevelRemoved;
    }

    Outcome add(const Event& e) noexcept {
        const std::uint32_t off = offset(e.price);
        if (e.quantity.v == 0) return {OutcomeCode::ZeroQuantity, 0};
        if (off >= span_) return {OutcomeCode::PriceOutOfRange, 0};
        if (!legal_id(e.order_id)) return {OutcomeCode::IdOutOfRange, 0};
        if (ids_.find(e.order_id.v) != kNil) return {OutcomeCode::DuplicateOrderId, 0};
        if (live_ >= config_.max_orders || !slots_.available()) return {OutcomeCode::CapacityExhausted, 0};
        const std::uint32_t before = prices_.best(e.side);
        const std::uint8_t changed = join(e.side, off, e.order_id.v, e);
        return {OutcomeCode::Applied, with_best(changed, e.side, before)};
    }
    Outcome reduce(const Event& e) noexcept {
        if (e.quantity.v == 0) return {OutcomeCode::ZeroQuantity, 0};
        const std::uint32_t i = ids_.find(e.order_id.v);
        if (i == kNil) return {OutcomeCode::UnknownOrderId, 0};
        Hot& h = slots_.hot(i);
        if (e.quantity.v > h.quantity) return {OutcomeCode::OverReduction, 0};
        if (e.quantity.v == h.quantity) return remove_order(e.order_id.v, i);
        h.quantity -= e.quantity.v;
        level_of(i)->total -= e.quantity.v;
        return {OutcomeCode::Applied, 0};
    }
    Outcome remove_order(std::uint64_t id, std::uint32_t i) noexcept {
        const Side side = side_of(slots_.hot(i));
        const std::uint32_t before = prices_.best(side);
        const std::uint8_t changed = leave(id, i) | kOrderRemoved;
        return {OutcomeCode::Applied, with_best(changed, side, before)};
    }
    Outcome replace(const Event& e) noexcept {
        const std::uint32_t off = offset(e.price);
        if (e.quantity.v == 0) return {OutcomeCode::ZeroQuantity, 0};
        if (off >= span_) return {OutcomeCode::PriceOutOfRange, 0};
        if (!legal_id(e.new_order_id)) return {OutcomeCode::IdOutOfRange, 0};
        const std::uint32_t i = ids_.find(e.order_id.v);
        if (i == kNil) return {OutcomeCode::UnknownOrderId, 0};
        if (e.new_order_id != e.order_id && ids_.find(e.new_order_id.v) != kNil) return {OutcomeCode::DuplicateOrderId, 0};
        // The released slot is normally reused at once. Only a retiring slot needs a spare.
        if (!slots_.reusable(i) && !slots_.available()) return {OutcomeCode::CapacityExhausted, 0};
        const Side side = side_of(slots_.hot(i));
        const std::uint32_t before = prices_.best(side);
        std::uint8_t changed = leave(e.order_id.v, i);
        changed |= join(side, off, e.new_order_id.v, e);
        return {OutcomeCode::Applied, with_best(changed, side, before)};
    }
    [[nodiscard]] std::uint8_t with_best(std::uint8_t changed, Side s, std::uint32_t before) const noexcept {
        return prices_.best(s) == before ? changed : static_cast<std::uint8_t>(changed | kBestChanged);
    }

    BookConfig config_;
    std::uint32_t span_;
    std::uint32_t live_ = 0;
    Arena arena_;
    Ids ids_;
    Prices prices_;
    Queue queue_;
    SlotPool slots_;
};

}  // namespace layout
}  // namespace bf
