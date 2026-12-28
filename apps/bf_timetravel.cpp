// bf_timetravel: moves through a recorded session.
//   bf_timetravel info DIR
//   bf_timetravel checkpoint DIR --every N
//   bf_timetravel verify-seeks DIR [--count N] [--seed S]
//   bf_timetravel states DIR            reads positions from stdin, prints one JSON state per line
//   bf_timetravel compare DIR DIR
//   bf_timetravel shell DIR             reads commands from stdin; "help" lists them
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <random>
#include <sstream>
#include <thread>

#include "bookforge/domain/decimal.hpp"
#include "bookforge/replay/timeline.hpp"

namespace {
using namespace bf;
using namespace bf::replay;
using Clock = std::chrono::steady_clock;

int die(const std::string& message) {
    std::cerr << "bf_timetravel: " << message << '\n';
    return 2;
}
template <class T>
T must(Result<T> r) {
    if (!r) throw std::runtime_error(r.error().detail);
    return std::move(*r);
}
std::string name(const wire::Session& s) { return {s.data(), std::ranges::find(s, '\0')}; }
std::uint64_t since(Clock::time_point start) { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count()); }

void print_state(const Timeline& t, bool books) {
    std::cout << "{\"position\":" << t.position() << ",\"at_ns\":" << t.now_ns() << ",\"partitions\":[";
    for (std::size_t i = 0; i < t.partitions(); ++i) {
        const auto& p = t.partition(i);
        const auto& v = p.view();
        const auto gap = p.gap();
        std::cout << (i == 0 ? "" : ",") << "{\"session\":\"" << name(v.session) << "\",\"state\":\"" << to_string(v.state) << "\",\"cause\":\"" << to_string(v.cause)
                  << "\",\"generation\":" << v.generation << ",\"next\":" << v.next << ",\"missing\":" << gap.count << ",\"instruments\":[";
        for (std::size_t k = 0; k < v.status.size(); ++k) {
            const auto bid = p.book(k).top(Side::Bid).value_or(LevelView{});
            const auto ask = p.book(k).top(Side::Ask).value_or(LevelView{});
            std::cout << (k == 0 ? "" : ",") << "{\"top\":[" << bid.price.v << ',' << bid.quantity.v << ',' << ask.price.v << ',' << ask.quantity.v << "],\"orders\":" << p.book(k).live_orders();
            if (books) std::cout << ",\"book\":" << to_json(p.book(k).export_canonical());
            std::cout << '}';
        }
        std::cout << "]}";
    }
    std::cout << "]}\n";
}

int info(const std::string& dir) {
    const auto t = must(Timeline::open(dir));
    std::uint64_t bytes = 0;
    std::uint64_t dropped = 0;
    for (const auto& s : t.journal().segments()) {
        bytes += s.bytes;
        dropped += s.dropped_bytes;
    }
    std::uint64_t checkpoint_bytes = 0;
    for (const auto& c : t.checkpoints()) checkpoint_bytes += c.bytes;
    std::cout << "{\"inputs\":" << t.size() << ",\"segments\":" << t.journal().segments().size() << ",\"bytes\":" << bytes << ",\"interrupted_tail_bytes\":" << dropped
              << ",\"partitions\":" << t.partitions() << ",\"checkpoints\":" << t.checkpoints().size() << ",\"checkpoint_bytes\":" << checkpoint_bytes
              << ",\"index_rebuilt\":" << (t.index_rebuilt() ? "true" : "false") << "}\n";
    return 0;
}

