// Every distinct layout program and both hand-written baselines behind one function pointer each. The
// pointer selects a whole run; nothing inside a run is dispatched.
#pragma once
#include <span>
#include <string>
#include <vector>

#include "bookforge/domain/event_file.hpp"

namespace bf::portable {

struct KernelRun {
    std::string diverged;             // empty when every check against the reference passed
    std::uint32_t outcomes_crc = 0;   // over the result of every event, in order
    std::uint32_t final_crc = 0;      // over the canonical final state
    std::vector<double> pass_ns;      // one untraced pass per repetition, opening state excluded
};
struct Kernel {
    const char* name;
    KernelRun (*run)(const EventFile& file, std::uint32_t repetitions);
};

// Names match code_key in forge/registry.py; B0 and B2 are the baselines without a layout policy.
std::vector<Kernel> kernels();

}  // namespace bf::portable
