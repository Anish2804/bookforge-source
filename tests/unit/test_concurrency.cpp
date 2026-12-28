// Run natively and under ThreadSanitizer: the threaded cases are only meaningful with both.
#include <random>
#include <thread>

#include "avx2_bits.hpp"
#include "bftest.hpp"
#include "bookforge/engine/engine_book.hpp"
#include "bookforge/engine/publisher.hpp"
using namespace bf;

namespace {
struct Wide {  // every word equal, so a torn read cannot go unnoticed
    std::array<std::uint64_t, 12> v{};
    static Wide of(std::uint64_t n) {
        Wide w;
        w.v.fill(n);
        return w;
    }
    [[nodiscard]] bool whole() const {
        return std::ranges::all_of(v, [&](std::uint64_t x) { return x == v[0]; });
    }
};
constexpr wire::Session kSession{'T', 'E', 'S', 'T'};
constexpr wire::Symbol kSymbol{'S', 'I', 'M', 'A'};
constexpr BookConfig kBook{1000, {1}, {1000}, {1}, {100000}};
using Engine = recovery::Partition<engine::EngineBook>;

// One message per frame: a directory entry, then adds that raise the best bid one tick at a time.
std::vector<std::byte> frame(std::uint64_t seq) {
    std::array<std::byte, 128> buffer{};
    std::array<std::byte, wire::kMaxItchMessage> m{};
    wire::FrameWriter w(buffer, kSession);
    w.begin(seq);
    Event add = make_add(seq, seq, Side::Bid, static_cast<std::int32_t>(seq), 5);
    add.instrument = {1};
    add.exchange_ns = {seq};
    CHECK(w.append(seq == 1 ? wire::encode_directory(1, kSymbol, 1, m) : wire::encode_itch(add, kSymbol, m)));
    const auto f = w.finish();
    return {f.begin(), f.end()};
}
}  // namespace

