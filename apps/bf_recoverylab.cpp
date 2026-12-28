// bf_recoverylab: replays one market through the recovery engine in virtual time, under a declared
// fault schedule, and evaluates four strategies against four pause policies at every step.
//   bf_recoverylab ALFA.bfev BETA.bfev GAMMA.bfev [--seed N] [--pack N] [--log FILE] [--fault SPEC]...
//                 [--journal DIR] [--burst PERCENT]
// --journal records every engine input for bf_timetravel. --burst sends that share of messages, in
// runs of a thousand, at ten times the normal rate.
// Partition 0 carries ALFA and BETA, partition 1 carries GAMMA. SPEC is one of
//   lose:PART:LINES:FIRST:COUNT      datagrams holding these messages never arrive (LINES is a, b or ab)
//   delay:PART:LINES:FIRST:COUNT:NS  they arrive late, behind their successors
//   bogus:PART:LINES:SEQ             the message is replaced by a cancel of an order that never existed
//   mute:PART:LINES:FROM_NS:TO_NS    the line is dead, heartbeats included
//   restart:PART:SEQ                 the publisher opens a new session instead of sending SEQ
//   dropreq:PART:N  dropsnap:PART:N  the server ignores the first N requests
//   slowreq:PART:NS                  retransmissions take this much longer
//   badsnap:PART:MODE:N              the first N snapshots are damaged (crc, stale, session or aggregate)
// Nothing reads a clock, so a run is a pure function of its arguments. The engine never sees the schedule.
#include <algorithm>
#include <deque>
#include <fstream>
#include <iostream>
#include <map>
#include <queue>
#include <random>

#include "bookforge/engine/engine_book.hpp"
#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/recovery/partition.hpp"
#include "bookforge/replay/journal.hpp"

namespace {
using namespace bf;
using namespace bf::recovery;
using Buffer = std::vector<std::byte>;

constexpr std::uint64_t kUs = 1000;
constexpr std::uint64_t kMs = 1000 * kUs;
constexpr std::uint64_t kStart = kMs;                       // local time of the first message
constexpr std::uint64_t kOpen = 34'200'000 * kMs;           // exchange time at local time 0: 09:30
constexpr std::array<std::uint64_t, 2> kMessageGap{2 * kUs, 4 * kUs};
constexpr std::uint64_t kHeartbeat = kMs;
constexpr std::uint64_t kTick = 100 * kUs;
constexpr std::uint64_t kGatewayDelay = 50 * kUs;
constexpr std::uint64_t kWindow = 2 * kMs;
constexpr std::uint64_t kRetransmitLatency = 150 * kUs;
constexpr std::uint64_t kSnapshotLatency = kMs;
constexpr std::uint64_t kTrustDelay = 300 * kUs;            // until the operator confirms a new session
constexpr std::array<wire::Symbol, 3> kSymbols{{{'A', 'L', 'F', 'A', ' ', ' ', ' ', ' '}, {'B', 'E', 'T', 'A', ' ', ' ', ' ', ' '}, {'G', 'A', 'M', 'M', 'A', ' ', ' ', ' '}}};

int die(const std::string& message) {
    std::cerr << "bf_recoverylab: " << message << '\n';
    return 2;
}

struct Fault {
    std::string kind;
    std::size_t partition = 0;
    std::string word;  // LINES or MODE
    std::vector<std::uint64_t> n;
};
Fault parse_fault(const std::string& spec) {
    static const std::map<std::string, std::pair<bool, std::size_t>> kShape{{"lose", {true, 2}}, {"delay", {true, 3}}, {"bogus", {true, 1}}, {"mute", {true, 2}}, {"restart", {false, 1}},
                                                                            {"dropreq", {false, 1}}, {"dropsnap", {false, 1}}, {"slowreq", {false, 1}}, {"badsnap", {true, 1}}};
    std::vector<std::string> parts(1);
    for (const char c : spec) {
        if (c == ':') parts.emplace_back();
        else parts.back() += c;
    }
    const auto shape = kShape.find(parts[0]);
    const std::size_t fixed = 2 + (shape != kShape.end() && shape->second.first ? 1U : 0U);
    if (shape == kShape.end() || parts.size() != fixed + shape->second.second || (parts[1] != "0" && parts[1] != "1")) throw std::runtime_error("invalid fault " + spec);
    Fault f{parts[0], parts[1] == "1" ? 1U : 0U, fixed == 3 ? parts[2] : "", {}};
    for (std::size_t i = fixed; i < parts.size(); ++i) {
        const auto number = parse_u64(parts[i]);
        if (!number) throw std::runtime_error("invalid number in fault " + spec);
        f.n.push_back(*number);
    }
    return f;
}

struct Published {
    Buffer bytes;
    std::uint64_t at = 0;
};
struct SessionLog {
    wire::Session id{};
    std::vector<Published> messages;
};
struct Publisher {
    std::vector<std::size_t> instruments;  // indices into kSymbols; locate is index + 1
    std::vector<SessionLog> sessions;
    std::uint64_t end = 0;

