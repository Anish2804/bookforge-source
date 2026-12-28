// Merges redundant copies of one sequenced session into a single in-order message stream.
//
// Identity is the message sequence, never the packet: the lines may pack messages differently.
// Each sequence is delivered at most once. A bounded ring holds messages that arrived early and
// keeps delivered ones for exact comparison until their slot is needed, so a copy that disagrees
// is detected rather than discarded as a duplicate. Single-threaded; one instance per partition.
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <vector>

#include "bookforge/wire/codec.hpp"
#include "bookforge/wire/itch.hpp"
#include "bookforge/wire/mold.hpp"

namespace bf::feed {

inline constexpr std::size_t kLines = 2;

struct LineStats {
    std::uint64_t frames = 0;
    std::uint64_t messages = 0;
    std::uint64_t first_copies = 0;
    std::uint64_t duplicates = 0;      // equal to a retained copy
    std::uint64_t expired = 0;         // below the cursor, but the copy to compare with is gone
    std::uint64_t beyond_window = 0;   // too far ahead to hold; stays missing until repaired
    std::uint64_t foreign_session = 0;
};

struct Gap {
    std::uint64_t first = 0;
    std::uint64_t count = 0;  // 0 when nothing is known to be missing
};

// Sink requirements, all called synchronously with borrowed bytes:
//   deliver(sequence, bytes)                       next message in order, exactly once
//   paired(delay_ns)                               the other line's copy arrived this much later
//   conflict(sequence, held, incoming, delivered)  copies disagree; `delivered` means too late to stop
class LineMerger {
public:
    // Window size is rounded up to a power of two.
    LineMerger(const wire::Session& session, std::uint64_t next, std::size_t window)
        : session_(session), next_(next), announced_(next), ring_(std::bit_ceil(std::max<std::size_t>(window, 2))) {}

    static std::uint64_t bytes(std::size_t window) noexcept { return std::uint64_t{std::bit_ceil(std::max<std::size_t>(window, 2))} * sizeof(Slot); }

    template <class Sink>
    void accept(std::size_t line, std::uint64_t now_ns, const wire::Frame& frame, Sink&& sink) {
        LineStats& stats = lines_[line];
        if (frame.session != session_) {
            ++stats.foreign_session;
            return;
        }
        ++stats.frames;
        announced_ = std::max(announced_, frame.first + frame.count);
        ended_ = ended_ || frame.kind == wire::FrameKind::EndOfSession;
        frame.for_each([&](std::uint64_t seq, wire::Bytes message) {
            ++stats.messages;
            offer(line, now_ns, seq, message, stats, sink);
        });
        drain(sink);
    }

    // Fills or overrides one sequence from a source trusted over both lines. False when the
    // sequence is outside the window or already delivered.
    template <class Sink>
    bool repair(std::uint64_t seq, wire::Bytes message, Sink&& sink) {
        if (seq < next_ || seq - next_ >= ring_.size() || message.size() > wire::kMaxItchMessage) return false;
        announced_ = std::max(announced_, seq + 1);
        hold(slot(seq), seq, message, 0, 0);
        drain(sink);
        return true;
    }

    // Moves the cursor to a snapshot boundary, forwards or backwards. Copies still retained at or
    // above it are delivered (again), because the state they had been applied to was replaced.
    template <class Sink>
    void rebase(std::uint64_t next, Sink&& sink) {
        next_ = next;
        announced_ = std::max(announced_, next);
        for (Slot& s : ring_)
            if (s.state == State::Delivered && s.seq >= next) s.state = State::Pending;
        drain(sink);
    }

    // Starts another session. Nothing of the old one survives: its sequences will be reused.
    void restart(const wire::Session& session, std::uint64_t next) noexcept {
        session_ = session;
        next_ = announced_ = next;
        ended_ = false;
        for (Slot& s : ring_) s.state = State::Empty;
    }

    [[nodiscard]] const wire::Session& session() const noexcept { return session_; }
    [[nodiscard]] std::size_t window() const noexcept { return ring_.size(); }
    [[nodiscard]] std::uint64_t next() const noexcept { return next_; }            // first sequence not yet delivered
    [[nodiscard]] std::uint64_t announced() const noexcept { return announced_; }  // one past the highest sequence known to exist
    [[nodiscard]] bool ended() const noexcept { return ended_; }
    [[nodiscard]] bool complete() const noexcept { return next_ == announced_; }
    [[nodiscard]] const LineStats& line(std::size_t i) const noexcept { return lines_[i]; }
    [[nodiscard]] std::uint64_t conflicts() const noexcept { return conflicts_; }

    // The missing or disputed run that blocks delivery. O(window).
    [[nodiscard]] Gap first_gap() const noexcept {
        std::uint64_t end = next_;
        while (end < announced_ && !(end - next_ < ring_.size() && holds(slot(end), end, State::Pending))) ++end;
        return {next_, end - next_};
    }

