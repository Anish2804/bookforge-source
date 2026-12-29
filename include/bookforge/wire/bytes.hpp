// Big-endian access to untrusted bytes. Values are copied out, so no pointer is ever cast to a
// wider type and alignment never matters.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

namespace bf::wire {

using Bytes = std::span<const std::byte>;

// Precondition: at + N <= b.size(). Decoders establish it by checking the whole length first.
template <std::size_t N>
std::uint64_t load(Bytes b, std::size_t at) noexcept {
    static_assert(N >= 1 && N <= 8);
    if constexpr (N == 1) {
        return std::to_integer<std::uint64_t>(b[at]);
    } else if constexpr (std::has_single_bit(N)) {
        // One load and one swap. GCC 13 leaves the equivalent byte loop as N loads and shifts.
        std::conditional_t<N == 2, std::uint16_t, std::conditional_t<N == 4, std::uint32_t, std::uint64_t>> v;
        std::memcpy(&v, b.data() + at, N);
        return std::endian::native == std::endian::little ? std::byteswap(v) : v;
    } else {
        constexpr std::size_t kLow = std::bit_floor(N);
        return load<N - kLow>(b, at) << (8 * kLow) | load<kLow>(b, at + N - kLow);
    }
}
template <std::size_t N>
constexpr void store(std::span<std::byte> b, std::size_t at, std::uint64_t v) noexcept {
    static_assert(N >= 1 && N <= 8);
    for (std::size_t i = 0; i < N; ++i) b[at + i] = static_cast<std::byte>(v >> (8 * (N - 1 - i)) & 0xFFU);
}
constexpr char text(Bytes b, std::size_t at) noexcept { return static_cast<char>(b[at]); }

}  // namespace bf::wire
