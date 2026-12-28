// The four example strategies and four pause policies of the recovery laboratory. The laboratory
// evaluates them while it records; a replay asks the same question at any position.
#pragma once
#include "bookforge/recovery/readiness.hpp"

namespace bf::lab {

inline constexpr std::uint64_t kStrategyWindow = 2'000'000;  // trade history the rolling strategy needs
// Declares ALFA and BETA in partition 0 and GAMMA in partition 1.
const std::vector<recovery::Strategy>& strategies();

struct NamedPolicy {
    const char* name;
    recovery::PausePolicy policy;
};
inline constexpr std::array<NamedPolicy, 4> kPolicies{{{"global", {.global = true, .history = false}},
                                                       {"dependent", {.global = false, .history = false}},
                                                       {"dependent_history", {.global = false, .history = true}},
                                                       {"global_history", {.global = true, .history = true}}}};

}  // namespace bf::lab
