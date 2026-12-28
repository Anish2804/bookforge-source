// Exact decimal parsing. Nothing here goes through floating point.
#pragma once
#include <cstdint>
#include <string_view>

#include "bookforge/domain/result.hpp"
#include "bookforge/domain/types.hpp"

namespace bf {

// Digits only: no sign, whitespace, leading zeros (except "0") or silent wraparound.
Result<std::uint64_t> parse_u64(std::string_view text);

// Converts a decimal price to ticks, where one tick is `tick` / 10^`tick_decimals` currency units.
// A price that is not an exact multiple of the tick is an error, never rounded.
Result<PriceTicks> parse_price(std::string_view text, unsigned tick_decimals, std::uint32_t tick);

}  // namespace bf
