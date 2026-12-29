// bf_soak: the live engine under continuous faults, for as long as asked.
//
//   bf_soak --seconds N --dir NEW_DIRECTORY [--rate MESSAGES_PER_S] [--seed N] [--session-messages N]
//
// Three threads share only the queues production uses. The publisher generates two instruments,
// packs them into two redundant lines and damages the transport. The engine recovers, publishes and
// at times records a journal, whose disk work has a thread of its own. The auditor drains observer
// samples and replays finished journals.
//
// Truth is the publisher's own ReferenceBook. Whenever the engine is READY its best levels must
// equal the truth at its cursor, and at the end of a session the whole books must. Occupancy is held
// level, so resident memory is comparable over the entire run.
// Prints one JSON line per interval and a summary. Exit status 1 names the first violated check.
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <thread>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/engine/engine_book.hpp"
#include "bookforge/engine/publisher.hpp"
#include "bookforge/replay/background_journal.hpp"
#include "bookforge/replay/timeline.hpp"

namespace {
using namespace bf;
using namespace std::chrono_literals;
using recovery::FeedState;
using replay::InputKind;
using Clock = std::chrono::steady_clock;
using Buffer = std::vector<std::byte>;
using Engine = recovery::Partition<engine::EngineBook>;
namespace fs = std::filesystem;

constexpr std::size_t kInstruments = 2;
constexpr std::size_t kMaxDatagram = 1400;
constexpr std::size_t kHistory = 1U << 16U;       // messages the publisher can retransmit
constexpr std::size_t kTruths = 1U << 18U;        // cursors at which the engine can be checked
constexpr std::size_t kLiveOrders = 2000;         // per instrument
constexpr std::uint64_t kJournalEvery = 20;       // sessions
constexpr auto kStuck = 30s;                      // no progress for this long is a deadlock
constexpr std::array<wire::Symbol, kInstruments> kSymbols{{{'A', 'L', 'F', 'A'}, {'B', 'E', 'T', 'A'}}};

struct Options {
    std::uint64_t seconds = 0, rate = 100'000, seed = 1, session_messages = 1'000'000;
    fs::path dir;
};
struct Packet {
    InputKind kind{};
    std::uint8_t line = 0;
    std::uint32_t size = 0;
    std::uint64_t attempt = 0;
    std::array<std::byte, kMaxDatagram> bytes;
};
struct Truth {
    std::uint64_t session = 0;
    std::uint64_t seq = 0;
    std::array<std::array<LevelView, 2>, kInstruments> best{};
};
std::uint64_t now_ns() { return static_cast<std::uint64_t>(std::chrono::nanoseconds(Clock::now().time_since_epoch()).count()); }
wire::Session session_name(std::uint64_t n) {
    wire::Session s;
    s.fill('0');
    for (std::size_t i = s.size(); n != 0; n /= 10) s[--i] = static_cast<char>('0' + n % 10);
    return s;
}
std::vector<recovery::InstrumentConfig> instruments(const Options& o) {
    std::vector<recovery::InstrumentConfig> out;
    out.reserve(kInstruments);
    for (const auto& s : kSymbols) out.push_back({s, {.max_orders = 2 * kLiveOrders, .price_lo = {1}, .price_hi = {10'000}, .id_lo = {1}, .id_hi = {o.session_messages}}});
    return out;
}

// Counters have one writer each; the reporting thread only reads.
class Counter {
public:
    void add(std::uint64_t n = 1) noexcept { v_.store(v_.load(std::memory_order_relaxed) + n, std::memory_order_release); }
    void raise(std::uint64_t n) noexcept {
        if (n > v_.load(std::memory_order_relaxed)) v_.store(n, std::memory_order_release);
    }
    [[nodiscard]] std::uint64_t get() const noexcept { return v_.load(std::memory_order_acquire); }
    std::uint64_t take() noexcept { return v_.exchange(0, std::memory_order_acq_rel); }

private:
    std::atomic<std::uint64_t> v_{0};
};
struct Counters {
    // publisher
    Counter sessions, published, sent, bursts, outages, lost, delayed, duplicated, truncated, conflicting, poisoned, silences, abrupt_ends, queue_full, requests_ignored, bad_snapshots;
    // engine
    Counter taken, applied, checked, unchecked, full_checks, invalidations, retransmits, snapshots, operator_rebuilds, stalls, restarts, ready_ns, uncertain_ns;
    Counter backlog, longest_drain_ns, longest_uncertain_ns;  // reset by each report
    // auditor
    Counter samples, sample_gaps, replays, replayed_inputs;
};

struct Shared {
    explicit Shared(const Options& options) : o(options), truth(std::make_unique<Published<Truth>[]>(kTruths)) {}
    const Options& o;
    Counters n;
    SpscRing<Packet> inputs{8192};
    SpscRing<Buffer> snapshots{4};  // bodies too large for a packet, one per snapshot packet
    SpscRing<recovery::Request> requests{64};
    std::unique_ptr<Published<Truth>[]> truth;
    engine::ObserverFeed samples{4096, 16};
    // End of a session: the publisher fills `final`, then raises `ended`; the engine answers in `verified`.
    std::array<CanonicalBook, kInstruments> final;
    std::atomic<std::uint64_t> ended{0}, verified{0};
    // A finished journal passes to the auditor together with the state it must reproduce.
    std::mutex audit;
    fs::path journal;
    Buffer state;
    std::atomic<bool> auditing{false};
    std::atomic<bool> stop{false};

    void fail(const std::string& what) {
        const std::lock_guard lock(error_lock_);
        if (error_.empty()) error_ = what;
        stop.store(true);
    }
    [[nodiscard]] std::string error() {
        const std::lock_guard lock(error_lock_);
        return error_;
    }

private:
    std::mutex error_lock_;
    std::string error_;
};

class Source {
public:
    explicit Source(Shared& s) : s_(s), rng_(s.o.seed), history_(kHistory) {
        for (const auto& i : instruments(s.o)) market_.push_back({.book = ReferenceBook(i.book), .live = {}});
    }

    void run() {
        next_tick_ = Clock::now();
        for (std::uint64_t n = 1; !s_.stop.load(); ++n) session(n);
    }

private:
    struct Stored {
        std::uint8_t size = 0;
        std::array<std::byte, wire::kMaxItchMessage> bytes;
    };
    struct Market {
        ReferenceBook book;
        std::vector<std::uint64_t> live;
        std::uint64_t next_id = 1;
        std::int32_t middle = 5000;
    };
    struct Held {
        std::uint64_t tick;
        std::size_t line;
        Buffer bytes;
    };

    [[nodiscard]] std::uint64_t pick(std::uint64_t n) { return rng_() % n; }
    [[nodiscard]] bool once_in(std::uint64_t n) { return pick(n) == 0; }

    void session(std::uint64_t number) {
        number_ = number;
        name_ = session_name(number);
        next_ = 1;
        held_.clear();
        for (auto& i : market_) i.book.apply(make_simple(0, EventKind::Clear)), i.live.clear(), i.next_id = 1;
        const auto first = Buffer(std::as_bytes(std::span(name_)).begin(), std::as_bytes(std::span(name_)).end());
        // Packets of the new session overtake the word that it may be trusted.
        if (number > 1) for (std::size_t line = 0; line < 2; ++line) (void)push(InputKind::Datagram, line, 0, wire::FrameWriter(scratch_, name_).control(wire::FrameKind::Heartbeat, 1));
        while (!push(InputKind::Session, 0, 1, first) && !s_.stop.load()) std::this_thread::sleep_for(100us);
        s_.n.sessions.add();
        const std::uint64_t length = s_.o.session_messages - pick(s_.o.session_messages / 4);
        while (next_ <= length && !s_.stop.load()) tick(true);
        if (once_in(8)) {
            s_.n.abrupt_ends.add();
            return;
        }
        finish();
    }
    void finish() {
        for (std::size_t i = 0; i < kInstruments; ++i) s_.final[i] = market_[i].book.export_canonical();
        s_.ended.store(number_, std::memory_order_release);
        const auto from = Clock::now();
        while (s_.verified.load(std::memory_order_acquire) != number_ && !s_.stop.load()) {
            tick(false);
            if (Clock::now() - from > kStuck) s_.fail("session " + std::to_string(number_) + " never converged after its end");
        }
    }

    // One millisecond of the feed.
    void tick(bool open) {
        std::this_thread::sleep_until(next_tick_ += 1ms);
        if (Clock::now() - next_tick_ > 1s) next_tick_ = Clock::now();  // the machine slept; do not repay it as a burst
        ++tick_;
        if (open) schedule_faults();
        if (open) {
            owed_ += static_cast<double>(s_.o.rate) / 1000 * (tick_ < burst_until_ ? 10 : 1);
            while (owed_ >= 1 && next_ < s_.o.session_messages) datagram();
        }
        for (std::size_t i = 0; i < held_.size();) {
            if (held_[i].tick > tick_) {
                ++i;
                continue;
            }
            (void)push(InputKind::Datagram, held_[i].line, 0, held_[i].bytes);
            held_[i] = std::move(held_.back());
            held_.pop_back();
        }
        if (tick_ >= silent_until_)
            for (std::size_t line = 0; line < 2; ++line) (void)push(InputKind::Datagram, line, 0, wire::FrameWriter(scratch_, name_).control(open ? wire::FrameKind::Heartbeat : wire::FrameKind::EndOfSession, next_));
        answer();
    }
    void schedule_faults() {
        if (once_in(20'000)) burst_until_ = tick_ + 100, s_.n.bursts.add();
        if (once_in(2000)) outage_ = 1 + pick(200), s_.n.outages.add();         // datagrams lost on both lines
        if (once_in(10'000)) silent_until_ = tick_ + 12, s_.n.silences.add();   // longer than the engine tolerates
        if (once_in(5000)) poison_ = true;
    }

    void datagram() {
        const std::size_t wanted = 1 + pick(8);
        const std::uint64_t first = next_;
        std::array<std::byte, wire::kMaxItchMessage> b{};
        for (std::size_t i = 0; i < wanted && next_ < s_.o.session_messages; ++i) {
            const auto m = message(b);
            Stored& h = history_[next_ % kHistory];
            h.size = static_cast<std::uint8_t>(m.size());
            std::ranges::copy(m, h.bytes.begin());
            Truth t{.session = number_, .seq = next_, .best = {}};
            for (std::size_t k = 0; k < kInstruments; ++k)
                for (const Side side : {Side::Bid, Side::Ask}) t.best[k][index_of(side)] = market_[k].book.top(side).value_or(LevelView{});
            s_.truth[next_ % kTruths].store(t);
            ++next_;
            owed_ -= 1;
        }
        s_.n.published.add(next_ - first);
        send(first, static_cast<std::size_t>(next_ - first));
    }
    wire::Bytes message(std::span<std::byte, wire::kMaxItchMessage> b) {
        const std::uint64_t ns = 34'200'000'000'000 + next_ * 1000;
        if (next_ <= kInstruments) return wire::encode_directory(static_cast<std::uint16_t>(next_), kSymbols[next_ - 1], ns, b);
        const std::size_t k = next_ <= 2 * kInstruments ? next_ - kInstruments - 1 : pick(kInstruments);
        Event e = next_ <= 2 * kInstruments ? opening() : change(market_[k]);
        e.instrument = {static_cast<std::uint32_t>(k + 1)};
        e.exchange_ns = {ns};
        if (e.kind != EventKind::Status && market_[k].book.apply(e).code != OutcomeCode::Applied) s_.fail("the publisher generated an illegal event");
        return wire::encode_itch(e, kSymbols[k], b);
    }
    static Event opening() {
        Event e = make_simple(0, EventKind::Status);
        e.status = TradingStatus::Trading;
        return e;
    }
    Event change(Market& m) {
        if (once_in(5000)) m.middle = std::clamp(m.middle + (once_in(2) ? 1 : -1), 1000, 9000);
        const auto quantity = static_cast<std::uint32_t>(1 + pick(100));
        const auto price = [&](Side s) { return m.middle + (s == Side::Bid ? -1 - static_cast<std::int32_t>(pick(50)) : static_cast<std::int32_t>(pick(50))); };
        if (m.live.empty() || pick(100) < (m.live.size() < kLiveOrders ? 60U : 20U)) {
            const Side side = once_in(2) ? Side::Bid : Side::Ask;
            m.live.push_back(m.next_id);
            return make_add(next_, m.next_id++, side, price(side), quantity);
        }
        std::uint64_t& slot = m.live[pick(m.live.size())];
        const std::uint64_t id = slot;
        const OrderInfo order = m.book.order({id}).value_or(OrderInfo{});
        const std::uint64_t action = pick(10);
        if (action < 2) {
            slot = m.next_id++;
            return make_replace(next_, id, slot, price(order.side), quantity);
        }
        if (action < 5 && order.remaining.v > 1) return make_reduce(next_, id, 1 + static_cast<std::uint32_t>(pick(order.remaining.v - 1)), once_in(3) ? ReduceReason::Cancel : ReduceReason::Execute);
        slot = m.live.back();
        m.live.pop_back();
        return action < 8 ? make_delete(next_, id) : make_reduce(next_, id, order.remaining.v, ReduceReason::Execute);
    }

    wire::Bytes frame(std::uint64_t first, std::size_t count) {
        wire::FrameWriter w(scratch_, name_);
        w.begin(first);
        for (std::uint64_t q = first; q < first + count; ++q)
            if (!w.append(wire::Bytes(history_[q % kHistory].bytes).first(history_[q % kHistory].size))) break;
        return w.finish();
    }
    // Sends one datagram on both lines, with whatever befalls it.
    void send(std::uint64_t first, std::size_t count) {
        const bool silent = tick_ < silent_until_;
        if (outage_ > 0 || silent) {
            outage_ -= outage_ > 0 ? 1 : 0;
            s_.n.lost.add(2);
            return;
        }
        if (first > 2 * kInstruments && std::exchange(poison_, false)) {
            impossible(first);
            return;
        }
        bool complete = false;  // whether line 0 carried the true bytes first
        for (std::size_t line = 0; line < 2; ++line) {
            auto f = frame(first, count);
            if (once_in(500)) {
                s_.n.lost.add();
            } else if (once_in(1000)) {
                s_.n.delayed.add();
                held_.push_back({tick_ + 1 + pick(5), line, Buffer(f.begin(), f.end())});
            } else if (once_in(5000)) {
                s_.n.truncated.add();
                (void)push(InputKind::Datagram, line, 0, f.first(f.size() - 1 - pick(f.size() - 1)));
            } else if (line == 1 && complete && once_in(20'000)) {
                s_.n.conflicting.add();
                scratch_[f.size() - 1] ^= std::byte{1};
                (void)push(InputKind::Datagram, line, 0, f);
            } else {
                complete = push(InputKind::Datagram, line, 0, f);
                if (once_in(1000)) s_.n.duplicated.add(), (void)push(InputKind::Datagram, line, 0, f);
            }
        }
    }
    // Both lines agree on a cancel of an order that never existed.
    void impossible(std::uint64_t seq) {
        s_.n.poisoned.add();
        Event e = make_delete(seq, s_.o.session_messages);
        e.instrument = {1};
        std::array<std::byte, wire::kMaxItchMessage> b{};
        wire::FrameWriter w(scratch_, name_);
        w.begin(seq);
        (void)w.append(wire::encode_itch(e, kSymbols[0], b));
        const auto f = w.finish();
        for (std::size_t line = 0; line < 2; ++line) (void)push(InputKind::Datagram, line, 0, f);
    }

    void answer() {
        while (const recovery::Request* r = s_.requests.front()) {
            const recovery::Request request = *r;
            s_.requests.pop();
            if (request.session != name_ || once_in(6)) {
                s_.n.requests_ignored.add();
            } else if (request.kind == recovery::Request::Kind::Retransmit) {
                std::uint64_t at = request.first;
                const std::uint64_t end = std::min<std::uint64_t>(at + request.count, next_);
                while (at < end && at + kHistory > next_) {
                    wire::Frame f;
                    const auto bytes = frame(at, static_cast<std::size_t>(end - at));
                    if (wire::parse_frame(bytes, f) != wire::FrameError::None || !push(InputKind::Retransmit, 0, request.attempt, bytes)) break;
                    at += f.count;
                }
            } else {
                snapshot(request.attempt);
            }
        }
    }
    void snapshot(std::uint64_t attempt) {
        Buffer* body = s_.snapshots.claim();
        if (body == nullptr) return;
        recovery::Snapshot s{.partition = 0, .session = name_, .next = next_, .generation = next_, .exchange_ns = 34'200'000'000'000 + (next_ - 1) * 1000, .instruments = {}};
        for (std::size_t k = 0; k < kInstruments; ++k) s.instruments.push_back({static_cast<std::uint16_t>(k + 1), kSymbols[k], next_ > kInstruments + k + 1 ? TradingStatus::Trading : TradingStatus::None, market_[k].book.export_canonical()});
        *body = recovery::encode_snapshot(s);
        const bool stale = once_in(8) && !previous_.empty();  // one taken earlier, possibly in another session
        std::swap(previous_, *body);
        if (!stale) *body = previous_;
        const bool damaged = once_in(10);
        if (damaged) (*body)[pick(body->size())] ^= std::byte{4};
        if (stale || damaged) s_.n.bad_snapshots.add();
        if (push(InputKind::Snapshot, 0, attempt, {})) s_.snapshots.publish();
    }

    // A full queue loses the packet, as a full socket buffer would.
    bool push(InputKind kind, std::size_t line, std::uint64_t attempt, wire::Bytes bytes) {
        Packet* p = s_.inputs.claim();
        if (p == nullptr) {
            s_.n.queue_full.add();
            return false;
        }
        p->kind = kind;
        p->line = static_cast<std::uint8_t>(line);
        p->attempt = attempt;
        p->size = static_cast<std::uint32_t>(bytes.size());
        std::ranges::copy(bytes, p->bytes.begin());
        s_.inputs.publish();
        s_.n.sent.add();
        return true;
    }

    Shared& s_;
    std::mt19937_64 rng_;
    std::vector<Stored> history_;
    std::vector<Market> market_;
    std::vector<Held> held_;
    Buffer previous_;
    std::array<std::byte, kMaxDatagram> scratch_{};
    wire::Session name_{};
    Clock::time_point next_tick_;
    std::uint64_t number_ = 0, next_ = 1, tick_ = 0;
    std::uint64_t burst_until_ = 0, silent_until_ = 0, outage_ = 0;
    double owed_ = 0;
    bool poison_ = false;
};

class Worker {
public:
    explicit Worker(Shared& s) : s_(s), rng_(s.o.seed + 1) {}

    void run() {
        started_ = now_ns();
        while (!s_.stop.load()) {
            const std::uint64_t sent = s_.n.sent.get(), taken = s_.n.taken.get();  // a packet can be taken before it is counted as sent
            const std::uint64_t waiting = sent > taken ? sent - taken : 0;
            s_.n.backlog.raise(waiting);
            if (waiting > 1000 && behind_since_ == 0) behind_since_ = now_ns();
            if (waiting < 10 && behind_since_ != 0) s_.n.longest_drain_ns.raise(now_ns() - std::exchange(behind_since_, 0));
            if (const Packet* p = s_.inputs.front()) {
                take(*p);
                s_.inputs.pop();
                s_.n.taken.add();
            } else {
                std::this_thread::sleep_for(50us);
            }
            if (partition_ && partition_->next_timer() != 0 && now_ns() >= partition_->next_timer()) apply({.kind = InputKind::Timer, .at_ns = now_ns(), .bytes = {}});
            if (partition_ && rng_() % 200'000 == 0) {
                s_.n.stalls.add();
                std::this_thread::sleep_for(30ms);
            }
        }
    }

private:
    void take(const Packet& p) {
        const wire::Bytes bytes{p.bytes.data(), p.size};
        if (p.kind == InputKind::Session) return begin(bytes);
        if (!partition_) return;  // nothing before the first session
        if (p.kind == InputKind::Snapshot) {
            const Buffer* body = s_.snapshots.front();
            while (body == nullptr) body = s_.snapshots.front();  // published right after the packet
            apply({.kind = p.kind, .at_ns = now_ns(), .attempt = p.attempt, .bytes = *body});
            s_.snapshots.pop();
            return;
        }
        apply({.kind = p.kind, .line = p.line, .at_ns = now_ns(), .attempt = p.attempt, .bytes = bytes});
    }

    void begin(wire::Bytes bytes) {
        wire::Session name;
        std::memcpy(name.data(), bytes.data(), name.size());
        ++number_;
        retire_journal();
        // A recorded session begins with a cold engine, as after a process restart.
        if (!partition_ || (number_ % kJournalEvery == 2 && !s_.auditing.load(std::memory_order_acquire))) {
            partition_ = std::make_unique<Engine>(std::uint16_t{0}, name, 1, instruments(s_.o), recovery::RecoveryLimits{});
            publisher_ = std::make_unique<engine::Publisher>(kInstruments, &s_.samples);
            s_.n.restarts.add();
            if (number_ % kJournalEvery == 2) {
                const auto dir = s_.o.dir / ("journal-" + std::to_string(number_));
                auto w = replay::BackgroundJournal::create(dir, {.id = number_, .limits = {}, .partitions = {{name, 1, instruments(s_.o)}}});
                if (!w) return s_.fail("journal: " + w.error().detail);
                journal_.emplace(std::move(*w));
                journal_dir_ = dir;
                committed_at_ = now_ns();
            }
            return;
        }
        apply({.kind = InputKind::Session, .at_ns = now_ns(), .attempt = 1, .bytes = bytes});
    }
    void retire_journal() {
        if (!journal_) return;
        if (const auto r = journal_->close(); !r) return s_.fail("journal: " + r.error().detail);
        journal_.reset();
        wire::ByteWriter w;
        partition_->save(w);
        const std::lock_guard lock(s_.audit);
        s_.journal = journal_dir_;
        s_.state = std::move(w.out);
        s_.auditing.store(true, std::memory_order_release);
    }

    // The one way an input reaches the partition, so the journal misses none.
    void apply(const replay::Input& in) {
        if (journal_) {
            if (const auto r = journal_->append(in); !r) return s_.fail("journal: " + r.error().detail);
            if (in.at_ns - committed_at_ > 1'000'000'000) {
                if (const auto r = journal_->request_commit(); !r) return s_.fail("journal: " + r.error().detail);
                committed_at_ = in.at_ns;
            }
        }
        Engine& p = *partition_;
        const bool ready = p.view().state == FeedState::Ready;
        const std::uint64_t applied = p.stats().applied;
        switch (in.kind) {
            case InputKind::Datagram: p.on_datagram(in.line, in.at_ns, in.bytes); break;
            case InputKind::Retransmit: p.on_retransmit(in.attempt, in.at_ns, in.bytes); break;
            case InputKind::Snapshot: (void)p.on_snapshot(in.attempt, in.at_ns, in.bytes); break;
            case InputKind::Timer: p.on_timer(in.at_ns); break;
            case InputKind::Session: {
                wire::Session name;
                std::memcpy(name.data(), in.bytes.data(), name.size());
                p.begin_session(name, in.attempt, in.at_ns);
                break;
            }
            case InputKind::Rebuild: p.rebuild(in.at_ns); break;
            case InputKind::Loss: break;
        }
        s_.n.applied.add(p.stats().applied - applied);
        publisher_->publish(p);
        for (const auto& r : p.requests) {
            (r.kind == recovery::Request::Kind::Snapshot ? s_.n.snapshots : s_.n.retransmits).add();
            if (recovery::Request* slot = s_.requests.claim()) *slot = r, s_.requests.publish();
        }
        p.requests.clear();
        p.transitions.clear();
        account(in.at_ns, ready);
        check();
        if (p.view().state == FeedState::Failed) {
            s_.n.operator_rebuilds.add();
            apply({.kind = InputKind::Rebuild, .at_ns = in.at_ns, .bytes = {}});
        }
    }
    void account(std::uint64_t now, bool was_ready) {
        const auto state = partition_->view().state;
        const bool settled = state == FeedState::Ready || state == FeedState::Stopped;
        (was_ready ? s_.n.ready_ns : s_.n.uncertain_ns).add(now - started_);
        started_ = now;
        if (was_ready && !settled) s_.n.invalidations.add();
        if (settled) uncertain_since_ = 0;
        else if (uncertain_since_ == 0) uncertain_since_ = now;
        else s_.n.longest_uncertain_ns.raise(now - uncertain_since_);
    }
    void check() {
        const auto& v = partition_->view();
        if (v.state == FeedState::Ready && v.next > 1) {
            Truth t;
            if (!s_.truth[(v.next - 1) % kTruths].try_load(t) || t.session != number_ || t.seq != v.next - 1) {
                s_.n.unchecked.add();
            } else {
                s_.n.checked.add();
                for (std::size_t k = 0; k < kInstruments; ++k)
                    for (const Side side : {Side::Bid, Side::Ask})
                        if (partition_->book(k).top(side).value_or(LevelView{}) != t.best[k][index_of(side)]) s_.fail("READY with a wrong best level in session " + std::to_string(number_) + " at message " + std::to_string(t.seq));
            }
        }
        if (v.state == FeedState::Stopped && s_.ended.load(std::memory_order_acquire) == number_ && s_.verified.load(std::memory_order_relaxed) != number_) {
            for (std::size_t k = 0; k < kInstruments; ++k) {
                if (partition_->book(k).export_canonical() != s_.final[k]) s_.fail("the final book of session " + std::to_string(number_) + " differs from the truth");
                if (const auto problem = partition_->book(k).validate(); !problem.empty()) s_.fail("inconsistent book: " + problem);
            }
            s_.n.full_checks.add();
            s_.verified.store(number_, std::memory_order_release);
        }
    }
    Shared& s_;
    std::mt19937_64 rng_;
    std::unique_ptr<Engine> partition_;
    std::unique_ptr<engine::Publisher> publisher_;
    std::optional<replay::BackgroundJournal> journal_;
    fs::path journal_dir_;
    std::uint64_t number_ = 0, started_ = 0, committed_at_ = 0, behind_since_ = 0, uncertain_since_ = 0;
};

class Auditor {
public:
    explicit Auditor(Shared& s) : s_(s), rng_(s.o.seed + 2) {}
    void run() {
        while (!s_.stop.load()) {
            while (const engine::InstrumentView* v = s_.samples.ring.front()) {
                s_.n.samples.add();
                if (v->ordinal > last_ + s_.samples.sample_every && last_ != 0) s_.n.sample_gaps.add();
                last_ = v->ordinal;
                s_.samples.ring.pop();
            }
            if (s_.auditing.load(std::memory_order_acquire)) {
                replay();
                s_.auditing.store(false, std::memory_order_release);
            }
            std::this_thread::sleep_for(once_in(5000) ? 2s : 1ms);  // at times a viewer hangs
        }
    }

private:
    [[nodiscard]] bool once_in(std::uint64_t n) { return rng_() % n == 0; }
    void replay() {
        const std::lock_guard lock(s_.audit);
        std::uint64_t whole = 0;
        {
            auto t = replay::Timeline::open(s_.journal);
            if (!t) return s_.fail("replay: " + t.error().detail);
            if (const auto r = t->seek(t->size()); !r) return s_.fail("replay: " + r.error().detail);
            if (t->state() != s_.state) return s_.fail("replaying " + s_.journal.filename().string() + " gives another state");
            whole = t->size();
        }
        // The same journal as an interrupted write would have left it.
        fs::path last;
        for (const auto& e : fs::directory_iterator(s_.journal)) last = std::max(last, e.path());
        const auto size = fs::file_size(last);
        fs::resize_file(last, size - 1 - rng_() % std::min<std::uintmax_t>(40, size - 1));  // damages the end marker only
        if (const auto j = replay::Journal::open(s_.journal); !j || j->size() != whole) return s_.fail("a torn end marker cost recorded inputs");
        fs::remove_all(s_.journal);
        s_.n.replays.add();
        s_.n.replayed_inputs.add(whole);
    }
    Shared& s_;
    std::mt19937_64 rng_;
    std::uint64_t last_ = 0;
};

std::uint64_t resident_bytes() {
    std::ifstream in("/proc/self/statm");
    std::uint64_t total = 0, resident = 0;
    in >> total >> resident;
    return resident * static_cast<std::uint64_t>(::sysconf(_SC_PAGESIZE));
}
void print(const Counters& n) {
    auto put = [first = true](const char* name, std::uint64_t v) mutable { std::printf("%s\"%s\":%llu", std::exchange(first, false) ? "" : ",", name, static_cast<unsigned long long>(v)); };
#define BF_PUT(field) put(#field, n.field.get())
    BF_PUT(sessions), BF_PUT(published), BF_PUT(sent), BF_PUT(bursts), BF_PUT(outages), BF_PUT(lost), BF_PUT(delayed), BF_PUT(duplicated), BF_PUT(truncated), BF_PUT(conflicting), BF_PUT(poisoned);
    BF_PUT(silences), BF_PUT(abrupt_ends), BF_PUT(queue_full), BF_PUT(requests_ignored), BF_PUT(bad_snapshots), BF_PUT(taken), BF_PUT(applied), BF_PUT(checked), BF_PUT(unchecked), BF_PUT(full_checks);
    BF_PUT(invalidations), BF_PUT(retransmits), BF_PUT(snapshots), BF_PUT(operator_rebuilds), BF_PUT(stalls), BF_PUT(restarts), BF_PUT(ready_ns), BF_PUT(uncertain_ns), BF_PUT(samples), BF_PUT(sample_gaps);
    BF_PUT(replays), BF_PUT(replayed_inputs);
#undef BF_PUT
}

int run(const Options& o) {
    Shared s(o);
    Source source(s);
    Worker worker(s);
    Auditor auditor(s);
    const auto guarded = [&s](auto& part) {
        return std::jthread([&s, &part] {
            try {
                part.run();
            } catch (const std::exception& e) {
                s.fail(e.what());
            }
        });
    };
    const auto start = Clock::now();
    {
        const auto a = guarded(auditor), w = guarded(worker), p = guarded(source);
        std::uint64_t applied = 0;
        auto progress = start, report = start;
        std::vector<std::uint64_t> resident;
        while (!s.stop.load() && Clock::now() - start < std::chrono::seconds(o.seconds)) {
            std::this_thread::sleep_for(500ms);
            resident.push_back(resident_bytes());
            const auto now = Clock::now();
            if (const auto n = s.n.applied.get(); n != applied) applied = n, progress = now;
            if (now - progress > kStuck) {
                std::fprintf(stderr, "bf_soak: no message was applied for 30 s\n");
                std::fflush(nullptr);
                _exit(3);  // a stuck thread cannot be joined
            }
            if (now - report < 10s) continue;
            report = now;
            std::ranges::nth_element(resident, resident.begin() + static_cast<std::ptrdiff_t>(resident.size() / 2));
            std::printf("{\"at_s\":%.1f,\"rss_bytes\":%llu,\"peak_backlog\":%llu,\"longest_drain_ns\":%llu,\"longest_uncertain_ns\":%llu,", std::chrono::duration<double>(now - start).count(),
                        static_cast<unsigned long long>(resident[resident.size() / 2]), static_cast<unsigned long long>(s.n.backlog.take()), static_cast<unsigned long long>(s.n.longest_drain_ns.take()),
                        static_cast<unsigned long long>(s.n.longest_uncertain_ns.take()));
            print(s.n);
            std::printf("}\n");
            std::fflush(stdout);
            resident.clear();
        }
        s.stop.store(true);
    }
    const auto error = s.error();
    std::printf("{\"summary\":true,\"seconds\":%.1f,\"input_queue\":%zu,\"samples_offered\":%llu,\"samples_dropped\":%llu,", std::chrono::duration<double>(Clock::now() - start).count(), s.inputs.capacity(),
                static_cast<unsigned long long>(s.samples.offered.load()), static_cast<unsigned long long>(s.samples.dropped.load()));
    print(s.n);
    std::printf("}\n");
    if (!error.empty()) std::fprintf(stderr, "bf_soak: %s\n", error.c_str());
    return error.empty() ? 0 : 1;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        Options o;
        for (int i = 1; i < argc; i += 2) {
            const std::string name = argv[i], value = i + 1 < argc ? argv[i + 1] : "";
            const auto n = parse_u64(value);
            if (name == "--dir" && !value.empty()) o.dir = value;
            else if (name == "--seconds" && n) o.seconds = *n;
            else if (name == "--rate" && n && *n >= 1000) o.rate = *n;
            else if (name == "--seed" && n) o.seed = *n;
            else if (name == "--session-messages" && n && *n >= 10'000) o.session_messages = *n;
            else throw std::runtime_error("invalid option " + name);
        }
        if (o.seconds == 0 || o.dir.empty() || !fs::create_directories(o.dir)) throw std::runtime_error("needs --seconds and a --dir that does not exist");
        return run(o);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "bf_soak: %s\n", e.what());
        return 2;
    }
}
