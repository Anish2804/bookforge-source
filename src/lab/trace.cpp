#include "bookforge/lab/trace.hpp"

#include <fstream>
#include <limits>
#include <ostream>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/event_json.hpp"

namespace bf::lab {

Result<EventFile> load_trace(const std::string& path) {
    if (!path.ends_with(".jsonl")) return read_event_file(path);
    EventFile file;
    file.config = {1U << 16, {-(1 << 30) + 2}, {(1 << 30) - 1}, {0}, {std::numeric_limits<std::uint64_t>::max()}};
    std::ifstream in(path);
    if (!in) return fail(ErrorCode::IoError, path);
    std::string line;
    std::string instrument;
    for (std::size_t number = 1; std::getline(in, line); ++number) {
        if (line.empty()) continue;
        auto parsed = parse_event_json(line);
        if (!parsed) return fail(parsed.error().code, "line " + std::to_string(number) + ": " + parsed.error().detail);
        if (instrument.empty()) instrument = parsed->instrument;
        if (!parsed->instrument.empty() && parsed->instrument != instrument)
            return fail(ErrorCode::InvalidField, "line " + std::to_string(number) + ": one instrument per book trace");
        file.events.push_back(parsed->event);
    }
    return file;
}

Result<bool> write_states(std::ostream& out, const EventFile& file, bool every) {
    ReferenceBook book(file.config);
    for (const auto& e : file.events) {
        const auto outcome = book.apply(e);
        if (every)
            out << "{\"seq\":\"" << e.seq.v << "\",\"outcome\":\"" << kOutcomeNames[static_cast<std::size_t>(outcome.code)] << "\",\"changed\":" << static_cast<int>(outcome.changed)
                << ",\"book\":" << to_json(book.export_canonical()) << "}\n";
    }
    if (const auto problem = book.validate(); !problem.empty()) return fail(ErrorCode::InvalidField, "invariant violated: " + problem);
    out << to_json(book.export_canonical()) << '\n';
    return true;
}

}  // namespace bf::lab
