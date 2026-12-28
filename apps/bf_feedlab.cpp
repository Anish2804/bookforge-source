// bf_feedlab: sends one ITCH session over two independently impaired UDP lines on this host,
// merges what arrives and compares the resulting book with the clean trace.
//   bf_feedlab TRACE.bfev [--transport unicast|multicast] [--seed N] [--rate MESSAGES_PER_S]
//              [--window N] [--rcvbuf BYTES] [--loss-a P --loss-b P --duplicate P --reorder P --cut P]
// Fault probabilities are per million datagrams and drawn from the seed before anything is sent.
// The schedule is hidden from the receiver and used only to judge its result.
#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <random>
#include <thread>

#include "bookforge/book/hand_ladder.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/feed/line_merger.hpp"
#include "bookforge/net/udp.hpp"

namespace {
using Clock = std::chrono::steady_clock;
using Buffer = std::vector<std::byte>;

constexpr bf::wire::Session kSession{'B', 'F', 'L', 'A', 'B', '0', '0', '0', '0', '1'};
constexpr bf::wire::Symbol kSymbol{'S', 'I', 'M', 'A', ' ', ' ', ' ', ' '};
constexpr std::uint16_t kLocate = 1;
constexpr std::size_t kMaxPayload = 1400;  // below a 1500-byte Ethernet MTU after IP and UDP headers

int die(const std::string& message) {
    std::cerr << "bf_feedlab: " << message << '\n';
    return 2;
}
template <class T>
T must(bf::Result<T> r) {
    if (!r) throw std::runtime_error(std::string(bf::to_string(r.error().code)) + ": " + r.error().detail);
    return std::move(*r);
}
std::uint64_t since(Clock::time_point start) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
}

struct Faults {
    std::uint64_t loss = 0, duplicate = 0, reorder = 0, cut = 0;  // per million datagrams
};
struct Planned {
    Buffer bytes;
    std::uint64_t due_ns = 0;
};
struct Line {
    std::vector<Planned> sends;     // what actually goes on the wire, in order
    std::vector<bool> unavailable;  // by sequence: this line never carries a usable copy
    std::uint64_t datagrams = 0, lost = 0, duplicated = 0, reordered = 0, cut = 0;
    std::uint64_t sent = 0, send_failures = 0;
};

// Each line packs the same messages differently, as redundant publishers may.
Line plan(const std::vector<Buffer>& messages, const Faults& faults, std::uint64_t seed, double ns_per_message) {
    std::mt19937_64 rng(seed);
    const auto hit = [&rng](std::uint64_t per_million) { return rng() % 1'000'000 < per_million; };
    Line line;
    line.unavailable.assign(messages.size() + 1, false);
    std::array<std::byte, kMaxPayload> scratch{};
    bf::wire::FrameWriter writer(scratch, kSession);
    for (std::size_t i = 0; i < messages.size();) {
        const std::size_t first = i;
        const std::size_t wanted = 1 + rng() % 30;
        writer.begin(first + 1);
        while (i < messages.size() && i - first < wanted && writer.append(messages[i])) ++i;
        const auto frame = writer.finish();
        Planned p{Buffer(frame.begin(), frame.end()), static_cast<std::uint64_t>(static_cast<double>(i) * ns_per_message)};
        ++line.datagrams;
        const bool lost = hit(faults.loss);
        const bool cut = !lost && hit(faults.cut);
        if (lost || cut) std::fill(line.unavailable.begin() + static_cast<std::ptrdiff_t>(first + 1), line.unavailable.begin() + static_cast<std::ptrdiff_t>(i + 1), true);
        if (lost) {
            ++line.lost;
            continue;
        }
        if (cut) {
            ++line.cut;
            p.bytes.resize(p.bytes.size() - 1 - rng() % (p.bytes.size() - 1));
        }
        if (hit(faults.duplicate)) {
            ++line.duplicated;
            line.sends.push_back(p);
        }
        line.sends.push_back(std::move(p));
    }
    // A reordered datagram trades places with one up to eight positions later; the schedule of times stays.
    for (std::size_t i = 0; i + 9 < line.sends.size(); ++i)
        if (hit(faults.reorder)) {
            ++line.reordered;
            std::swap(line.sends[i].bytes, line.sends[i + 1 + rng() % 8].bytes);
        }
    // End of session repeats, so losing the tail cannot hide that messages are missing.
    const auto end = writer.control(bf::wire::FrameKind::EndOfSession, messages.size() + 1);
    const std::uint64_t last = line.sends.empty() ? 0 : line.sends.back().due_ns;
    for (std::uint64_t k = 1; k <= 5; ++k) line.sends.push_back({Buffer(end.begin(), end.end()), last + k * 2'000'000});
    return line;
}

void transmit(Line& line, const bf::net::UdpSender& sender, Clock::time_point start) {
    for (const auto& p : line.sends) {
        const auto due = start + std::chrono::nanoseconds(p.due_ns);
        // Sleep only when well ahead: a timer wake-up is coarser than the packet gap.
        if (due - Clock::now() > std::chrono::microseconds(200)) std::this_thread::sleep_until(due);
        if (sender.send(p.bytes)) ++line.sent;
        else ++line.send_failures;
    }
}

