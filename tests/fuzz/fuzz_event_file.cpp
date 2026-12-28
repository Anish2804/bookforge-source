// The .bfev reader, with counts and checksums that match often enough to get past the header.
#include "fuzz.hpp"
using namespace bf;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    fuzz::Buffer file(fuzz::bytes(data, size).begin(), fuzz::bytes(data, size).end());
    if (size > sizeof(EventFileHeader) && (data[size - 1] & 3U) != 0) {  // three in four are repaired
        EventFileHeader h;
        std::memcpy(&h, file.data(), sizeof h);
        std::memcpy(h.magic, kEventMagic, sizeof h.magic);
        h.header_size = sizeof h;
        h.record_size = sizeof(Event);
        h.count = (size - sizeof h) / sizeof(Event);
        file.resize(sizeof h + static_cast<std::size_t>(h.count) * sizeof(Event));
        h.payload_crc32 = crc32(file.data() + sizeof h, file.size() - sizeof h);
        std::memcpy(file.data(), &h, sizeof h);
    }
    const auto path = fuzz::scratch() / "in.bfev";
    fuzz::put_file(path, file);
    const auto read = read_event_file(path);
    if (!read) return 0;
    PROPERTY(read->config.problem() == nullptr);
    PROPERTY(read->prefill <= read->events.size());
    for (const auto& e : read->events) PROPERTY(validate_shape(e) == nullptr);
    const auto copy = fuzz::scratch() / "copy.bfev";
    PROPERTY(write_event_file(copy, *read).has_value());
    const auto again = read_event_file(copy);
    PROPERTY(again.has_value());
    PROPERTY(again->events == read->events);
    return 0;
}
