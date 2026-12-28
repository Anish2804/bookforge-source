// Owns one partition: line merging, books, trade history and the recovery state machine.
//
// Single writer. Time only enters through arguments, so any run can be repeated exactly.
//
//   COLD -> WARMING -> READY <-> SUSPECT -> REPAIRING -> REBUILDING -> FAILED
//
// From any uncertain state READY returns the moment nothing known is missing, whichever source
// supplied it. While uncertain the books stay at the last verified prefix. A missing message has an
// unknown instrument, so uncertainty always covers the whole partition.
#pragma once
#include <memory>
#include <optional>

#include "bookforge/book/contract.hpp"
#include "bookforge/feed/line_merger.hpp"
#include "bookforge/recovery/readiness.hpp"
#include "bookforge/recovery/snapshot.hpp"

namespace bf::recovery {

struct RecoveryLimits {
    std::size_t window = 4096;                       // messages held above a gap
    std::uint64_t line_wait_ns = 500'000;            // how long the other line may take before asking
    std::uint64_t retransmit_timeout_ns = 2'000'000;
    std::uint64_t snapshot_timeout_ns = 20'000'000;
    std::uint64_t silence_ns = 5'000'000;            // several heartbeat intervals
    std::uint32_t retransmit_attempts = 3;
    std::uint32_t snapshot_attempts = 3;
    std::uint16_t request_messages = 1024;           // most one request may ask for
    std::uint32_t executions_kept = 1U << 14U;       // per instrument
};
struct InstrumentConfig {
    wire::Symbol symbol{};
    BookConfig book;
};
struct Request {
    enum class Kind : std::uint8_t { Retransmit, Snapshot } kind{};
    std::uint64_t attempt = 0;  // must come back with the reply
    wire::Session session{};
    std::uint64_t first = 0;    // Retransmit: first missing. Snapshot: lowest acceptable `next`
    std::uint16_t count = 0;    // Retransmit only
};
struct Transition {
    std::uint64_t at_ns = 0;
    std::uint64_t generation = 0;
    FeedState from{};
    FeedState to{};
    Cause cause{};
    std::uint64_t next = 0;
};
struct RecoveryStats {
    std::uint64_t applied = 0;
    std::uint64_t peak_behind = 0;  // most messages known to exist but not yet applied
    std::uint64_t malformed_frames = 0;
    std::uint64_t conflicts = 0;
    std::uint64_t retired_session_frames = 0;
    std::uint64_t obsolete_replies = 0;
    std::uint64_t retransmits_requested = 0;
    std::uint64_t snapshots_requested = 0;
    std::uint64_t snapshots_applied = 0;
    std::array<std::uint64_t, kSnapshotErrors> snapshots_refused{};
};

// Fixed-size record of recent displayed executions. Overwriting an unexpired entry is reported, so
// a full ring shortens the claimed coverage instead of silently undercounting.
class ExecutionHistory {
public:
    struct Sum {
        std::uint64_t executions = 0;
        std::uint64_t shares = 0;
        friend bool operator==(const Sum&, const Sum&) = default;
    };
    explicit ExecutionHistory(std::uint32_t capacity) : ring_(std::bit_ceil(std::max(capacity, 1U))) {}
    static std::uint64_t bytes(std::uint32_t capacity) noexcept { return std::uint64_t{std::bit_ceil(std::max(capacity, 1U))} * sizeof(Entry); }
    void clear() noexcept { count_ = 0; }
    // Returns the exchange time of an evicted execution, or 0.
    std::uint64_t record(std::uint64_t ns, std::uint32_t shares) noexcept {
        Entry& e = ring_[count_ & (ring_.size() - 1)];
        const std::uint64_t evicted = count_ >= ring_.size() ? e.ns : 0;
        e = {ns, shares};
        ++count_;
        return evicted;
    }
    // Executions in (now - window, now]. O(matches).
    [[nodiscard]] Sum over(std::uint64_t now, std::uint64_t window) const noexcept {
        Sum sum;
        const std::uint64_t from = now > window ? now - window : 0;
        const std::uint64_t kept = std::min<std::uint64_t>(count_, ring_.size());
        for (std::uint64_t i = 0; i < kept; ++i) {
            const Entry& e = ring_[(count_ - 1 - i) & (ring_.size() - 1)];
            if (e.ns <= from && now > window) break;
            ++sum.executions;
            sum.shares += e.shares;
        }
        return sum;
    }

