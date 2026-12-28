// Replays one market through the recovery engine in virtual time under a declared fault schedule, and
// evaluates four strategies against four pause policies at every step.
//
// Partition 0 carries ALFA and BETA, partition 1 carries GAMMA. SPEC is one of
//   lose:PART:LINES:FIRST:COUNT      datagrams holding these messages never arrive (LINES is a, b or ab)
//   delay:PART:LINES:FIRST:COUNT:NS  they arrive late, behind their successors
//   bogus:PART:LINES:SEQ             the message is replaced by a cancel of an order that never existed
//   mute:PART:LINES:FROM_NS:TO_NS    the line is dead, heartbeats included
//   restart:PART:SEQ                 the publisher opens a new session instead of sending SEQ
//   dropreq:PART:N  dropsnap:PART:N  the server ignores the first N requests
//   slowreq:PART:NS                  retransmissions take this much longer
//   badsnap:PART:MODE:N              the first N snapshots are damaged (crc, stale, session or aggregate)
// Nothing reads a clock, so a run is a pure function of its arguments. The engine never sees the schedule.
#pragma once
#include <iosfwd>
#include <string>
#include <vector>

#include "bookforge/domain/event_file.hpp"

namespace bf::lab {

struct RecoveryLabOptions {
    std::uint64_t seed = 1;
    std::uint64_t pack = 6;   // most messages in one datagram
    std::uint64_t burst = 0;  // percent of messages sent, in runs of a thousand, at ten times the rate
    std::vector<std::string> faults;
    std::string journal;          // directory that receives every engine input; empty for none
    std::ostream* log = nullptr;  // JSON lines for the independent judge
};

Result<bool> run_recovery_lab(const std::vector<EventFile>& files, const RecoveryLabOptions& options, std::ostream& report);

}  // namespace bf::lab
