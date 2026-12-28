#include "bookforge/replay/timeline_json.hpp"

#include <algorithm>
#include <ostream>

namespace bf::replay {
namespace {
std::string name(const wire::Session& s) { return {s.begin(), std::ranges::find(s, '\0')}; }
}  // namespace

void write_state(std::ostream& out, const Timeline& t, bool books) {
    out << "{\"position\":" << t.position() << ",\"at_ns\":" << t.now_ns() << ",\"partitions\":[";
    for (std::size_t i = 0; i < t.partitions(); ++i) {
        const auto& p = t.partition(i);
        const auto& v = p.view();
        const auto gap = p.gap();
        out << (i == 0 ? "" : ",") << "{\"session\":\"" << name(v.session) << "\",\"state\":\"" << to_string(v.state) << "\",\"cause\":\"" << to_string(v.cause)
                  << "\",\"generation\":" << v.generation << ",\"next\":" << v.next << ",\"missing\":" << gap.count << ",\"instruments\":[";
        for (std::size_t k = 0; k < v.status.size(); ++k) {
            const auto bid = p.book(k).top(Side::Bid).value_or(LevelView{});
            const auto ask = p.book(k).top(Side::Ask).value_or(LevelView{});
            out << (k == 0 ? "" : ",") << "{\"top\":[" << bid.price.v << ',' << bid.quantity.v << ',' << ask.price.v << ',' << ask.quantity.v << "],\"orders\":" << p.book(k).live_orders();
            if (books) out << ",\"book\":" << to_json(p.book(k).export_canonical());
            out << '}';
        }
        out << "]}";
    }
    out << "]}\n";
}

void write_transitions(std::ostream& out, const Timeline& t) {
    for (std::size_t i = 0; i < t.partitions(); ++i)
        for (const auto& c : t.partition(i).transitions)
            out << "{\"position\":" << t.position() << ",\"at_ns\":" << c.at_ns << ",\"partition\":" << i << ",\"from\":\"" << to_string(c.from) << "\",\"to\":\"" << to_string(c.to)
                      << "\",\"cause\":\"" << to_string(c.cause) << "\",\"next\":" << c.next << "}\n";
}

}  // namespace bf::replay
