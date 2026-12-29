#include <sys/resource.h>
#include <unistd.h>

#include <csignal>
#include <random>

#include "bftest.hpp"
#include "bookforge/replay/background_journal.hpp"
using namespace bf;
using namespace bf::replay;
namespace fs = std::filesystem;

namespace {
struct Scratch {
    Scratch() {
        std::string name = (fs::temp_directory_path() / "bf-background-XXXXXX").string();
        if (::mkdtemp(name.data()) == nullptr) throw std::runtime_error("no scratch directory");
        path = name;
    }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
    ~Scratch() { fs::remove_all(path); }
    fs::path path;
};
JournalConfig config() { return {.id = 9, .limits = {}, .partitions = {{.session = {'B'}, .first = 1, .instruments = {}}}}; }
std::vector<std::byte> bytes_of(std::uint64_t n, std::size_t size) {
    std::vector<std::byte> b(size);
    for (std::size_t i = 0; i < size; ++i) b[i] = static_cast<std::byte>(n * 31 + i);
    return b;
}
Input input(std::uint64_t n, const std::vector<std::byte>& b) {
    return {.kind = InputKind::Datagram, .partition = 0, .line = static_cast<std::uint8_t>(n % 2), .at_ns = n * 10, .attempt = n, .bytes = b};
}
std::vector<std::byte> contents(const fs::path& dir) {
    std::vector<std::byte> all;
    std::vector<fs::path> files;
    for (const auto& f : fs::directory_iterator(dir)) files.push_back(f.path());
    std::ranges::sort(files);
    for (const auto& f : files) {
        const auto b = read_file(f);
        if (!b) throw std::runtime_error(b.error().detail);
        all.insert(all.end(), b->begin(), b->end());
    }
    return all;
}
}  // namespace

TEST(the_files_are_those_of_the_direct_writer) {
    // A small ring wraps often and fills up; some inputs are larger than half of it.
    const Scratch a, b;
    const WriterOptions small{.segment_bytes = 40'000, .buffer_bytes = 2048};
    auto direct = JournalWriter::create(a.path, config(), small);
    auto background = BackgroundJournal::create(b.path, config(), {.writer = small, .ring_bytes = 4096});
    REQUIRE(direct.has_value() && background.has_value());
    std::mt19937_64 rng(5);
    for (std::uint64_t n = 0; n < 5000; ++n) {
        const auto data = bytes_of(n, n % 97 == 0 ? 3000 + rng() % 9000 : rng() % 300);
        const auto one = direct->append(input(n, data)), two = background->append(input(n, data));
        CHECK(one.has_value() && two.has_value() && *one == *two);
        if (rng() % 50 == 0) CHECK(direct->commit().has_value() && background->request_commit().has_value());
    }
    CHECK(background->stalls() > 0);
    CHECK(direct->close().has_value() && background->close().has_value());
    CHECK_EQ(background->durable(), 5000U);
    CHECK(contents(a.path) == contents(b.path));
}
TEST(durable_never_runs_ahead_and_a_commit_waits_for_it) {
    const Scratch dir;
    auto j = BackgroundJournal::create(dir.path, config());
    REQUIRE(j.has_value());
    const auto data = bytes_of(1, 50);
    for (std::uint64_t n = 0; n < 100; ++n) CHECK(j->append(input(n, data)).has_value());
    CHECK_EQ(j->durable(), 0U);  // nobody asked
    CHECK(j->commit().has_value());
    CHECK_EQ(j->durable(), 100U);
    CHECK_EQ(Journal::open(dir.path)->size(), 100U);
    CHECK(j->append(input(100, data)).has_value());
    CHECK_EQ(j->durable(), 100U);
}
TEST(a_journal_left_open_is_written_and_can_be_resumed) {
    const Scratch dir;
    const auto data = bytes_of(1, 50);
    {
        auto j = BackgroundJournal::create(dir.path, config());
        REQUIRE(j.has_value());
        for (std::uint64_t n = 0; n < 10; ++n) CHECK(j->append(input(n, data)).has_value());
        auto moved = std::move(*j);
        CHECK(moved.append(input(10, data)).has_value());
    }
    auto j = BackgroundJournal::resume(dir.path);
    REQUIRE(j.has_value());
    CHECK(j->next() == 11 && j->durable() == 11);
    CHECK(!j->append(input(9, data)).has_value());  // runs back in time
    CHECK_EQ(j->next(), 11U);
    CHECK(j->append(input(11, data)).has_value() && j->close().has_value());
    CHECK(!j->append(input(12, data)).has_value() && !j->commit().has_value() && !j->close().has_value());
    CHECK_EQ(Journal::open(dir.path)->size(), 12U);
}
TEST(a_failed_disk_reaches_the_caller_and_nothing_hangs) {
    const Scratch dir;
    auto j = BackgroundJournal::create(dir.path, config(), {.ring_bytes = 4096});
    REQUIRE(j.has_value());
    const auto data = bytes_of(1, 200);
    CHECK(j->append(input(0, data)).has_value() && j->commit().has_value());
    std::signal(SIGXFSZ, SIG_IGN);  // the write then fails like one on a full disk
    rlimit before{};
    REQUIRE(::getrlimit(RLIMIT_FSIZE, &before) == 0);
    const rlimit none{500, before.rlim_max};
    REQUIRE(::setrlimit(RLIMIT_FSIZE, &none) == 0);
    bool healthy = true;
    for (std::uint64_t n = 1; healthy && n < 100'000; ++n) healthy = j->append(input(n, data)).has_value();
    CHECK(!healthy);
    CHECK(!j->commit().has_value());
    CHECK(!j->append(input(200'000, bytes_of(1, 9000))).has_value());
    CHECK(!j->close().has_value());
    REQUIRE(::setrlimit(RLIMIT_FSIZE, &before) == 0);
    CHECK_EQ(j->durable(), 1U);
    CHECK_EQ(Journal::open(dir.path)->size() >= 1, true);
}
TEST(unusable_options_are_refused) {
    const Scratch dir;
    CHECK(!BackgroundJournal::create(dir.path / "a", config(), {.writer = {.mode = CaptureMode::Sampled}}).has_value());
    CHECK(!BackgroundJournal::create(dir.path / "b", config(), {.cpu = 100'000}).has_value());
    CHECK(!BackgroundJournal::create("/proc/bookforge", config()).has_value());
    CHECK(!BackgroundJournal::resume(dir.path / "c").has_value());
}
BFTEST_MAIN()
