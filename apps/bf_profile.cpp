// bf_profile: workload statistics that drive layout design, measured against the reference book.
//   bf_profile TRACE.bfev
#include <algorithm>
#include <cstdio>
#include <unordered_map>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/event_file.hpp"

namespace {
std::uint64_t rank(std::vector<std::uint64_t>& v, unsigned percent) {
    if (v.empty()) return 0;
    const std::size_t i = (v.size() * percent + 99) / 100;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(std::max<std::size_t>(i, 1) - 1), v.end());
    return v[std::max<std::size_t>(i, 1) - 1];
}
void put(const char* name, std::vector<std::uint64_t> v) {
    double mean = 0;
    for (const auto x : v) mean += static_cast<double>(x);
    std::printf("\"%s\":{\"n\":%zu,\"mean\":%.3f", name, v.size(), v.empty() ? 0.0 : mean / static_cast<double>(v.size()));
    for (const unsigned p : {50U, 90U, 99U}) std::printf(",\"p%u\":%llu", p, static_cast<unsigned long long>(rank(v, p)));
    std::printf(",\"max\":%llu},", static_cast<unsigned long long>(rank(v, 100)));
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::fputs("usage: bf_profile TRACE.bfev\n", stderr), 2;
    const auto file = bf::read_event_file(argv[1]);
    if (!file) return std::fprintf(stderr, "bf_profile: %s\n", file.error().detail.c_str()), 2;

    bf::ReferenceBook book(file->config);
    std::vector<std::uint64_t> live, distance, gaps, lifetime, next_gap, queue_depth;
    std::unordered_map<std::uint64_t, std::uint64_t> born;
    std::uint64_t counts[10] = {}, full_reductions = 0, levels_created = 0, levels_removed = 0, best_changes = 0, best_removed = 0, rejected = 0;
    std::uint64_t lowest_id = ~0ULL, highest_id = 0, last_ns = 0;
    std::size_t levels[2] = {0, 0};
    std::vector<bf::LevelView> two(2);

    for (std::size_t i = 0; i < file->events.size(); ++i) {
        const auto& e = file->events[i];
        const bool measured = i >= file->prefill;
        const auto existing = e.kind == bf::EventKind::Add ? std::nullopt : book.order(e.order_id);
        const bf::Side side = existing ? existing->side : e.side;
        const auto best = book.top(side);
        const std::int32_t price = existing ? existing->price.v : e.price.v;
        if (measured && best) {  // measured before the event is applied
            distance.push_back(static_cast<std::uint64_t>(std::abs(std::int64_t{price} - best->price.v)));
            if (existing) {
                const auto n = book.depth(side, two);
                if (n == 2 && price == two[0].price.v && two[0].orders == 1) next_gap.push_back(static_cast<std::uint64_t>(std::abs(std::int64_t{two[0].price.v} - two[1].price.v)));
            }
        }
        const auto out = book.apply(e);
        const bool ok = out.code == bf::OutcomeCode::Applied;
        if (ok && (out.changed & bf::kLevelCreated)) ++levels[bf::index_of(side)];
        if (ok && (out.changed & bf::kLevelRemoved)) --levels[bf::index_of(side)];
        if (ok && (e.kind == bf::EventKind::Add || e.kind == bf::EventKind::Replace)) {
            const std::uint64_t id = e.kind == bf::EventKind::Add ? e.order_id.v : e.new_order_id.v;
            lowest_id = std::min(lowest_id, id);
            highest_id = std::max(highest_id, id);
            born[id] = i;
        }
        const bool left = ok && ((out.changed & bf::kOrderRemoved) || e.kind == bf::EventKind::Replace);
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
        full_reductions += e.kind == bf::EventKind::Reduce && (out.changed & bf::kOrderRemoved) != 0;
        levels_created += (out.changed & bf::kLevelCreated) != 0;
        levels_removed += (out.changed & bf::kLevelRemoved) != 0;
        best_changes += (out.changed & bf::kBestChanged) != 0;
        best_removed += (out.changed & bf::kLevelRemoved) != 0 && (out.changed & bf::kBestChanged) != 0;
        live.push_back(book.live_orders());
        queue_depth.push_back(book.live_orders() / std::max<std::size_t>(1, levels[0] + levels[1]));
    }
    const double n = static_cast<double>(std::max<std::size_t>(1, live.size()));
    const auto share = [n](std::uint64_t c) { return static_cast<double>(c) / n; };
    std::printf("{\"events\":%zu,\"max_orders\":%u,\"price_span\":%u,\"id_span\":%llu,", live.size(), file->config.max_orders, file->config.price_span(),
                static_cast<unsigned long long>(file->config.id_span()));
    const std::uint64_t observed_span = highest_id - lowest_id + 1;
    std::printf("\"levels_at_end\":%zu,\"ids_observed_span\":%llu,\"incomplete_lifetimes\":%zu,\"rejected\":%llu,", levels[0] + levels[1],
                static_cast<unsigned long long>(observed_span), born.size(), static_cast<unsigned long long>(rejected));
    put("live_orders", live);
    put("distance_from_best", distance);
    put("gap_to_second_level_when_best_empties", next_gap);
    put("interarrival_ns", gaps);
    put("lifetime_events", lifetime);
    put("orders_per_level", queue_depth);
    std::printf("\"mix\":{\"add\":%.5f,\"reduce_partial\":%.5f,\"reduce_full\":%.5f,\"delete\":%.5f,\"replace\":%.5f},", share(counts[1]),
                share(counts[2] - full_reductions), share(full_reductions), share(counts[3]), share(counts[4]));
    std::printf("\"levels_created\":%.5f,\"levels_removed\":%.5f,\"best_changes\":%.5f,\"best_removed\":%.5f}\n", share(levels_created), share(levels_removed),
                share(best_changes), share(best_removed));
    return 0;
}
