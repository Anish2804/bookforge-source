// FlatBits with a 256-bit scan of the empty stretch. Same interface and results. Kept beside the
// benchmarks until a measurement justifies a specialized kernel in the engine.
#pragma once
#include <immintrin.h>

#include "bookforge/book/layout/prices.hpp"

namespace bf::layout {

class Avx2Bits {
public:
    static std::size_t bytes(std::size_t span) noexcept { return FlatBits::bytes(span); }
    Avx2Bits(Arena& a, std::size_t span) : words_(a.take<std::uint64_t>((span + 63) / 64)), count_(static_cast<std::uint32_t>((span + 63) / 64)) {}
    void set(std::uint32_t off) noexcept { words_[off / 64] |= std::uint64_t{1} << (off % 64); }
    void clear(std::uint32_t off) noexcept { words_[off / 64] &= ~(std::uint64_t{1} << (off % 64)); }
    [[nodiscard, gnu::target("avx2")]] std::uint32_t above(const Level*, std::uint32_t off) const noexcept {
        std::uint32_t w = off / 64;
        std::uint64_t bits = words_[w] & (~std::uint64_t{1} << (off % 64));
        if (bits == 0) {
            ++w;
            while (w + 4 <= count_ && empty(words_ + w)) w += 4;
            while (w < count_ && words_[w] == 0) ++w;
            if (w == count_) return kNil;
            bits = words_[w];
        }
        return w * 64 + static_cast<std::uint32_t>(std::countr_zero(bits));
    }
    [[nodiscard, gnu::target("avx2")]] std::uint32_t below(const Level*, std::uint32_t off) const noexcept {
        std::uint32_t w = off / 64;
        std::uint64_t bits = words_[w] & ((std::uint64_t{1} << (off % 64)) - 1);
        if (bits == 0) {
            while (w >= 4 && empty(words_ + w - 4)) w -= 4;  // w is one past the next word to look at
            while (w > 0 && words_[w - 1] == 0) --w;
            if (w == 0) return kNil;
            bits = words_[--w];
        }
        return w * 64 + 63 - static_cast<std::uint32_t>(std::countl_zero(bits));
    }

private:
    [[gnu::target("avx2")]] static bool empty(const std::uint64_t* four) noexcept {
        const __m256i v = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(four));
        return _mm256_testz_si256(v, v) != 0;
    }
    std::uint64_t* words_;
    std::uint32_t count_;
};

}  // namespace bf::layout