    void save(wire::ByteWriter& w) const {
        const std::uint64_t kept = std::min<std::uint64_t>(count_, ring_.size());
        w.put<4>(kept);
        for (std::uint64_t i = count_ - kept; i < count_; ++i) {
            const Entry& e = ring_[i & (ring_.size() - 1)];
            w.put<8>(e.ns);
            w.put<4>(e.shares);
        }
    }
    [[nodiscard]] bool load(wire::ByteReader& r) noexcept {
        clear();
        const auto kept = r.get<4>();
        if (kept > ring_.size()) return false;
        for (std::uint64_t i = 0; i < kept; ++i) {
            const auto ns = r.get<8>();
            record(ns, static_cast<std::uint32_t>(r.get<4>()));
        }
        return r.ok();
    }

private:
    struct Entry {
        std::uint64_t ns;
        std::uint32_t shares;
    };
    std::vector<Entry> ring_;
    std::uint64_t count_ = 0;
};

template <QueueBookPolicy Book>
class Partition {
public:
    // `first` is the sequence the session starts at; the books are empty before it.
    Partition(std::uint16_t id, const wire::Session& session, std::uint64_t first, const std::vector<InstrumentConfig>& instruments, const RecoveryLimits& limits)
        : id_(id), limits_(limits), merger_(session, first, limits.window), by_locate_(1U << 16U, kUnbound) {
        // Two books per instrument from the start: a rebuild must not depend on finding memory.
        for (const auto& i : instruments) instruments_.push_back(std::make_unique<Instrument>(i, limits.executions_kept));
        view_.session = session;
        view_.next = first;
        view_.status.assign(instruments_.size(), TradingStatus::None);
    }

    // What the constructor will allocate, for callers that take the configuration from a file.
    [[nodiscard]] static std::uint64_t fixed_bytes(const RecoveryLimits& l) noexcept { return feed::LineMerger::bytes(l.window) + (std::uint64_t{1} << 16U) * (sizeof(std::uint16_t) + sizeof(wire::Symbol)); }
    [[nodiscard]] static std::uint64_t instrument_bytes(const InstrumentConfig& i, const RecoveryLimits& l) noexcept { return 2 * Book::reserved_bytes(i.book) + ExecutionHistory::bytes(l.executions_kept); }

    // The view's address is stable for the partition's lifetime.
    [[nodiscard]] const PartitionView& view() const noexcept { return view_; }
    [[nodiscard]] const Book& book(std::size_t instrument) const noexcept { return instruments_[instrument]->books[live_]; }
    [[nodiscard]] ExecutionHistory::Sum executions(std::size_t instrument, std::uint64_t window_ns) const noexcept {
        return instruments_[instrument]->history.over(view_.exchange_ns, window_ns);
    }
    [[nodiscard]] const RecoveryStats& stats() const noexcept { return stats_; }
    [[nodiscard]] const feed::LineStats& line(std::size_t i) const noexcept { return merger_.line(i); }
    [[nodiscard]] feed::Gap gap() const noexcept { return merger_.first_gap(); }
    // Drained by the caller after each call that changes the partition.
    std::vector<Request> requests;
    std::vector<Transition> transitions;

