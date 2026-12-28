// The strict event reader: whatever it accepts must survive being written and read again.
#include "fuzz.hpp"

#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_json.hpp"
using namespace bf;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string line(reinterpret_cast<const char*>(data), size);
    if (const auto e = parse_event_json(line)) {
        PROPERTY(validate_shape(e->event) == nullptr);
        const auto text = to_json(*e);
        const auto again = parse_event_json(text);
        PROPERTY(again.has_value());
        PROPERTY(again->event == e->event);
        PROPERTY(to_json(*again) == text);
    }
    if (const auto n = parse_u64(line)) PROPERTY(std::to_string(*n) == line);
    (void)parse_price(line, 4, 1);
    return 0;
}