TEST(ring_refuses_when_full_and_wraps_in_order) {
    SpscRing<int> ring(3);
    CHECK_EQ(ring.capacity(), std::size_t{4});
    CHECK(ring.front() == nullptr);
    int next = 0;
    int expected = 0;
    for (int round = 0; round < 10; ++round) {
        while (int* slot = ring.claim()) {
            *slot = next++;
            ring.publish();
        }
        CHECK_EQ(next - expected, 4);
        for (int i = 0; i < 3; ++i) {
            REQUIRE(ring.front() != nullptr);
            CHECK_EQ(*ring.front(), expected++);
            ring.pop();
        }
    }
}
TEST(ring_hands_over_every_item_between_threads) {
    constexpr std::uint64_t kItems = 200'000;
    SpscRing<Wide> ring(8);
    std::jthread producer([&] {
        for (std::uint64_t n = 0; n < kItems;)
            if (Wide* slot = ring.claim()) {
                *slot = Wide::of(n++);
                ring.publish();
            } else std::this_thread::yield();
    });
    std::uint64_t wrong = 0;
    for (std::uint64_t n = 0; n < kItems;)
        if (const Wide* item = ring.front()) {
            wrong += !item->whole() || item->v[0] != n;
            ring.pop();
            ++n;
        } else std::this_thread::yield();
    CHECK_EQ(wrong, std::uint64_t{0});
    CHECK(ring.front() == nullptr);
}
TEST(published_value_is_never_torn_or_older) {
    constexpr std::uint64_t kWrites = 200'000;
    Published<Wide> cell;
    Wide unread;
    CHECK(!cell.try_load(unread));
    std::atomic<std::uint64_t> wrong{0};
    std::atomic<std::uint64_t> seen{0};
    {
        std::vector<std::jthread> readers;
        for (int r = 0; r < 2; ++r)
            readers.emplace_back([&] {
                Wide w;
                for (std::uint64_t last = 0; last != kWrites;) {
                    if (!cell.try_load(w)) continue;
                    if (!w.whole() || w.v[0] < last) ++wrong;
                    last = w.v[0];
                    ++seen;
                }
            });
        for (std::uint64_t n = 1; n <= kWrites; ++n) cell.store(Wide::of(n));
    }
    CHECK_EQ(wrong.load(), std::uint64_t{0});
    CHECK(seen.load() >= 2);
}
TEST(published_view_follows_the_partition) {
    Engine p(0, kSession, 1, {{kSymbol, kBook}}, {});
    engine::Publisher out(1);
    engine::InstrumentView v;
    CHECK(!out.view(0).try_load(v));
    for (std::uint64_t s = 1; s <= 10; ++s) {
        p.on_datagram(0, s, frame(s));
        out.publish(p);
        REQUIRE(out.view(0).try_load(v));
        CHECK_EQ(v.ordinal, s);
        CHECK_EQ(v.next, s + 1);
        CHECK(v.state == recovery::FeedState::Ready);
        CHECK(s == 1 ? v.bid.orders == 0 : v.bid.price.v == static_cast<std::int32_t>(s) && v.bid.quantity.v == 5);
        CHECK_EQ(v.ask.orders, 0U);
    }
    p.on_datagram(0, 11, frame(12));  // 11 is missing: the view must say so and keep the verified book
    out.publish(p);
    REQUIRE(out.view(0).try_load(v));
    CHECK(v.state == recovery::FeedState::Suspect);
    CHECK_EQ(v.next, std::uint64_t{11});
    CHECK_EQ(v.bid.price.v, 10);
}
TEST(a_stalled_observer_loses_samples_and_changes_nothing) {
    engine::ObserverFeed feed(4, 2);
    Engine watched(0, kSession, 1, {{kSymbol, kBook}}, {});
    Engine alone(0, kSession, 1, {{kSymbol, kBook}}, {});
    engine::Publisher out(1, &feed);
    for (std::uint64_t s = 1; s <= 100; ++s) {
        watched.on_datagram(0, s, frame(s));
        alone.on_datagram(0, s, frame(s));
        out.publish(watched);
    }
    CHECK_EQ(feed.offered.load(), std::uint64_t{50});
    CHECK_EQ(feed.dropped.load(), std::uint64_t{46});
    CHECK(watched.book(0).export_canonical() == alone.book(0).export_canonical());
    std::uint64_t kept = 0;
    while (const auto* sample = feed.ring.front()) {
        CHECK_EQ(sample->ordinal, 2 * ++kept);  // the oldest are kept; the ordinal shows the loss
        feed.ring.pop();
    }
    CHECK_EQ(kept, std::uint64_t{4});
}
TEST(concurrent_observers_account_for_every_sample) {
    constexpr std::uint64_t kInputs = 900;
    engine::ObserverFeed feed(16, 1);
    Engine p(0, kSession, 1, {{kSymbol, kBook}}, {});
    engine::Publisher out(1, &feed);
    std::atomic<bool> done{false};
    std::uint64_t received = 0;
    std::uint64_t wrong = 0;
    std::atomic<std::uint64_t> torn{0};
    {
        std::jthread observer([&] {
            for (std::uint64_t last = 0;;) {
                const bool finished = done.load(std::memory_order_acquire);
                while (const auto* v = feed.ring.front()) {
                    wrong += v->ordinal <= last || v->next != v->ordinal + 1;
                    last = v->ordinal;
                    ++received;
                    feed.ring.pop();
                }
                if (finished) break;
            }
        });
        std::jthread strategy([&] {
            engine::InstrumentView v;
            while (!done.load(std::memory_order_acquire))
                if (out.view(0).try_load(v) && (v.next != v.ordinal + 1 || (v.ordinal > 1 && v.bid.price.v != static_cast<std::int32_t>(v.ordinal)))) ++torn;
        });
        for (std::uint64_t s = 1; s <= kInputs; ++s) {
            p.on_datagram(0, s, frame(s));
            out.publish(p);
        }
        done.store(true, std::memory_order_release);
    }
    CHECK_EQ(wrong, std::uint64_t{0});
    CHECK_EQ(torn.load(), std::uint64_t{0});
    CHECK_EQ(received + feed.dropped.load(), kInputs);
    CHECK_EQ(feed.offered.load(), kInputs);
}
TEST(vector_scan_equals_scalar_scan) {
    if (!__builtin_cpu_supports("avx2")) {
        std::cerr << "SKIPPED: this CPU has no AVX2\n";
        return;
    }
    std::mt19937_64 rng(11);
    for (const std::uint32_t span : {1U, 63U, 64U, 65U, 257U, 1000U, 5000U}) {
        Arena a(2 * layout::FlatBits::bytes(span), PagePolicy::Ordinary);
        layout::FlatBits scalar(a, span);
        layout::Avx2Bits vector(a, span);
        for (int round = 0; round < 60; ++round) {
            const auto off = static_cast<std::uint32_t>(rng() % span);
            if (rng() % 3 != 0) scalar.set(off), vector.set(off);
            else scalar.clear(off), vector.clear(off);
            bool same = true;
            for (std::uint32_t i = 0; i < span; ++i) same &= scalar.above(nullptr, i) == vector.above(nullptr, i) && scalar.below(nullptr, i) == vector.below(nullptr, i);
            CHECK(same);
        }
    }
}
BFTEST_MAIN()