// One timeline only moves forward from the start. The other jumps somewhere random and then to each
// target. Both must hold byte-identical complete state. Half of the targets are chosen while a
// partition is uncertain, if the journal has such moments.
int verify_seeks(const std::string& dir, std::uint64_t count, std::uint64_t seed) {
    auto forward = must(Timeline::open(dir));
    auto jumper = must(Timeline::open(dir));
    std::vector<std::uint64_t> uncertain;
    while (must(forward.step()))
        for (std::size_t i = 0; i < forward.partitions(); ++i) {
            const auto s = forward.partition(i).view().state;
            if (s == recovery::FeedState::Suspect || s == recovery::FeedState::Repairing || s == recovery::FeedState::Rebuilding) {
                uncertain.push_back(forward.position());
                break;
            }
        }
    std::mt19937_64 rng(seed);
    std::vector<std::uint64_t> targets;
    for (std::uint64_t i = 0; i < count; ++i) targets.push_back(i % 2 == 0 && !uncertain.empty() ? uncertain[rng() % uncertain.size()] : rng() % (forward.size() + 1));
    std::ranges::sort(targets);
    const auto inside = static_cast<std::uint64_t>(std::ranges::count_if(targets, [&](std::uint64_t t) { return std::ranges::binary_search(uncertain, t); }));
    auto replay = must(Timeline::open(dir));
    std::vector<std::uint64_t> took;
    std::uint64_t replayed = 0;
    std::uint64_t restored = 0;
    std::uint64_t most = 0;
    std::uint64_t compared = 0;
    for (const std::uint64_t target : targets) {
        while (replay.position() < target) must(replay.step());
        must(jumper.seek(rng() % (jumper.size() + 1)));
        const auto start = Clock::now();
        const auto r = must(jumper.seek(target));
        took.push_back(since(start));
        replayed += r.replayed;
        most = std::max(most, r.replayed);
        restored += r.restored ? 1U : 0U;
        const auto expected = replay.state();
        compared += expected.size();
        if (jumper.state() != expected || jumper.now_ns() != replay.now_ns()) {
            std::cout << "{\"verdict\":\"MISMATCH\",\"position\":" << target << ",\"replayed\":" << r.replayed << "}\n";
            return 1;
        }
    }
    std::ranges::sort(took);
    const auto at = [&](std::uint64_t percent) { return took.empty() ? 0 : took[(took.size() * percent + 99) / 100 - 1]; };
    std::uint64_t bytes = 0;
    for (const auto& c : jumper.checkpoints()) bytes += c.bytes;
    std::cout << "{\"verdict\":\"MATCH\",\"seeks\":" << targets.size() << ",\"inside_a_gap\":" << inside << ",\"bytes_compared\":" << compared << ",\"restored_from_checkpoint\":" << restored
              << ",\"mean_replayed\":" << (targets.empty() ? 0 : replayed / targets.size()) << ",\"max_replayed\":" << most << ",\"checkpoints\":" << jumper.checkpoints().size()
              << ",\"checkpoint_bytes\":" << bytes << ",\"seek_ns\":{\"p50\":" << at(50) << ",\"p99\":" << at(99) << ",\"max\":" << at(100) << "}}\n";
    return 0;
}

int states(const std::string& dir) {
    auto t = must(Timeline::open(dir));
    for (std::string line; std::getline(std::cin, line);) {
        const auto position = parse_u64(line);
        if (!position) return die("positions must be numbers");
        must(t.seek(*position));
        print_state(t, true);
    }
    return 0;
}

// Two recordings of one market differ in what was lost and repaired. Reported are the first input
// that differs, the first position where the complete state does, and whether the final books agree.
int compare(const std::string& left, const std::string& right) {
    auto a = must(Timeline::open(left));
    auto b = must(Timeline::open(right));
    if (a.partitions() != b.partitions()) return die("the journals have different partitions");
    std::string first_input = "null";
    std::string first_state = "null";
    while (a.position() < a.size() && b.position() < b.size()) {
        if (first_input == "null") {
            const auto x = must(a.peek());
            const auto y = must(b.peek());
            if (x.kind != y.kind || x.partition != y.partition || x.line != y.line || x.at_ns != y.at_ns || x.attempt != y.attempt || !std::ranges::equal(x.bytes, y.bytes))
                first_input = std::to_string(a.position());
        }
        must(a.step());
        must(b.step());
        // Equal inputs cannot give different states, so comparing starts at the first difference.
        if (first_input != "null" && a.state() != b.state()) {
            first_state = std::to_string(a.position());
            break;
        }
    }
    must(a.seek(a.size()));
    must(b.seek(b.size()));
    std::cout << "{\"inputs\":[" << a.size() << ',' << b.size() << "],\"first_different_input\":" << first_input << ",\"first_different_state\":" << first_state << ",\"final\":[";
    for (std::size_t i = 0; i < a.partitions(); ++i) {
        const auto& p = a.partition(i);
        const auto& q = b.partition(i);
        bool same = p.view().session == q.view().session && p.view().next == q.view().next && p.view().status.size() == q.view().status.size();
        for (std::size_t k = 0; same && k < p.view().status.size(); ++k) same = p.book(k).export_canonical() == q.book(k).export_canonical();
        std::cout << (i == 0 ? "" : ",") << "{\"next\":[" << p.view().next << ',' << q.view().next << "],\"generation\":[" << p.view().generation << ',' << q.view().generation
                  << "],\"books_equal\":" << (same ? "true" : "false") << '}';
    }
    std::cout << "]}\n";
    return 0;
}

