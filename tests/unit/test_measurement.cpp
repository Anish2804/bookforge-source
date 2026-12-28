#include <algorithm>
#include <vector>

#include "bftest.hpp"
#include "bookforge/platform/arena.hpp"
#include "bookforge/platform/histogram.hpp"
#include "bookforge/platform/tsc.hpp"
using namespace bf;

TEST(quantiles_are_nearest_rank) {
    Histogram h;
    for (std::uint64_t v = 1; v <= 1000; ++v) h.record(v);
    CHECK_EQ(h.quantile(50'000), 500U);
    CHECK_EQ(h.quantile(99'000), 990U);
    CHECK_EQ(h.quantile(99'900), 999U);
    CHECK_EQ(h.quantile(99'990), 1000U);
    CHECK_EQ(h.quantile(0), 1U);
    CHECK_EQ(Histogram{}.quantile(50'000), 0U);
}
TEST(quantiles_match_a_full_sort_across_the_range) {
    std::vector<std::uint64_t> values;
    std::uint64_t x = 88172645463325252ULL;
    Histogram h;
    for (int i = 0; i < 100'000; ++i) {
        x ^= x << 13U;
        x ^= x >> 7U;
        x ^= x << 17U;
        const std::uint64_t v = x >> (x % 60U);  // spans 4 to 64 bits
        values.push_back(v);
        h.record(v);
    }
    std::sort(values.begin(), values.end());
    for (const std::uint64_t q : {1'000U, 50'000U, 95'000U, 99'000U, 99'900U, 99'990U}) {
        const auto exact = static_cast<double>(values[(values.size() * q + 99'999) / 100'000 - 1]);
        const auto got = static_cast<double>(h.quantile(q));
        CHECK(got >= exact && got <= exact * 1.004);
    }
    CHECK_EQ(h.max(), values.back());
    CHECK_EQ(h.quantile(100'000), values.back());
}
TEST(merge_is_equivalent_to_pooling) {
    Histogram a, b, pooled;
    for (std::uint64_t v = 0; v < 5000; ++v) {
        (v % 3 == 0 ? a : b).record(v * 97);
        pooled.record(v * 97);
    }
    a.merge(b);
    for (const std::uint64_t q : {50'000U, 99'000U, 99'990U}) CHECK_EQ(a.quantile(q), pooled.quantile(q));
    CHECK_EQ(a.count(), 5000U);
}
TEST(tsc_calibration_is_consistent) {
    const auto c = calibrate_tsc();
    if (!c.usable) return;  // reported as unavailable by the harness
    CHECK(c.ns_per_tick > 0.1 && c.ns_per_tick < 2);
    CHECK(c.empty_p50 > 0 && c.empty_p50 < 2000);
}
TEST(arena_is_zeroed_aligned_and_sized) {
    for (const auto policy : {PagePolicy::Ordinary, PagePolicy::Huge}) {
        Arena a(array_bytes<int>(3) + array_bytes<long>(9), policy);
        const auto* x = a.take<int>(3);
        const auto* y = a.take<long>(9);
        CHECK_EQ(reinterpret_cast<std::uintptr_t>(x) % 64, 0U);
        CHECK_EQ(reinterpret_cast<std::uintptr_t>(y) % 64, 0U);
        CHECK(x[2] == 0 && y[8] == 0);
        CHECK_EQ(a.used(), 192U);
    }
    Arena ordinary(8U << 20U, PagePolicy::Ordinary);
    CHECK_EQ(ordinary.huge_backed_bytes(), 0U);
}
BFTEST_MAIN()