    void on_datagram(std::size_t line, std::uint64_t now, wire::Bytes datagram) {
        wire::Frame frame;
        if (wire::parse_frame(datagram, frame) != wire::FrameError::None) {
            ++stats_.malformed_frames;  // if it carried anything, the sequence will show the hole
            return;
        }
        if (frame.session != merger_.session()) {
            if (std::ranges::find(retired_, frame.session) != retired_.end()) {
                ++stats_.retired_session_frames;
                return;
            }
            foreign_ = true;  // possibly a restart; only a trusted source can say so
            settle(now);
            return;
        }
        view_.heard_ns = now;
        if (view_.state == FeedState::Cold) enter(FeedState::Warming, Cause::FirstFrame, now);
        merger_.accept(line, now, frame, *this);
        settle(now);
    }

    void on_retransmit(std::uint64_t attempt, std::uint64_t now, wire::Bytes datagram) {
        wire::Frame frame;
        if (attempt != attempt_ || view_.state != FeedState::Repairing || wire::parse_frame(datagram, frame) != wire::FrameError::None || frame.session != merger_.session()) {
            ++stats_.obsolete_replies;
            return;
        }
        frame.for_each([&](std::uint64_t seq, wire::Bytes message) { merger_.repair(seq, message, *this); });
        settle(now);
    }

    SnapshotError on_snapshot(std::uint64_t attempt, std::uint64_t now, wire::Bytes bytes) {
        if (attempt != attempt_ || view_.state != FeedState::Rebuilding) {
            ++stats_.obsolete_replies;
            return SnapshotError::Superseded;
        }
        const auto refused = restore(bytes);
        if (refused != SnapshotError::None) {
            ++stats_.snapshots_refused[static_cast<std::size_t>(refused)];
            return refused;  // the deadline stays armed and doubles as back-off
        }
        ++stats_.snapshots_applied;
        rebuilt_ = true;
        settle(now);
        return refused;
    }

    void on_timer(std::uint64_t now) {
        if (view_.state == FeedState::Ready && now - view_.heard_ns > limits_.silence_ns) {
            enter(FeedState::Suspect, Cause::Silence, now);  // proves nothing about what was lost, so nothing is requested
            return;
        }
        if (deadline_ == 0 || now < deadline_) return;
        switch (view_.state) {
            case FeedState::Suspect: ask_retransmit(now, Cause::Gap); break;
            case FeedState::Repairing:
                if (tries_ < limits_.retransmit_attempts) ask_retransmit(now, Cause::RetransmitTimeout);
                else ask_snapshot(now, Cause::RetransmitTimeout);
                break;
            case FeedState::Rebuilding:
                if (tries_ < limits_.snapshot_attempts) ask_snapshot(now, Cause::SnapshotTimeout);
                else {
                    disarm();
                    enter(FeedState::Failed, Cause::SnapshotTimeout, now);
                }
                break;
            default: break;
        }
    }

    // Earliest time at which on_timer() would do anything; 0 when only new input can matter. Lets an
    // event loop sleep instead of polling.
    [[nodiscard]] std::uint64_t next_timer() const noexcept {
        if (view_.state == FeedState::Ready) return view_.heard_ns + limits_.silence_ns + 1;
        return deadline_;
    }

    // A trusted session transition. Packets of every earlier session are ignored from here on.
    void begin_session(const wire::Session& session, std::uint64_t first, std::uint64_t now) {
        retired_.push_back(merger_.session());
        merger_.restart(session, first);
        for (auto& i : instruments_) {
            i->books[live_].reset();
            i->history.clear();
        }
        std::ranges::fill(by_locate_, kUnbound);
        std::ranges::fill(view_.status, TradingStatus::None);
        directory_.clear();
        books_from_ = first;
        poisoned_.reset();
        foreign_ = false;
        disarm();
        view_.session = session;
        view_.next = first;
        view_.exchange_ns = view_.history_from_ns = 0;
        enter(FeedState::Warming, Cause::SessionStarted, now);
    }

    // Operator action: distrust the books and rebuild. The only way out of FAILED within a session.
    void rebuild(std::uint64_t now) {
        poison(view_.next - 1, Cause::OperatorRequest);
        tries_ = 0;
        ask_snapshot(now, Cause::OperatorRequest);
    }

