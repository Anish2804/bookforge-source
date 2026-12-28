#include "bookforge/recovery/readiness.hpp"

#include <algorithm>

namespace bf::recovery {

const char* to_string(FeedState s) noexcept {
    switch (s) {
        case FeedState::Cold: return "COLD";
        case FeedState::Warming: return "WARMING";
        case FeedState::Ready: return "READY";
        case FeedState::Suspect: return "SUSPECT";
        case FeedState::Repairing: return "REPAIRING";
        case FeedState::Rebuilding: return "REBUILDING";
        case FeedState::Failed: return "FAILED";
        case FeedState::Stopped: return "STOPPED";
    }
    return "unknown";
}
const char* to_string(Cause c) noexcept {
    switch (c) {
        case Cause::None: return "none";
        case Cause::FirstFrame: return "first_frame";
        case Cause::SessionStarted: return "session_started";
        case Cause::Complete: return "complete";
        case Cause::Gap: return "gap";
        case Cause::WindowExceeded: return "window_exceeded";
        case Cause::ConflictingCopies: return "conflicting_copies";
        case Cause::BadMessage: return "bad_message";
        case Cause::BookRejected: return "book_rejected";
        case Cause::DirectoryMismatch: return "directory_mismatch";
        case Cause::UnknownSession: return "unknown_session";
        case Cause::Silence: return "silence";
        case Cause::RetransmitTimeout: return "retransmit_timeout";
        case Cause::SnapshotTimeout: return "snapshot_timeout";
        case Cause::SnapshotApplied: return "snapshot_applied";
        case Cause::OperatorRequest: return "operator_request";
        case Cause::SessionEnded: return "session_ended";
    }
    return "unknown";
}
const char* to_string(Refusal r) noexcept {
    switch (r) {
        case Refusal::None: return "none";
        case Refusal::PartitionNotReady: return "partition_not_ready";
        case Refusal::OtherPartitionNotReady: return "other_partition_not_ready";
        case Refusal::NotTrading: return "not_trading";
        case Refusal::HistoryIncomplete: return "history_incomplete";
        case Refusal::InputStale: return "input_stale";
        case Refusal::ClockSkew: return "clock_skew";
        case Refusal::Expired: return "expired";
        case Refusal::Superseded: return "superseded";
    }
    return "unknown";
}

Result<ReadinessGate> ReadinessGate::create(std::vector<const PartitionView*> partitions, std::vector<Strategy> strategies, PausePolicy policy) {
    ReadinessGate gate;
    gate.affected_.resize(partitions.size());
    for (std::uint32_t i = 0; i < strategies.size(); ++i) {
        const auto& s = strategies[i];
        if (s.inputs.empty() || s.inputs.size() > kMaxInputs) return fail(ErrorCode::InvalidConfig, s.name + ": needs 1 to 4 inputs");
        if (s.ttl_ns == 0 || s.max_age_ns == 0) return fail(ErrorCode::InvalidConfig, s.name + ": ttl and maximum age must be positive");
        for (const auto& d : s.inputs) {
            if (d.partition >= partitions.size() || d.instrument >= partitions[d.partition]->status.size())
                return fail(ErrorCode::InvalidConfig, s.name + ": input is not declared by any partition");
            auto& affected = gate.affected_[d.partition];
            if (affected.empty() || affected.back() != i) affected.push_back(i);
        }
    }
    if (policy.global)
        for (auto& affected : gate.affected_) {
            affected.resize(strategies.size());
            for (std::uint32_t i = 0; i < affected.size(); ++i) affected[i] = i;
        }
    gate.partitions_ = std::move(partitions);
    gate.strategies_ = std::move(strategies);
    gate.policy_ = policy;
    return gate;
}

Refusal ReadinessGate::check(const Strategy& s, std::uint64_t now) const noexcept {
    std::uint64_t oldest = ~0ULL;
    std::uint64_t newest = 0;
    for (const auto& d : s.inputs) {
        const PartitionView& p = *partitions_[d.partition];
        if (p.state != FeedState::Ready) return Refusal::PartitionNotReady;
        if (p.status[d.instrument] != TradingStatus::Trading) return Refusal::NotTrading;
        if (now - p.heard_ns > s.max_age_ns) return Refusal::InputStale;
        const bool covered = p.history_from_ns == 0 || (p.exchange_ns >= d.window_ns && p.exchange_ns - d.window_ns >= p.history_from_ns);
        if (policy_.history && d.window_ns != 0 && !covered) return Refusal::HistoryIncomplete;
        oldest = std::min(oldest, p.exchange_ns);
        newest = std::max(newest, p.exchange_ns);
    }
    if (s.inputs.size() > 1 && newest - oldest > s.max_skew_ns) return Refusal::ClockSkew;
    if (policy_.global && std::ranges::any_of(partitions_, [](const PartitionView* p) { return p->state != FeedState::Ready; })) return Refusal::OtherPartitionNotReady;
    return Refusal::None;
}

Decision ReadinessGate::decide(std::uint32_t strategy, std::uint64_t now) noexcept {
    const Strategy& s = strategies_[strategy];
    Decision d{.id = ++decisions_, .strategy = strategy, .refusal = check(s, now), .issued_ns = now, .expires_ns = now + s.ttl_ns};
    for (std::size_t i = 0; i < s.inputs.size(); ++i) d.generations[i] = partitions_[s.inputs[i].partition]->generation;
    return d;
}

Refusal ReadinessGate::revalidate(const Decision& d, std::uint64_t now) const noexcept {
    if (!d.allowed()) return d.refusal;
    if (now >= d.expires_ns) return Refusal::Expired;
    const Strategy& s = strategies_[d.strategy];
    for (std::size_t i = 0; i < s.inputs.size(); ++i)
        if (partitions_[s.inputs[i].partition]->generation != d.generations[i]) return Refusal::Superseded;
    return check(s, now);
}
}  // namespace bf::recovery
