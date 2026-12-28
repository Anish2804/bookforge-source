// B0: the readable reference. Sorted maps, std::list queues and a hash index; clarity over speed.
// It deliberately shares no code with the layout templates it is used to check.
#pragma once
#include <list>
#include <map>
#include <unordered_map>

#include "bookforge/book/contract.hpp"

namespace bf {

class ReferenceBook {
public:
    explicit ReferenceBook(const BookConfig& config) : config_(config) {}

    void reset() noexcept;
    Outcome apply(const Event& e) noexcept;
    [[nodiscard]] std::optional<LevelView> top(Side s) const noexcept;
    std::size_t depth(Side s, std::span<LevelView> out) const noexcept;
    [[nodiscard]] TotalQuantity quantity_at(Side s, PriceTicks price) const noexcept;
    [[nodiscard]] bool contains(OrderId id) const noexcept { return index_.contains(id.v); }
    [[nodiscard]] std::uint32_t live_orders() const noexcept { return static_cast<std::uint32_t>(index_.size()); }
    [[nodiscard]] std::optional<QueuePosition> queue_ahead(OrderId id) const noexcept;
    [[nodiscard]] std::optional<OrderInfo> order(OrderId id) const noexcept;
    [[nodiscard]] std::optional<OrderId> front(Side s) const noexcept;  // next order to execute
    [[nodiscard]] CanonicalBook export_canonical() const;
    [[nodiscard]] std::string validate() const;
    [[nodiscard]] std::size_t bytes_used() const noexcept;  // estimate: node-based containers

private:
    struct Order {
        OrderId id;
        Quantity remaining;
        Quantity original;
        Seq added_seq;
        Nanoseconds added_ns;
    };
    struct Level {
        std::uint64_t total = 0;
        std::list<Order> orders;
    };
    struct Location {
        Side side;
        std::int32_t price;
        std::list<Order>::iterator order;
    };
    using Levels = std::map<std::int32_t, Level>;

    std::uint8_t insert(Side side, const Event& e, OrderId id);
    std::uint8_t remove(std::unordered_map<std::uint64_t, Location>::iterator where);
    [[nodiscard]] std::optional<std::int32_t> best_price(Side s) const noexcept;

    BookConfig config_;
    Levels levels_[2];
    std::unordered_map<std::uint64_t, Location> index_;
};

}  // namespace bf
