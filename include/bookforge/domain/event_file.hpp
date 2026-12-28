// .bfev: little-endian fixed-record event files with a declared session profile and CRC-32.
#pragma once
#include <string>
#include <vector>

#include "bookforge/book/contract.hpp"
#include "bookforge/domain/result.hpp"

namespace bf {

struct EventFileHeader {
    char magic[8];
    std::uint32_t header_size;
    std::uint32_t record_size;
    std::uint64_t count;
    std::uint32_t max_orders;
    std::int32_t price_lo;
    std::int32_t price_hi;
    std::uint32_t payload_crc32;
    std::uint64_t id_lo;
    std::uint64_t id_hi;
    std::uint64_t prefill;  // leading events that only build the opening state
};
static_assert(sizeof(EventFileHeader) == 64);
inline constexpr char kEventMagic[8] = {'B', 'F', 'E', 'V', '0', '0', '0', '1'};

struct EventFile {
    BookConfig config;
    std::uint64_t prefill = 0;
    std::vector<Event> events;
};

std::uint32_t crc32(const void* data, std::size_t size, std::uint32_t seed = 0) noexcept;

// Rejects wrong magic, sizes, truncation, trailing bytes, checksum mismatch and malformed records.
Result<EventFile> read_event_file(const std::string& path);
Result<bool> write_event_file(const std::string& path, const EventFile& file);

}  // namespace bf
