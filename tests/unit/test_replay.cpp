#include <unistd.h>

#include <algorithm>
#include <fstream>

#include "bftest.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/replay/timeline.hpp"
using namespace bf;
using namespace bf::replay;
namespace fs = std::filesystem;
using Buffer = std::vector<std::byte>;

struct Scratch {
    fs::path path;
    Scratch() {
        std::string pattern = (fs::temp_directory_path() / "bf-replay-XXXXXX").string();
        if (mkdtemp(pattern.data()) == nullptr) throw std::runtime_error("no scratch directory");
        path = pattern;
    }
    ~Scratch() { fs::remove_all(path); }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
};
static void put_file(const fs::path& p, wire::Bytes b) { std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); }
static Buffer get_file(const fs::path& p) { return *read_file(p); }

static const wire::Session kDay1{'D', '1'};
static const wire::Session kDay2{'D', '2'};
static const wire::Symbol kAlfa{'A'};
static JournalConfig config(std::uint64_t id = 9) {
    recovery::RecoveryLimits limits{.window = 16, .line_wait_ns = 10, .retransmit_timeout_ns = 40, .snapshot_timeout_ns = 100, .silence_ns = 5000};
    limits.executions_kept = 4;
    return {.id = id, .limits = limits, .partitions = {{kDay1, 1, {{kAlfa, {.max_orders = 64, .price_lo = {1}, .price_hi = {1000}, .id_lo = {1}, .id_hi = {1000}}}}}}};
}
static Input timer(std::uint64_t at) { return {.kind = InputKind::Timer, .at_ns = at, .attempt = 0, .bytes = {}}; }
static Input datagram(std::uint64_t at, wire::Bytes b) { return {.kind = InputKind::Datagram, .at_ns = at, .attempt = 0, .bytes = b}; }

// Thirty messages, two of them lost and repaired, an unanswered hole and a new session.
static std::uint64_t record_session(const fs::path& dir, std::size_t segment_bytes = 700) {
    std::vector<Buffer> messages;
    std::array<std::byte, wire::kMaxItchMessage> b{};
    const auto put = [&](wire::Bytes m) { messages.emplace_back(m.begin(), m.end()); };
    put(wire::encode_directory(1, kAlfa, 1, b));
    for (std::uint32_t i = 1; i < 30; ++i) {
        Event e = i % 3 == 2 ? make_reduce(0, i - 1, 2, ReduceReason::Execute) : make_add(0, i, i % 2 == 0 ? Side::Bid : Side::Ask, i % 2 == 0 ? 100 : 105, 10);
        e.instrument = {1};
        e.exchange_ns = {i * 100ULL};
        put(wire::encode_itch(e, kAlfa, b));
    }
    const auto frame = [&](std::uint64_t first, std::uint64_t last, const wire::Session& session = kDay1) {
        Buffer buffer(1400);
        wire::FrameWriter w(buffer, session);
        w.begin(first);
        for (auto s = first; s <= last; ++s) CHECK(w.append(messages[static_cast<std::size_t>(s - 1)]));
        const auto f = w.finish();
        return Buffer(f.begin(), f.end());
    };
    auto w = JournalWriter::create(dir, config(), {.segment_bytes = segment_bytes, .buffer_bytes = 256});
    if (!w) throw std::runtime_error(w.error().detail);
    std::uint64_t at = 100;
    const auto add = [&](Input i) {
        i.at_ns = at += 5;
        CHECK(w->append(i).has_value());
    };
    for (std::uint64_t s = 1; s <= 30; s += 2) {
        const auto f = frame(s, s + 1);
        if (s != 11 && s != 21) add(datagram(0, f));
        add(timer(0));
        if (s == 15) {  // attempt numbers count from the engine's own requests
            const auto repair = frame(11, 12);
            for (std::uint64_t attempt = 1; attempt < 6; ++attempt) add({.kind = InputKind::Retransmit, .attempt = attempt, .bytes = repair});
        }
        if (s == 17) CHECK(w->commit().has_value());
    }
    add({.kind = InputKind::Session, .attempt = 1, .bytes = std::as_bytes(std::span(kDay2))});
    add(datagram(0, frame(1, 9, kDay2)));
    CHECK(w->close().has_value());
    return w->next();
}

