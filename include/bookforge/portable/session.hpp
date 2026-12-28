// The command interpreter behind both the browser module and the native tool bf_portable. The same
// commands must produce the same bytes in both, timings aside; tools/bf test wasm-parity checks it.
//
// A command is one line: an operation, then key=value words. Values hold no spaces.
//   describe
//   generate out=FILE seed=N events=N KEY=N...     KEY as in lab::WorkloadParams
//   states trace=FILE [every=1]                    text lines of lab::write_states
//   kernel name=NAME trace=FILE [reps=N]
//   lab trace=A trace=B trace=C [seed=N] [pack=N] [burst=N] [journal=DIR] [fault=SPEC]...
//   open journal=DIR | close | info | digest
//   seek position=N | seek time=N | seek partition=N session=NAME sequence=N
//   step [count=N]                                 stops early at a state change when until=change
//   state [books=1]
//   inputs from=N [count=N]
// The answer is JSON, JSON lines for step and states, or {"error":{"code":...,"message":...}}.
#pragma once
#include <optional>
#include <string>
#include <string_view>

#include "bookforge/portable/kernels.hpp"
#include "bookforge/replay/timeline.hpp"

namespace bf::portable {

inline constexpr int kApiVersion = 1;
inline constexpr std::size_t kMaxAnswerBytes = std::size_t{16} << 20U;

class Session {
public:
    Session() : kernels_(kernels()) {}
    std::string call(std::string_view command);

private:
    std::vector<Kernel> kernels_;
    std::optional<replay::Timeline> timeline_;
};

}  // namespace bf::portable
