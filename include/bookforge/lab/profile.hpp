// Workload statistics that drive layout design, measured against the reference book.
#pragma once
#include <iosfwd>

#include "bookforge/domain/event_file.hpp"

namespace bf::lab {

// One JSON object. The opening state is replayed but not counted.
void write_profile(std::ostream& out, const EventFile& file);

}  // namespace bf::lab
