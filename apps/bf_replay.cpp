// bf_replay: applies a normalized trace to the C++ reference book and prints canonical results.
//   bf_replay TRACE.{jsonl,bfev} [--states every|final] [--max-orders N]
#include <iostream>

#include "bookforge/domain/decimal.hpp"
#include "bookforge/lab/trace.hpp"

namespace {
int die(const std::string& message) {
    std::cerr << "bf_replay: " << message << '\n';
    return 2;
}
}  // namespace

int main(int argc, char** argv) {
    std::string path;
    std::string states = "final";
    std::uint64_t max_orders = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--states" && i + 1 < argc) states = argv[++i];
        else if (arg == "--max-orders" && i + 1 < argc) {
            auto n = bf::parse_u64(argv[++i]);
            if (!n || *n == 0 || *n >= (1ULL << 31U)) return die("invalid --max-orders");
            max_orders = *n;
        } else if (path.empty() && !arg.starts_with("--")) path = arg;
        else return die("unrecognized argument " + arg);
    }
    if (path.empty() || (states != "every" && states != "final")) return die("usage: TRACE [--states every|final] [--max-orders N]");
    auto file = bf::lab::load_trace(path);
    if (!file) return die(std::string(bf::to_string(file.error().code)) + ": " + file.error().detail);
    if (max_orders != 0) file->config.max_orders = static_cast<std::uint32_t>(max_orders);

    std::ios::sync_with_stdio(false);
    if (const auto done = bf::lab::write_states(std::cout, *file, states == "every"); !done) return die(done.error().detail);
    return std::cout.flush() ? 0 : 2;
}