struct LineReceipts {
    std::uint64_t datagrams = 0, bytes = 0, truncated = 0;
    std::map<std::string, std::uint64_t> malformed;
};

class Receiver {
public:
    explicit Receiver(const bf::BookConfig& config) : book_(config) {}

    void deliver(std::uint64_t seq, bf::wire::Bytes bytes) {
        bf::wire::ItchMessage m;
        if (const auto e = bf::wire::decode_itch(bytes, seq, m); e != bf::wire::ItchError::None) {
            ++decode_errors;
            return;
        }
        if (directory_.observe(m) != bf::wire::Directory::Check::Ok) ++directory_errors;
        if (m.effect == bf::wire::Effect::Book && book_.apply(m.event).code != bf::OutcomeCode::Applied) ++rejected;
        ++delivered;
    }
    void paired(std::uint64_t delay_ns) { delays.push_back(delay_ns); }
    void conflict(std::uint64_t, bf::wire::Bytes, bf::wire::Bytes, bool) {}  // counted by the merger

    [[nodiscard]] const bf::HandLadder& book() const { return book_; }
    std::uint64_t delivered = 0, decode_errors = 0, directory_errors = 0, rejected = 0;
    std::vector<std::uint64_t> delays;

private:
    bf::HandLadder book_;
    bf::wire::Directory directory_;
};

