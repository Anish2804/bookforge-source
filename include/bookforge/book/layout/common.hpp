#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>

#include "bookforge/book/contract.hpp"
#include "bookforge/platform/arena.hpp"

namespace bf::layout {

inline constexpr std::uint32_t kNil = std::numeric_limits<std::uint32_t>::max();

// Prices inside a layout are unsigned offsets from the declared low price.
struct Level {
    std::uint64_t total;
    std::uint32_t head;  // slot or chunk index, meaningful only while count > 0
    std::uint32_t tail;
    std::uint32_t count;
    std::uint32_t unused;
};
static_assert(sizeof(Level) == 24);

// True when offset a is a better price than b for the side.
constexpr bool better(Side s, std::uint32_t a, std::uint32_t b) noexcept { return s == Side::Bid ? a > b : a < b; }

inline constexpr const char* kLevelFields = "total:8 head:4 tail:4 orders:4 unused:4";

inline void prefetch(const void* p) noexcept { __builtin_prefetch(p, 1, 3); }

inline constexpr std::uint64_t kImpossible = std::uint64_t{1} << 60U;  // saturating "cannot be built" size

}  // namespace bf::layout
