#include <algorithm>
#include <stdexcept>
#include <string>

#include "bftest.hpp"
#include "bookforge/engine/engine_book.hpp"
#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/recovery/partition.hpp"
using namespace bf;
using namespace bf::recovery;
using Buffer = std::vector<std::byte>;

static const wire::Session kDay1{'D', 'A', 'Y', '1'};
static const wire::Session kDay2{'D', 'A', 'Y', '2'};
static const wire::Symbol kAlfa{'A', 'L', 'F', 'A'};
static const wire::Symbol kBeta{'B', 'E', 'T', 'A'};
static const BookConfig kBook{.max_orders = 64, .price_lo = {1}, .price_hi = {1000}, .id_lo = {1}, .id_hi = {100'000}};

// A partition with ALFA at locate 1 and BETA at locate 2. Messages 1 to 4 list and open both.
struct Feed {
    std::vector<Buffer> messages;
    Feed() {
        std::array<std::byte, wire::kMaxItchMessage> b{};
        put(wire::encode_directory(1, kAlfa, 1, b));
        put(wire::encode_directory(2, kBeta, 1, b));
        for (const std::uint16_t locate : {std::uint16_t{1}, std::uint16_t{2}}) status(locate, TradingStatus::Trading);
    }
    void put(wire::Bytes b) { messages.emplace_back(b.begin(), b.end()); }
    [[nodiscard]] std::uint64_t next() const { return messages.size() + 1; }
    // Appends an event stamped with exchange time 1000 x its sequence.
    std::uint64_t event(std::uint16_t locate, Event e) {
        std::array<std::byte, wire::kMaxItchMessage> b{};
        e.instrument = {locate};
        e.exchange_ns = {next() * 1000};
        put(wire::encode_itch(e, locate == 1 ? kAlfa : kBeta, b));
        return messages.size();
    }
    void status(std::uint16_t locate, TradingStatus s) {
        Event e = make_simple(0, EventKind::Status);
        e.status = s;
        event(locate, e);
    }
    [[nodiscard]] Buffer frame(std::uint64_t first, std::uint64_t last, const wire::Session& session = kDay1) const {
        Buffer buffer(1400);
        wire::FrameWriter w(buffer, session);
        w.begin(first);
        for (auto s = first; s <= last; ++s) CHECK(w.append(messages[static_cast<std::size_t>(s - 1)]));
        const auto f = w.finish();
        return {f.begin(), f.end()};
    }
    [[nodiscard]] static Buffer control(wire::FrameKind kind, std::uint64_t next, const wire::Session& session = kDay1) {
        Buffer buffer(64);
        const auto f = wire::FrameWriter(buffer, session).control(kind, next);
        return {f.begin(), f.end()};
    }
    // The publisher's own state after every message below `next`.
    [[nodiscard]] Snapshot snapshot(std::uint64_t next, std::uint16_t partition = 7) const {
        ReferenceBook books[2]{ReferenceBook(kBook), ReferenceBook(kBook)};
        Snapshot s{.partition = partition, .session = kDay1, .next = next, .generation = 1, .exchange_ns = 0, .instruments = {{1, kAlfa, {}, {}}, {2, kBeta, {}, {}}}};
        for (std::uint64_t seq = 1; seq < next; ++seq) {
            wire::ItchMessage m;
            CHECK(wire::decode_itch(messages[static_cast<std::size_t>(seq - 1)], seq, m) == wire::ItchError::None);
            if (m.effect == wire::Effect::Book) CHECK(books[m.locate - 1].apply(m.event).code == OutcomeCode::Applied);
            if (m.effect == wire::Effect::Status) s.instruments[m.locate - 1U].status = m.event.status;
            s.exchange_ns = std::max(s.exchange_ns, m.event.exchange_ns.v);
        }
        for (std::size_t i = 0; i < 2; ++i) s.instruments[i].book = books[i].export_canonical();
        return s;
    }
};
// Ten resting orders and two executions: sequences 5 to 16.
static Feed sample() {
    Feed f;
    for (std::uint32_t i = 0; i < 10; ++i) f.event(static_cast<std::uint16_t>(1 + i % 2), make_add(0, 11 + i, i % 4 < 2 ? Side::Bid : Side::Ask, i % 4 < 2 ? 100 : 105, 10 + i));
    f.event(1, make_reduce(0, 11, 4, ReduceReason::Execute));
    f.event(2, make_reduce(0, 12, 5, ReduceReason::Execute));
    return f;
}
using Engine = Partition<bf::engine::EngineBook>;
static RecoveryLimits limits() {
    return {.window = 16, .line_wait_ns = 10, .retransmit_timeout_ns = 100, .snapshot_timeout_ns = 1000, .silence_ns = 5000, .retransmit_attempts = 2, .snapshot_attempts = 2};
}
static Engine make_engine(RecoveryLimits l = limits()) { return Engine(7, kDay1, 1, {{kAlfa, kBook}, {kBeta, kBook}}, l); }
static bool matches(const Engine& e, const Feed& f) {
    const auto s = f.snapshot(e.view().next);
    return e.book(0).export_canonical() == s.instruments[0].book && e.book(1).export_canonical() == s.instruments[1].book;
}
static std::string path(const Engine& e) {
    std::string s;
    for (const auto& t : e.transitions) s += std::string(s.empty() ? "" : " ") + to_string(t.to) + ":" + to_string(t.cause);
    return s;
}
#define STATE(engine, expected) CHECK_EQ(std::string(to_string((engine).view().state)), std::string(expected))

TEST(first_frame_warms_and_completes) {
    const Feed f = sample();
    Engine e = make_engine();
    STATE(e, "COLD");
    e.on_datagram(0, 1, f.frame(1, 16));
    CHECK_EQ(path(e), std::string("WARMING:first_frame READY:complete"));
    CHECK(matches(e, f));
    CHECK_EQ(e.view().history_from_ns, 0U);
    CHECK(e.executions(0, 1'000'000) == (ExecutionHistory::Sum{1, 4}));
}
TEST(next_timer_names_the_first_moment_a_timer_acts) {
    const Feed f = sample();
    Engine e = make_engine();
    CHECK_EQ(e.next_timer(), 0U);
    e.on_datagram(0, 1, f.frame(1, 9));
    const auto acts_exactly_at_next_timer = [&] {
        const auto at = e.next_timer();
        const auto generation = e.view().generation;
        REQUIRE(at > 1);
        e.on_timer(at - 1);
        CHECK_EQ(e.view().generation, generation);
        e.on_timer(at);
        CHECK_EQ(e.view().generation, generation + 1);
    };
    acts_exactly_at_next_timer();  // silence
    STATE(e, "SUSPECT");
    CHECK_EQ(e.next_timer(), 0U);  // nothing is known to be missing, so there is nothing to ask for
    e.on_datagram(0, e.view().heard_ns + limits().silence_ns + 2, f.frame(12, 16));
    while (e.view().state != FeedState::Failed) {  // every request and escalation up to giving up
        const auto before = bftest::failures();
        acts_exactly_at_next_timer();
        if (bftest::failures() != before) return;
    }
    CHECK_EQ(e.next_timer(), 0U);
}
TEST(the_other_line_repairs_a_hole_without_a_request) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(0, 2, f.frame(11, 16));
    STATE(e, "SUSPECT");
    CHECK_EQ(e.view().next, 10U);
    CHECK(matches(e, f));  // the last verified prefix stays readable
    e.on_datagram(1, 5, f.frame(8, 12));
    STATE(e, "READY");
    CHECK(e.requests.empty());
    CHECK(matches(e, f));
    CHECK_EQ(e.view().history_from_ns, 0U);
}
// The delivery 10, 11, 13, 12, 12, 14 with the depth worked out by hand at each step.
TEST(late_and_repeated_messages_apply_once_and_in_order) {
    Feed f;
    for (std::uint32_t i = 0; i < 5; ++i) f.event(2, make_add(0, 50 + i, Side::Ask, 200, 1));
    f.event(1, make_add(0, 1, Side::Bid, 100, 70));                   // 10
    f.event(1, make_add(0, 2, Side::Bid, 100, 40));                   // 11
    f.event(1, make_reduce(0, 1, 30, ReduceReason::Execute));         // 12
    f.event(1, make_reduce(0, 2, 10, ReduceReason::Cancel));          // 13
    CHECK_EQ(f.event(1, make_delete(0, 1)), 14U);
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    CHECK_EQ(e.view().next, 10U);
    struct Step {
        std::uint64_t message;
        std::size_t line;
        const char* state;
        std::uint64_t next;
        std::vector<std::pair<std::uint64_t, std::uint32_t>> queue;  // order and what remains, oldest first
    };
    const Step steps[]{
        {10, 0, "READY", 11, {{1, 70}}},
        {11, 0, "READY", 12, {{1, 70}, {2, 40}}},
        {13, 0, "SUSPECT", 12, {{1, 70}, {2, 40}}},  // held back: the depth of 110 is the last verified one
        {12, 1, "READY", 14, {{1, 40}, {2, 30}}},    // 12 brings 13 with it
        {12, 0, "READY", 14, {{1, 40}, {2, 30}}},    // a repeated copy changes nothing
        {14, 0, "READY", 15, {{2, 30}}},
    };
    std::uint64_t at = 1;
    for (const Step& s : steps) {
        e.on_datagram(s.line, ++at, f.frame(s.message, s.message));
        STATE(e, s.state);
        CHECK_EQ(e.view().next, s.next);
        const auto book = e.book(0).export_canonical();
        REQUIRE(book.bids.size() == 1);
        REQUIRE(book.bids[0].orders.size() == s.queue.size());
        std::uint64_t depth = 0;
        for (std::size_t i = 0; i < s.queue.size(); ++i) {
            CHECK_EQ(book.bids[0].orders[i].id.v, s.queue[i].first);
            CHECK_EQ(book.bids[0].orders[i].remaining.v, s.queue[i].second);
            depth += s.queue[i].second;
        }
        CHECK_EQ(book.bids[0].quantity.v, depth);
    }
}
TEST(retransmission_repairs_a_loss_on_both_lines) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(1, 2, f.frame(12, 16));
    e.on_timer(11);
    CHECK(e.requests.empty());  // still inside the wait for the other line
    e.on_timer(12);
    REQUIRE(e.requests.size() == 1);
    CHECK(e.requests[0].kind == Request::Kind::Retransmit);
    CHECK_EQ(e.requests[0].first, 10U);
    CHECK_EQ(e.requests[0].count, 2U);
    STATE(e, "REPAIRING");
    e.on_retransmit(e.requests[0].attempt, 20, f.frame(10, 10));  // a partial answer is kept
    STATE(e, "REPAIRING");
    e.on_retransmit(e.requests[0].attempt, 21, f.frame(11, 11));
    STATE(e, "READY");
    CHECK(matches(e, f));
    CHECK_EQ(e.view().history_from_ns, 0U);  // nothing was skipped, so history is whole
}
TEST(a_second_hole_gets_its_own_request) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 5));
    e.on_datagram(0, 1, f.frame(7, 9));
    e.on_datagram(0, 1, f.frame(12, 16));
    e.on_timer(11);
    e.on_retransmit(e.requests.back().attempt, 20, f.frame(6, 6));
    REQUIRE(e.requests.size() == 2);
    CHECK_EQ(e.requests[1].first, 10U);
    e.on_retransmit(e.requests[0].attempt, 21, f.frame(10, 11));
    CHECK_EQ(e.stats().obsolete_replies, 1U);  // right data, superseded attempt
    e.on_retransmit(e.requests[1].attempt, 22, f.frame(10, 11));
    STATE(e, "READY");
}
TEST(silent_server_escalates_to_a_snapshot) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(0, 1, f.frame(11, 14));
    e.on_timer(11);
    e.on_timer(111);
    e.on_timer(211);
    CHECK_EQ(path(e), std::string("WARMING:first_frame READY:complete SUSPECT:gap REPAIRING:gap REPAIRING:retransmit_timeout REBUILDING:retransmit_timeout"));
    CHECK_EQ(e.requests.back().first, 11U);  // it must include the missing message 10
    e.on_datagram(0, 220, f.frame(15, 15));
    CHECK(e.on_snapshot(e.requests.back().attempt, 230, encode_snapshot(f.snapshot(13))) == SnapshotError::None);
    STATE(e, "READY");
    CHECK_EQ(e.view().next, 16U);  // buffered 13 to 15 were applied on top
    CHECK(matches(e, f));
    CHECK_EQ(e.view().history_from_ns, 12'000U);
    e.on_retransmit(e.requests[0].attempt, 240, f.frame(10, 10));
    e.on_datagram(1, 241, f.frame(10, 10));  // delayed copies cannot touch the restored book
    CHECK(matches(e, f));
    STATE(e, "READY");
}
TEST(a_snapshot_below_a_newer_hole_stays_uncertain) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 5));
    e.on_datagram(0, 1, f.frame(7, 9));
    e.on_datagram(0, 1, f.frame(12, 16));
    e.on_timer(11);
    e.on_timer(111);
    e.on_timer(211);
    CHECK(e.on_snapshot(e.requests.back().attempt, 230, encode_snapshot(f.snapshot(8))) == SnapshotError::None);
    STATE(e, "SUSPECT");
    CHECK_EQ(e.view().next, 10U);
    CHECK(matches(e, f));
    e.on_datagram(1, 235, f.frame(10, 11));
    STATE(e, "READY");
    CHECK(matches(e, f));
}
TEST(bad_snapshots_leave_the_old_book_alone) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(0, 1, f.frame(11, 16));
    e.on_timer(11);
    e.on_timer(111);
    e.on_timer(211);
    const auto attempt = e.requests.back().attempt;
    const auto good = f.snapshot(13);
    const auto refuse = [&](Snapshot s, SnapshotError expected) { CHECK(e.on_snapshot(attempt, 220, encode_snapshot(s)) == expected); };
    auto s = good;
    s.partition = 8;
    refuse(s, SnapshotError::WrongPartition);
    s = good;
    s.session = kDay2;
    refuse(s, SnapshotError::WrongSession);
    refuse(f.snapshot(10), SnapshotError::TooOld);
    s = good;
    s.instruments.pop_back();
    refuse(s, SnapshotError::InstrumentMismatch);
    s = good;
    s.instruments[1].symbol = kAlfa;
    refuse(s, SnapshotError::InstrumentMismatch);
    s.instruments[1].symbol = {'X'};
    refuse(s, SnapshotError::InstrumentMismatch);
    s = good;
    s.instruments[0].book.asks[0].orders[0].id = s.instruments[0].book.bids[0].orders[0].id;  // one order on both sides
    refuse(s, SnapshotError::Inconsistent);
    CHECK(e.on_snapshot(attempt, 220, encode_snapshot(good, Detail::Aggregate)) == SnapshotError::AggregateOnly);
    CHECK(e.on_snapshot(attempt - 1, 220, encode_snapshot(good)) == SnapshotError::Superseded);
    STATE(e, "REBUILDING");
    CHECK_EQ(e.view().next, 10U);
    CHECK(matches(e, f));
    CHECK(e.on_snapshot(attempt, 230, encode_snapshot(good)) == SnapshotError::None);
    CHECK(matches(e, f));
}
TEST(recovery_gives_up_and_an_operator_can_restart_it) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(0, 1, f.frame(11, 16));
    for (const std::uint64_t t : {11U, 111U, 211U, 1211U, 2211U}) e.on_timer(t);
    STATE(e, "FAILED");
    CHECK_EQ(e.requests.size(), 4U);
    e.on_timer(9000);
    e.on_datagram(1, 9001, f.frame(10, 10));  // even the missing message does not undo a failure on its own
    STATE(e, "FAILED");
    e.rebuild(9100);
    STATE(e, "REBUILDING");
    CHECK(e.on_snapshot(e.requests.back().attempt, 9200, encode_snapshot(f.snapshot(17))) == SnapshotError::None);
    STATE(e, "READY");
    CHECK(matches(e, f));
}
TEST(a_gap_wider_than_the_window_goes_straight_to_a_snapshot) {
    Feed f = sample();
    for (std::uint32_t i = 0; i < 20; ++i) f.event(1, make_add(0, 100 + i, Side::Bid, 90, 1));
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(0, 2, f.frame(30, 36));
    STATE(e, "REBUILDING");
    CHECK(e.view().cause == Cause::WindowExceeded);
    CHECK(e.on_snapshot(e.requests.back().attempt, 3, encode_snapshot(f.snapshot(37))) == SnapshotError::None);
    STATE(e, "READY");
    CHECK(matches(e, f));
}
TEST(heartbeat_reveals_a_lost_tail) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 14));
    e.on_datagram(0, 2, Feed::control(wire::FrameKind::Heartbeat, 17));
    STATE(e, "SUSPECT");
    e.on_timer(12);
    CHECK_EQ(e.requests.back().first, 15U);
    CHECK_EQ(e.requests.back().count, 2U);
}
TEST(silence_is_suspicious_but_proves_no_loss) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 16));
    e.on_timer(5001);
    STATE(e, "READY");
    e.on_timer(5002);
    STATE(e, "SUSPECT");
    CHECK(e.view().cause == Cause::Silence);
    e.on_timer(50'000);
    CHECK(e.requests.empty());
    e.on_datagram(0, 50'001, Feed::control(wire::FrameKind::Heartbeat, 17));
    STATE(e, "READY");
}
TEST(conflicting_copies_need_a_trusted_source) {
    const Feed f = sample();
    auto wrong = f.frame(10, 10);
    wrong.back() ^= std::byte{1};  // the last price byte
    {
        Engine e = make_engine();  // disagreement seen before delivery: the retransmitted copy decides
        e.on_datagram(0, 1, f.frame(1, 8));
        e.on_datagram(0, 2, wrong);
        e.on_datagram(1, 3, f.frame(10, 16));
        e.on_datagram(1, 4, f.frame(9, 9));
        STATE(e, "SUSPECT");
        CHECK_EQ(e.view().next, 10U);
        e.on_timer(12);
        CHECK_EQ(e.requests.back().first, 10U);
        e.on_retransmit(e.requests.back().attempt, 13, f.frame(10, 10));
        STATE(e, "READY");
        CHECK(matches(e, f));
    }
    Engine e = make_engine();  // seen after delivery: the book may already be wrong, so only a snapshot will do
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(0, 2, wrong);
    e.on_datagram(0, 3, f.frame(11, 16));
    CHECK(!matches(e, f));
    e.on_datagram(1, 4, f.frame(10, 10));
    STATE(e, "REBUILDING");
    CHECK(e.view().cause == Cause::ConflictingCopies);
    CHECK(e.on_snapshot(e.requests.back().attempt, 5, encode_snapshot(f.snapshot(10))) == SnapshotError::TooOld);
    CHECK(e.on_snapshot(e.requests.back().attempt, 6, encode_snapshot(f.snapshot(12))) == SnapshotError::None);
    STATE(e, "READY");
    CHECK(matches(e, f));
}
TEST(impossible_messages_stop_the_book_and_force_a_rebuild) {
    const auto poisoned = [](Feed f, Buffer bad, Cause cause) {
        const auto good = f.frame(1, 16);
        f.messages[11] = std::move(bad);
        Engine e = make_engine();
        e.on_datagram(0, 1, f.frame(1, 16));
        STATE(e, "REBUILDING");
        CHECK(e.view().cause == cause);
        CHECK_EQ(e.view().next, 12U);
        CHECK_EQ(e.requests.back().first, 13U);
    };
    Feed odd;
    std::array<std::byte, wire::kMaxItchMessage> b{};
    odd.event(1, make_delete(0, 99));
    poisoned(sample(), odd.messages.back(), Cause::BookRejected);
    poisoned(sample(), Buffer(3, std::byte{'J'}), Cause::BadMessage);
    const auto rebound = wire::encode_directory(1, kBeta, 1, b);
    poisoned(sample(), Buffer(rebound.begin(), rebound.end()), Cause::DirectoryMismatch);
}
TEST(a_new_session_needs_a_trusted_transition) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 16));
    const auto before = e.view().generation;
    e.on_datagram(0, 2, f.frame(1, 5, kDay2));
    STATE(e, "SUSPECT");
    CHECK(e.view().cause == Cause::UnknownSession);
    e.on_timer(3000);
    CHECK(e.requests.empty());
    e.begin_session(kDay2, 1, 3001);
    STATE(e, "WARMING");
    CHECK_EQ(e.book(0).live_orders(), 0U);
    e.on_datagram(0, 3002, f.frame(14, 16));  // sequence numbers of the old day mean nothing now
    CHECK_EQ(e.stats().retired_session_frames, 1U);
    STATE(e, "WARMING");
    e.on_datagram(0, 3003, f.frame(1, 16, kDay2));
    STATE(e, "READY");
    CHECK(matches(e, f));
    CHECK(e.view().generation > before);
}
TEST(a_complete_session_stops) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 15));
    e.on_datagram(0, 2, Feed::control(wire::FrameKind::EndOfSession, 17));
    STATE(e, "SUSPECT");
    e.on_datagram(1, 3, f.frame(16, 16));
    STATE(e, "STOPPED");
    CHECK(matches(e, f));
}
TEST(generations_never_repeat) {
    const Feed f = sample();
    Engine e = make_engine();
    for (std::uint64_t s = 1; s <= 16; s += 2) e.on_datagram(0, s, f.frame(s + 1, s + 1));
    for (std::uint64_t s = 1; s <= 16; s += 2) e.on_datagram(1, 20 + s, f.frame(s, s));
    REQUIRE(e.transitions.size() > 2);
    for (std::size_t i = 0; i < e.transitions.size(); ++i) CHECK_EQ(e.transitions[i].generation, i + 1);
}
TEST(a_full_execution_ring_shortens_the_claimed_history) {
    ExecutionHistory h(2);
    CHECK_EQ(h.record(10, 1), 0U);
    CHECK_EQ(h.record(20, 2), 0U);
    CHECK_EQ(h.record(30, 4), 10U);
    CHECK(h.over(30, 10) == (ExecutionHistory::Sum{1, 4}));  // the window excludes its left edge
    CHECK(h.over(30, 11) == (ExecutionHistory::Sum{2, 6}));
}