int run(int argc, char** argv) {
    if (argc < 2) return die("expected TRACE.bfev");
    std::map<std::string, std::uint64_t> options{{"--seed", 1}, {"--rate", 400'000}, {"--window", 8192}, {"--rcvbuf", 4 << 20}, {"--loss-a", 0},
                                                 {"--loss-b", 0}, {"--duplicate", 0}, {"--reorder", 0}, {"--cut", 0}};
    bool multicast = false;
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::string name = argv[i];
        const std::string value = argv[i + 1];
        if (name == "--transport" && (value == "unicast" || value == "multicast")) {
            multicast = value == "multicast";
            continue;
        }
        const auto number = bf::parse_u64(value);
        if (!options.contains(name) || !number) return die("invalid value for " + name);
        options[name] = *number;
    }
    if (argc % 2 != 0) return die("missing option value");
    if (options["--rate"] == 0 || options["--window"] > (1U << 24U) || options["--rcvbuf"] > (1U << 30U)) return die("option out of range");
    const auto file = must(bf::read_event_file(argv[1]));

    std::vector<Buffer> messages;
    messages.reserve(file.events.size() + 2);
    std::array<std::byte, bf::wire::kMaxItchMessage> scratch{};
    const auto store = [&messages](bf::wire::Bytes b) { messages.emplace_back(b.begin(), b.end()); };
    store(bf::wire::encode_directory(kLocate, kSymbol, 0, scratch));
    for (bf::Event e : file.events) {
        e.instrument = {kLocate};
        e.seq = {messages.size() + 1};
        e.exchange_ns.v %= bf::wire::kNanosPerDay;
        const auto bytes = bf::wire::encode_itch(e, kSymbol, scratch);
        if (bytes.empty() || e.price.v < 0) return die("the trace holds an event ITCH cannot express");
        store(bytes);
    }
    store(bf::wire::encode_system('C', 0, scratch));

    const double ns_per_message = 1e9 / static_cast<double>(options["--rate"]);
    const Faults common{0, options["--duplicate"], options["--reorder"], options["--cut"]};
    std::array<Line, 2> lines;
    for (std::size_t i = 0; i < 2; ++i) {
        Faults f = common;
        f.loss = options[i == 0 ? "--loss-a" : "--loss-b"];
        lines[i] = plan(messages, f, options["--seed"] * 2 + i, ns_per_message);
    }

    std::vector<bf::net::UdpReceiver> sockets;
    std::vector<bf::net::UdpSender> senders;
    const auto poller = must(bf::net::Poller::create());
    for (std::uint32_t i = 0; i < 2; ++i) {
        // Administratively scoped groups (RFC 2365); TTL 0 keeps them on this host.
        bf::net::Endpoint at;
        if (multicast) at.address = i == 0 ? "239.255.77.1" : "239.255.77.2";
        sockets.push_back(must(bf::net::UdpReceiver::open(at, static_cast<int>(options["--rcvbuf"]))));
        senders.push_back(must(bf::net::UdpSender::connect(sockets[i].local())));
        must(poller.add(sockets[i].fd(), i));
    }

    Receiver receiver(file.config);
    receiver.delays.reserve(messages.size());
    bf::feed::LineMerger merger(kSession, 1, options["--window"]);
    std::array<LineReceipts, 2> receipts;
    Buffer buffer(2048);
    const auto start = Clock::now() + std::chrono::milliseconds(20);
    const auto origin = Clock::now();
    {
        std::array<std::jthread, 2> threads;
        for (std::size_t i = 0; i < 2; ++i) threads[i] = std::jthread([&, i] { transmit(lines[i], senders[i], start); });
        std::array<std::uint32_t, 2> tags{};
        for (;;) {
            const auto ready = must(poller.wait(500, tags));
            if (ready.empty()) break;  // both lines have been silent far longer than the end-of-session cadence
            for (const std::uint32_t i : ready)
                for (int budget = 32; budget > 0; --budget) {  // bounded, so a busy line cannot starve the other
                    const auto got = must(sockets[i].receive(buffer));
                    if (!got) break;
                    auto& r = receipts[i];
                    ++r.datagrams;
                    r.bytes += got->size;
                    if (got->truncated) {
                        ++r.truncated;
                        continue;
                    }
                    bf::wire::Frame frame;
                    if (const auto e = bf::wire::parse_frame(bf::wire::Bytes(buffer).first(got->size), frame); e != bf::wire::FrameError::None) {
                        ++r.malformed[bf::wire::to_string(e)];
                        continue;
                    }
                    merger.accept(i, since(origin), frame, receiver);
                }
        }
    }
    const double elapsed_s = static_cast<double>(since(origin)) / 1e9;

    // Judge the receiver against the clean trace at the boundary it reached.
    bf::HandLadder clean(file.config);
    for (std::uint64_t seq = 2; seq < merger.next() && seq - 2 < file.events.size(); ++seq) clean.apply(file.events[seq - 2]);
    const bool state_matches = clean.export_canonical() == receiver.book().export_canonical() && receiver.book().validate().empty();
    std::uint64_t lost_on_both = 0;
    std::uint64_t first_lost_on_both = 0;
    for (std::uint64_t seq = 1; seq <= messages.size(); ++seq)
        if (lines[0].unavailable[seq] && lines[1].unavailable[seq] && lost_on_both++ == 0) first_lost_on_both = seq;

    std::uint64_t kernel_drops = 0;
    bool reconciled = true;
    std::cout << "{\"transport\":\"" << (multicast ? "multicast" : "unicast") << "\",\"messages\":" << messages.size() << ",\"lines\":[";
    for (std::size_t i = 0; i < 2; ++i) {
        const std::uint64_t drops = must(sockets[i].kernel_drops());
        kernel_drops += drops;
        const auto& l = lines[i];
        const auto& r = receipts[i];
        const auto& s = merger.line(i);
        reconciled = reconciled && l.send_failures == 0 && l.sent == r.datagrams + drops;
        std::cout << (i == 0 ? "" : ",") << "{\"datagrams_built\":" << l.datagrams << ",\"lost_by_schedule\":" << l.lost << ",\"cut\":" << l.cut
                  << ",\"duplicated\":" << l.duplicated << ",\"reordered\":" << l.reordered << ",\"sent\":" << l.sent << ",\"send_failures\":" << l.send_failures
                  << ",\"received\":" << r.datagrams << ",\"kernel_drops\":" << drops << ",\"bytes\":" << r.bytes << ",\"truncated\":" << r.truncated
                  << ",\"malformed\":{";
        const char* sep = "";
        for (const auto& [name, n] : r.malformed) {
            std::cout << sep << '"' << name << "\":" << n;
            sep = ",";
        }
        std::cout << "},\"messages\":" << s.messages << ",\"first_copies\":" << s.first_copies << ",\"duplicates\":" << s.duplicates
                  << ",\"expired\":" << s.expired << ",\"beyond_window\":" << s.beyond_window << '}';
    }
    auto& d = receiver.delays;
    std::ranges::sort(d);
    const auto at = [&d](std::size_t percent) { return d.empty() ? 0 : d[(d.size() - 1) * percent / 100]; };
    const auto gap = merger.first_gap();
    std::cout << "],\"delivered\":" << receiver.delivered << ",\"next\":" << merger.next() << ",\"announced\":" << merger.announced()
              << ",\"complete\":" << (merger.complete() && merger.ended() ? "true" : "false") << ",\"gap\":{\"first\":" << gap.first << ",\"count\":" << gap.count
              << "},\"hidden_truth\":{\"lost_on_both_lines\":" << lost_on_both << ",\"first\":" << first_lost_on_both << "},\"conflicts\":" << merger.conflicts()
              << ",\"decode_errors\":" << receiver.decode_errors << ",\"directory_errors\":" << receiver.directory_errors << ",\"rejected\":" << receiver.rejected
              << ",\"kernel_drops\":" << kernel_drops << ",\"reconciled\":" << (reconciled ? "true" : "false") << ",\"state_matches_clean_prefix\":"
              << (state_matches ? "true" : "false") << ",\"line_delay_ns\":{\"samples\":" << d.size() << ",\"p50\":" << at(50) << ",\"p99\":" << at(99)
              << ",\"max\":" << at(100) << "},\"elapsed_s\":" << elapsed_s << "}\n";
    return std::cout.flush() ? 0 : 2;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        return die(e.what());
    }
}
