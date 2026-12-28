#include <random>
#include <string>

#include "bftest.hpp"
#include "bookforge/feed/line_merger.hpp"
using namespace bf;
using namespace bf::feed;

static const wire::Session kSession{'D', 'E', 'M', 'O', '0', '0', '0', '0', '0', '1'};
struct Log {
    std::vector<std::pair<std::uint64_t, std::string>> delivered;
    std::vector<std::uint64_t> delays;
    struct Conflict {
        std::uint64_t seq;
        std::string held, incoming;
        bool delivered;
    };
    std::vector<Conflict> conflicts;
    static std::string text(wire::Bytes b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }
    void deliver(std::uint64_t seq, wire::Bytes b) { delivered.emplace_back(seq, text(b)); }
    void paired(std::uint64_t ns) { delays.push_back(ns); }
    void conflict(std::uint64_t seq, wire::Bytes held, wire::Bytes incoming, bool done) { conflicts.push_back({seq, text(held), text(incoming), done}); }
    [[nodiscard]] std::string sequences() const {
        std::string s;
        for (const auto& [seq, _] : delivered) s += std::to_string(seq) + " ";
        return s;
    }
};
// Sends messages first, first+1, ... on a line. An empty list sends a heartbeat.
static void send(LineMerger& m, Log& log, std::size_t line, std::uint64_t first, const std::vector<std::string>& messages, std::uint64_t now = 0,
                 const wire::Session& session = kSession) {
    std::array<std::byte, 1400> buffer{};
    wire::FrameWriter w(buffer, session);
    w.begin(first);
    for (const auto& text : messages) CHECK(w.append(std::as_bytes(std::span(text))));
    wire::Frame f;
    CHECK(wire::parse_frame(messages.empty() ? w.control(wire::FrameKind::Heartbeat, first) : w.finish(), f) == wire::FrameError::None);
    m.accept(line, now, f, log);
}

