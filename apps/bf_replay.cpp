// bf_replay: applies a normalized trace to the C++ reference book and prints canonical results.
//   bf_replay TRACE.{jsonl,bfev} [--states every|final] [--max-orders N]
// Output lines match reference/oracle.py byte for byte, which is what the differential gate checks.
#include <cstring>
#include <fstream>
#include <iostream>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/domain/event_json.hpp"

namespace {
int die(const std::string& message) {
    std::cerr << "bf_replay: " << message << '\n';
    return 2;
}

bf::Result<bf::EventFile> load(const std::string& path) {
    if (!path.ends_with(".jsonl")) return bf::read_event_file(path);
    bf::EventFile file;
    file.config = {1U << 16, {-(1 << 30) + 2}, {(1 << 30) - 1}, {0}, {std::numeric_limits<std::uint64_t>::max()}};
    std::ifstream in(path);
    if (!in) return bf::fail(bf::ErrorCode::IoError, path);
    std::string line;
    std::string instrument;
    for (std::size_t number = 1; std::getline(in, line); ++number) {
        if (line.empty()) continue;
        auto parsed = bf::parse_event_json(line);
        if (!parsed) return bf::fail(parsed.error().code, "line " + std::to_string(number) + ": " + parsed.error().detail);
        if (instrument.empty()) instrument = parsed->instrument;
        if (!parsed->instrument.empty() && parsed->instrument != instrument)
            return bf::fail(bf::ErrorCode::InvalidField, "line " + std::to_string(number) + ": one instrument per book trace");
        file.events.push_back(parsed->event);
    }
    return file;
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
    auto file = load(path);
    if (!file) return die(std::string(bf::to_string(file.error().code)) + ": " + file.error().detail);
    if (max_orders != 0) file->config.max_orders = static_cast<std::uint32_t>(max_orders);

    std::ios::sync_with_stdio(false);
    bf::ReferenceBook book(file->config);
    for (const auto& e : file->events) {
        const auto out = book.apply(e);
        if (states != "every") continue;
        std::cout << "{\"seq\":\"" << e.seq.v << "\",\"outcome\":\"" << bf::kOutcomeNames[static_cast<std::size_t>(out.code)]
                  << "\",\"changed\":" << static_cast<int>(out.changed) << ",\"book\":" << bf::to_json(book.export_canonical()) << "}\n";
    }
    if (const auto problem = book.validate(); !problem.empty()) return die("invariant violated: " + problem);
    std::cout << bf::to_json(book.export_canonical()) << '\n';
    return std::cout.flush() ? 0 : 2;
}
