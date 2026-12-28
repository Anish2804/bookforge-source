#include "bookforge/book/reference_book.hpp"

namespace bf {

void ReferenceBook::reset() noexcept {
    index_.clear();
    levels_[0].clear();
    levels_[1].clear();
}

std::optional<std::int32_t> ReferenceBook::best_price(Side s) const noexcept {
    const auto& levels = levels_[index_of(s)];
    if (levels.empty()) return std::nullopt;
    return s == Side::Bid ? levels.rbegin()->first : levels.begin()->first;
}

std::uint8_t ReferenceBook::insert(Side side, const Event& e, OrderId id) {
    auto [level, created] = levels_[index_of(side)].try_emplace(e.price.v);
    level->second.orders.push_back({id, e.quantity, e.quantity, e.seq, e.exchange_ns});
    level->second.total += e.quantity.v;
    index_[id.v] = {side, e.price.v, std::prev(level->second.orders.end())};
    return created ? kLevelCreated : std::uint8_t{0};
}

std::uint8_t ReferenceBook::remove(std::unordered_map<std::uint64_t, Location>::iterator where) {
    const Location loc = where->second;
    auto& levels = levels_[index_of(loc.side)];
    auto level = levels.find(loc.price);
    level->second.total -= loc.order->remaining.v;
    level->second.orders.erase(loc.order);
    index_.erase(where);
    if (!level->second.orders.empty()) return 0;
    levels.erase(level);
    return kLevelRemoved;
}

Outcome ReferenceBook::apply(const Event& e) noexcept {
    const auto reject = [](OutcomeCode c) { return Outcome{c, 0}; };
    const bool price_ok = e.price >= config_.price_lo && e.price <= config_.price_hi;
    const auto id_ok = [&](OrderId id) { return id >= config_.id_lo && id <= config_.id_hi; };
    const auto found = index_.find(e.order_id.v);
    const bool known = found != index_.end();

    // Runs a mutation and folds in whether the affected side's best price moved.
    const auto commit = [&](Side side, auto mutation) {
        const auto before = best_price(side);
        std::uint8_t changed = mutation();
        if (best_price(side) != before) changed |= kBestChanged;
        return Outcome{OutcomeCode::Applied, changed};
    };

    switch (e.kind) {
        case EventKind::Add:
            if (e.quantity.v == 0) return reject(OutcomeCode::ZeroQuantity);
            if (!price_ok) return reject(OutcomeCode::PriceOutOfRange);
            if (!id_ok(e.order_id)) return reject(OutcomeCode::IdOutOfRange);
            if (known) return reject(OutcomeCode::DuplicateOrderId);
            if (index_.size() >= config_.max_orders) return reject(OutcomeCode::CapacityExhausted);
            return commit(e.side, [&] { return insert(e.side, e, e.order_id); });

        case EventKind::Reduce: {
            if (e.quantity.v == 0) return reject(OutcomeCode::ZeroQuantity);
            if (!known) return reject(OutcomeCode::UnknownOrderId);
            Location& loc = found->second;
            if (e.quantity > loc.order->remaining) return reject(OutcomeCode::OverReduction);
            return commit(loc.side, [&]() -> std::uint8_t {
                if (e.quantity == loc.order->remaining) return remove(found) | kOrderRemoved;
                loc.order->remaining.v -= e.quantity.v;
                levels_[index_of(loc.side)].at(loc.price).total -= e.quantity.v;
                return 0;
            });
        }
        case EventKind::Delete:
            if (!known) return reject(OutcomeCode::UnknownOrderId);
            return commit(found->second.side, [&]() -> std::uint8_t { return remove(found) | kOrderRemoved; });

        case EventKind::Replace: {
            if (e.quantity.v == 0) return reject(OutcomeCode::ZeroQuantity);
            if (!price_ok) return reject(OutcomeCode::PriceOutOfRange);
            if (!id_ok(e.new_order_id)) return reject(OutcomeCode::IdOutOfRange);
            if (!known) return reject(OutcomeCode::UnknownOrderId);
            if (e.new_order_id != e.order_id && contains(e.new_order_id)) return reject(OutcomeCode::DuplicateOrderId);
            const Side side = found->second.side;
            return commit(side, [&]() -> std::uint8_t {
                const std::uint8_t removed = remove(found);
                return removed | insert(side, e, e.new_order_id);
            });
        }
        case EventKind::Clear: {
            const std::uint8_t changed =
                index_.empty() ? std::uint8_t{0} : std::uint8_t{kLevelRemoved | kOrderRemoved | kBestChanged};
            reset();
            return {OutcomeCode::Applied, changed};
        }
        default: return reject(OutcomeCode::NoBookChange);
    }
}

std::optional<LevelView> ReferenceBook::top(Side s) const noexcept {
    LevelView view[1];
    if (depth(s, view) == 0) return std::nullopt;
    return view[0];
}

std::size_t ReferenceBook::depth(Side s, std::span<LevelView> out) const noexcept {
    std::size_t n = 0;
    const auto emit = [&](const auto& entry) {
        out[n++] = {{entry.first}, {entry.second.total}, static_cast<std::uint32_t>(entry.second.orders.size())};
    };
    const auto& levels = levels_[index_of(s)];
    if (s == Side::Bid)
        for (auto it = levels.rbegin(); it != levels.rend() && n < out.size(); ++it) emit(*it);
    else
        for (auto it = levels.begin(); it != levels.end() && n < out.size(); ++it) emit(*it);
    return n;
}

TotalQuantity ReferenceBook::quantity_at(Side s, PriceTicks price) const noexcept {
    const auto& levels = levels_[index_of(s)];
    const auto it = levels.find(price.v);
    return {it == levels.end() ? 0 : it->second.total};
}

std::optional<QueuePosition> ReferenceBook::queue_ahead(OrderId id) const noexcept {
    const auto it = index_.find(id.v);
    if (it == index_.end()) return std::nullopt;
    QueuePosition pos;
    for (const auto& o : levels_[index_of(it->second.side)].at(it->second.price).orders) {
        if (o.id == id) break;
        ++pos.orders_ahead;
        pos.quantity_ahead.v += o.remaining.v;
    }
    return pos;
}

std::optional<OrderInfo> ReferenceBook::order(OrderId id) const noexcept {
    const auto it = index_.find(id.v);
    if (it == index_.end()) return std::nullopt;
    const Order& o = *it->second.order;
    return OrderInfo{it->second.side, {it->second.price}, o.remaining, o.original, o.added_seq, o.added_ns};
}

std::optional<OrderId> ReferenceBook::front(Side s) const noexcept {
    const auto price = best_price(s);
    if (!price) return std::nullopt;
    return levels_[index_of(s)].at(*price).orders.front().id;
}

CanonicalBook ReferenceBook::export_canonical() const {
    CanonicalBook out;
    const auto copy = [](const auto& entry) {
        CanonicalLevel level{{entry.first}, {entry.second.total}, {}};
        for (const auto& o : entry.second.orders) level.orders.push_back({o.id, o.remaining});
        return level;
    };
    for (auto it = levels_[0].rbegin(); it != levels_[0].rend(); ++it) out.bids.push_back(copy(*it));
    for (const auto& entry : levels_[1]) out.asks.push_back(copy(entry));
    return out;
}

std::string ReferenceBook::validate() const {
    std::size_t orders = 0;
    for (const auto& levels : levels_) {
        for (const auto& [price, level] : levels) {
            if (level.orders.empty()) return "empty level retained at " + std::to_string(price);
            std::uint64_t total = 0;
            for (const auto& o : level.orders) {
                if (o.remaining.v == 0) return "zero-quantity order " + std::to_string(o.id.v);
                if (!index_.contains(o.id.v)) return "unindexed order " + std::to_string(o.id.v);
                total += o.remaining.v;
                ++orders;
            }
            if (total != level.total) return "level total mismatch at " + std::to_string(price);
        }
    }
    return orders == index_.size() ? std::string{} : "index size mismatch";
}

std::size_t ReferenceBook::bytes_used() const noexcept {
    constexpr std::size_t kNode = 2 * sizeof(void*);
    return index_.size() * (sizeof(Order) + sizeof(Location) + 8 + 2 * kNode) + index_.bucket_count() * sizeof(void*) +
           (levels_[0].size() + levels_[1].size()) * (sizeof(Level) + 8 + 4 * sizeof(void*));
}

static_assert(QueueBookPolicy<ReferenceBook>);

}  // namespace bf