TEST(redundant_copies_are_delivered_once) {
    LineMerger m(kSession, 101, 8);
    Log log;
    send(m, log, 0, 101, {"a", "b"}, 100);
    send(m, log, 1, 101, {"a", "b"}, 350);
    CHECK_EQ(log.sequences(), std::string("101 102 "));
    CHECK_EQ(m.line(1).duplicates, 2U);
    CHECK(log.delays == (std::vector<std::uint64_t>{250, 250}));
}
TEST(partial_overlap_uses_only_the_new_suffix) {
    LineMerger m(kSession, 101, 8);
    Log log;
    send(m, log, 0, 101, {"a", "b", "c"});
    send(m, log, 1, 102, {"b", "c", "d", "e"});
    CHECK_EQ(log.sequences(), std::string("101 102 103 104 105 "));
}
TEST(the_other_line_fills_a_gap_without_repair) {
    LineMerger m(kSession, 101, 8);
    Log log;
    send(m, log, 0, 102, {"b"});
    CHECK(log.delivered.empty());
    CHECK_EQ(m.first_gap().first, 101U);
    CHECK_EQ(m.first_gap().count, 1U);
    send(m, log, 1, 101, {"a"});
    CHECK_EQ(log.sequences(), std::string("101 102 "));
    CHECK(m.complete());
    CHECK_EQ(m.first_gap().count, 0U);
}
TEST(a_heartbeat_reveals_a_lost_tail) {
    LineMerger m(kSession, 101, 8);
    Log log;
    send(m, log, 0, 101, {"a"});
    CHECK(m.complete());
    send(m, log, 0, 104, {});
    CHECK(!m.complete());
    CHECK_EQ(m.first_gap().first, 102U);
    CHECK_EQ(m.first_gap().count, 2U);
}
TEST(ring_aliases_do_not_collide) {
    LineMerger m(kSession, 101, 8);  // 105 and 113 share a slot
    Log log;
    send(m, log, 0, 105, {"early"});
    send(m, log, 1, 113, {"alias"});
    CHECK_EQ(m.line(1).beyond_window, 1U);
    send(m, log, 1, 101, {"a", "b", "c", "d"});
    CHECK_EQ(log.sequences(), std::string("101 102 103 104 105 "));
    CHECK_EQ(log.delivered.back().second, std::string("early"));
    CHECK_EQ(m.first_gap().first, 106U);
    CHECK_EQ(m.first_gap().count, 8U);  // 113 was never held, so it is still missing
}
TEST(conflicting_copies_block_until_a_trusted_repair) {
    LineMerger m(kSession, 101, 8);
    Log log;
    send(m, log, 0, 102, {"x"});
    send(m, log, 1, 102, {"y"});
    send(m, log, 0, 101, {"a"});
    CHECK_EQ(log.sequences(), std::string("101 "));  // neither copy of 102 is trusted
    REQUIRE(log.conflicts.size() == 1);
    CHECK_EQ(log.conflicts[0].held + log.conflicts[0].incoming, std::string("xy"));
    CHECK(!log.conflicts[0].delivered);
    CHECK_EQ(m.first_gap().first, 102U);
    const std::string truth = "y";
    CHECK(m.repair(102, std::as_bytes(std::span(truth)), log));
    CHECK_EQ(log.delivered.back().second, std::string("y"));
    CHECK(!m.repair(102, std::as_bytes(std::span(truth)), log));
}
TEST(a_conflict_after_delivery_is_reported_as_too_late) {
    LineMerger m(kSession, 101, 8);
    Log log;
    send(m, log, 0, 101, {"a"});
    send(m, log, 1, 101, {"z"});
    REQUIRE(log.conflicts.size() == 1);
    CHECK(log.conflicts[0].delivered);
    CHECK_EQ(log.sequences(), std::string("101 "));
}
TEST(old_copies_past_the_comparison_window_are_counted) {
    LineMerger m(kSession, 1, 2);
    Log log;
    send(m, log, 0, 1, {"a", "b", "c", "d"});
    CHECK_EQ(log.sequences(), std::string("1 2 "));  // a frame longer than the window cannot be held whole
    send(m, log, 0, 3, {"c", "d"});
    send(m, log, 1, 1, {"a"});
    CHECK_EQ(m.line(1).expired, 1U);
    CHECK_EQ(log.sequences(), std::string("1 2 3 4 "));
}
TEST(foreign_sessions_and_oversized_messages_do_not_deliver) {
    LineMerger m(kSession, 101, 8);
    Log log;
    send(m, log, 0, 101, {"a"}, 0, {'O', 'L', 'D'});
    CHECK_EQ(m.line(0).foreign_session, 1U);
    CHECK(m.complete());
    send(m, log, 0, 101, {std::string(51, 'q')});
    CHECK(log.delivered.empty());
    CHECK_EQ(m.first_gap().first, 101U);
}
TEST(any_arrival_order_yields_the_same_stream) {
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        std::mt19937_64 rng(seed);
        struct Send {
            std::size_t line;
            std::uint64_t first;
            std::vector<std::string> messages;
        };
        std::vector<Send> sends;
        std::vector<std::string> expected;
        for (std::uint64_t s = 1; s <= 60; ++s) expected.push_back("m" + std::to_string(s * seed));
        for (std::size_t line = 0; line < 2; ++line)
            for (std::uint64_t s = 1; s <= 60;) {
                const std::uint64_t n = std::min<std::uint64_t>(1 + rng() % 7, 61 - s);
                sends.push_back({line, s, {expected.begin() + static_cast<std::ptrdiff_t>(s - 1), expected.begin() + static_cast<std::ptrdiff_t>(s - 1 + n)}});
                s += n;
            }
        std::ranges::shuffle(sends, rng);
        LineMerger m(kSession, 1, 64);
        Log log;
        for (const auto& s : sends) send(m, log, s.line, s.first, s.messages);
        REQUIRE(log.delivered.size() == expected.size());
        bool same = true;
        for (std::size_t i = 0; i < expected.size(); ++i) same = same && log.delivered[i] == std::pair{std::uint64_t{i + 1}, expected[i]};
        CHECK(same);
        CHECK(log.conflicts.empty());
    }
}
BFTEST_MAIN()