TEST(inputs_survive_the_round_trip) {
    const Scratch dir;
    const auto count = record_session(dir.path);
    auto j = Journal::open(dir.path);
    REQUIRE(j.has_value());
    CHECK_EQ(j->size(), count);
    CHECK(j->segments().size() > 2);
    CHECK(std::ranges::all_of(j->segments(), &SegmentInfo::complete));
    std::uint64_t last = 0;
    for (std::uint64_t i = 0; i < count; ++i) {
        const auto input = j->read(i);
        REQUIRE(input.has_value());
        CHECK(input->at_ns > last);
        last = input->at_ns;
    }
    CHECK(!j->read(count).has_value());
    CHECK_EQ(*j->count_until(0), 0U);
    CHECK_EQ(*j->count_until(j->read(7)->at_ns), 8U);
    CHECK_EQ(*j->count_until(~0ULL), count);
    CHECK(!JournalWriter::create(dir.path, config()).has_value());  // never overwrites
}
TEST(every_torn_write_leaves_a_readable_prefix) {
    const Scratch dir;
    {
        auto w = JournalWriter::create(dir.path, config());
        REQUIRE(w.has_value());
        for (std::uint64_t i = 0; i < 6; ++i) CHECK(w->append(timer(i)).has_value());
        CHECK(w->commit().has_value());
        for (std::uint64_t i = 6; i < 10; ++i) CHECK(w->append(timer(i)).has_value());
        CHECK(w->drain().has_value());
    }
    const auto segment = dir.path / "segment-00000000.bfj";
    const auto whole = get_file(segment);
    const std::size_t head = whole.size() - 11 * 40;  // ten timers and a commit marker, 40 bytes each
    for (std::size_t n = head; n <= whole.size(); ++n) {
        put_file(segment, wire::Bytes(whole).first(n));
        const auto j = Journal::open(dir.path);
        REQUIRE(j.has_value());
        const std::size_t records = (n - head) / 40;
        CHECK_EQ(j->size(), records <= 6 ? records : records - 1);
    }
    for (std::size_t n = 0; n < head; ++n) {
        put_file(segment, wire::Bytes(whole).first(n));
        CHECK(!Journal::open(dir.path).has_value());
    }
}
TEST(damage_before_a_commit_stops_reading_and_damage_after_it_is_dropped) {
    const Scratch dir;
    {
        auto w = JournalWriter::create(dir.path, config());
        REQUIRE(w.has_value());
        for (std::uint64_t i = 0; i < 6; ++i) CHECK(w->append(timer(i)).has_value());
        CHECK(w->commit().has_value());
        for (std::uint64_t i = 6; i < 10; ++i) CHECK(w->append(timer(i)).has_value());
        CHECK(w->drain().has_value());
    }
    const auto segment = dir.path / "segment-00000000.bfj";
    const auto whole = get_file(segment);
    const std::size_t committed = whole.size() - 5 * 40;
    for (std::size_t bit = 0; bit < whole.size() * 8; ++bit) {
        auto damaged = whole;
        damaged[bit / 8] ^= static_cast<std::byte>(1U << (bit % 8));
        put_file(segment, damaged);
        const auto j = Journal::open(dir.path);
        if (bit / 8 < committed) CHECK(!j.has_value());
        else CHECK(j.has_value() && j->size() >= 6 && j->size() < 10 && j->segments()[0].dropped_bytes > 0);
    }
}
TEST(completed_segments_are_checked_in_full_and_must_all_be_present) {
    const Scratch dir;
    const auto count = record_session(dir.path);
    const auto middle = dir.path / "segment-00000001.bfj";
    const auto whole = get_file(middle);
    auto damaged = whole;
    damaged[damaged.size() / 2] ^= std::byte{1};
    put_file(middle, damaged);
    auto j = Journal::open(dir.path);
    REQUIRE(j.has_value());
    const auto first = j->segments()[1].first;
    CHECK(j->read(first - 1).has_value());
    CHECK(!j->read(first).has_value());
    fs::remove(middle);
    CHECK(!Journal::open(dir.path).has_value());
    put_file(middle, whole);
    CHECK_EQ(Journal::open(dir.path)->size(), count);
}
TEST(a_restarted_writer_continues_after_the_torn_tail) {
    const Scratch dir;
    const auto segment = dir.path / "segment-00000000.bfj";
    {
        auto w = JournalWriter::create(dir.path, config());
        REQUIRE(w.has_value());
        for (std::uint64_t i = 0; i < 5; ++i) CHECK(w->append(timer(i)).has_value());
        CHECK(w->commit().has_value());
    }
    auto torn = get_file(segment);
    torn.resize(torn.size() + 17, std::byte{0xAB});
    put_file(segment, torn);
    {
        auto w = JournalWriter::resume(dir.path);
        REQUIRE(w.has_value());
        CHECK_EQ(w->next(), 5U);
        CHECK(!w->append(timer(3)).has_value());  // time may not run back across the restart either
        CHECK_EQ(*w->append(timer(9)), 5U);
        CHECK(w->close().has_value());
        CHECK(!w->append(timer(10)).has_value());
    }
    CHECK(get_file(segment) == torn);  // old bytes are left alone
    auto j = Journal::open(dir.path);
    REQUIRE(j.has_value());
    CHECK_EQ(j->size(), 6U);
    CHECK_EQ(j->read(5)->at_ns, 9U);
}
TEST(sampling_drops_with_a_count_and_cannot_be_replayed) {
    const Scratch dir;
    auto w = JournalWriter::create(dir.path, config(), {.mode = CaptureMode::Sampled, .buffer_bytes = 80});
    REQUIRE(w.has_value());
    for (std::uint64_t i = 0; i < 5; ++i) CHECK(w->append(timer(i)).has_value());
    CHECK_EQ(w->dropped(), 3U);
    CHECK_EQ(w->stalls(), 0U);
    CHECK(w->drain().has_value());
    CHECK(w->append(timer(9)).has_value());
    CHECK(w->close().has_value());
    auto j = Journal::open(dir.path);
    REQUIRE(j.has_value());
    CHECK_EQ(j->size(), 4U);
    CHECK(j->read(2)->kind == InputKind::Loss);
    CHECK_EQ(j->read(2)->attempt, 3U);
    CHECK(!Timeline::open(dir.path).has_value());
}
TEST(lossless_capture_stalls_instead_of_dropping) {
    const Scratch dir;
    auto w = JournalWriter::create(dir.path, config(), {.buffer_bytes = 80});
    REQUIRE(w.has_value());
    for (std::uint64_t i = 0; i < 9; ++i) CHECK(w->append(timer(i)).has_value());
    CHECK(w->stalls() > 0);
    CHECK_EQ(w->dropped(), 0U);
    CHECK(w->close().has_value());
    CHECK_EQ(Journal::open(dir.path)->size(), 9U);
}

