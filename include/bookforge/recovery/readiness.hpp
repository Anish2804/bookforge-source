// Decides whether a strategy may act on the views it depends on, and says why not.
//
// The gate reads published partition views only. Every decision records the generation of each
// input, so any later invalidation, including one that has already been repaired, voids it.
#pragma once
#include <array>
#include <span>
#include <string>
#include <vector>

#include "bookforge/domain/event.hpp"
#include "bookforge/domain/result.hpp"
#include "bookforge/wire/mold.hpp"

namespace bf::recovery {

enum class FeedState : std::uint8_t {
    Cold,        // nothing received
    Warming,     // a session is known, completeness is not
    Ready,       // every message known to exist has been applied
    Suspect,     // something is missing or doubtful; waiting briefly for the other line
    Repairing,   // retransmission requested
    Rebuilding,  // snapshot requested
    Failed,      // automatic recovery gave up; an operator has to act
    Stopped      // the session ended completely
};
const char* to_string(FeedState s) noexcept;

enum class Cause : std::uint8_t {
    None,
    FirstFrame,
    SessionStarted,
    Complete,
    Gap,
    WindowExceeded,
    ConflictingCopies,
    BadMessage,
    BookRejected,
    DirectoryMismatch,
    UnknownSession,
    Silence,
    RetransmitTimeout,
    SnapshotTimeout,
    SnapshotApplied,
    OperatorRequest,
    SessionEnded
};
const char* to_string(Cause c) noexcept;

// What a partition publishes about itself. Books are read through the engine; everything needed to
// judge them is here. `generation` rises on every state change and never restarts.
struct PartitionView {
    wire::Session session{};
    FeedState state = FeedState::Cold;
    Cause cause = Cause::None;
    std::uint64_t generation = 0;
    std::uint64_t next = 0;             // first sequence not applied
    std::uint64_t heard_ns = 0;         // local receive time of the last valid frame
    std::uint64_t exchange_ns = 0;      // exchange time of the last applied message
    std::uint64_t history_from_ns = 0;  // every trade after this exchange time was seen; 0 covers the session
    std::vector<TradingStatus> status;  // by declared instrument
};

struct Dependency {
    std::uint32_t partition = 0;
    std::uint32_t instrument = 0;
    std::uint64_t window_ns = 0;  // trade history needed, in the partition's exchange time; 0 means book only
};
struct Strategy {
    std::string name;
    std::vector<Dependency> inputs;
    std::uint64_t max_age_ns = 0;   // oldest acceptable last frame, by the local clock
    std::uint64_t max_skew_ns = 0;  // largest exchange-time difference between inputs; assumes the publishers share a clock
    std::uint64_t ttl_ns = 0;       // decision lifetime
};
inline constexpr std::size_t kMaxInputs = 4;

struct PausePolicy {
    bool global = false;   // any partition that is not ready pauses every strategy
    bool history = true;   // rolling inputs also need complete history
};

enum class Refusal : std::uint8_t { None, PartitionNotReady, OtherPartitionNotReady, NotTrading, HistoryIncomplete, InputStale, ClockSkew, Expired, Superseded };
const char* to_string(Refusal r) noexcept;

struct Decision {
    std::uint64_t id = 0;
    std::uint32_t strategy = 0;
    Refusal refusal = Refusal::None;
    std::uint64_t issued_ns = 0;
    std::uint64_t expires_ns = 0;
    std::array<std::uint64_t, kMaxInputs> generations{};  // by input position
    [[nodiscard]] bool allowed() const noexcept { return refusal == Refusal::None; }
};

class ReadinessGate {
public:
    // Views must outlive the gate. An input that no partition declares is a configuration error.
    static Result<ReadinessGate> create(std::vector<const PartitionView*> partitions, std::vector<Strategy> strategies, PausePolicy policy);

    [[nodiscard]] Decision decide(std::uint32_t strategy, std::uint64_t now_ns) noexcept;
    // For the last moment before acting. Data can still change after the send; nothing here covers that.
    [[nodiscard]] Refusal revalidate(const Decision& d, std::uint64_t now_ns) const noexcept;
    // Strategies whose answer can change when this partition does. O(1).
    [[nodiscard]] std::span<const std::uint32_t> affected_by(std::uint32_t partition) const noexcept { return affected_[partition]; }
    [[nodiscard]] const std::vector<Strategy>& strategies() const noexcept { return strategies_; }

private:
    ReadinessGate() = default;
    [[nodiscard]] Refusal check(const Strategy& s, std::uint64_t now_ns) const noexcept;
    std::vector<const PartitionView*> partitions_;
    std::vector<Strategy> strategies_;
    std::vector<std::vector<std::uint32_t>> affected_;
    PausePolicy policy_;
    std::uint64_t decisions_ = 0;
};

}  // namespace bf::recovery