    // The session and message count visible at a moment.
    [[nodiscard]] std::pair<const SessionLog*, std::uint64_t> at(std::uint64_t now) const {
        const SessionLog* current = &sessions.front();
        for (const auto& s : sessions)
            if (!s.messages.empty() && s.messages.front().at <= now) current = &s;
        const auto& m = current->messages;
        return {current, static_cast<std::uint64_t>(std::ranges::upper_bound(m, now, {}, &Published::at) - m.begin())};
    }
};

struct Arrival {
    enum class Kind : std::uint8_t { Datagram, Retransmit, Snapshot, Trust, Tick } kind{};
    std::uint64_t at = 0;
    std::uint64_t order = 0;
    std::size_t partition = 0;
    std::size_t line = 0;
    std::uint64_t attempt = 0;
    Buffer bytes{};  // NOLINT(readability-redundant-member-init): GCC warns about designated initializers without it
};
struct Later {
    bool operator()(const Arrival& a, const Arrival& b) const { return a.at != b.at ? a.at > b.at : a.order > b.order; }
};

std::vector<Published> publish(const std::vector<std::size_t>& instruments, const std::vector<EventFile>& files, std::uint64_t start, std::uint64_t gap, std::uint64_t burst) {
    std::vector<Published> out;
    std::uint64_t clock = start;
    std::array<std::byte, wire::kMaxItchMessage> b{};
    const auto put = [&](wire::Bytes bytes) { 
        out.push_back({Buffer(bytes.begin(), bytes.end()), clock});
        clock += out.size() % 1000 < burst * 10 ? gap / 10 : gap;
    };
    const auto exchange = [&] { return kOpen + clock; };
    for (const std::size_t i : instruments) put(wire::encode_directory(static_cast<std::uint16_t>(i + 1), kSymbols[i], exchange(), b));
    const auto event = [&](std::size_t i, Event e) {
        e.instrument = {static_cast<std::uint32_t>(i + 1)};
        e.exchange_ns = {exchange()};
        put(wire::encode_itch(e, kSymbols[i], b));
        if (out.back().bytes.empty()) throw std::runtime_error("the trace holds an event ITCH cannot express");
    };
    for (const std::size_t i : instruments) {
        Event open = make_simple(0, EventKind::Status);
        open.status = TradingStatus::Trading;
        event(i, open);
    }
    for (std::size_t n = 0; n < files[instruments[0]].events.size(); ++n)
        for (const std::size_t i : instruments)
            if (n < files[i].events.size()) event(i, files[i].events[n]);
    return out;
}

std::string hex(const Buffer& b) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string s;
    for (const std::byte v : b) {
        s += kDigits[std::to_integer<unsigned>(v) >> 4U];
        s += kDigits[std::to_integer<unsigned>(v) & 15U];
    }
    return s;
}
std::string name(const wire::Session& s) { return {s.data(), s.size()}; }

