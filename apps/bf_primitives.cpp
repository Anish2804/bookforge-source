// bf_primitives: local costs used as priors by the layout cost model.
//   bf_primitives CPU
// For each working-set size: dependent random loads (latency) and independent random loads
// (throughput). Real accesses overlap, so sums of these are a heuristic, not a prediction.
#include <sched.h>

#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <vector>

#include "bookforge/platform/tsc.hpp"

namespace {
struct alignas(64) Line {
    std::uint64_t next;
};
std::uint64_t rng_state = 42;
std::uint64_t below(std::uint64_t n) {
    rng_state ^= rng_state << 13U;
    rng_state ^= rng_state >> 7U;
    rng_state ^= rng_state << 17U;
    return rng_state % n;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return std::fputs("usage: bf_primitives CPU\n", stderr), 2;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(static_cast<std::size_t>(std::atoi(argv[1])), &set);
    if (sched_setaffinity(0, sizeof set, &set) != 0) return std::fputs("cannot pin\n", stderr), 2;
    const auto cal = bf::calibrate_tsc();
    if (!cal.usable) return 3;
    std::uint64_t sink = 0;
    std::printf("{\"ns_per_tick\":%.9f,\"working_sets\":[", cal.ns_per_tick);
    const char* sep = "";
    for (std::size_t bytes = std::size_t{16} << 10U; bytes <= std::size_t{128} << 20U; bytes *= 2) {
        const std::size_t n = bytes / sizeof(Line);
        std::vector<Line> lines(n);
        std::vector<std::uint64_t> order(n);
        std::iota(order.begin(), order.end(), std::uint64_t{0});
        for (std::size_t i = n - 1; i > 0; --i) std::swap(order[i], order[below(i + 1)]);  // one full cycle
        for (std::size_t i = 0; i < n; ++i) lines[order[i]].next = order[(i + 1) % n];
        constexpr std::size_t kLoads = 400'000;
        double dependent = 1e18, independent = 1e18;
        for (int rep = 0; rep < 4; ++rep) {
            std::uint64_t at = 0;
            std::uint64_t t = bf::tsc_begin();
            for (std::size_t i = 0; i < kLoads; ++i) at = lines[at].next;
            dependent = std::min(dependent, static_cast<double>(bf::tsc_end() - t));
            sink += at;
            std::uint64_t x = 1;
            t = bf::tsc_begin();
            for (std::size_t i = 0; i < kLoads; ++i) {
                x = x * 6364136223846793005ULL + 1442695040888963407ULL;
                sink += lines[(x >> 33U) & (n - 1)].next;
            }
            independent = std::min(independent, static_cast<double>(bf::tsc_end() - t));
        }
        std::printf("%s{\"bytes\":%zu,\"dependent_ns\":%.3f,\"independent_ns\":%.3f}", sep, bytes, dependent * cal.ns_per_tick / kLoads,
                    independent * cal.ns_per_tick / kLoads);
        sep = ",";
    }
    // Branch cost: the same summation over random and constant directions.
    std::vector<unsigned char> random(1U << 16U), constant(1U << 16U, 1);
    for (auto& b : random) b = static_cast<unsigned char>(below(2));
    const auto branchy = [&](const std::vector<unsigned char>& bits) {
        double best = 1e18;
        for (int rep = 0; rep < 20; ++rep) {
            const std::uint64_t t = bf::tsc_begin();
            for (const auto b : bits) {
                if (b != 0) asm volatile("addq $1, %0" : "+r"(sink));
                else asm volatile("subq $1, %0" : "+r"(sink));
            }
            best = std::min(best, static_cast<double>(bf::tsc_end() - t));
        }
        return best * cal.ns_per_tick / static_cast<double>(bits.size());
    };
    const double predictable = branchy(constant);
    const double unpredictable = branchy(random);
    std::printf("],\"mispredict_ns\":%.3f,\"sink\":%llu}\n", 2 * (unpredictable - predictable), static_cast<unsigned long long>(sink));
    return 0;
}
