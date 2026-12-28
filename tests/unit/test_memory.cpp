#include <array>
#include <sstream>
#include <stdexcept>

#include "bftest.hpp"
#include "bookforge/book/layout/book.hpp"
#include "bookforge/portable/memory.hpp"
#include "bookforge/portable/trace_view.hpp"

using namespace bf;

namespace {

using Joined = layout::Book<layout::DirectIds, layout::DenseScan, layout::LinkedQueue, layout::JoinedRecords>;

constexpr BookConfig kConfig{8, {1}, {100}, {1}, {64}};

Event event(EventKind kind, std::uint64_t seq, std::uint64_t id) {
    Event e{};
    e.kind = kind;
    e.seq = {seq};
    e.order_id = {id};
    return e;
}
Event add(std::uint64_t seq, std::uint64_t id, Side side, std::int32_t price, std::uint32_t quantity) {
    Event e = event(EventKind::Add, seq, id);
    e.side = side;
    e.price = {price};
    e.quantity = {quantity};
    return e;
}
Event execute(std::uint64_t seq, std::uint64_t id, std::uint32_t quantity) {
    Event e = event(EventKind::Reduce, seq, id);
    e.reason = ReduceReason::Execute;
    e.quantity = {quantity};
    return e;
}

portable::MemoryUpdate observe(Joined& book, const Event& e) {
    portable::MemoryObserver o(book.arena().bytes());
    book.regions([&](const char* name, const auto* first, std::uint64_t count, const char* fields) { o.region(name, first, sizeof *first, count, fields); });
    book.lookups(e, [&](const char* role, const auto* element) { o.lookup(role, element); });
    return o.finish(book.apply(e));
}

const portable::MemoryUpdate::Touch* change(const portable::MemoryUpdate& u, const std::string& region, const std::string& field) {
    for (const auto& c : u.changes)
        if (u.regions[c.region].name == region && c.role == field) return &c;
    return nullptr;
}

}  // namespace

TEST(partial_execution_changes_one_order_and_one_total) {
    Joined book(kConfig);
    book.apply(add(1, 7, Side::Bid, 50, 70));
    const auto u = observe(book, execute(2, 7, 30));
    CHECK(u.outcome.code == OutcomeCode::Applied);
    CHECK_EQ(u.changed_fields, 2U);
    const auto* total = change(u, "bid levels", "total");
    CHECK(total != nullptr);
    if (total != nullptr) {
        CHECK_EQ(total->before, 70U);
        CHECK_EQ(total->after, 40U);
        CHECK_EQ(total->index, 49U);  // price 50 on a ladder that starts at 1
    }
}

TEST(rejected_event_changes_no_byte) {
    Joined book(kConfig);
    book.apply(add(1, 7, Side::Bid, 50, 70));
    for (const Event& e : {execute(2, 7, 71), execute(3, 9, 1), add(4, 7, Side::Ask, 60, 5)}) {
        const auto u = observe(book, e);
        CHECK(u.outcome.code != OutcomeCode::Applied);
        CHECK_EQ(u.changed_fields, 0U);
        CHECK_EQ(u.changed_lines, 0U);
        CHECK(!u.lookups.empty());  // finding out still reads memory
    }
}

TEST(second_order_links_behind_the_first) {
    Joined book(kConfig);
    book.apply(add(1, 7, Side::Ask, 60, 10));
    const auto u = observe(book, add(2, 8, Side::Ask, 60, 5));
    const auto* total = change(u, "ask levels", "total");
    const auto* orders = change(u, "ask levels", "orders");
    CHECK(total != nullptr && total->before == 10 && total->after == 15);
    CHECK(orders != nullptr && orders->before == 1 && orders->after == 2);
    CHECK(change(u, "ask levels", "head") == nullptr);
    CHECK(change(u, "ask levels", "tail") != nullptr);
    CHECK(change(u, "bid levels", "total") == nullptr);
}

TEST(observer_refuses_a_wrong_description) {
    alignas(64) std::array<std::byte, 128> storage{};
    const auto refused = [](auto&& f) {
        try {
            f();
        } catch (const std::logic_error&) {
            return true;
        }
        return false;
    };
    CHECK(refused([&] { portable::MemoryObserver(storage).region("too long", storage.data(), 8, 17, "x:8"); }));
    CHECK(refused([&] { portable::MemoryObserver(storage).region("fields missing", storage.data(), 8, 1, "x:4"); }));
    CHECK(refused([&] {
        portable::MemoryObserver o(storage);
        o.region("first half", storage.data(), 8, 8, "x:8");
        storage[100] = std::byte{1};
        (void)o.finish({});
    }));
}

TEST(trace_view_moves_both_ways) {
    EventFile file;
    file.config = kConfig;
    file.events = {add(1, 7, Side::Bid, 50, 70), add(2, 8, Side::Bid, 50, 40), execute(3, 7, 30), execute(4, 7, 40)};
    portable::TraceView view("t", file);
    const auto at = [&](std::size_t n) {
        std::ostringstream out;
        view.write_book(out, n, 10, 10);
        return out.str();
    };
    const std::string three = at(3);
    CHECK(three.find(R"("bids":[{"price":50,"total":80,"orders":[["7",40,1],["8",40,2]]}])") != std::string::npos);
    CHECK(three.find(R"("tape":[[3,50,30,"bid"]])") != std::string::npos);
    CHECK(at(4).find(R"("orders":[["8",40,2]])") != std::string::npos);
    CHECK_EQ(at(3), three);
    std::ostringstream map;
    view.write_heatmap(map, 0, 4, 2, 5);
    CHECK_EQ(map.str(), std::string(R"({"columns":[{"at":0,"bids":[],"asks":[]},{"at":4,"bids":[[50,40]],"asks":[]}]})"));
    CHECK_EQ(at(3), three);
}

BFTEST_MAIN()
