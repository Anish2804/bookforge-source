#include "bookforge/platform/tsc.hpp"

#include <cpuid.h>
#include <time.h>

#include <algorithm>
#include <vector>

namespace bf {
namespace {
std::uint64_t mono_ns() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC_RAW, &t);
    return static_cast<std::uint64_t>(t.tv_sec) * 1'000'000'000ULL + static_cast<std::uint64_t>(t.tv_nsec);
}
struct Anchor {
    std::uint64_t ns, tick;
};
// The tightest of several clock/TSC pairs bounds the error an interrupt could introduce.
Anchor anchor() {
    Anchor best{};
    std::uint64_t narrowest = ~std::uint64_t{0};
    for (int i = 0; i < 50; ++i) {
        const std::uint64_t a = tsc_begin();
        const std::uint64_t ns = mono_ns();
        const std::uint64_t b = tsc_end();
        if (b - a < narrowest) {
            narrowest = b - a;
            best = {ns, a + (b - a) / 2};
        }
    }
    return best;
}
bool invariant_tsc() {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid(0x80000007U, &a, &b, &c, &d) == 0 || (d & (1U << 8U)) == 0) return false;
    return __get_cpuid(0x80000001U, &a, &b, &c, &d) != 0 && (d & (1U << 27U)) != 0;
}
}  // namespace

TscCalibration calibrate_tsc() {
    TscCalibration out;
    if (!invariant_tsc()) return out;
    double lo = 1e9, hi = 0, sum = 0;
    constexpr int kWindows = 5;
    for (int w = 0; w < kWindows; ++w) {
        const Anchor a = anchor();
        while (mono_ns() - a.ns < 20'000'000) {
        }
        const Anchor b = anchor();
        const double r = static_cast<double>(b.ns - a.ns) / static_cast<double>(b.tick - a.tick);
        lo = std::min(lo, r);
        hi = std::max(hi, r);
        sum += r;
    }
    out.ns_per_tick = sum / kWindows;
    out.spread_ppm = (hi - lo) / out.ns_per_tick * 1e6;
    std::vector<std::uint64_t> empty(200'000);
    for (auto& e : empty) {
        const std::uint64_t t = tsc_begin();
        e = tsc_end() - t;
    }
    std::sort(empty.begin(), empty.end());
    out.empty_p50 = empty[empty.size() / 2];
    out.empty_p99 = empty[empty.size() * 99 / 100];
    out.empty_max = empty.back();
    out.usable = out.spread_ppm < 1000;
    return out;
}
}  // namespace bf
