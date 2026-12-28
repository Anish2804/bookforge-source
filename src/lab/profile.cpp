#include "bookforge/lab/profile.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <ostream>
#include <unordered_map>

#include "bookforge/book/reference_book.hpp"

namespace bf::lab {
namespace {
std::uint64_t rank(std::vector<std::uint64_t>& v, unsigned percent) {
    if (v.empty()) return 0;
    const std::size_t i = (v.size() * percent + 99) / 100;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(std::max<std::size_t>(i, 1) - 1), v.end());
    return v[std::max<std::size_t>(i, 1) - 1];
}
std::string number(double v, int digits) {
    std::array<char, 64> text{};
    return {text.data(), static_cast<std::size_t>(std::snprintf(text.data(), text.size(), "%.*f", digits, v))};
}
void put(std::ostream& out, const char* name, std::vector<std::uint64_t> v) {
    double mean = 0;
    for (const auto x : v) mean += static_cast<double>(x);
    out << '"' << name << "\":{\"n\":" << v.size() << ",\"mean\":" << number(v.empty() ? 0.0 : mean / static_cast<double>(v.size()), 3);
    for (const unsigned p : {50U, 90U, 99U}) out << ",\"p" << p << "\":" << rank(v, p);
    out << ",\"max\":" << rank(v, 100) << "},";
}
}  // namespace

void write_profile(std::ostream& out, const EventFile& file) {
    ReferenceBook book(file.config);
    std::vector<std::uint64_t> live, distance, gaps, lifetime, next_gap, queue_depth;
    std::unordered_map<std::uint64_t, std::uint64_t> born;
    std::uint64_t counts[10] = {}, full_reductions = 0, levels_created = 0, levels_removed = 0, best_changes = 0, best_removed = 0, rejected = 0;
    std::uint64_t lowest_id = ~0ULL, highest_id = 0, last_ns = 0;
    std::size_t levels[2] = {0, 0};
    std::vector<LevelView> two(2);

    for (std::size_t i = 0; i < file.events.size(); ++i) {
        const auto& e = file.events[i];
        const bool measured = i >= file.prefill;
        const auto existing = e.kind == EventKind::Add ? std::nullopt : book.order(e.order_id);
        const Side side = existing ? existing->side : e.side;
        const auto best = book.top(side);
        const std::int32_t price = existing ? existing->price.v : e.price.v;
        if (measured && best) {  // measured before the event is applied
            distance.push_back(static_cast<std::uint64_t>(std::abs(std::int64_t{price} - best->price.v)));
            if (existing) {
                const auto n = book.depth(side, two);
                if (n == 2 && price == two[0].price.v && two[0].orders == 1) next_gap.push_back(static_cast<std::uint64_t>(std::abs(std::int64_t{two[0].price.v} - two[1].price.v)));
            }
        }
        const auto result = book.apply(e);
        const bool ok = result.code == OutcomeCode::Applied;
        if (ok && (result.changed & kLevelCreated)) ++levels[index_of(side)];
        if (ok && (result.changed & kLevelRemoved)) --levels[index_of(side)];
        if (ok && (e.kind == EventKind::Add || e.kind == EventKind::Replace)) {
            const std::uint64_t id = e.kind == EventKind::Add ? e.order_id.v : e.new_order_id.v;
            lowest_id = std::min(lowest_id, id);
            highest_id = std::max(highest_id, id);
            born[id] = i;
        }
        const bool left = ok && ((result.changed & kOrderRemoved) || e.kind == EventKind::Replace);
        if (left) {
            if (measured) lifetime.push_back(i - born[e.order_id.v]);
            born.erase(e.order_id.v);
        }
        if (!measured) {
            last_ns = e.exchange_ns.v;
            continue;
        }
        gaps.push_back(e.exchange_ns.v - last_ns);
        last_ns = e.exchange_ns.v;
        ++counts[static_cast<std::size_t>(e.kind)];
        rejected += ok ? 0 : 1;
        full_reductions += e.kind == EventKind::Reduce && (result.changed & kOrderRemoved) != 0;
        levels_created += (result.changed & kLevelCreated) != 0;
        levels_removed += (result.changed & kLevelRemoved) != 0;
        best_changes += (result.changed & kBestChanged) != 0;
        best_removed += (result.changed & kLevelRemoved) != 0 && (result.changed & kBestChanged) != 0;
        live.push_back(book.live_orders());
        queue_depth.push_back(book.live_orders() / std::max<std::size_t>(1, levels[0] + levels[1]));
    }
    const double n = static_cast<double>(std::max<std::size_t>(1, live.size()));
    const std::uint64_t observed_span = highest_id - lowest_id + 1;
    out << "{\"events\":" << live.size() << ",\"max_orders\":" << file.config.max_orders << ",\"price_span\":" << file.config.price_span() << ",\"id_span\":" << file.config.id_span()
        << ",\"levels_at_end\":" << levels[0] + levels[1] << ",\"ids_observed_span\":" << observed_span << ",\"incomplete_lifetimes\":" << born.size() << ",\"rejected\":" << rejected << ',';
    put(out, "live_orders", live);
    put(out, "distance_from_best", distance);
    put(out, "gap_to_second_level_when_best_empties", next_gap);
    put(out, "interarrival_ns", gaps);
    put(out, "lifetime_events", lifetime);
    put(out, "orders_per_level", queue_depth);
    const auto put_share = [&](const char* name, std::uint64_t c, const char* after) { out << '"' << name << "\":" << number(static_cast<double>(c) / n, 5) << after; };
    out << "\"mix\":{";
    put_share("add", counts[1], ",");
    put_share("reduce_partial", counts[2] - full_reductions, ",");
    put_share("reduce_full", full_reductions, ",");
    put_share("delete", counts[3], ",");
    put_share("replace", counts[4], "},");
    put_share("levels_created", levels_created, ",");
    put_share("levels_removed", levels_removed, ",");
    put_share("best_changes", best_changes, ",");
    put_share("best_removed", best_removed, "}\n");
}

}  // namespace bf::lab
