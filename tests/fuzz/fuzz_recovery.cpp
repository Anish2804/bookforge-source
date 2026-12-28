// The recovery engine behind a hostile network. A clean publisher holds the truth; the input decides
// what is lost, repeated, reordered, cut short or answered late. Whenever the engine says READY its
// books must equal the truth at its cursor, and with a working server it must catch up in the end.
//
// Undetectable corruption is out of scope: MoldUDP64 has no checksum, so one altered copy that nothing
// contradicts cannot be told from the truth.
#include "fuzz.hpp"

#include "bookforge/book/reference_book.hpp"
#include "bookforge/engine/engine_book.hpp"
#include "bookforge/recovery/partition.hpp"
using namespace bf;
using Engine = recovery::Partition<engine::EngineBook>;

static const wire::Session kDay{'D', '1'};
static const wire::Symbol kAlfa{'A'};
static const BookConfig kBook{.max_orders = 32, .price_lo = {1}, .price_hi = {100}, .id_lo = {1}, .id_hi = {64}};
static const recovery::RecoveryLimits kLimits{.window = 8, .line_wait_ns = 10, .retransmit_timeout_ns = 40, .snapshot_timeout_ns = 100, .silence_ns = 5000, .executions_kept = 4};
static const std::vector<recovery::InstrumentConfig> kInstruments{{kAlfa, kBook}};

struct Publisher {
    std::vector<fuzz::Buffer> messages;
    std::vector<CanonicalBook> books;  // books[n]: after the first n messages
    ReferenceBook book{kBook};
    std::array<std::byte, wire::kMaxItchMessage> buffer{};

    void publish(wire::Bytes m) {
        messages.emplace_back(m.begin(), m.end());
        books.push_back(book.export_canonical());
    }
    explicit Publisher(FuzzedDataProvider& in) {
        books.push_back(book.export_canonical());
        publish(wire::encode_directory(1, kAlfa, 1, buffer));
        const auto count = in.ConsumeIntegralInRange<std::uint32_t>(1, 60);
        for (std::uint32_t i = 1; i <= count; ++i) {
            const auto id = in.ConsumeIntegralInRange<std::uint64_t>(1, 40);
            const auto price = in.ConsumeIntegralInRange<std::int32_t>(1, 100);
            const auto quantity = in.ConsumeIntegralInRange<std::uint32_t>(1, 5);
            Event e = make_add(0, id, in.ConsumeBool() ? Side::Bid : Side::Ask, price, quantity);
            if (in.ConsumeBool()) e = in.ConsumeBool() ? make_reduce(0, id, quantity, ReduceReason::Execute) : make_delete(0, id);
            e.instrument = {1};
            e.exchange_ns = {i * 100ULL};
            if (book.apply(e).code == OutcomeCode::Applied) publish(wire::encode_itch(e, kAlfa, buffer));
        }
    }
    [[nodiscard]] std::uint64_t end() const { return messages.size() + 1; }
    [[nodiscard]] fuzz::Buffer frame(std::uint64_t first, std::uint64_t count) const {
        fuzz::Buffer b(1400);
        wire::FrameWriter w(b, kDay);
        w.begin(first);
        for (std::uint64_t s = first; s < std::min(end(), first + count); ++s) PROPERTY(w.append(messages[static_cast<std::size_t>(s - 1)]));
        const auto f = w.count() == 0 ? w.control(wire::FrameKind::Heartbeat, first) : w.finish();
        return {f.begin(), f.end()};
    }
    [[nodiscard]] fuzz::Buffer snapshot(std::uint64_t next) const {
        recovery::Snapshot s{.partition = 0, .session = kDay, .next = next, .generation = 1, .exchange_ns = next * 100, .instruments = {}};
        s.instruments.push_back({.locate = 1, .symbol = kAlfa, .status = TradingStatus::Trading, .book = books[static_cast<std::size_t>(next - 1)]});
        return recovery::encode_snapshot(s);
    }
};

static void check(const Engine& e, const Publisher& p) {
    PROPERTY(e.view().next <= p.end());
    if (e.view().state == recovery::FeedState::Ready) PROPERTY(e.book(0).export_canonical() == p.books[static_cast<std::size_t>(e.view().next - 1)]);
}
static fuzz::Buffer state(const Engine& e) {
    wire::ByteWriter w;
    e.save(w);
    return std::move(w.out);
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    FuzzedDataProvider in(data, size);
    const Publisher p(in);
    Engine e(0, kDay, 1, kInstruments, kLimits);
    std::uint64_t now = 1;
    std::uint64_t generation = 0;
    for (int i = 0; i < 400 && in.remaining_bytes() > 0; ++i) {
        now += in.ConsumeIntegralInRange<std::uint64_t>(0, 60);
        const auto first = in.ConsumeIntegralInRange<std::uint64_t>(1, p.end());
        const auto count = in.ConsumeIntegralInRange<std::uint64_t>(0, 12);
        const auto line = in.ConsumeIntegralInRange<std::size_t>(0, 1);
        const auto attempt = in.ConsumeBool() && !e.requests.empty() ? e.requests.back().attempt : in.ConsumeIntegralInRange<std::uint64_t>(0, 20);
        switch (in.ConsumeIntegralInRange<int>(0, 7)) {
            case 0:
            case 1:
            case 2: e.on_datagram(line, now, p.frame(first, count)); break;
            case 3: {
                const auto whole = p.frame(first, count);
                e.on_datagram(line, now, wire::Bytes(whole).first(in.ConsumeIntegralInRange<std::size_t>(0, whole.size())));
                break;
            }
            case 4: e.on_retransmit(attempt, now, p.frame(first, count)); break;
            case 5: {
                auto s = p.snapshot(first);
                if (in.ConsumeBool()) s[in.ConsumeIntegralInRange<std::size_t>(0, s.size() - 1)] ^= std::byte{1};
                (void)e.on_snapshot(attempt, now, s);
                break;
            }
            case 6: e.on_timer(now); break;
            default: {  // a restart from saved state must not change anything
                static Engine copy(0, kDay, 1, kInstruments, kLimits);  // whatever it held before must not show
                const auto saved = state(e);
                wire::ByteReader r(saved);
                PROPERTY(copy.load(r) && r.done());
                PROPERTY(state(copy) == saved);
                break;
            }
        }
        PROPERTY(e.view().generation >= generation);
        generation = e.view().generation;
        check(e, p);
    }
    // The network heals, the server answers and an operator restarts what had given up.
    for (int round = 0; round < 300 && !(e.view().state == recovery::FeedState::Ready && e.view().next == p.end()); ++round) {
        now += 50;
        e.on_datagram(0, now, p.frame(p.end(), 0));
        e.on_timer(now);
        if (e.view().state == recovery::FeedState::Failed) e.rebuild(now);
        if (!e.requests.empty()) {
            const auto r = e.requests.back();
            if (r.kind == recovery::Request::Kind::Retransmit) e.on_retransmit(r.attempt, now, p.frame(r.first, r.count));
            else PROPERTY(e.on_snapshot(r.attempt, now, p.snapshot(p.end())) != recovery::SnapshotError::Inconsistent);
        }
        check(e, p);
    }
    PROPERTY(e.view().state == recovery::FeedState::Ready && e.view().next == p.end());
    return 0;
}
