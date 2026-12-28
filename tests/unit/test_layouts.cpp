// Every distinct layout type, compared with the reference after every event on hostile traces.
#include <set>

#include "bftest.hpp"
#include "bookforge/book/hand_ladder.hpp"
#include "bookforge/book/layout/book.hpp"
#include "bookforge/book/reference_book.hpp"
using namespace bf;
using namespace bf::layout;

namespace {
struct Rng {
    std::uint64_t s;
    std::uint32_t below(std::uint32_t n) {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<std::uint32_t>(((s >> 32U) * n) >> 32U);
    }
};

struct Regime {
    const char* name;
    BookConfig config;
    std::uint32_t price_window;  // prices are drawn from a window that jumps around the legal range
    std::uint32_t id_range;
    int events;
};
const Regime kRegimes[] = {
    {"tiny", {4, {-3}, {3}, {10}, {25}}, 7, 16, 3000},
    {"word_edges", {40, {0}, {129}, {1}, {200}}, 130, 200, 3000},
    {"deep_queues", {96, {50}, {52}, {0}, {300}}, 3, 300, 3000},
    {"wide", {48, {-200000}, {200000}, {1000}, {5000}}, 300, 4000, 3000},
    {"window_edges", {64, {0}, {9000}, {0}, {999}}, 9001, 1000, 3000},
    {"single_tick", {8, {7}, {7}, {5}, {30}}, 1, 25, 1000},
};

Event draw(Rng& rng, const Regime& r, std::uint64_t seq, std::int32_t& base) {
    const auto& c = r.config;
    if (rng.below(200) == 0) base = c.price_lo.v + static_cast<std::int32_t>(rng.below(c.price_span()));
    const auto id = [&] { return c.id_lo.v + rng.below(r.id_range + 2) - (c.id_lo.v > 0 ? 1 : 0); };  // sometimes illegal
    const auto price = [&] { return base + static_cast<std::int32_t>(rng.below(r.price_window)) - static_cast<std::int32_t>(r.price_window / 2); };
    const auto qty = [&] { return rng.below(40) == 0 ? (rng.below(2) ? 0U : 0xFFFFFFFFU) : 1 + rng.below(6); };
    const std::uint32_t roll = rng.below(1000);
    if (roll < 2) return make_simple(seq, EventKind::Clear);
    if (roll < 12) return make_simple(seq, EventKind::Heartbeat);
    if (roll < 480) return make_add(seq, id(), static_cast<Side>(rng.below(2)), price(), qty());
    if (roll < 680) return make_reduce(seq, id(), qty(), rng.below(2) ? ReduceReason::Cancel : ReduceReason::Execute);
    if (roll < 780) return make_delete(seq, id());
    const std::uint64_t old = id();
    return make_replace(seq, old, rng.below(5) == 0 ? old : id(), price(), qty());
}

[[maybe_unused]] CanonicalBook without_orders(CanonicalBook b) {
    for (auto* side : {&b.bids, &b.asks})
        for (auto& level : *side) level.orders.clear();
    return b;
}

template <class B>
void matches_reference(const char* name) {
    for (const auto& r : kRegimes) {
        B book(r.config);
        ReferenceBook ref(r.config);
        Rng rng{std::uint64_t{r.config.max_orders} * 977 + 5};
        std::int32_t base = r.config.price_lo.v + static_cast<std::int32_t>(r.config.price_span() / 2);
        std::set<OutcomeCode> seen;
        for (int i = 1; i <= r.events; ++i) {
            const Event e = draw(rng, r, static_cast<std::uint64_t>(i), base);
            const Outcome expected = ref.apply(e);
            const Outcome actual = book.apply(e);
            seen.insert(expected.code);
            bool same = actual == expected && book.live_orders() == ref.live_orders();
            for (const Side s : {Side::Bid, Side::Ask}) {
                LevelView a[5], b[5];
                const auto n = ref.depth(s, a);
                same = same && book.top(s) == ref.top(s) && book.depth(s, b) == n && std::equal(a, a + n, b);
                same = same && book.quantity_at(s, e.price) == ref.quantity_at(s, e.price);
            }
            same = same && book.contains(e.order_id) == ref.contains(e.order_id) && book.order(e.order_id) == ref.order(e.order_id);
            const std::string invariant = book.validate();
            if constexpr (QueueBookPolicy<B>) {
                if constexpr (requires { book.queue_ahead(e.order_id); }) same = same && book.queue_ahead(e.order_id) == ref.queue_ahead(e.order_id);
                same = same && book.export_canonical() == ref.export_canonical();
            } else {
                same = same && book.export_canonical() == without_orders(ref.export_canonical());
            }
            ++bftest::checks();
            if (!same || !invariant.empty()) {
                bftest::report(__FILE__, __LINE__, std::string(name) + " diverges in " + r.name + " at event " + std::to_string(i) + " kind " +
                                                       std::to_string(static_cast<int>(e.kind)) + " " + invariant);
                return;
            }
        }
        CHECK(seen.size() >= 7);  // the trace must actually exercise the rejections
    }
}

template <class Ids, class Prices, class Queue>
void both_records(const char* name) {
    matches_reference<Book<Ids, Prices, Queue, JoinedRecords>>(name);
    matches_reference<Book<Ids, Prices, Queue, SplitRecords>>(name);
}
template <class Ids, class Queue>
void all_prices(const char* name) {
    both_records<Ids, DenseScan, Queue>(name);
    both_records<Ids, SortedPrices, Queue>(name);
    both_records<Ids, BitmapScan, Queue>(name);
    both_records<Ids, BitmapTree, Queue>(name);
    both_records<Ids, CentredScan, Queue>(name);
    both_records<Ids, CentredTree, Queue>(name);
}
}  // namespace

