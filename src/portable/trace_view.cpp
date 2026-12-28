#include "bookforge/portable/trace_view.hpp"

#include <algorithm>
#include <ostream>

namespace bf::portable {
namespace {
const char* side_name(Side s) { return s == Side::Bid ? "bid" : "ask"; }
}  // namespace

// Ids are strings: they use all 64 bits, which a JavaScript number cannot hold.
void write_event(std::ostream& out, const Event& e) {
    out << "{\"seq\":" << e.seq.v << ",\"at_ns\":" << e.exchange_ns.v;
    switch (e.kind) {
        case EventKind::Add:
            out << ",\"kind\":\"add\",\"id\":\"" << e.order_id.v << "\",\"side\":\"" << side_name(e.side) << "\",\"price\":" << e.price.v << ",\"quantity\":" << e.quantity.v;
            break;
        case EventKind::Reduce:
            out << ",\"kind\":\"" << (e.reason == ReduceReason::Execute ? "execute" : "cancel") << "\",\"id\":\"" << e.order_id.v << "\",\"quantity\":" << e.quantity.v;
            break;
        case EventKind::Delete: out << ",\"kind\":\"delete\",\"id\":\"" << e.order_id.v << '"'; break;
        case EventKind::Replace:
            out << ",\"kind\":\"replace\",\"id\":\"" << e.order_id.v << "\",\"new_id\":\"" << e.new_order_id.v << "\",\"price\":" << e.price.v << ",\"quantity\":" << e.quantity.v;
            break;
        case EventKind::Trade: out << ",\"kind\":\"trade\",\"price\":" << e.price.v << ",\"quantity\":" << e.quantity.v; break;
        case EventKind::Clear: out << ",\"kind\":\"clear\""; break;
        case EventKind::Status: out << ",\"kind\":\"status\""; break;
        default: out << ",\"kind\":\"control\""; break;
    }
    out << '}';
}

void TraceView::go(std::size_t at) {
    if (at < at_) {
        book_ = ReferenceBook(file_.config);
        at_ = 0;
        executions_.clear();
        last_ = {};
    }
    for (; at_ < at; ++at_) {
        const Event& e = file_.events[at_];
        const auto resting = e.kind == EventKind::Reduce && e.reason == ReduceReason::Execute ? book_.order(e.order_id) : std::nullopt;
        last_ = book_.apply(e);
        if (resting && last_.code == OutcomeCode::Applied) executions_.push_back({e.seq.v, resting->price.v, e.quantity.v, resting->side});
    }
}

void TraceView::write_book(std::ostream& out, std::size_t at, std::size_t depth, std::size_t tape) {
    go(at);
    out << "{\"at\":" << at_ << ",\"events\":" << file_.events.size() << ",\"prefill\":" << file_.prefill << ",\"live_orders\":" << book_.live_orders();
    if (at_ != 0) {
        out << ",\"event\":";
        write_event(out, file_.events[at_ - 1]);
        out << ",\"outcome\":\"" << kOutcomeNames[static_cast<std::size_t>(last_.code)] << "\",\"changed\":" << static_cast<int>(last_.changed);
    }
    const auto book = book_.export_canonical();
    for (const Side s : {Side::Bid, Side::Ask}) {
        const auto& levels = s == Side::Bid ? book.bids : book.asks;
        out << ",\"" << side_name(s) << "_levels\":" << levels.size() << ",\"" << side_name(s) << "s\":[";
        for (std::size_t i = 0; i < std::min(depth, levels.size()); ++i) {
            out << (i == 0 ? "" : ",") << "{\"price\":" << levels[i].price.v << ",\"total\":" << levels[i].quantity.v << ",\"orders\":[";
            const char* sep = "";
            for (const auto& o : levels[i].orders) {
                const auto detail = book_.order(o.id);
                out << sep << "[\"" << o.id.v << "\"," << o.remaining.v << ',' << (detail ? detail->added_seq.v : 0) << ']';
                sep = ",";
            }
            out << "]}";
        }
        out << ']';
    }
    out << ",\"executions\":" << executions_.size() << ",\"tape\":[";
    for (std::size_t i = 0; i < std::min(tape, executions_.size()); ++i) {
        const auto& x = executions_[executions_.size() - 1 - i];
        out << (i == 0 ? "" : ",") << '[' << x.seq << ',' << x.price << ',' << x.quantity << ",\"" << side_name(x.side) << "\"]";
    }
    out << "]}";
}

void TraceView::write_heatmap(std::ostream& out, std::size_t from, std::size_t to, std::size_t columns, std::size_t depth) {
    const std::size_t here = at_;
    std::vector<LevelView> levels(depth);
    out << "{\"columns\":[";
    for (std::size_t c = 0; c < columns; ++c) {
        go(columns == 1 ? to : from + static_cast<std::size_t>(std::uint64_t{to - from} * c / (columns - 1)));
        out << (c == 0 ? "" : ",") << "{\"at\":" << at_;
        for (const Side s : {Side::Bid, Side::Ask}) {
            out << ",\"" << side_name(s) << "s\":[";
            const std::size_t n = book_.depth(s, levels);
            for (std::size_t i = 0; i < n; ++i) out << (i == 0 ? "" : ",") << '[' << levels[i].price.v << ',' << levels[i].quantity.v << ']';
            out << ']';
        }
        out << '}';
    }
    out << "]}";
    go(here);
}

void TraceView::write_events(std::ostream& out, std::size_t from, std::size_t count) const {
    out << "{\"total\":" << file_.events.size() << ",\"prefill\":" << file_.prefill << ",\"items\":[";
    for (std::size_t i = from; i < file_.events.size() && i - from < count; ++i) {
        if (i != from) out << ',';
        write_event(out, file_.events[i]);
    }
    out << "]}";
}

}  // namespace bf::portable
