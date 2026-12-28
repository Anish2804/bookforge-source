// JSON lines that describe a timeline, shared by the command line and the browser module.
#pragma once
#include <iosfwd>

#include "bookforge/replay/timeline.hpp"

namespace bf::replay {

void write_state(std::ostream& out, const Timeline& t, bool books);
// One line per state change caused by the last input.
void write_transitions(std::ostream& out, const Timeline& t);

}  // namespace bf::replay