    // LineMerger sink.
    void deliver(std::uint64_t seq, wire::Bytes bytes) {
        if (poisoned_) return;  // the books stay at the last verified prefix
        wire::ItchMessage m;
        if (wire::decode_itch(bytes, seq, m) != wire::ItchError::None) return poison(seq, Cause::BadMessage);
        if (directory_.observe(m) != wire::Directory::Check::Ok) return poison(seq, Cause::DirectoryMismatch);
        if (m.effect == wire::Effect::Directory) bind(m.locate, m.symbol);
        const std::uint16_t slot = by_locate_[m.locate];
        if (slot != kUnbound) {  // other instruments may share the partition without being subscribed
            Instrument& i = *instruments_[slot];
            if (m.effect == wire::Effect::Status) view_.status[slot] = m.event.status;
            if (m.effect == wire::Effect::Book) {
                if (i.books[live_].apply(m.event).code != OutcomeCode::Applied) return poison(seq, Cause::BookRejected);
                if (m.event.kind == EventKind::Reduce && m.event.reason == ReduceReason::Execute)
                    view_.history_from_ns = std::max(view_.history_from_ns, i.history.record(m.event.exchange_ns.v, m.event.quantity.v));
            }
        }
        view_.exchange_ns = std::max(view_.exchange_ns, m.event.exchange_ns.v);
        view_.next = seq + 1;
        ++stats_.applied;
    }
    void paired(std::uint64_t) {}
    void conflict(std::uint64_t seq, wire::Bytes, wire::Bytes, bool delivered) {
        ++stats_.conflicts;
        // Before delivery the merger withholds the message, which reads as a gap. Afterwards the
        // books may already contain the wrong copy.
        // Sequences below the last snapshot are not in the current books at all.
        if (delivered && seq >= books_from_) poison(seq, Cause::ConflictingCopies);
    }

