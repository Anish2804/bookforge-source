// The semantic contract every book implementation shares. Candidates may differ only in memory
// representation: outcomes, change flags, queue order and query answers must be identical.
#pragma once
#include <concepts>
#include <optional>
#include <span>
#include <string>

#include "bookforge/domain/canonical.hpp"
#include "bookforge/domain/event.hpp"

namespace bf {

// Declared bounds of a session. They are part of the contract, not a layout detail: every book
// rejects the same out-of-profile event, so a bounded layout never gains by refusing legal input.
struct BookConfig {
    std::uint32_t max_orders = 0;
    PriceTicks price_lo;
    PriceTicks price_hi;
    OrderId id_lo;
    OrderId id_hi;
    // Slot generations stop here and the slot is retired. Lowered only by tests.
    std::uint32_t generation_limit = std::numeric_limits<std::uint32_t>::max();

    [[nodiscard]] constexpr std::uint32_t price_span() const noexcept {
        return static_cast<std::uint32_t>(std::int64_t{price_hi.v} - price_lo.v + 1);
    }
    // Saturates at 2^64-1: the full 64-bit range has one more id than the type can count.
    [[nodiscard]] constexpr std::uint64_t id_span() const noexcept {
        const std::uint64_t last = id_hi.v - id_lo.v;
        return last == std::numeric_limits<std::uint64_t>::max() ? last : last + 1;
    }
    [[nodiscard]] const char* problem() const noexcept {
        if (max_orders == 0 || max_orders >= (1U << 31)) return "max_orders must be in [1, 2^31)";
        if (price_hi < price_lo) return "price_hi is below price_lo";
        if (std::int64_t{price_hi.v} - price_lo.v >= (std::int64_t{1} << 31) - 1) return "price span must be below 2^31-1 ticks";
        if (id_hi < id_lo) return "id_hi is below id_lo";
        if (generation_limit == 0) return "generation_limit must be positive";
        return nullptr;
    }
};

enum class OutcomeCode : std::uint8_t {
    Applied = 0,
    NoBookChange,  // status, trade report, heartbeat, session marker
    ZeroQuantity,
    PriceOutOfRange,
    IdOutOfRange,
    UnknownOrderId,
    DuplicateOrderId,
    OverReduction,
    CapacityExhausted,
};
inline constexpr const char* kOutcomeNames[] = {
    "applied",       "no_book_change",     "zero_quantity",  "price_out_of_range", "id_out_of_range",
    "unknown_order", "duplicate_order_id", "over_reduction", "capacity_exhausted"};

// Change flags. Replace reports its removal and insertion steps together, except BestChanged,
// which compares the side's best price before and after the whole event.
inline constexpr std::uint8_t kLevelCreated = 1;
inline constexpr std::uint8_t kLevelRemoved = 2;
inline constexpr std::uint8_t kOrderRemoved = 4;
inline constexpr std::uint8_t kBestChanged = 8;

struct Outcome {
    OutcomeCode code = OutcomeCode::Applied;
    std::uint8_t changed = 0;
    friend constexpr bool operator==(const Outcome&, const Outcome&) = default;
};

struct LevelView {
    PriceTicks price;
    TotalQuantity quantity;
    std::uint32_t orders = 0;
    friend constexpr bool operator==(const LevelView&, const LevelView&) = default;
};
struct QueuePosition {
    std::uint32_t orders_ahead = 0;
    TotalQuantity quantity_ahead;
    friend constexpr bool operator==(const QueuePosition&, const QueuePosition&) = default;
};
struct OrderInfo {
    Side side{};
    PriceTicks price;
    Quantity remaining;
    Quantity original;
    Seq added_seq;
    Nanoseconds added_ns;
    friend constexpr bool operator==(const OrderInfo&, const OrderInfo&) = default;
};

// Rejection precedence is contractual:
//   add:     ZeroQuantity, PriceOutOfRange, IdOutOfRange, DuplicateOrderId, CapacityExhausted
//   reduce:  ZeroQuantity, UnknownOrderId, OverReduction (an exact reduction removes the order)
//   delete:  UnknownOrderId
//   replace: ZeroQuantity, PriceOutOfRange, IdOutOfRange (new), UnknownOrderId (old),
//            DuplicateOrderId (new, unless equal to old)
// A replacement keeps the side, joins the tail of its new level and always loses priority.
// Every rejection leaves the book unchanged.
template <class B>
concept BookPolicy = requires(B b, const B cb, const Event& e, Side s, OrderId id, std::span<LevelView> out) {
    { b.reset() } noexcept;
    { b.apply(e) } noexcept -> std::same_as<Outcome>;
    { cb.top(s) } noexcept -> std::same_as<std::optional<LevelView>>;
    { cb.depth(s, out) } noexcept -> std::same_as<std::size_t>;
    { cb.quantity_at(s, PriceTicks{}) } noexcept -> std::same_as<TotalQuantity>;
    { cb.contains(id) } noexcept -> std::same_as<bool>;
    { cb.live_orders() } noexcept -> std::same_as<std::uint32_t>;
    { cb.export_canonical() } -> std::same_as<CanonicalBook>;
    { cb.validate() } -> std::same_as<std::string>;  // empty when every invariant holds
    { cb.bytes_used() } noexcept -> std::same_as<std::size_t>;
};

template <class B>
concept QueueBookPolicy = BookPolicy<B> && requires(const B cb, OrderId id) {
    { cb.queue_ahead(id) } noexcept -> std::same_as<std::optional<QueuePosition>>;
    { cb.order(id) } noexcept -> std::same_as<std::optional<OrderInfo>>;
};

}  // namespace bf
