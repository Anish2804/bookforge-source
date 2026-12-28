// Applies a trace to the reference book and writes canonical results. The lines match
// reference/oracle.py byte for byte, which is what the differential gate checks.
#pragma once
#include <iosfwd>
#include <string>

#include "bookforge/domain/event_file.hpp"

namespace bf::lab {

// Reads .jsonl (one instrument, no declared limits) or .bfev.
Result<EventFile> load_trace(const std::string& path);
// Writes the final state, preceded by the state after every event when asked.
Result<bool> write_states(std::ostream& out, const EventFile& file, bool every);

}  // namespace bf::lab