TEST(snapshot_round_trip_and_damage) {
    const auto s = sample().snapshot(17);
    const auto bytes = encode_snapshot(s);
    Snapshot out;
    CHECK(decode_snapshot(bytes, out) == SnapshotError::None);
    CHECK(out == s);
    const Snapshot untouched = out;
    for (std::size_t n = 0; n < bytes.size(); ++n) CHECK(decode_snapshot(wire::Bytes(bytes).first(n), out) != SnapshotError::None);
    for (std::size_t i = 0; i < bytes.size() * 8; ++i) {
        auto damaged = bytes;
        damaged[i / 8] ^= static_cast<std::byte>(1U << (i % 8));
        CHECK(decode_snapshot(damaged, out) != SnapshotError::None);
    }
    // A valid checksum does not excuse contradictory contents.
    const auto resealed = [&](std::size_t at, std::byte value) {
        auto b = bytes;
        b[at] = value;
        wire::store<4>(b, b.size() - 4, crc32(b.data(), b.size() - 4));
        return decode_snapshot(b, out);
    };
    CHECK(resealed(10, std::byte{3}) == SnapshotError::Malformed);                 // detail
    CHECK(resealed(48 + 10, std::byte{9}) == SnapshotError::Malformed);            // status
    CHECK(resealed(48 + 11, std::byte{0xFF}) == SnapshotError::Malformed);         // bid count beyond the input
    CHECK(resealed(48 + 19 + 11, std::byte{0xFF}) == SnapshotError::Malformed);    // level total disagrees with its orders
    CHECK(out == untouched);
}