class Lab {
public:
    Lab(const std::vector<EventFile>& files, std::vector<Fault> faults, std::uint64_t seed, std::uint64_t pack, std::uint64_t burst, std::ostream* log, const std::string& journal)
        : files_(files), faults_(std::move(faults)), rng_(seed), pack_(pack), burst_(burst), log_(log) {
        publishers_[0].instruments = {0, 1};
        publishers_[1].instruments = {2};
        for (std::size_t p = 0; p < 2; ++p) build(p);
        std::vector<const PartitionView*> views;
        replay::JournalConfig recorded{.id = seed, .limits = {}, .partitions = {}};
        for (std::size_t p = 0; p < 2; ++p) {
            std::vector<InstrumentConfig> instruments;
            for (const std::size_t i : publishers_[p].instruments) instruments.push_back({kSymbols[i], files[i].config});
            partitions_.push_back(std::make_unique<Partition<engine::EngineBook>>(static_cast<std::uint16_t>(p), publishers_[p].sessions[0].id, 1, instruments, RecoveryLimits{}));
            views.push_back(&partitions_.back()->view());
            recorded.partitions.push_back({publishers_[p].sessions[0].id, 1, instruments});
        }
        if (!journal.empty()) {
            auto writer = replay::JournalWriter::create(journal, recorded);
            if (!writer) throw std::runtime_error(writer.error().detail);
            journal_.emplace(std::move(*writer));
        }
        const std::vector<Strategy> strategies{{"alfa_top", {{0, 0, 0}}, 3 * kMs, 0, 500 * kUs},
                                               {"gamma_top", {{1, 0, 0}}, 3 * kMs, 0, 500 * kUs},
                                               {"alfa_gamma_spread", {{0, 0, 0}, {1, 0, 0}}, 3 * kMs, 200 * kUs, 500 * kUs},
                                               {"alfa_executions", {{0, 0, kWindow}}, 3 * kMs, 0, 500 * kUs}};
        for (const auto& [label, policy] : kPolicies) {
            auto gate = ReadinessGate::create(views, strategies, policy);
            if (!gate) throw std::runtime_error(gate.error().detail);
            runs_.push_back({label, std::move(*gate), {}, {}});
        }
    }

    void run() {
        const std::uint64_t end = std::max(publishers_[0].end, publishers_[1].end);
        account_from_ = std::max(publishers_[0].sessions[0].messages[0].at, publishers_[1].sessions[0].messages[0].at) + 2 * kWindow;
        account_to_ = std::min(publishers_[0].end, publishers_[1].end);
        for (std::uint64_t t = kTick; t <= end + 10 * kMs; t += kTick) push({.kind = Arrival::Kind::Tick, .at = t});
        while (!queue_.empty()) {
            const Arrival a = queue_.top();
            queue_.pop();
            step(a);
        }
        if (journal_)
            if (const auto r = journal_->close(); !r) throw std::runtime_error(r.error().detail);
    }