bool command_waiting() {
    pollfd p{STDIN_FILENO, POLLIN, 0};
    return std::cin.rdbuf()->in_avail() > 0 || ::poll(&p, 1, 0) > 0;
}
void show_transitions(const Timeline& t) {
    for (std::size_t i = 0; i < t.partitions(); ++i)
        for (const auto& c : t.partition(i).transitions)
            std::cout << "{\"position\":" << t.position() << ",\"at_ns\":" << c.at_ns << ",\"partition\":" << i << ",\"from\":\"" << to_string(c.from) << "\",\"to\":\"" << to_string(c.to)
                      << "\",\"cause\":\"" << to_string(c.cause) << "\",\"next\":" << c.next << "}\n";
}
// Paces inputs by their recorded times until the end or the next command, whichever comes first.
void play(Timeline& t, std::uint64_t speed_percent) {
    const auto start = Clock::now();
    const std::uint64_t from = t.now_ns();
    while (t.position() < t.size()) {
        const auto due = start + std::chrono::nanoseconds((must(t.peek()).at_ns - from) * 100 / speed_percent);
        while (due > Clock::now()) {
            if (command_waiting()) return;
            std::this_thread::sleep_for(std::min<Clock::duration>(due - Clock::now(), std::chrono::milliseconds(20)));
        }
        if (command_waiting()) return;
        must(t.step());
        show_transitions(t);
        std::cout.flush();
    }
}
int shell(const std::string& dir) {
    auto t = must(Timeline::open(dir));
    print_state(t, false);
    std::cout.flush();
    for (std::string line; std::getline(std::cin, line);) {
        std::istringstream words(line);
        std::string command;
        std::vector<std::string> args;
        words >> command;
        for (std::string w; words >> w;) args.push_back(w);
        const auto number = [&](std::size_t i, std::uint64_t fallback) -> std::uint64_t {
            if (i >= args.size()) return fallback;
            const auto n = parse_u64(args[i]);
            if (!n) throw std::invalid_argument(args[i] + " is not a number");
            return *n;
        };
        try {
            if (command == "quit") return 0;
            if (command == "help") {
                std::cout << "step [N] | back [N] | seek POSITION | time NS | message PARTITION SESSION SEQUENCE | play [PERCENT] | pause | book | quit\n";
                continue;
            }
            if (command == "step") {
                for (std::uint64_t i = number(0, 1); i > 0 && must(t.step()); --i) show_transitions(t);
            } else if (command == "back") {
                must(t.seek(t.position() - std::min(t.position(), number(0, 1))));
            } else if (command == "seek" && args.size() == 1) {
                must(t.seek(number(0, 0)));
            } else if (command == "time" && args.size() == 1) {
                must(t.seek_time(number(0, 0)));
            } else if (command == "message" && args.size() == 3 && args[1].size() <= 10) {
                wire::Session session{};
                std::ranges::copy(args[1], session.begin());
                must(t.seek_message(static_cast<std::size_t>(number(0, 0)), session, number(2, 0)));
            } else if (command == "play") {
                if (number(0, 100) == 0) throw std::invalid_argument("speed must be positive");
                play(t, number(0, 100));
            } else if (command != "pause" && command != "book") {
                throw std::invalid_argument("unknown command; try help");
            }
            print_state(t, command == "book");
        } catch (const std::exception& e) {
            std::cout << "error: " << e.what() << '\n';
        }
        std::cout.flush();
    }
    return 0;
}

int run(int argc, char** argv) {
    if (argc < 3) return die("expected a command and a journal directory");
    const std::string command = argv[1];
    const std::string dir = argv[2];
    if (command == "info" && argc == 3) return info(dir);
    if (command == "states" && argc == 3) return states(dir);
    if (command == "shell" && argc == 3) return shell(dir);
    if (command == "compare" && argc == 4) return compare(dir, argv[3]);
    std::uint64_t every = 0;
    std::uint64_t count = 1000;
    std::uint64_t seed = 1;
    for (int i = 3; i + 1 < argc; i += 2) {
        const std::string option = argv[i];
        const auto n = parse_u64(argv[i + 1]);
        if (!n || (option != "--every" && option != "--count" && option != "--seed")) return die("invalid option " + option);
        (option == "--every" ? every : option == "--count" ? count : seed) = *n;
    }
    if (argc % 2 == 0) return die("missing option value");
    if (command == "verify-seeks") return verify_seeks(dir, count, seed);
    if (command == "checkpoint") {
        auto t = must(Timeline::open(dir));
        must(t.write_checkpoints(every));
        return info(dir);
    }
    return die("unknown command " + command);
}
}  // namespace

int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);  // lets command_waiting() see input that is already buffered
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        return die(e.what());
    }
}
