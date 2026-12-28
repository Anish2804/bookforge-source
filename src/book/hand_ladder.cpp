#include "bookforge/book/hand_ladder.hpp"

namespace bf {

std::uint64_t HandLadder::required_bytes(const BookConfig& c) noexcept {
    std::uint64_t n = array_bytes<Entry>(buckets(c)) + array_bytes<Order>(c.max_orders + 1U) + array_bytes<Arrival>(c.max_orders + 1U) +
                    2 * array_bytes<Level>(c.price_span());
    for (int t = 0; t < 3; ++t) n += 2 * array_bytes<std::uint64_t>(words(c, t));
    return n;
}

HandLadder::HandLadder(const BookConfig& c, PagePolicy pages)
    : config_(c), span_(c.price_span()), shift_(static_cast<unsigned>(32 - std::countr_zero(buckets(c)))), mask_(buckets(c) - 1),
      top_words_(words(c, 2)), arena_(required_bytes(c), pages), table_(arena_.take<Entry>(buckets(c))),
      orders_(arena_.take<Order>(c.max_orders + 1U)), arrivals_(arena_.take<Arrival>(c.max_orders + 1U)),
      levels_{arena_.take<Level>(c.price_span()), arena_.take<Level>(c.price_span())} {
    for (auto& side : bits_)
        for (int t = 0; t < 3; ++t) side[t] = arena_.take<std::uint64_t>(words(c, t));
}

void HandLadder::reset() noexcept {
    for (std::uint32_t o = 1; o <= fresh_ && live_ != 0; ++o)
        if (orders_[o].quantity != 0) unlink(o);
}

std::uint32_t HandLadder::worse(std::size_t s, std::uint32_t p) const noexcept {
    // Diagnostic and depth queries only: a word scan is enough.
    const std::uint64_t* words = bits_[s][0];
    std::size_t w = p / 64;
    if (s == 0) {
        std::uint64_t word = words[w] & ((std::uint64_t{1} << (p % 64)) - 1);
        while (word == 0) {
            if (w-- == 0) return kEmpty;
            word = words[w];
        }
        return static_cast<std::uint32_t>(w * 64 + 63) - static_cast<std::uint32_t>(std::countl_zero(word));
    }
    std::uint64_t word = words[w] & (~std::uint64_t{1} << (p % 64));
    while (word == 0) {
        if (++w == words_end()) return kEmpty;
        word = words[w];
    }
    return static_cast<std::uint32_t>(w * 64) + static_cast<std::uint32_t>(std::countr_zero(word));
}

std::optional<LevelView> HandLadder::top(Side s) const noexcept {
    const std::uint32_t p = best_[index_of(s)];
    if (p == kEmpty) return std::nullopt;
    return view(index_of(s), p);
}

std::size_t HandLadder::depth(Side s, std::span<LevelView> out) const noexcept {
    std::size_t n = 0;
    for (std::uint32_t p = best_[index_of(s)]; p != kEmpty && n < out.size(); p = worse(index_of(s), p)) out[n++] = view(index_of(s), p);
    return n;
}

TotalQuantity HandLadder::quantity_at(Side s, PriceTicks price) const noexcept {
    const std::uint32_t p = offset(price);
    return {p < span_ ? levels_[index_of(s)][p].total : 0};
}

std::optional<QueuePosition> HandLadder::queue_ahead(OrderId id) const noexcept {
    const std::uint32_t o = find(id.v);
    if (o == kNone) return std::nullopt;
    QueuePosition pos;
    for (std::uint32_t i = orders_[o].prev; i != kNone; i = orders_[i].prev) {
        ++pos.orders_ahead;
        pos.quantity_ahead.v += orders_[i].quantity;
    }
    return pos;
}

std::optional<OrderInfo> HandLadder::order(OrderId id) const noexcept {
    const std::uint32_t o = find(id.v);
    if (o == kNone) return std::nullopt;
    const Order& x = orders_[o];
    return OrderInfo{static_cast<Side>(x.side), view(x.side, x.price).price, {x.quantity}, {x.original}, {arrivals_[o].seq}, {arrivals_[o].ns}};
}

CanonicalBook HandLadder::export_canonical() const {
    CanonicalBook out;
    for (std::size_t s = 0; s < 2; ++s)
        for (std::uint32_t p = best_[s]; p != kEmpty; p = worse(s, p)) {
            auto& levels = s == 0 ? out.bids : out.asks;
            levels.push_back({view(s, p).price, {levels_[s][p].total}, {}});
            for (std::uint32_t o = levels_[s][p].head; o != kNone; o = orders_[o].next)
                levels.back().orders.push_back({{orders_[o].id}, {orders_[o].quantity}});
        }
    return out;
}

std::string HandLadder::validate() const {
    std::uint32_t orders = 0;
    for (std::size_t s = 0; s < 2; ++s) {
        std::uint32_t levels = 0;
        for (std::uint32_t p = best_[s]; p != kEmpty; p = worse(s, p), ++levels) {
            std::uint64_t total = 0;
            std::uint32_t count = 0;
            for (std::uint32_t o = levels_[s][p].head; o != kNone; o = orders_[o].next, ++count) {
                if (orders_[o].side != s || orders_[o].price != p || find(orders_[o].id) != o) return "order is misfiled";
                total += orders_[o].quantity;
                if (count > levels_[s][p].count) return "queue is longer than its count";
            }
            if (count == 0 || count != levels_[s][p].count || total != levels_[s][p].total) return "level aggregate mismatch";
            orders += count;
        }
        if (levels != level_count_[s]) return "level count mismatch";
    }
    return orders == live_ ? std::string{} : "live order count mismatch";
}

static_assert(QueueBookPolicy<HandLadder>);

}  // namespace bf
