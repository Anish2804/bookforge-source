#include "bookforge/domain/event_file.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace bf {
static_assert(std::endian::native == std::endian::little, "the .bfev format is little-endian");

namespace {
// Entry [k][b] is the checksum of byte b followed by k zero bytes, which lets eight input bytes be
// folded with eight independent lookups instead of eight dependent ones.
constexpr auto kCrcTable = [] {
    std::array<std::array<std::uint32_t, 256>, 8> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1U) != 0 ? 0xEDB88320U ^ (c >> 1U) : c >> 1U;
        t[0][i] = c;
    }
    for (std::size_t k = 1; k < 8; ++k)
        for (std::size_t i = 0; i < 256; ++i) t[k][i] = t[0][t[k - 1][i] & 0xFFU] ^ (t[k - 1][i] >> 8U);
    return t;
}();
}  // namespace

std::uint32_t crc32(const void* data, std::size_t size, std::uint32_t seed) noexcept {
    const auto* p = static_cast<const unsigned char*>(data);
    std::uint32_t c = ~seed;
    const auto word = [](const unsigned char* q) { return std::uint32_t{q[0]} | std::uint32_t{q[1]} << 8U | std::uint32_t{q[2]} << 16U | std::uint32_t{q[3]} << 24U; };
    for (; size >= 8; size -= 8, p += 8) {
        const std::uint32_t lo = c ^ word(p), hi = word(p + 4);
        c = kCrcTable[7][lo & 0xFFU] ^ kCrcTable[6][lo >> 8U & 0xFFU] ^ kCrcTable[5][lo >> 16U & 0xFFU] ^ kCrcTable[4][lo >> 24U] ^
            kCrcTable[3][hi & 0xFFU] ^ kCrcTable[2][hi >> 8U & 0xFFU] ^ kCrcTable[1][hi >> 16U & 0xFFU] ^ kCrcTable[0][hi >> 24U];
    }
    for (; size > 0; --size, ++p) c = kCrcTable[0][(c ^ *p) & 0xFFU] ^ (c >> 8U);
    return ~c;
}

Result<EventFile> read_event_file(const std::string& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return fail(ErrorCode::IoError, path + ": " + ec.message());
    std::ifstream in(path, std::ios::binary);
    EventFileHeader h{};
    if (!in || size < sizeof h) return fail(ErrorCode::MalformedFile, "missing header");
    in.read(reinterpret_cast<char*>(&h), sizeof h);
    if (!in || std::memcmp(h.magic, kEventMagic, sizeof h.magic) != 0) return fail(ErrorCode::MalformedFile, "bad magic");
    if (h.header_size != sizeof h || h.record_size != sizeof(Event))
        return fail(ErrorCode::MalformedFile, "unsupported header layout");
    // Compare against the real file length before allocating anything the header asks for.
    if (h.count != (size - sizeof h) / sizeof(Event) || (size - sizeof h) % sizeof(Event) != 0)
        return fail(ErrorCode::MalformedFile, "record count does not match file length");

    if (h.prefill > h.count) return fail(ErrorCode::MalformedFile, "prefill exceeds record count");

    EventFile out;
    out.prefill = h.prefill;
    out.config = {h.max_orders, {h.price_lo}, {h.price_hi}, {h.id_lo}, {h.id_hi}};
    if (const char* problem = out.config.problem()) return fail(ErrorCode::InvalidConfig, problem);
    out.events.resize(static_cast<std::size_t>(h.count));  // bounded by the file length above
    in.read(reinterpret_cast<char*>(out.events.data()), static_cast<std::streamsize>(h.count * sizeof(Event)));
    if (!in) return fail(ErrorCode::IoError, "short read");
    if (crc32(out.events.data(), out.events.size() * sizeof(Event)) != h.payload_crc32) return fail(ErrorCode::MalformedFile, "payload checksum mismatch");
    for (std::size_t i = 0; i < out.events.size(); ++i)
        if (const char* problem = validate_shape(out.events[i]))
            return fail(ErrorCode::MalformedFile, "record " + std::to_string(i) + ": " + problem);
    return out;
}

Result<bool> write_event_file(const std::string& path, const EventFile& file) {
    EventFileHeader h{};
    std::memcpy(h.magic, kEventMagic, sizeof h.magic);
    h.header_size = sizeof h;
    h.record_size = sizeof(Event);
    h.count = file.events.size();
    h.max_orders = file.config.max_orders;
    h.price_lo = file.config.price_lo.v;
    h.price_hi = file.config.price_hi.v;
    h.id_lo = file.config.id_lo.v;
    h.id_hi = file.config.id_hi.v;
    h.prefill = file.prefill;
    h.payload_crc32 = crc32(file.events.data(), file.events.size() * sizeof(Event));
    // Publish by rename so a killed writer never leaves a plausible partial file at `path`.
    const std::string partial = path + ".partial";
    {
        std::ofstream out(partial, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(&h), sizeof h);
        out.write(reinterpret_cast<const char*>(file.events.data()), static_cast<std::streamsize>(file.events.size() * sizeof(Event)));
        out.flush();
        if (!out) return fail(ErrorCode::IoError, "write failed: " + partial);
    }
    std::error_code ec;
    std::filesystem::rename(partial, path, ec);
    if (ec) return fail(ErrorCode::IoError, ec.message());
    return true;
}

}  // namespace bf