    // The complete state, open holes, deadlines and retained packets included: a partition loaded
    // from these bytes answers every later input exactly as this one would. Equal states save to
    // equal bytes. Undrained requests and transitions are output, not state.
    void save(wire::ByteWriter& w) const {
        merger_.save(w);
        w.put<1>(static_cast<std::uint8_t>(view_.state));
        w.put<1>(static_cast<std::uint8_t>(view_.cause));
        for (const std::uint64_t v : {view_.generation, view_.next, view_.heard_ns, view_.exchange_ns, view_.history_from_ns, books_from_, attempt_, deadline_, asked_through_, std::uint64_t{tries_}}) w.put<8>(v);
        w.put<1>((foreign_ ? 1U : 0U) | (rebuilt_ ? 2U : 0U) | (poisoned_ ? 4U : 0U));
        w.put<8>(poisoned_ ? poisoned_->seq : 0);
        w.put<1>(poisoned_ ? static_cast<std::uint8_t>(poisoned_->cause) : 0U);
        for (const std::uint64_t v : counters()) w.put<8>(v);
        for (const std::uint64_t v : stats_.snapshots_refused) w.put<8>(v);
        w.put<4>(retired_.size());
        for (const auto& s : retired_) w.text(s);
        std::uint32_t listed = 0;
        directory_.for_each([&](std::uint16_t, const wire::Symbol&) { ++listed; });
        w.put<4>(listed);
        directory_.for_each([&](std::uint16_t locate, const wire::Symbol& symbol) {
            w.put<2>(locate);
            w.text(symbol);
        });
        for (std::size_t i = 0; i < instruments_.size(); ++i) {
            w.put<1>(static_cast<std::uint8_t>(view_.status[i]));
            instruments_[i]->history.save(w);
            const Book& b = book(i);
            const CanonicalBook canonical = b.export_canonical();
            w.put<4>(b.live_orders());
            for (const Side side : {Side::Bid, Side::Ask})
                for (const auto& level : side == Side::Bid ? canonical.bids : canonical.asks)
                    for (const auto& o : level.orders) {
                        const OrderInfo info = b.order(o.id).value_or(OrderInfo{});
                        w.put<1>(static_cast<std::uint8_t>(side));
                        w.put<4>(static_cast<std::uint32_t>(level.price.v));
                        w.put<8>(o.id.v);
                        w.put<4>(info.original.v);
                        w.put<4>(o.remaining.v);
                        w.put<8>(info.added_seq.v);
                        w.put<8>(info.added_ns.v);
                    }
        }
    }
    // False on any inconsistency. The partition is then unusable until a later load succeeds.
    [[nodiscard]] bool load(wire::ByteReader& r) {
        requests.clear();
        transitions.clear();
        if (!merger_.load(r)) return false;
        const auto state = r.get<1>();
        const auto cause = r.get<1>();
        if (state > static_cast<std::uint8_t>(FeedState::Stopped) || cause > static_cast<std::uint8_t>(Cause::SessionEnded)) return false;
        view_.session = merger_.session();
        view_.state = static_cast<FeedState>(state);
        view_.cause = static_cast<Cause>(cause);
        for (std::uint64_t* v : {&view_.generation, &view_.next, &view_.heard_ns, &view_.exchange_ns, &view_.history_from_ns, &books_from_, &attempt_, &deadline_, &asked_through_}) *v = r.get<8>();
        tries_ = static_cast<std::uint32_t>(r.get<8>());
        const auto flags = r.get<1>();
        foreign_ = (flags & 1U) != 0;
        rebuilt_ = (flags & 2U) != 0;
        const Poison poison{r.get<8>(), static_cast<Cause>(r.get<1>())};
        if (poison.cause > Cause::SessionEnded) return false;
        poisoned_ = (flags & 4U) != 0 ? std::optional(poison) : std::nullopt;
        std::array<std::uint64_t, 9> c{};
        for (auto& v : c) v = r.get<8>();
        stats_ = {c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], {}};
        for (auto& v : stats_.snapshots_refused) v = r.get<8>();
        const auto retired = r.get<4>();
        if (!r.has(retired, 10)) return false;
        retired_.clear();
        for (std::uint64_t i = 0; i < retired; ++i) retired_.push_back(r.text<10>());
        directory_.clear();
        std::ranges::fill(by_locate_, kUnbound);
        const auto listed = r.get<4>();
        if (!r.has(listed, 10)) return false;
        for (std::uint64_t i = 0; i < listed; ++i) {
            const auto locate = static_cast<std::uint16_t>(r.get<2>());
            const auto symbol = r.text<8>();
            directory_.bind(locate, symbol);
            bind(locate, symbol);
        }
        for (std::size_t i = 0; i < instruments_.size(); ++i) {
            const auto status = r.get<1>();
            if (status > static_cast<std::uint8_t>(TradingStatus::Closed)) return false;
            view_.status[i] = static_cast<TradingStatus>(status);
            if (!instruments_[i]->history.load(r)) return false;
            Book& b = instruments_[i]->books[live_];
            b.reset();
            const auto orders = r.get<4>();
            for (std::uint64_t n = 0; n < orders; ++n) {
                const auto side = r.get<1>() == 0 ? Side::Bid : Side::Ask;
                const auto price = static_cast<std::int32_t>(static_cast<std::uint32_t>(r.get<4>()));
                const auto id = r.get<8>();
                const auto original = static_cast<std::uint32_t>(r.get<4>());
                const auto remaining = static_cast<std::uint32_t>(r.get<4>());
                Event add = make_add(r.get<8>(), id, side, price, original);
                add.exchange_ns = {r.get<8>()};
                // Re-adding at the original size and then reducing also restores what order() reports.
                if (!r.ok() || remaining == 0 || remaining > original || b.apply(add).code != OutcomeCode::Applied) return false;
                if (remaining < original && b.apply(make_reduce(0, id, original - remaining, ReduceReason::Cancel)).code != OutcomeCode::Applied) return false;
            }
        }
        return r.ok();
    }

private:
    static constexpr std::uint16_t kUnbound = 0xFFFF;
    struct Instrument {
        Instrument(const InstrumentConfig& c, std::uint32_t executions) : symbol(c.symbol), books{Book(c.book), Book(c.book)}, history(executions) {}
        wire::Symbol symbol;
        std::array<Book, 2> books;
        ExecutionHistory history;
    };
    struct Poison {
        std::uint64_t seq;
        Cause cause;
    };