// Each (id policy, queue policy) pair is its own binary, so the matrix builds and runs in parallel.
#if !defined(BF_IDS) || !defined(BF_QUEUE)
#error "BF_IDS and BF_QUEUE select the shard"
#endif
#define BF_STR2(x) #x
#define BF_STR(x) BF_STR2(x)
TEST(layouts_match_reference) { all_prices<BF_IDS, BF_QUEUE>(BF_STR(BF_IDS) "/" BF_STR(BF_QUEUE)); }
TEST(hand_ladder_matches_reference) { matches_reference<HandLadder>("hand_ladder"); }

using Any = Book<BF_IDS, CentredTree, BF_QUEUE, SplitRecords>;
TEST(stale_handles_do_not_resolve_after_slot_reuse) {
    Any b({2, {0}, {10}, {1}, {9}});
    b.apply(make_add(1, 1, Side::Bid, 5, 5));
    const auto first = b.handle({1});
    REQUIRE(first.has_value());
    CHECK(b.resolve(*first) == OrderId{1});
    b.apply(make_delete(2, 1));
    b.apply(make_add(3, 2, Side::Bid, 5, 5));
    const auto second = b.handle({2});
    REQUIRE(second.has_value());
    CHECK_EQ(second->slot, first->slot);
    CHECK(!b.resolve(*first).has_value());
    b.reset();
    CHECK(!b.resolve(OrderHandle{first->slot, first->generation + 1}).has_value());
}
TEST(exhausted_generations_retire_slots_and_fail_closed) {
    BookConfig c{1, {0}, {10}, {1}, {9}};
    c.generation_limit = 2;
    Any b(c);
    for (std::uint64_t i = 0; i < 2; ++i) {
        CHECK(b.apply(make_add(1, 1, Side::Bid, 5, 5)).code == OutcomeCode::Applied);
        CHECK(b.apply(make_delete(2, 1)).code == OutcomeCode::Applied);
    }
    CHECK(b.apply(make_add(3, 1, Side::Bid, 5, 5)).code == OutcomeCode::Applied);
    const auto before = b.export_canonical();
    CHECK(b.apply(make_replace(4, 1, 2, 6, 5)).code == OutcomeCode::CapacityExhausted);  // must stay atomic
    CHECK(b.export_canonical() == before);
    CHECK(b.apply(make_delete(5, 1)).code == OutcomeCode::Applied);
    CHECK(b.apply(make_add(6, 1, Side::Bid, 5, 5)).code == OutcomeCode::CapacityExhausted);
    CHECK_EQ(b.retired_slots(), 1U);
    CHECK_EQ(b.validate(), std::string());
}
TEST(moving_touch_recentres_the_window) {
    Any b({64, {0}, {1000000}, {1}, {1000000}});
    for (std::uint64_t i = 1; i <= 50000; ++i) {
        b.apply(make_add(i, i, Side::Bid, static_cast<std::int32_t>(i * 20), 1));
        if (i > 32) b.apply(make_delete(i, i - 32));
    }
    CHECK(b.recentres() > 100);
    const auto top = b.top(Side::Bid);
    REQUIRE(top.has_value());
    CHECK_EQ(top->price.v, 1000000);
    CHECK_EQ(b.validate(), std::string());
}
BFTEST_MAIN()