    // Everything that can influence later behaviour, retained copies included.
    void save(wire::ByteWriter& w) const {
        w.text(session_);
        w.put<8>(next_);
        w.put<8>(announced_);
        w.put<1>(ended_ ? 1 : 0);
        w.put<8>(conflicts_);
        for (const auto& l : lines_)
            for (const std::uint64_t v : {l.frames, l.messages, l.first_copies, l.duplicates, l.expired, l.beyond_window, l.foreign_session}) w.put<8>(v);
        w.put<4>(static_cast<std::uint64_t>(std::ranges::count_if(ring_, [](const Slot& s) { return s.state != State::Empty; })));
        for (const Slot& s : ring_) {
            if (s.state == State::Empty) continue;
            w.put<8>(s.seq);
            w.put<8>(s.arrived_ns);
            w.put<1>(s.line);
            w.put<1>(static_cast<std::uint8_t>(s.state));
            w.put<1>(s.paired ? 1 : 0);
            w.put<1>(s.length);
            w.raw(view(s));
        }
    }
    [[nodiscard]] bool load(wire::ByteReader& r) {
        session_ = r.text<10>();
        next_ = r.get<8>();
        announced_ = r.get<8>();
        ended_ = r.get<1>() != 0;
        conflicts_ = r.get<8>();
        for (auto& l : lines_)
            for (std::uint64_t* v : {&l.frames, &l.messages, &l.first_copies, &l.duplicates, &l.expired, &l.beyond_window, &l.foreign_session}) *v = r.get<8>();
        for (Slot& s : ring_) s.state = State::Empty;
        const auto held = r.get<4>();
        if (held > ring_.size()) return false;
        for (std::uint64_t i = 0; i < held; ++i) {
            const auto seq = r.get<8>();
            Slot& s = slot(seq);
            if (s.state != State::Empty) return false;
            const auto arrived = r.get<8>();
            const auto line = r.get<1>();
            const auto state = r.get<1>();
            const auto paired = r.get<1>();
            const auto length = r.get<1>();
            if (line >= kLines || state == 0 || state > static_cast<std::uint8_t>(State::Delivered) || length > wire::kMaxItchMessage) return false;
            hold(s, seq, r.raw(length), static_cast<std::size_t>(line), arrived);
            s.state = static_cast<State>(state);
            s.paired = paired != 0;
        }
        return r.ok();
    }

private:
    enum class State : std::uint8_t { Empty, Pending, Disputed, Delivered };
    struct Slot {
        std::uint64_t seq = 0;
        std::uint64_t arrived_ns = 0;
        std::array<std::byte, wire::kMaxItchMessage> bytes{};
        std::uint8_t length = 0;
        std::uint8_t line = 0;
        State state = State::Empty;
        bool paired = false;
    };
    [[nodiscard]] Slot& slot(std::uint64_t seq) noexcept { return ring_[seq & (ring_.size() - 1)]; }
    [[nodiscard]] const Slot& slot(std::uint64_t seq) const noexcept { return ring_[seq & (ring_.size() - 1)]; }
    static bool holds(const Slot& s, std::uint64_t seq, State state) noexcept { return s.state == state && s.seq == seq; }
    static wire::Bytes view(const Slot& s) noexcept { return wire::Bytes(s.bytes).first(s.length); }
    static void hold(Slot& s, std::uint64_t seq, wire::Bytes message, std::size_t line, std::uint64_t now) noexcept {
        std::copy(message.begin(), message.end(), s.bytes.begin());
        s.seq = seq;
        s.arrived_ns = now;
        s.length = static_cast<std::uint8_t>(message.size());
        s.line = static_cast<std::uint8_t>(line);
        s.state = State::Pending;
        s.paired = false;
    }

    template <class Sink>
    void offer(std::size_t line, std::uint64_t now, std::uint64_t seq, wire::Bytes message, LineStats& stats, Sink& sink) {
        if (seq >= next_ && seq - next_ >= ring_.size()) {
            ++stats.beyond_window;
            return;
        }
        Slot& s = slot(seq);
        if (s.state != State::Empty && s.seq == seq) {  // the full sequence is stored, so ring aliases cannot match
            if (!std::ranges::equal(view(s), message)) {
                ++conflicts_;
                sink.conflict(seq, view(s), message, s.state == State::Delivered);
                // Arrival order says nothing about which copy is right, so neither is used.
                if (s.state == State::Pending) s.state = State::Disputed;
                return;
            }
            ++stats.duplicates;
            if (s.line != line && !s.paired) {
                s.paired = true;
                sink.paired(now - s.arrived_ns);
            }
            return;
        }
        if (seq < next_) {
            ++stats.expired;
            return;
        }
        // No ITCH message is this long. Holding it as disputed blocks delivery instead of truncating.
        const bool oversized = message.size() > wire::kMaxItchMessage;
        hold(s, seq, oversized ? message.first(wire::kMaxItchMessage) : message, line, now);
        if (oversized) s.state = State::Disputed;
        ++stats.first_copies;
    }

    template <class Sink>
    void drain(Sink& sink) {
        for (Slot* s = &slot(next_); holds(*s, next_, State::Pending); s = &slot(next_)) {
            s->state = State::Delivered;
            sink.deliver(next_++, view(*s));
        }
    }

    wire::Session session_;
    std::uint64_t next_;
    std::uint64_t announced_;
    bool ended_ = false;
    std::uint64_t conflicts_ = 0;
    std::array<LineStats, kLines> lines_{};
    std::vector<Slot> ring_;
};

}  // namespace bf::feed
