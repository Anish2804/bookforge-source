#include "bookforge/domain/event.hpp"

namespace bf {

const char* validate_shape(const Event& e) noexcept {
    bool order = false, new_order = false, price = false, quantity = false, reason = false, status = false;
    switch (e.kind) {
        case EventKind::Add: order = price = quantity = true; break;
        case EventKind::Reduce: order = quantity = reason = true; break;
        case EventKind::Delete: order = true; break;
        case EventKind::Replace: order = new_order = price = quantity = true; break;
        case EventKind::Trade: price = quantity = true; break;
        case EventKind::Status: status = true; break;
        case EventKind::Clear:
        case EventKind::Heartbeat:
        case EventKind::SessionChange: break;
        default: return "unknown event kind";
    }
    if (static_cast<unsigned>(e.side) > 1) return "invalid side";
    if (e.kind != EventKind::Add && e.side != Side{}) return "side is only valid on add";
    if (static_cast<unsigned>(e.reason) > 2) return "invalid reduce reason";
    if (reason != (e.reason != ReduceReason::None)) return "reduce reason presence mismatch";
    if (static_cast<unsigned>(e.status) > 4) return "invalid trading status";
    if (status != (e.status != TradingStatus::None)) return "trading status presence mismatch";
    if (!order && e.order_id.v != 0) return "unexpected order_id";
    if (!new_order && e.new_order_id.v != 0) return "unexpected new_order_id";
    if (!price && e.price.v != 0) return "unexpected price";
    // A zero quantity on a quantity-carrying kind is a semantic rejection made by the book.
    if (!quantity && e.quantity.v != 0) return "unexpected quantity";
    return nullptr;
}

}  // namespace bf
