// Full-range latency histogram. Values below 65536 are exact; above, bins are 1/256 wide
// (at most 0.4% relative error). Nothing is clipped or dropped, and the maximum is exact.
#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <ostream>
#include <vector>

namespace bf {

class Histogram {
    static constexpr std::uint32_t kExact = 1U << 16U;
    static constexpr std::uint32_t kSub = 256;

public:
    Histogram() : bins_(kExact + (64 - 16) * kSub) {}

    void record(std::uint64_t v) noexcept {
        ++bins_[bin(v)];
        ++count_;
        if (v > max_) max_ = v;
    }
    void merge(const Histogram& other) noexcept {
        for (std::size_t i = 0; i < bins_.size(); ++i) bins_[i] += other.bins_[i];
        count_ += other.count_;
        if (other.max_ > max_) max_ = other.max_;
    }
    [[nodiscard]] std::uint64_t count() const noexcept { return count_; }
    [[nodiscard]] std::uint64_t max() const noexcept { return max_; }

    // Nearest rank: the smallest recorded value with at least per_100k/100000 of samples at or
    // below it. Integer arithmetic, so 99.9% of 1000 samples is rank 999, not 1000.
    [[nodiscard]] std::uint64_t quantile(std::uint64_t per_100k) const noexcept {
        if (count_ == 0) return 0;
        const std::uint64_t rank = std::max<std::uint64_t>(1, (count_ * per_100k + 99'999) / 100'000);
        std::uint64_t seen = 0;
        for (std::size_t i = 0; i < bins_.size(); ++i) {
            seen += bins_[i];
            if (seen >= rank) return std::min(upper(i), max_);
        }
        return max_;
    }
    void write_csv(std::ostream& out) const {
        out << "upper_tick,count\n";
        for (std::size_t i = 0; i < bins_.size(); ++i)
            if (bins_[i] != 0) out << std::min(upper(i), max_) << ',' << bins_[i] << '\n';
    }

private:
    static std::size_t bin(std::uint64_t v) noexcept {
        if (v < kExact) return static_cast<std::size_t>(v);
        const auto magnitude = static_cast<std::uint32_t>(std::bit_width(v)) - 1;  // 16..63
        return kExact + (magnitude - 16) * kSub + static_cast<std::size_t>((v >> (magnitude - 8)) & (kSub - 1));
    }
    static std::uint64_t upper(std::size_t i) noexcept {
        if (i < kExact) return i;
        const auto magnitude = static_cast<std::uint32_t>((i - kExact) / kSub) + 16;
        const std::uint64_t sub = (i - kExact) % kSub;
        return ((std::uint64_t{kSub} + sub + 1) << (magnitude - 8)) - 1;
    }
    std::vector<std::uint64_t> bins_;
    std::uint64_t count_ = 0, max_ = 0;
};

}  // namespace bf
