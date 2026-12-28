#include "bookforge/domain/canonical.hpp"

namespace bf {
namespace {
void put_side(std::string& s, const std::vector<CanonicalLevel>& levels) {
    s += '[';
    for (std::size_t i = 0; i < levels.size(); ++i) {
        const auto& level = levels[i];
        s += i == 0 ? "{\"price\":\"" : ",{\"price\":\"";
        s += std::to_string(level.price.v) + "\",\"quantity\":\"" + std::to_string(level.quantity.v) + "\",\"orders\":[";
        for (std::size_t j = 0; j < level.orders.size(); ++j) {
            s += j == 0 ? "[\"" : ",[\"";
            s += std::to_string(level.orders[j].id.v) + "\",\"" + std::to_string(level.orders[j].remaining.v) + "\"]";
        }
        s += "]}";
    }
    s += ']';
}
}  // namespace

std::string to_json(const CanonicalBook& book) {
    std::string s = "{\"bids\":";
    put_side(s, book.bids);
    s += ",\"asks\":";
    put_side(s, book.asks);
    return s + "}";
}
CanonicalBook without_orders(CanonicalBook book) {
    for (auto* side : {&book.bids, &book.asks})
        for (auto& level : *side) level.orders.clear();
    return book;
}

}  // namespace bf
