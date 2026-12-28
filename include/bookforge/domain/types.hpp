// Strongly typed domain quantities. Mixing a price with a quantity does not compile.
#pragma once
#include <compare>
#include <concepts>
#include <cstdint>
#include <limits>

namespace bf {

template <class Tag, std::integral Rep>
struct Strong {
    using rep = Rep;
    Rep v{};
    friend constexpr auto operator<=>(const Strong&, const Strong&) = default;
};

using SessionId = Strong<struct SessionTag, std::uint64_t>;
using PartitionId = Strong<struct PartitionTag, std::uint16_t>;
using InstrumentId = Strong<struct InstrumentTag, std::uint32_t>;
using Seq = Strong<struct SeqTag, std::uint64_t>;
using OrderId = Strong<struct OrderTag, std::uint64_t>;
using Generation = Strong<struct GenerationTag, std::uint64_t>;
using Nanoseconds = Strong<struct NanosTag, std::uint64_t>;

// Signed 32-bit ticks cover every ITCH Price(4) value (maximum 2,000,000,000).
using PriceTicks = Strong<struct PriceTag, std::int32_t>;

// One order holds at most 2^32-1 units, matching the ITCH shares field.
using Quantity = Strong<struct QuantityTag, std::uint32_t>;

// A level sums at most 2^32 orders of at most 2^32-1 units, so 64 bits cannot overflow.
using TotalQuantity = Strong<struct TotalQuantityTag, std::uint64_t>;

enum class Side : std::uint8_t { Bid = 0, Ask = 1 };

constexpr std::size_t index_of(Side s) noexcept { return static_cast<std::size_t>(s); }

}  // namespace bf
