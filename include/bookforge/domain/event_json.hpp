// Strict reader for one-line bf.event.v1 objects. Every value is a JSON string, so 64-bit
// integers survive JavaScript. Unknown, duplicate, missing and inapplicable fields are errors.
#pragma once
#include <string>
#include <string_view>

#include "bookforge/domain/event.hpp"
#include "bookforge/domain/result.hpp"

namespace bf {

struct EventEnvelope {
    std::string partition;
    std::string session;
    std::string event_id;
    std::string instrument;    // resolved to an InstrumentId by the caller's instrument table
    std::string clock_domain;  // empty when the source supplied no exchange time
    Event event;
};

Result<EventEnvelope> parse_event_json(std::string_view line);
std::string to_json(const EventEnvelope& envelope);

}  // namespace bf