    [[nodiscard]] std::array<std::uint64_t, 9> counters() const noexcept {
        return {stats_.applied, stats_.peak_behind, stats_.malformed_frames, stats_.conflicts, stats_.retired_session_frames, stats_.obsolete_replies,
                stats_.retransmits_requested, stats_.snapshots_requested, stats_.snapshots_applied};
    }
    void bind(std::uint16_t locate, const wire::Symbol& symbol) noexcept {
        for (std::size_t i = 0; i < instruments_.size(); ++i)
            if (instruments_[i]->symbol == symbol) by_locate_[locate] = static_cast<std::uint16_t>(i);
    }
    // Keeps the latest doubtful sequence: a snapshot has to reach past all of them.
    void poison(std::uint64_t seq, Cause cause) noexcept {
        if (!poisoned_ || seq > poisoned_->seq) poisoned_ = Poison{seq, cause};
    }
    [[nodiscard]] std::uint64_t snapshot_floor() const noexcept { return poisoned_ ? poisoned_->seq + 1 : merger_.next() + 1; }

    void enter(FeedState to, Cause cause, std::uint64_t now) {
        transitions.push_back({now, ++view_.generation, view_.state, to, cause, view_.next});
        view_.state = to;
        view_.cause = cause;
    }
    void disarm() noexcept {
        deadline_ = 0;
        tries_ = 0;
        ++attempt_;  // replies still in flight no longer match
    }

    // Moves the state machine to wherever the evidence now points.
    void settle(std::uint64_t now) {
        const FeedState state = view_.state;
        stats_.peak_behind = std::max(stats_.peak_behind, merger_.announced() - std::min(merger_.announced(), view_.next));
        if (state == FeedState::Stopped || state == FeedState::Failed) return;
        if (foreign_) {
            disarm();
            if (view_.cause != Cause::UnknownSession) enter(FeedState::Suspect, Cause::UnknownSession, now);
            return;
        }
        if (!poisoned_ && merger_.complete()) {
            const Cause cause = std::exchange(rebuilt_, false) ? Cause::SnapshotApplied : Cause::Complete;
            if (state != FeedState::Ready) {
                disarm();
                enter(FeedState::Ready, cause, now);
            }
            if (merger_.ended()) enter(FeedState::Stopped, Cause::SessionEnded, now);
            return;
        }
        const bool rebuilt = std::exchange(rebuilt_, false);
        if (state == FeedState::Rebuilding && !rebuilt) return;
        if (!poisoned_ && merger_.announced() - merger_.next() > merger_.window()) {
            // The hole cannot be held open. Follow the live stream instead, so that what arrives
            // during the rebuild is retained for the snapshot to join up with.
            poison(merger_.announced() - 1, Cause::WindowExceeded);
            merger_.rebase(merger_.announced(), *this);
        }
        if (poisoned_) {
            tries_ = 0;
            ask_snapshot(now, poisoned_->cause);
        } else if (state == FeedState::Repairing) {
            if (merger_.next() >= asked_through_) {  // that hole is filled and there is another
                tries_ = 0;
                ask_retransmit(now, Cause::Gap);
            }
        } else if (state != FeedState::Suspect || deadline_ == 0) {
            disarm();
            enter(FeedState::Suspect, Cause::Gap, now);
            deadline_ = now + limits_.line_wait_ns;
        }
    }

