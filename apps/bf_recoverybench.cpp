// bf_recoverybench: native time to repair one partition from memory.
//   bf_recoverybench TRACE.bfev gap|snapshot [--trials N]
// gap       both lines lose 1 to 64 messages while up to 1024 later ones wait; timed from the last
//           missing message to READY, waiting messages included.
// snapshot  the whole trace prefix is rebuilt; decode, book construction, validation and swap are timed.
// Network waits are excluded: they belong to the server, not to this code. Prints one JSON object.
#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>

#include "bookforge/engine/engine_book.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/recovery/partition.hpp"

namespace {
using namespace bf;
using namespace bf::recovery;
using Clock = std::chrono::steady_clock;
using Buffer = std::vector<std::byte>;
constexpr wire::Session kSession{'B', 'E', 'N', 'C', 'H'};
constexpr wire::Symbol kSymbol{'S', 'I', 'M', 'A'};

int die(const std::string& message) {
    std::cerr << "bf_recoverybench: " << message << '\n';
    return 2;
}
std::vector<Buffer> frames(const std::vector<Buffer>& messages, std::uint64_t first, std::uint64_t last) {
    std::vector<Buffer> out;
    std::array<std::byte, 1400> scratch{};
    wire::FrameWriter w(scratch, kSession);
    for (std::uint64_t s = first; s <= last;) {
        w.begin(s);
        while (s <= last && w.append(messages[s - 1])) ++s;
        const auto f = w.finish();
        out.emplace_back(f.begin(), f.end());
    }
    return out;
}

int run(int argc, char** argv) {
    if (argc != 3 && argc != 5) return die("expected TRACE.bfev gap|snapshot [--trials N]");
    const std::string mode = argv[2];
    std::uint64_t trials = mode == "gap" ? 4000 : 200;
    if (argc == 5) {
        const auto n = parse_u64(argv[4]);
        if (std::string(argv[3]) != "--trials" || !n || *n == 0) return die("invalid --trials");
        trials = *n;
    }
    if (mode != "gap" && mode != "snapshot") return die("mode must be gap or snapshot");
    const auto file = read_event_file(argv[1]);
    if (!file) return die(file.error().detail);

    std::vector<Buffer> messages;
    std::array<std::byte, wire::kMaxItchMessage> b{};
    const auto put = [&](wire::Bytes bytes) { messages.emplace_back(bytes.begin(), bytes.end()); };
    put(wire::encode_directory(1, kSymbol, 1, b));
    for (Event e : file->events) {
        e.instrument = {1};
        e.exchange_ns.v %= wire::kNanosPerDay;
        put(wire::encode_itch(e, kSymbol, b));
    }
    RecoveryLimits limits;
    limits.line_wait_ns = 1;
    Partition<engine::EngineBook> partition(0, kSession, 1, {{kSymbol, file->config}}, limits);
    std::vector<std::uint64_t> samples;
    samples.reserve(trials);
    const auto took = [](Clock::time_point from) { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - from).count()); };
    const auto ready = [&] { return partition.view().state == FeedState::Ready; };

    std::uint64_t now = 1;
    for (const auto& f : frames(messages, 1, file->prefill + 1)) partition.on_datagram(0, ++now, f);
    if (!ready()) return die("the opening state did not load");
    std::uint64_t bytes = 0;
    if (mode == "gap") {
        std::mt19937_64 rng(1);
        for (std::uint64_t t = 0; t < trials; ++t) {
            const std::uint64_t first = partition.view().next;
            const std::uint64_t missing = 1 + rng() % 64;
            const std::uint64_t waiting = 1 + rng() % 1024;
            if (first + missing + waiting > messages.size()) return die("the trace is too short for this many trials");
            for (const auto& f : frames(messages, first + missing, first + missing + waiting - 1)) partition.on_datagram(0, ++now, f);
            partition.on_timer(now += 2);
            if (partition.requests.empty()) return die("no request was made");
            const auto attempt = partition.requests.back().attempt;
            partition.requests.clear();
            if (missing > 1)
                for (const auto& f : frames(messages, first, first + missing - 2)) partition.on_retransmit(attempt, now, f);
            const auto last = frames(messages, first + missing - 1, first + missing - 1);
            if (ready()) return die("ready before the repair was complete");
            const auto start = Clock::now();
            partition.on_retransmit(attempt, ++now, last[0]);
            samples.push_back(took(start));
            if (!ready() || partition.view().next != first + missing + waiting) return die("the repair did not complete");
        }
    } else {
        const Snapshot truth{.partition = 0, .session = kSession, .next = partition.view().next, .generation = 1, .exchange_ns = partition.view().exchange_ns,
                             .instruments = {{1, kSymbol, TradingStatus::Trading, partition.book(0).export_canonical()}}};
        const Buffer encoded = encode_snapshot(truth);
        bytes = encoded.size();
        for (std::uint64_t t = 0; t < trials; ++t) {
            partition.rebuild(++now);
            const auto attempt = partition.requests.back().attempt;
            const auto start = Clock::now();
            const auto refused = partition.on_snapshot(attempt, ++now, encoded);
            samples.push_back(took(start));
            if (refused != SnapshotError::None || !ready()) return die(std::string("the rebuild was refused: ") + to_string(refused));
        }
        if (partition.book(0).export_canonical() != truth.instruments[0].book) return die("the rebuilt book differs");
    }
    std::ranges::sort(samples);
    const auto at = [&](std::uint64_t permille) { return samples[(samples.size() * permille + 999) / 1000 - 1]; };
    std::cout << "{\"mode\":\"" << mode << "\",\"trials\":" << samples.size() << ",\"live_orders\":" << partition.book(0).live_orders() << ",\"snapshot_bytes\":" << bytes
              << ",\"ns\":{\"p50\":" << at(500) << ",\"p95\":" << at(950) << ",\"p99\":" << at(990) << ",\"max\":" << samples.back() << "}}\n";
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        return die(e.what());
    }
}
