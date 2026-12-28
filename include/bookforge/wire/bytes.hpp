// Checked big-endian access to untrusted bytes. Values are assembled byte by byte, so no pointer
// is ever cast to a wider type and alignment never matters.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace bf::wire {

using Bytes = std::span<const std::byte>;

// Precondition: at + N <= b.size(). Decoders establish it by checking the whole length first.
template <std::size_t N>
constexpr std::uint64_t load(Bytes b, std::size_t at) noexcept {
    static_assert(N >= 1 && N <= 8);
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < N; ++i) v = v << 8U | std::to_integer<std::uint64_t>(b[at + i]);
    return v;
}
template <std::size_t N>
constexpr void store(std::span<std::byte> b, std::size_t at, std::uint64_t v) noexcept {
    static_assert(N >= 1 && N <= 8);
    for (std::size_t i = 0; i < N; ++i) b[at + i] = static_cast<std::byte>(v >> (8 * (N - 1 - i)) & 0xFFU);
}
constexpr char text(Bytes b, std::size_t at) noexcept { return static_cast<char>(b[at]); }

}  // namespace bf::wire
