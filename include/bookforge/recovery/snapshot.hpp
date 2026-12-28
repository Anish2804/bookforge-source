// Full-depth snapshot of one partition: every resting order in queue order, plus the message
// boundary it is exact at. Big-endian, checksummed and canonical, so equal states give equal bytes.
//
//   magic[8] partition[2] detail[1] zero[1] session[10] next[8] generation[8] exchange_ns[8] instruments[2]
//   instrument  locate[2] symbol[8] status[1] bids[4] asks[4] then bid levels, ask levels
//   level       price[4] total[8] orders[4] { id[8] remaining[4] } x orders
//   crc32[4]    over everything before it
//
// An aggregate snapshot omits the orders. It is a recognized format that recovery refuses: totals
// cannot serve a later cancel that names an order.
#pragma once
#include <vector>

#include "bookforge/domain/canonical.hpp"
#include "bookforge/domain/event.hpp"
#include "bookforge/wire/itch.hpp"
#include "bookforge/wire/mold.hpp"

namespace bf::recovery {

enum class Detail : std::uint8_t { Orders = 1, Aggregate = 2 };

struct InstrumentState {
    std::uint16_t locate = 0;
    wire::Symbol symbol{};
    TradingStatus status{};
    CanonicalBook book;
    friend bool operator==(const InstrumentState&, const InstrumentState&) = default;
};
struct Snapshot {
    std::uint16_t partition = 0;
    wire::Session session{};
    std::uint64_t next = 0;        // first sequence the snapshot does not include
    std::uint64_t generation = 0;  // publisher's counter, for provenance only
    std::uint64_t exchange_ns = 0; // time of the last included message
    std::vector<InstrumentState> instruments;
    friend bool operator==(const Snapshot&, const Snapshot&) = default;
};

enum class SnapshotError : std::uint8_t {
    None,
    Truncated,
    BadMagic,
    BadChecksum,
    AggregateOnly,
    Malformed,           // unsorted, empty or inconsistent levels, or bytes left over
    WrongPartition,
    WrongSession,
    TooOld,              // ends before the first message that has to be replaced
    InstrumentMismatch,  // does not cover exactly the instruments this partition declares
    Inconsistent,        // a book refused an order or failed validation
    Superseded           // answers a request that is no longer current
};
inline constexpr std::size_t kSnapshotErrors = 12;
const char* to_string(SnapshotError e) noexcept;

[[nodiscard]] std::vector<std::byte> encode_snapshot(const Snapshot& s, Detail detail = Detail::Orders);
// Allocation is bounded by the input size: every declared count is checked against the bytes left.
[[nodiscard]] SnapshotError decode_snapshot(wire::Bytes bytes, Snapshot& out);

}  // namespace bf::recovery