    void ask_retransmit(std::uint64_t now, Cause cause) {
        const feed::Gap gap = merger_.first_gap();
        const auto count = static_cast<std::uint16_t>(std::min<std::uint64_t>(gap.count, limits_.request_messages));
        asked_through_ = gap.first + count;
        ++tries_;
        ++stats_.retransmits_requested;
        deadline_ = now + limits_.retransmit_timeout_ns;
        requests.push_back({Request::Kind::Retransmit, ++attempt_, merger_.session(), gap.first, count});
        enter(FeedState::Repairing, cause, now);
    }
    void ask_snapshot(std::uint64_t now, Cause cause) {
        if (view_.state != FeedState::Rebuilding) tries_ = 0;
        ++tries_;
        ++stats_.snapshots_requested;
        deadline_ = now + limits_.snapshot_timeout_ns;
        requests.push_back({Request::Kind::Snapshot, ++attempt_, merger_.session(), snapshot_floor(), 0});
        enter(FeedState::Rebuilding, cause, now);
    }

    // Builds the spare books and swaps them in only when every check has passed.
    SnapshotError restore(wire::Bytes bytes) {
        Snapshot s;
        if (const auto e = decode_snapshot(bytes, s); e != SnapshotError::None) return e;
        if (s.partition != id_) return SnapshotError::WrongPartition;
        if (s.session != merger_.session()) return SnapshotError::WrongSession;
        if (s.next < snapshot_floor()) return SnapshotError::TooOld;
        if (s.instruments.size() != instruments_.size()) return SnapshotError::InstrumentMismatch;
        const std::size_t spare = live_ ^ 1U;
        std::vector<const InstrumentState*> found(instruments_.size());
        for (const auto& state : s.instruments) {
            const auto match = std::ranges::find(instruments_, state.symbol, [](const auto& i) { return i->symbol; });
            if (match == instruments_.end()) return SnapshotError::InstrumentMismatch;
            found[static_cast<std::size_t>(match - instruments_.begin())] = &state;
            Book& book = (*match)->books[spare];
            book.reset();
            for (const Side side : {Side::Bid, Side::Ask})
                for (const auto& level : side == Side::Bid ? state.book.bids : state.book.asks)
                    for (const auto& o : level.orders)
                        if (book.apply(make_add(s.next - 1, o.id.v, side, level.price.v, o.remaining.v)).code != OutcomeCode::Applied) return SnapshotError::Inconsistent;
            if (!book.validate().empty()) return SnapshotError::Inconsistent;
        }
        if (std::ranges::find(found, nullptr) != found.end()) return SnapshotError::InstrumentMismatch;  // one symbol listed twice

        live_ = spare;
        directory_.clear();
        std::ranges::fill(by_locate_, kUnbound);
        for (std::size_t i = 0; i < found.size(); ++i) {
            wire::ItchMessage listing;
            listing.effect = wire::Effect::Directory;
            listing.locate = found[i]->locate;
            listing.symbol = found[i]->symbol;
            listing.has_symbol = true;
            directory_.observe(listing);
            by_locate_[listing.locate] = static_cast<std::uint16_t>(i);
            view_.status[i] = found[i]->status;
            instruments_[i]->history.clear();
        }
        poisoned_.reset();
        books_from_ = s.next;
        view_.next = s.next;
        view_.exchange_ns = view_.history_from_ns = s.exchange_ns;  // trades before the boundary are not in a snapshot
        merger_.rebase(s.next, *this);
        return SnapshotError::None;
    }

    std::uint16_t id_;
    RecoveryLimits limits_;
    feed::LineMerger merger_;
    wire::Directory directory_;
    std::vector<std::uint16_t> by_locate_;
    std::vector<std::unique_ptr<Instrument>> instruments_;
    std::size_t live_ = 0;
    PartitionView view_;
    RecoveryStats stats_;
    std::vector<wire::Session> retired_;
    std::optional<Poison> poisoned_;
    std::uint64_t books_from_ = 0;  // first sequence applied on top of the last snapshot
    bool foreign_ = false;
    bool rebuilt_ = false;
    std::uint64_t attempt_ = 0;
    std::uint32_t tries_ = 0;
    std::uint64_t deadline_ = 0;  // 0 when nothing is timed
    std::uint64_t asked_through_ = 0;
};

}  // namespace bf::recovery