    void report(std::ostream& out) const {
        out << "{\"account_from_ns\":" << account_from_ << ",\"account_to_ns\":" << account_to_ << ",\"partitions\":[";
        for (std::size_t p = 0; p < 2; ++p) {
            const auto& e = *partitions_[p];
            const auto& s = e.stats();
            out << (p == 0 ? "" : ",") << "{\"state\":\"" << to_string(e.view().state) << "\",\"session\":\"" << name(e.view().session) << "\",\"next\":" << e.view().next
                << ",\"published\":" << publishers_[p].sessions.back().messages.size() << ",\"state_matches_truth\":" << (matches(p) ? "true" : "false")
                << ",\"applied\":" << s.applied << ",\"peak_behind\":" << s.peak_behind << ",\"conflicts\":" << s.conflicts << ",\"retired_session_frames\":" << s.retired_session_frames
                << ",\"obsolete_replies\":" << s.obsolete_replies << ",\"retransmits_requested\":" << s.retransmits_requested << ",\"snapshots_requested\":" << s.snapshots_requested
                << ",\"snapshots_applied\":" << s.snapshots_applied << ",\"snapshots_refused\":{";
            const char* sep = "";
            for (std::size_t i = 0; i < kSnapshotErrors; ++i)
                if (s.snapshots_refused[i] != 0) {
                    out << sep << '"' << to_string(static_cast<SnapshotError>(i)) << "\":" << s.snapshots_refused[i];
                    sep = ",";
                }
            out << "},\"transitions\":[";
            sep = "";
            for (const auto& t : e.transitions) {
                out << sep << "{\"at_ns\":" << t.at_ns << ",\"generation\":" << t.generation << ",\"from\":\"" << to_string(t.from) << "\",\"to\":\"" << to_string(t.to) << "\",\"cause\":\""
                    << to_string(t.cause) << "\",\"next\":" << t.next << '}';
                sep = ",";
            }
            out << "]}";
        }
        out << "],\"policies\":{";
        const char* sep = "";
        for (const auto& r : runs_) {
            out << sep << '"' << r.label << "\":{";
            sep = ",";
            for (std::size_t s = 0; s < 4; ++s) {
                out << (s == 0 ? "" : ",") << '"' << r.gate.strategies()[s].name << "\":{\"blocked_ns\":{";
                const char* inner = "";
                for (const auto& [why, ns] : r.blocked[s]) {
                    out << inner << '"' << to_string(why) << "\":" << ns;
                    inner = ",";
                }
                out << "}}";
            }
            out << '}';
        }
        out << "},\"gateway\":{\"checked\":" << gateway_checked_ << ",\"refused\":{";
        sep = "";
        for (const auto& [why, n] : gateway_refused_) {
            out << sep << '"' << to_string(why) << "\":" << n;
            sep = ",";
        }
        out << "}}}\n";
    }

private:
    static constexpr std::array<std::pair<const char*, PausePolicy>, 4> kPolicies{{{"global", {.global = true, .history = false}},
                                                                                   {"dependent", {.global = false, .history = false}},
                                                                                   {"dependent_history", {.global = false, .history = true}},
                                                                                   {"global_history", {.global = true, .history = true}}}};
    static constexpr std::size_t kStrict = 2;
    struct PolicyRun {
        const char* label;
        ReadinessGate gate;
        std::array<Refusal, 4> last;
        std::array<std::map<Refusal, std::uint64_t>, 4> blocked;
    };

    [[nodiscard]] std::uint64_t setting(const char* kind, std::size_t p, std::size_t k = 0) const {
        for (const auto& f : faults_)
            if (f.kind == kind && f.partition == p) return f.n[k];
        return 0;
    }
    static bool on_line(const Fault& f, std::size_t line) { return f.word.find(line == 0 ? 'a' : 'b') != std::string::npos; }
    void push(Arrival a) {
        a.order = order_++;
        queue_.push(std::move(a));
    }

    // Publishes both sessions of a partition and schedules what each line delivers.
    void build(std::size_t p) {
        Publisher& pub = publishers_[p];
        const char letter = p == 0 ? 'P' : 'Q';
        pub.sessions.push_back({{letter, '0', '0', '0', '0', '0', '0', '0', '0', '1'}, publish(pub.instruments, files_, kStart, kMessageGap[p], burst_)});
        if (const auto restart = setting("restart", p); restart > 1 && restart <= pub.sessions[0].messages.size()) {
            const std::uint64_t at = pub.sessions[0].messages[restart - 1].at;
            pub.sessions[0].messages.resize(restart - 1);
            pub.sessions.push_back({{letter, '0', '0', '0', '0', '0', '0', '0', '0', '2'}, publish(pub.instruments, files_, at, kMessageGap[p], burst_)});
            push({.kind = Arrival::Kind::Trust, .at = at + kTrustDelay, .partition = p});
        }
        pub.end = pub.sessions.back().messages.back().at;
        if (log_ != nullptr)
            for (const auto& s : pub.sessions)
                for (std::size_t i = 0; i < s.messages.size(); ++i)
                    *log_ << "{\"k\":\"m\",\"p\":" << p << ",\"s\":\"" << name(s.id) << "\",\"n\":" << i + 1 << ",\"t\":" << s.messages[i].at << ",\"x\":\"" << hex(s.messages[i].bytes) << "\"}\n";
        for (std::size_t line = 0; line < 2; ++line) schedule(p, line);
    }

