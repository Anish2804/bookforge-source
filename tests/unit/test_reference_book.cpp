#include "bftest.hpp"
#include "bookforge/book/reference_book.hpp"
using namespace bf;
using enum OutcomeCode;

static const BookConfig kConfig{4, {1}, {1000}, {1}, {100}};

TEST(hand_checkable_book) {
    ReferenceBook b(kConfig);
    CHECK(!b.top(Side::Bid).has_value());
    b.apply(make_add(1, 1, Side::Bid, 100, 70));
    b.apply(make_add(2, 2, Side::Bid, 100, 40));
    b.apply(make_reduce(3, 1, 30, ReduceReason::Execute));
    b.apply(make_reduce(4, 2, 10, ReduceReason::Cancel));
    CHECK_EQ(b.quantity_at(Side::Bid, {100}).v, 70U);
    CHECK_EQ(b.queue_ahead({2})->quantity_ahead.v, 40U);
    CHECK(b.apply(make_delete(5, 1)).code == Applied);
    CHECK_EQ(b.quantity_at(Side::Bid, {100}).v, 30U);
    CHECK_EQ(b.queue_ahead({2})->orders_ahead, 0U);
    CHECK_EQ(to_json(b.export_canonical()),
             std::string(R"({"bids":[{"price":"100","quantity":"30","orders":[["2","30"]]}],"asks":[]})"));
    CHECK_EQ(b.validate(), std::string());
}
TEST(rejections_do_not_mutate) {
    ReferenceBook b(kConfig);
    for (std::uint64_t id = 1; id <= 4; ++id) b.apply(make_add(id, id, Side::Ask, 10, 5));
    const auto before = b.export_canonical();
    const auto rejected = [&](const Event& e, OutcomeCode code) {
        CHECK(b.apply(e) == (Outcome{code, 0}));
        CHECK(b.export_canonical() == before);
    };
    rejected(make_add(9, 1, Side::Bid, 10, 5), DuplicateOrderId);
    rejected(make_add(9, 5, Side::Bid, 10, 5), CapacityExhausted);
    rejected(make_add(9, 5, Side::Bid, 10, 0), ZeroQuantity);
    rejected(make_add(9, 5, Side::Bid, 0, 5), PriceOutOfRange);
    rejected(make_add(9, 5, Side::Bid, 1001, 5), PriceOutOfRange);
    rejected(make_add(9, 101, Side::Bid, 10, 5), IdOutOfRange);
    rejected(make_reduce(9, 1, 6, ReduceReason::Execute), OverReduction);
    rejected(make_reduce(9, 7, 1, ReduceReason::Execute), UnknownOrderId);
    rejected(make_delete(9, 7), UnknownOrderId);
    rejected(make_replace(9, 1, 2, 10, 5), DuplicateOrderId);
    rejected(make_replace(9, 1, 5, 0, 5), PriceOutOfRange);
    rejected(make_replace(9, 1, 5, 10, 0), ZeroQuantity);
    rejected(make_replace(9, 7, 5, 10, 5), UnknownOrderId);
    CHECK(b.apply(make_simple(9, EventKind::Heartbeat)).code == NoBookChange);
}
TEST(replace_loses_priority_and_works_at_capacity) {
    ReferenceBook b(kConfig);
    for (std::uint64_t id = 1; id <= 4; ++id) b.apply(make_add(id, id, Side::Ask, 10, 5));
    CHECK(b.apply(make_replace(5, 1, 1, 10, 9)).code == Applied);
    CHECK_EQ(b.queue_ahead({1})->orders_ahead, 3U);
    CHECK(b.apply(make_replace(6, 2, 8, 9, 5)) == (Outcome{Applied, kLevelCreated | kBestChanged}));
    CHECK_EQ(b.top(Side::Ask)->price.v, 9);
    CHECK(!b.contains({2}));
}
TEST(change_flags) {
    ReferenceBook b(kConfig);
    CHECK_EQ(int{b.apply(make_add(1, 1, Side::Bid, 10, 5)).changed}, kLevelCreated | kBestChanged);
    CHECK_EQ(int{b.apply(make_add(2, 2, Side::Bid, 9, 5)).changed}, int{kLevelCreated});
    CHECK_EQ(int{b.apply(make_add(3, 3, Side::Bid, 10, 5)).changed}, 0);
    CHECK_EQ(int{b.apply(make_delete(4, 1)).changed}, int{kOrderRemoved});
    CHECK_EQ(int{b.apply(make_reduce(5, 3, 5, ReduceReason::Execute)).changed}, kOrderRemoved | kLevelRemoved | kBestChanged);
    CHECK_EQ(int{b.apply(make_replace(6, 2, 4, 9, 1)).changed}, kLevelCreated | kLevelRemoved);
    CHECK_EQ(int{b.apply(make_simple(7, EventKind::Clear)).changed}, kOrderRemoved | kLevelRemoved | kBestChanged);
    CHECK_EQ(b.live_orders(), 0U);
}
TEST(id_span_saturates_instead_of_wrapping) {
    CHECK_EQ((BookConfig{1, {0}, {1}, {5}, {9}}.id_span()), std::uint64_t{5});
    CHECK_EQ((BookConfig{1, {0}, {1}, {0}, {~std::uint64_t{0}}}.id_span()), ~std::uint64_t{0});
}
TEST(queries_on_missing_things_say_so) {
    ReferenceBook b(kConfig);
    CHECK(!b.front(Side::Bid).has_value());
    CHECK(!b.order({1}).has_value());
    CHECK(!b.queue_ahead({1}).has_value());
    CHECK_EQ(b.quantity_at(Side::Ask, {10}).v, 0U);
    CHECK_EQ(int{b.apply(make_simple(1, EventKind::Clear)).changed}, 0);
    const auto empty = b.bytes_used();
    b.apply(make_add(1, 2, Side::Ask, 10, 5));
    b.apply(make_add(2, 1, Side::Ask, 10, 7));
    CHECK(b.front(Side::Ask) == OrderId{2});
    CHECK(b.bytes_used() > empty);
    CHECK_EQ(b.order({1})->remaining.v, 7U);
}
TEST(impossible_configurations_are_named) {
    CHECK(kConfig.problem() == nullptr);
    const auto rejected = [](auto change) {
        BookConfig c = kConfig;
        change(c);
        return c.problem() != nullptr;
    };
    CHECK(rejected([](BookConfig& c) { c.max_orders = 0; }));
    CHECK(rejected([](BookConfig& c) { c.max_orders = 1U << 31U; }));
    CHECK(rejected([](BookConfig& c) { c.price_hi = {0}; }));
    CHECK(rejected([](BookConfig& c) { c.price_lo = {-2'000'000'000}, c.price_hi = {2'000'000'000}; }));
    CHECK(rejected([](BookConfig& c) { c.id_hi = {0}; }));
    CHECK(rejected([](BookConfig& c) { c.generation_limit = 0; }));
}
BFTEST_MAIN()
