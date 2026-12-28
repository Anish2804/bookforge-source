// bf_corescan: how much time each candidate CPU loses to interrupts and preemption while idle.
//   bf_corescan MILLISECONDS CPU...
// Contains no book code, so choosing a core with it cannot favour any design under test.
#include <sched.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "bookforge/platform/tsc.hpp"

int main(int argc, char** argv) {
    if (argc < 3) return std::fputs("usage: bf_corescan MILLISECONDS CPU...\n", stderr), 2;
    const auto cal = bf::calibrate_tsc();
    if (!cal.usable) return 3;
    const auto window = static_cast<std::uint64_t>(std::atof(argv[1]) * 1e6 / cal.ns_per_tick);
    const auto threshold = static_cast<std::uint64_t>(5'000 / cal.ns_per_tick);
    std::printf("[");
    for (int a = 2; a < argc; ++a) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(static_cast<std::size_t>(std::atoi(argv[a])), &set);
        if (sched_setaffinity(0, sizeof set, &set) != 0) return std::fputs("cannot pin\n", stderr), 2;
        std::uint64_t stalls = 0, stolen = 0, longest = 0;
        const std::uint64_t start = __rdtsc();
        for (std::uint64_t last = start; last - start < window;) {
            const std::uint64_t now = __rdtsc();
            if (now - last > threshold) {
                ++stalls;
                stolen += now - last;
                longest = std::max(longest, now - last);
            }
            last = now;
        }
        std::printf("%s{\"cpu\":%s,\"stalls\":%llu,\"stolen_us\":%.1f,\"longest_us\":%.1f}", a == 2 ? "" : ",", argv[a], static_cast<unsigned long long>(stalls),
                    static_cast<double>(stolen) * cal.ns_per_tick / 1e3, static_cast<double>(longest) * cal.ns_per_tick / 1e3);
    }
    std::puts("]");
    return 0;
}