TEST(every_position_can_be_reached_from_every_other) {
    const Scratch dir;
    const auto count = record_session(dir.path);
    auto t = Timeline::open(dir.path);
    REQUIRE(t.has_value());
    std::vector<Buffer> expected{t->state()};
    std::string states;
    while (*t->step()) {
        expected.push_back(t->state());
        for (const auto& c : t->partition(0).transitions) states += std::string(to_string(c.to)) + " ";
    }
    CHECK_EQ(states, std::string("WARMING READY SUSPECT REPAIRING READY SUSPECT REPAIRING WARMING READY "));
    REQUIRE(expected.size() == count + 1);
    REQUIRE(t->write_checkpoints(4).has_value());
    CHECK_EQ(t->checkpoints().size(), (count + 3) / 4);
    for (std::uint64_t from = 0; from <= count; ++from)
        for (std::uint64_t to = 0; to <= count; ++to) {
            REQUIRE(t->seek(from).has_value());
            const auto r = t->seek(to);
            REQUIRE(r.has_value());
            CHECK(r->replayed <= 4);
            CHECK(t->state() == expected[static_cast<std::size_t>(to)]);
        }
}
TEST(messages_and_times_are_found) {
    const Scratch dir;
    record_session(dir.path);
    auto t = Timeline::open(dir.path);
    REQUIRE(t.has_value());
    for (const bool indexed : {false, true}) {
        if (indexed) CHECK(t->write_checkpoints(5).has_value());
        REQUIRE(t->seek_message(0, kDay1, 14).has_value());
        CHECK_EQ(t->partition(0).view().next, 17U);  // 14 waited for the repair of 11, which released all up to 16
        const auto at = t->position();
        CHECK(t->seek(at - 1).has_value());
        CHECK(t->partition(0).view().next <= 14);
        CHECK(!t->seek_message(0, kDay1, 21).has_value());  // lost and never repaired
        CHECK(t->seek_message(0, kDay2, 3).has_value());
        CHECK(t->partition(0).view().session == kDay2);
        CHECK(!t->seek_message(0, {'X'}, 1).has_value());
        CHECK(t->seek_time(120).has_value());
        CHECK(t->now_ns() == 120);
        CHECK(!t->seek(t->size() + 1).has_value());
    }
}
TEST(damaged_checkpoints_and_index_cost_time_not_correctness) {
    const Scratch dir;
    const auto count = record_session(dir.path);
    Buffer expected;
    {
        auto t = Timeline::open(dir.path);
        CHECK(t->write_checkpoints(8).has_value());
        CHECK(t->seek(count - 1).has_value());
        expected = t->state();
        CHECK(!Timeline::open(dir.path)->index_rebuilt());
    }
    const auto index = dir.path / "index.bfi";
    const auto good_index = get_file(index);
    const auto check = [&](bool rebuilt, bool skipped) {
        auto t = Timeline::open(dir.path);
        REQUIRE(t.has_value());
        CHECK_EQ(t->index_rebuilt(), rebuilt);
        const auto r = t->seek(count - 1);
        REQUIRE(r.has_value());
        CHECK_EQ(r->skipped > 0, skipped);
        CHECK(t->state() == expected);
    };
    for (std::size_t i = 0; i < good_index.size(); i += 5) {
        auto bad = good_index;
        bad[i] ^= std::byte{0x10};
        put_file(index, bad);
        check(true, false);
    }
    fs::remove(index);
    check(true, false);
    check(false, false);  // the rebuilt index was published
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(dir.path))
        if (e.path().extension() == ".bfc") files.push_back(e.path());
    std::ranges::sort(files);
    const auto newest = files[files.size() - 2];  // the one a seek to count - 1 uses
    const auto good = get_file(newest);
    auto bad = good;
    bad[bad.size() / 2] ^= std::byte{1};
    put_file(newest, bad);
    check(false, true);
    put_file(newest, wire::Bytes(good).first(good.size() / 2));
    check(true, false);  // its size betrays it before it is opened
    put_file(newest, good);
    auto partial = newest;
    partial += ".partial";
    put_file(partial, wire::Bytes(good).first(10));  // a crash before the rename
    check(true, false);
    check(false, false);
}
TEST(checkpoints_of_another_recording_are_refused) {
    const Scratch a;
    const Scratch b;
    record_session(a.path);
    record_session(b.path);
    CHECK(Timeline::open(a.path)->write_checkpoints(8).has_value());
    // Same configuration and id but other inputs: only the record checksum tells them apart.
    {
        auto w = JournalWriter::create(b.path / "other", config());
        for (std::uint64_t i = 0; i < 40; ++i) CHECK(w->append(timer(i)).has_value());
        CHECK(w->close().has_value());
    }
    for (const auto& e : fs::directory_iterator(a.path))
        if (e.path().extension() == ".bfc") fs::copy(e.path(), b.path / "other" / e.path().filename());
    auto t = Timeline::open(b.path / "other");
    REQUIRE(t.has_value());
    const auto r = t->seek(20);
    REQUIRE(r.has_value());
    CHECK(r->skipped > 0 && !r->restored);
    CHECK_EQ(t->partition(0).view().next, 1U);
}
BFTEST_MAIN()
