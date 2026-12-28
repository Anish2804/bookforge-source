// Canonical, representation-free book state. Comparison is on full fields, never on a hash.
#pragma once
#include <string>
#include <vector>

#include "bookforge/domain/types.hpp"

namespace bf {

struct CanonicalOrder {
    OrderId id;
    Quantity remaining;
    friend bool operator==(const CanonicalOrder&, const CanonicalOrder&) = default;
};
struct CanonicalLevel {
    PriceTicks price;
    TotalQuantity quantity;
    std::vector<CanonicalOrder> orders;  // FIFO, first to execute first
    friend bool operator==(const CanonicalLevel&, const CanonicalLevel&) = default;
};
struct CanonicalBook {
    std::vector<CanonicalLevel> bids;  // highest price first
    std::vector<CanonicalLevel> asks;  // lowest price first
    friend bool operator==(const CanonicalBook&, const CanonicalBook&) = default;
};

// What an aggregate-only book can be compared with.
CanonicalBook without_orders(CanonicalBook book);

// Byte-stable JSON shared with the Python oracle. Integers are decimal strings.
std::string to_json(const CanonicalBook& book);

}  // namespace bf
