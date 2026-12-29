// Says why messages of an open-loop run were late.
//
// A busy period begins when a message is served on time and ends when the server has caught up. All
// messages in it wait for what went wrong before them. A hole is a stretch of at least `hole` ticks
// without progress. Taking a hole away shortens a wait by at most its length, so a late message is
// charged to the holes of its busy period only if they are long enough to account for the excess.
// What they cannot account for is Slow: the work itself took longer, or messages came too fast.
// A hole between two messages cannot be the server's work. One inside a message can be either, so a
// control that serves the same schedule without the server's code has to say how many are normal.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace bf {

enum class Blame : std::uint8_t { Start, Outside, Inside, Slow };

class DelayBlame {
public:
    // Messages before `start` belong to the cold start, whatever else happened to them.
    DelayBlame(std::uint64_t hole, std::uint64_t limit, std::uint64_t start) noexcept : hole_(hole), limit_(limit), start_(start) {}

    void caught_up() noexcept { period_ = {}; }
    // Time between two looks at the clock outside a message.
    void waited(std::uint64_t ticks) noexcept {
        if (ticks < hole_) return;
        note(0, ticks);
    }
    void served(std::uint64_t index, std::uint64_t ticks, std::uint64_t latency) noexcept {
        if (ticks >= hole_) note(1, ticks);
        if (latency <= limit_) return;
        const std::uint64_t excess = latency - limit_;
        const Blame b = index < start_ ? Blame::Start : excess <= period_[0] ? Blame::Outside : excess <= period_[0] + period_[1] ? Blame::Inside : Blame::Slow;
        ++late_[static_cast<std::size_t>(b)];
    }

    [[nodiscard]] std::uint64_t late(Blame b) const noexcept { return late_[static_cast<std::size_t>(b)]; }
    // Index 0: outside messages, 1: inside them.
    [[nodiscard]] const std::array<std::uint64_t, 2>& holes() const noexcept { return holes_; }
    [[nodiscard]] const std::array<std::uint64_t, 2>& lost() const noexcept { return lost_; }
    [[nodiscard]] const std::array<std::uint64_t, 2>& longest() const noexcept { return longest_; }

private:
    void note(std::size_t kind, std::uint64_t ticks) noexcept {
        period_[kind] += ticks;
        ++holes_[kind];
        lost_[kind] += ticks;
        longest_[kind] = std::max(longest_[kind], ticks);
    }
    std::uint64_t hole_, limit_, start_;
    std::array<std::uint64_t, 2> period_{};  // lost since the server last caught up
    std::array<std::uint64_t, 4> late_{};
    std::array<std::uint64_t, 2> holes_{}, lost_{}, longest_{};
};

}  // namespace bf
