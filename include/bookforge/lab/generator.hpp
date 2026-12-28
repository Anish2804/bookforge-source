// Deterministic synthetic L3 workloads. Every event is legal by construction because it is applied to
// the reference book as it is produced. Integer arithmetic only, so a seed yields the same bytes on
// every platform.
#pragma once
#include <map>
#include <string>
#include <string_view>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/event_file.hpp"

namespace bf::lab {

struct WorkloadParams {
    std::map<std::string, std::uint64_t> values{
        {"live", 0}, {"max_orders", 0}, {"half_width", 0}, {"near", 0}, {"far_permille", 0}, {"far_ticks", 0},
        {"id_stride", 1}, {"price_lo", 0}, {"price_hi", 0}, {"add", 0}, {"delete", 0}, {"execute_full", 0},
        {"cancel_full", 0}, {"reduce", 0}, {"replace", 0}, {"mean_gap_ns", 1000}, {"burst_every", 0}, {"burst_length", 0}};
    std::uint64_t operator[](const char* k) const { return values.at(k); }
    Result<bool> set(std::string_view assignment);  // "key=value"
};

struct Workload {
    EventFile file;
    std::map<std::string, std::uint64_t> counts;
    std::uint32_t live_orders = 0;
    CanonicalBook final_book;
};

Result<Workload> generate(const WorkloadParams& params, std::uint64_t seed, std::uint64_t events);

}  // namespace bf::lab