    void schedule(std::size_t p, std::size_t line) {
        const Publisher& pub = publishers_[p];
        std::array<std::byte, 1400> scratch{};
        std::vector<Arrival> sends;
        const auto send = [&](std::uint64_t at, wire::Bytes b) { sends.push_back({.kind = Arrival::Kind::Datagram, .at = at, .partition = p, .line = line, .bytes = Buffer(b.begin(), b.end())}); };
        std::vector<std::vector<std::pair<std::uint64_t, std::uint64_t>>> sent(pub.sessions.size());  // per session: time, next sequence
        std::map<std::size_t, std::uint64_t> late;  // index in sends -> extra delay
        for (std::size_t k = 0; k < pub.sessions.size(); ++k) {
            const auto& session = pub.sessions[k];
            wire::FrameWriter writer(scratch, session.id);
            for (std::size_t i = 0; i < session.messages.size();) {
                const std::size_t first = i;
                const std::size_t wanted = 1 + rng_() % pack_;
                writer.begin(first + 1);
                while (i < session.messages.size() && i - first < wanted && writer.append(altered(p, line, k, i, session.messages[i].bytes))) ++i;
                sent[k].emplace_back(session.messages[i - 1].at, i + 1);  // a lost datagram was still sent
                bool lost = false;
                std::uint64_t extra = 0;
                for (const auto& f : faults_) {
                    if (k != 0 || f.partition != p || !on_line(f, line) || (f.kind != "lose" && f.kind != "delay")) continue;
                    if (f.n[0] > i || f.n[0] + f.n[1] <= first + 1) continue;  // no message in common
                    if (f.kind == "lose") lost = true;
                    else extra = f.n[2];
                }
                if (lost) continue;
                if (extra != 0) late[sends.size()] = extra;
                send(session.messages[i - 1].at, writer.finish());
            }
        }
        for (std::uint64_t t = kStart + kHeartbeat; t < pub.end; t += kHeartbeat) {
            // Announces what this line has sent, not what the publisher has produced since.
            std::size_t k = pub.sessions.size() - 1;
            while (k > 0 && sent[k].front().first > t) --k;
            const auto after = std::ranges::upper_bound(sent[k], t, {}, &std::pair<std::uint64_t, std::uint64_t>::first);
            send(t, wire::FrameWriter(scratch, pub.sessions[k].id).control(wire::FrameKind::Heartbeat, after == sent[k].begin() ? 1 : std::prev(after)->second));
        }
        for (std::uint64_t i = 1; i <= 5; ++i) send(pub.end + i * kHeartbeat, wire::FrameWriter(scratch, pub.sessions.back().id).control(wire::FrameKind::EndOfSession, pub.sessions.back().messages.size() + 1));

        // A line delivers in the order sent; only a delay fault overtakes. Line B is slower.
        std::vector<std::size_t> order(sends.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::ranges::stable_sort(order, {}, [&](std::size_t i) { return sends[i].at; });
        std::uint64_t clock = 0;
        for (const std::size_t i : order) {
            Arrival& a = sends[i];
            const std::uint64_t due = a.at;
            const bool muted = std::ranges::any_of(faults_, [&](const Fault& f) { return f.kind == "mute" && f.partition == p && on_line(f, line) && due >= f.n[0] && due < f.n[1]; });
            if (muted) continue;
            clock = std::max(clock, due + (line == 0 ? 10 : 25) * kUs + rng_() % ((line == 0 ? 2 : 5) * kUs));
            const auto extra = late.find(i);
            a.at = clock + (extra == late.end() ? 0 : extra->second);
            push(std::move(a));
        }
    }

    [[nodiscard]] Buffer altered(std::size_t p, std::size_t line, std::size_t session, std::size_t index, const Buffer& message) const {
        for (const auto& f : faults_)
            if (f.kind == "bogus" && session == 0 && f.partition == p && on_line(f, line) && f.n[0] == index + 1) {
                std::array<std::byte, wire::kMaxItchMessage> b{};
                Event e = make_delete(0, ~0ULL);
                e.instrument = {static_cast<std::uint32_t>(publishers_[p].instruments[0] + 1)};
                e.exchange_ns = {wire::load<6>(message, 5)};
                const auto bytes = wire::encode_itch(e, {}, b);
                return {bytes.begin(), bytes.end()};
            }
        return message;
    }

    // The publisher's own full-depth state just before `next`.
    [[nodiscard]] Snapshot truth(std::size_t p, const SessionLog& session, std::uint64_t next) const {
        const auto& instruments = publishers_[p].instruments;
        Snapshot s{.partition = static_cast<std::uint16_t>(p), .session = session.id, .next = next, .generation = next, .exchange_ns = 0, .instruments = {}};
        std::vector<ReferenceBook> books;
        for (const std::size_t i : instruments) {
            books.emplace_back(files_[i].config);
            s.instruments.push_back({static_cast<std::uint16_t>(i + 1), kSymbols[i], {}, {}});
        }
        for (std::uint64_t seq = 1; seq < next; ++seq) {
            wire::ItchMessage m;
            if (wire::decode_itch(session.messages[seq - 1].bytes, seq, m) != wire::ItchError::None) throw std::logic_error("published an invalid message");
            const std::size_t slot = m.locate - 1U - instruments[0];
            if (m.effect == wire::Effect::Book) books[slot].apply(m.event);
            if (m.effect == wire::Effect::Status) s.instruments[slot].status = m.event.status;
            if (m.event.exchange_ns.v != 0) s.exchange_ns = m.event.exchange_ns.v;
        }
        for (std::size_t i = 0; i < books.size(); ++i) s.instruments[i].book = books[i].export_canonical();
        return s;
    }
    [[nodiscard]] bool matches(std::size_t p) const {
        const auto& e = *partitions_[p];
        const auto session = std::ranges::find(publishers_[p].sessions, e.view().session, &SessionLog::id);
        const Snapshot s = truth(p, *session, e.view().next);
        for (std::size_t i = 0; i < s.instruments.size(); ++i)
            if (e.book(i).export_canonical() != s.instruments[i].book || !e.book(i).validate().empty()) return false;
        return true;
    }

    void serve(std::size_t p, const Request& r, std::uint64_t now) {
        const auto [session, count] = publishers_[p].at(now);
        if (log_ != nullptr) *log_ << "{\"k\":\"q\",\"p\":" << p << ",\"t\":" << now << ",\"a\":" << r.attempt << ",\"snapshot\":" << (r.kind == Request::Kind::Snapshot ? "true" : "false") << "}\n";
        if (session->id != r.session) return;  // the old day's server is gone
        if (r.kind == Request::Kind::Retransmit) {
            if (retransmits_[p]++ < setting("dropreq", p)) return;
            std::array<std::byte, 1400> scratch{};
            wire::FrameWriter writer(scratch, session->id);
            std::uint64_t at = now + kRetransmitLatency + setting("slowreq", p);
            for (std::uint64_t seq = r.first; seq < r.first + r.count && seq <= count; at += kUs) {
                writer.begin(seq);
                while (seq < r.first + r.count && seq <= count && writer.append(session->messages[seq - 1].bytes)) ++seq;
                const auto f = writer.finish();
                push({.kind = Arrival::Kind::Retransmit, .at = at, .partition = p, .attempt = r.attempt, .bytes = Buffer(f.begin(), f.end())});
            }
            return;
        }
        const std::uint64_t n = snapshots_[p]++;
        if (n < setting("dropsnap", p)) return;
        std::string damage;
        for (const auto& f : faults_)
            if (f.kind == "badsnap" && f.partition == p && n < f.n[0]) damage = f.word;
        Snapshot s = truth(p, *session, damage == "stale" ? r.first - 1 : count + 1);
        if (damage == "session") s.session[0] = 'X';
        Buffer bytes = encode_snapshot(s, damage == "aggregate" ? Detail::Aggregate : Detail::Orders);
        if (damage == "crc") bytes[bytes.size() / 2] ^= std::byte{1};
        push({.kind = Arrival::Kind::Snapshot, .at = now + kSnapshotLatency, .partition = p, .attempt = r.attempt, .bytes = std::move(bytes)});
    }

    void record(const Arrival& a) {
        using replay::InputKind;
        const auto put = [&](InputKind kind, std::size_t partition, wire::Bytes bytes, std::uint64_t attempt) {
            const auto r = journal_->append({.kind = kind, .partition = static_cast<std::uint8_t>(partition), .line = static_cast<std::uint8_t>(a.line), .at_ns = a.at, .attempt = attempt, .bytes = bytes});
            if (!r) throw std::runtime_error(r.error().detail);
        };
        switch (a.kind) {
            case Arrival::Kind::Datagram: put(InputKind::Datagram, a.partition, a.bytes, 0); break;
            case Arrival::Kind::Retransmit: put(InputKind::Retransmit, a.partition, a.bytes, a.attempt); break;
            case Arrival::Kind::Snapshot: put(InputKind::Snapshot, a.partition, a.bytes, a.attempt); break;
            case Arrival::Kind::Trust: put(InputKind::Session, a.partition, std::as_bytes(std::span(publishers_[a.partition].sessions.back().id)), 1); break;
            case Arrival::Kind::Tick:
                for (std::size_t p = 0; p < 2; ++p) put(InputKind::Timer, p, {}, 0);
                break;
        }
    }

    void step(const Arrival& a) {
        if (journal_) record(a);
        accrue(a.at);
        if (log_ != nullptr && a.kind != Arrival::Kind::Tick) {
            static constexpr const char* kNames[] = {"d", "r", "s", "trust"};
            *log_ << "{\"k\":\"" << kNames[static_cast<std::size_t>(a.kind)] << "\",\"p\":" << a.partition << ",\"t\":" << a.at << ",\"l\":" << a.line << ",\"a\":" << a.attempt << ",\"x\":\"" << hex(a.bytes) << "\"}\n";
        }
        auto& e = *partitions_[a.partition];
        switch (a.kind) {
            case Arrival::Kind::Datagram: e.on_datagram(a.line, a.at, a.bytes); break;
            case Arrival::Kind::Retransmit: e.on_retransmit(a.attempt, a.at, a.bytes); break;
            case Arrival::Kind::Snapshot: e.on_snapshot(a.attempt, a.at, a.bytes); break;
            case Arrival::Kind::Trust: e.begin_session(publishers_[a.partition].sessions.back().id, 1, a.at); break;
            case Arrival::Kind::Tick:
                for (auto& p : partitions_) p->on_timer(a.at);
                break;
        }
        for (std::size_t p = 0; p < 2; ++p) {
            for (const auto& r : partitions_[p]->requests) serve(p, r, a.at);
            partitions_[p]->requests.clear();
        }
        evaluate(a);
        gateway(a);
    }

    void accrue(std::uint64_t now) {
        const std::uint64_t from = std::clamp(evaluated_, account_from_, account_to_);
        const std::uint64_t to = std::clamp(now, account_from_, account_to_);
        for (auto& r : runs_)
            for (std::size_t s = 0; s < 4; ++s)
                if (r.last[s] != Refusal::None && to > from) r.blocked[s][r.last[s]] += to - from;
        evaluated_ = now;
    }

    // An arrival can only change the strategies its partition feeds. Ages change for all, on a tick.
    void evaluate(const Arrival& a) {
        for (auto& r : runs_) {
            if (a.kind == Arrival::Kind::Tick)
                for (std::uint32_t s = 0; s < 4; ++s) r.last[s] = r.gate.decide(s, a.at).refusal;
            else
                for (const std::uint32_t s : r.gate.affected_by(static_cast<std::uint32_t>(a.partition))) r.last[s] = r.gate.decide(s, a.at).refusal;
        }
        if (log_ == nullptr) return;
        auto& out = *log_;
        out << "{\"k\":\"e\",\"t\":" << a.at;
        if (journal_) out << ",\"position\":" << journal_->next();
        out << ",\"allow\":[";
        for (std::size_t i = 0; i < runs_.size(); ++i) {
            unsigned mask = 0;
            for (std::size_t s = 0; s < 4; ++s) mask |= runs_[i].last[s] == Refusal::None ? 1U << s : 0U;
            out << (i == 0 ? "" : ",") << mask;
        }
        out << "],\"next\":[" << partitions_[0]->view().next << ',' << partitions_[1]->view().next << "],\"top\":[";
        for (std::size_t i = 0; i < 3; ++i) {
            const auto& book = i < 2 ? partitions_[0]->book(i) : partitions_[1]->book(0);
            const auto bid = book.top(Side::Bid).value_or(LevelView{});
            const auto ask = book.top(Side::Ask).value_or(LevelView{});
            out << (i == 0 ? "[" : ",[") << bid.price.v << ',' << bid.quantity.v << ',' << ask.price.v << ',' << ask.quantity.v << ']';
        }
        const auto sum = partitions_[0]->executions(0, kWindow);
        out << "],\"exec\":[" << sum.executions << ',' << sum.shares << "]}\n";
    }

    // Every tick issues one decision per strategy; each is checked again when it reaches the gateway.
    void gateway(const Arrival& a) {
        auto& gate = runs_[kStrict].gate;
        for (; !pending_.empty() && pending_.front().first <= a.at; pending_.pop_front()) {
            const auto& d = pending_.front().second;
            const Refusal why = gate.revalidate(d, a.at);
            ++gateway_checked_;
            if (why != Refusal::None) ++gateway_refused_[why];
            if (log_ != nullptr) *log_ << "{\"k\":\"g\",\"t\":" << a.at << ",\"s\":" << d.strategy << ",\"sent\":" << (why == Refusal::None ? "true" : "false") << "}\n";
        }
        if (a.kind != Arrival::Kind::Tick) return;
        for (std::uint32_t s = 0; s < 4; ++s)
            if (const Decision d = gate.decide(s, a.at); d.allowed()) pending_.emplace_back(a.at + kGatewayDelay, d);
    }

    const std::vector<EventFile>& files_;
    std::vector<Fault> faults_;
    std::mt19937_64 rng_;
    std::uint64_t pack_;
    std::uint64_t burst_;
    std::ostream* log_;
    std::optional<replay::JournalWriter> journal_;
    std::array<Publisher, 2> publishers_;
    std::vector<std::unique_ptr<Partition<engine::EngineBook>>> partitions_;
    std::vector<PolicyRun> runs_;
    std::priority_queue<Arrival, std::vector<Arrival>, Later> queue_;
    std::uint64_t order_ = 0;
    std::array<std::uint64_t, 2> retransmits_{}, snapshots_{};
    std::uint64_t account_from_ = 0, account_to_ = 0, evaluated_ = 0;
    std::deque<std::pair<std::uint64_t, Decision>> pending_;
    std::uint64_t gateway_checked_ = 0;
    std::map<Refusal, std::uint64_t> gateway_refused_;
};

int run(int argc, char** argv) {
    if (argc < 4 || argc % 2 != 0) return die("expected ALFA.bfev BETA.bfev GAMMA.bfev and option pairs");
    std::vector<EventFile> files;
    for (int i = 1; i < 4; ++i) {
        auto f = read_event_file(argv[i]);
        if (!f) return die(f.error().detail);
        files.push_back(std::move(*f));
    }
    std::uint64_t seed = 1;
    std::uint64_t pack = 6;
    std::uint64_t burst = 0;
    std::string journal;
    std::ofstream log;
    std::vector<Fault> faults;
    for (int i = 4; i < argc; i += 2) {
        const std::string option = argv[i];
        const std::string value = argv[i + 1];
        const auto number = parse_u64(value);
        if (option == "--fault") faults.push_back(parse_fault(value));
        else if (option == "--log") log.open(value);
        else if (option == "--journal") journal = value;
        else if (option == "--burst" && number && *number <= 100) burst = *number;
        else if (option == "--seed" && number) seed = *number;
        else if (option == "--pack" && number && *number >= 1 && *number <= 30) pack = *number;
        else return die("invalid option " + option);
    }
    if (!log) return die("cannot write the log");
    Lab lab(files, std::move(faults), seed, pack, burst, log.is_open() ? &log : nullptr, journal);
    lab.run();
    lab.report(std::cout);
    if (log.is_open() && !log.flush()) return die("cannot write the log");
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