static ReadinessGate gate(const std::vector<const PartitionView*>& views, PausePolicy policy) {
    std::vector<Strategy> all{{"alfa", {{0, 0, 0}}, 1000, 0, 50}, {"gamma", {{1, 0, 0}}, 1000, 0, 50}, {"spread", {{0, 0, 0}, {1, 0, 0}}, 1000, 500, 50}, {"trades", {{0, 0, 3000}}, 1000, 0, 50}};
    auto g = ReadinessGate::create(views, all, policy);
    if (!g) throw std::runtime_error(g.error().detail);
    return std::move(*g);
}
static PartitionView ready_view() {
    PartitionView v;
    v.state = FeedState::Ready;
    v.generation = 5;
    v.heard_ns = 10'000;
    v.exchange_ns = 9000;
    v.status = {TradingStatus::Trading};
    return v;
}
static std::string refusals(ReadinessGate& g, std::uint64_t now = 10'000) {
    std::string s;
    for (std::uint32_t i = 0; i < 4; ++i) s += std::string(i == 0 ? "" : " ") + to_string(g.decide(i, now).refusal);
    return s;
}
TEST(each_policy_pauses_what_it_promises) {
    PartitionView p = ready_view();
    PartitionView q = ready_view();
    auto global = gate({&p, &q}, {.global = true, .history = true});
    auto selective = gate({&p, &q}, {.global = false, .history = false});
    auto strict = gate({&p, &q}, {.global = false, .history = true});
    CHECK_EQ(refusals(global), std::string("none none none none"));
    p.state = FeedState::Suspect;
    CHECK_EQ(refusals(global), std::string("partition_not_ready other_partition_not_ready partition_not_ready partition_not_ready"));
    CHECK_EQ(refusals(strict), std::string("partition_not_ready none partition_not_ready partition_not_ready"));
    p.state = FeedState::Ready;
    p.history_from_ns = 6001;
    CHECK_EQ(refusals(strict), std::string("none none none history_incomplete"));
    CHECK_EQ(refusals(selective), std::string("none none none none"));
    p.exchange_ns = 9001;
    CHECK_EQ(refusals(strict), std::string("none none none none"));
    CHECK_EQ(strict.affected_by(0).size(), 3U);
    CHECK_EQ(strict.affected_by(1).size(), 2U);
    CHECK_EQ(global.affected_by(1).size(), 4U);
}
TEST(status_age_and_skew_are_checked) {
    PartitionView p = ready_view();
    PartitionView q = ready_view();
    auto g = gate({&p, &q}, {});
    CHECK_EQ(refusals(g, 11'001), std::string("input_stale input_stale input_stale input_stale"));
    q.exchange_ns = 9500;
    CHECK_EQ(refusals(g), std::string("none none none none"));  // exactly the permitted skew
    q.exchange_ns = 9501;
    CHECK_EQ(refusals(g), std::string("none none clock_skew none"));
    p.status[0] = TradingStatus::Halted;
    CHECK_EQ(refusals(g), std::string("not_trading none not_trading not_trading"));
}
TEST(a_decision_dies_with_its_inputs) {
    PartitionView p = ready_view();
    PartitionView q = ready_view();
    auto g = gate({&p, &q}, {});
    const auto d = g.decide(2, 10'000);
    CHECK(d.allowed());
    CHECK(g.revalidate(d, 10'049) == Refusal::None);
    CHECK(g.revalidate(d, 10'050) == Refusal::Expired);
    q.generation += 2;  // invalidated and already ready again
    CHECK(g.revalidate(d, 10'001) == Refusal::Superseded);
    p.state = FeedState::Suspect;
    const auto refused = g.decide(0, 10'000);
    CHECK(g.revalidate(refused, 10'001) == Refusal::PartitionNotReady);
}
TEST(undeclared_inputs_are_a_configuration_error) {
    const PartitionView p = ready_view();
    const auto rejected = [&](Strategy s) { return !ReadinessGate::create({&p}, {std::move(s)}, {}).has_value(); };
    CHECK(rejected({"partition", {{1, 0, 0}}, 1, 0, 1}));
    CHECK(rejected({"instrument", {{0, 1, 0}}, 1, 0, 1}));
    CHECK(rejected({"no inputs", {}, 1, 0, 1}));
    CHECK(rejected({"no lifetime", {{0, 0, 0}}, 1, 0, 0}));
    CHECK(!rejected({"fine", {{0, 0, 0}}, 1, 0, 1}));
}
TEST(every_state_cause_and_refusal_has_a_name) {
    CHECK(bftest::names_are_distinct(FeedState::Stopped));
    CHECK(bftest::names_are_distinct(Cause::SessionEnded));
    CHECK(bftest::names_are_distinct(Refusal::Superseded));
    CHECK(bftest::names_are_distinct(SnapshotError::Superseded));
}
TEST(contradictory_snapshots_are_refused_behind_a_valid_checksum) {
    const auto good = sample().snapshot(17);
    Snapshot out;
    const auto malformed = [&](auto change) {
        auto s = good;
        change(s);
        return decode_snapshot(encode_snapshot(s), out) == SnapshotError::Malformed;
    };
    CHECK(!malformed([](Snapshot&) {}));
    CHECK(malformed([](Snapshot& s) { s.instruments[0].locate = 0; }));
    CHECK(malformed([](Snapshot& s) { std::swap(s.instruments[0], s.instruments[1]); }));
    CHECK(malformed([](Snapshot& s) { auto& b = s.instruments[0].book.bids; b.push_back(b.back()); }));
    CHECK(malformed([](Snapshot& s) { auto& a = s.instruments[0].book.asks; a.push_back(a.back()); }));
    CHECK(malformed([](Snapshot& s) { s.instruments[0].book.bids[0].orders.clear(); }));
    CHECK(malformed([](Snapshot& s) { auto& l = s.instruments[0].book.bids[0]; l.quantity.v -= l.orders[0].remaining.v; l.orders[0].remaining = {0}; }));
    auto longer = encode_snapshot(good);
    longer.insert(longer.end() - 4, std::byte{0});
    wire::store<4>(longer, longer.size() - 4, crc32(longer.data(), longer.size() - 4));
    CHECK(decode_snapshot(longer, out) == SnapshotError::Malformed);
}
TEST(damaged_partition_state_is_refused_or_reproduced) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    e.on_datagram(0, 2, f.frame(12, 16));
    e.on_datagram(1, 3, f.frame(1, 3, kDay2));
    e.on_timer(20);
    wire::ByteWriter w;
    e.save(w);
    const auto load = [](wire::Bytes bytes, Engine& into) {
        wire::ByteReader r(bytes);
        return into.load(r) && r.done();
    };
    Engine other = make_engine();
    REQUIRE(load(w.out, other));
    wire::ByteWriter again;
    other.save(again);
    CHECK(again.out == w.out);
    for (std::size_t n = 0; n < w.out.size(); ++n) CHECK(!load(wire::Bytes(w.out).first(n), other));
    // No checksum guards these bytes here. Whatever is accepted must still be a consistent book.
    std::size_t refused = 0;
    for (std::size_t i = 0; i < w.out.size(); ++i)
        for (const auto value : {std::byte{0}, std::byte{0x7F}, std::byte{0xFF}}) {
            auto bad = w.out;
            bad[i] = value;
            if (!load(bad, other)) {
                ++refused;
                continue;
            }
            CHECK(other.view().state <= FeedState::Stopped && other.view().cause <= Cause::SessionEnded);
            for (std::size_t k = 0; k < 2; ++k) CHECK(other.book(k).validate().empty() && other.view().status[k] <= TradingStatus::Closed);
        }
    CHECK(refused > 100);
    CHECK(load(w.out, other));  // a refusal does not spoil the partition for good
}
TEST(a_loaded_partition_reports_orders_as_before) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 16));
    wire::ByteWriter w;
    e.save(w);
    Engine other = make_engine();
    wire::ByteReader r(w.out);
    REQUIRE(other.load(r));
    REQUIRE(e.book(0).order({11}).has_value());
    CHECK_EQ(e.book(0).order({11})->original.v, 10U);  // four of ten have been executed
    for (std::uint64_t id = 11; id < 21; ++id)
        for (std::size_t k = 0; k < 2; ++k) CHECK(other.book(k).order({id}) == e.book(k).order({id}));
}
TEST(garbage_is_counted_and_changes_nothing) {
    const Feed f = sample();
    Engine e = make_engine();
    e.on_datagram(0, 1, f.frame(1, 9));
    const auto before = e.view().generation;
    const Buffer junk(7, std::byte{0x55});
    e.on_datagram(0, 2, junk);
    e.on_retransmit(1, 3, junk);
    CHECK(e.on_snapshot(1, 4, junk) != SnapshotError::None);
    e.on_datagram(0, 5, f.frame(1, 9));
    CHECK_EQ(e.view().generation, before);
    CHECK_EQ(e.view().next, 10U);
    STATE(e, "READY");
}
BFTEST_MAIN()
