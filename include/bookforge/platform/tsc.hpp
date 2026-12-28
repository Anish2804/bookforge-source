// Serialized time-stamp reads and their calibration against the monotonic clock.
#pragma once
#include <x86intrin.h>

#include <cstdint>
#include <string>

namespace bf {

// lfence keeps earlier work out of the interval; rdtscp waits for the measured work to retire.
inline std::uint64_t tsc_begin() noexcept {
    _mm_lfence();
    const std::uint64_t t = __rdtsc();
    _mm_lfence();
    return t;
}
inline std::uint64_t tsc_end() noexcept {
    unsigned aux = 0;
    const std::uint64_t t = __rdtscp(&aux);
    _mm_lfence();
    return t;
}

struct TscCalibration {
    bool usable = false;       // invariant TSC and rdtscp present
    double ns_per_tick = 0;    // measured, never derived from nominal frequency
    double spread_ppm = 0;     // disagreement between independent calibration windows
    std::uint64_t empty_p50 = 0, empty_p99 = 0, empty_max = 0;  // ticks for an empty bracket
};
TscCalibration calibrate_tsc();

}  // namespace bf
