// Normalized market-data event: a fixed 48-byte tagged record.
//
// `kind` is the tag. Fields that do not apply to a kind must be zero; validate_shape() enforces it
// at every trust boundary, so book code never has to interpret a meaningless field.
#pragma once
#include <type_traits>

#include "bookforge/domain/types.hpp"

namespace bf {

enum class EventKind : std::uint8_t {
    Add = 1,
    Reduce = 2,
    Delete = 3,
    Replace = 4,
    Clear = 5,
    Status = 6,
    Trade = 7,
    Heartbeat = 8,
    SessionChange = 9,
};
enum class ReduceReason : std::uint8_t { None = 0, Cancel = 1, Execute = 2 };
enum class TradingStatus : std::uint8_t { None = 0, Trading = 1, Halted = 2, QuoteOnly = 3, Closed = 4 };

struct Event {
    Seq seq;
    OrderId order_id;      // Add, Reduce, Delete; the existing order for Replace
    OrderId new_order_id;  // Replace only
    Nanoseconds exchange_ns;  // 0 means the source supplied no exchange time
    PriceTicks price;      // Add, Replace, Trade
    Quantity quantity;     // Add, Reduce, Replace, Trade
    InstrumentId instrument;
    EventKind kind{};
    Side side{};           // Add only; Replace inherits the original side
    ReduceReason reason{};
    TradingStatus status{};

    friend constexpr bool operator==(const Event&, const Event&) = default;
};
static_assert(sizeof(Event) == 48 && std::is_trivially_copyable_v<Event> && std::is_standard_layout_v<Event>);

constexpr bool changes_book(EventKind k) noexcept { return k >= EventKind::Add && k <= EventKind::Clear; }

// Returns nullptr when well formed, otherwise a stable description of the first problem.
const char* validate_shape(const Event& e) noexcept;

constexpr Event make_add(std::uint64_t seq, std::uint64_t id, Side side, std::int32_t price, std::uint32_t qty) noexcept {
    Event e{};
    e.seq = {seq};
    e.order_id = {id};
    e.price = {price};
    e.quantity = {qty};
    e.kind = EventKind::Add;
    e.side = side;
    return e;
}
constexpr Event make_reduce(std::uint64_t seq, std::uint64_t id, std::uint32_t qty, ReduceReason why) noexcept {
    Event e{};
    e.seq = {seq};
    e.order_id = {id};
    e.quantity = {qty};
    e.kind = EventKind::Reduce;
    e.reason = why;
    return e;
}
constexpr Event make_delete(std::uint64_t seq, std::uint64_t id) noexcept {
    Event e{};
    e.seq = {seq};
    e.order_id = {id};
    e.kind = EventKind::Delete;
    return e;
}
constexpr Event make_replace(std::uint64_t seq, std::uint64_t id, std::uint64_t new_id, std::int32_t price,
                             std::uint32_t qty) noexcept {
    Event e{};
    e.seq = {seq};
    e.order_id = {id};
    e.new_order_id = {new_id};
    e.price = {price};
    e.quantity = {qty};
    e.kind = EventKind::Replace;
    return e;
}
constexpr Event make_simple(std::uint64_t seq, EventKind kind) noexcept {
    Event e{};
    e.seq = {seq};
    e.kind = kind;
    return e;
}

}  // namespace bf
