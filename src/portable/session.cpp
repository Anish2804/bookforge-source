#include "bookforge/portable/session.hpp"

#include <algorithm>
#include <new>
#include <ostream>
#include <stdexcept>
#include <streambuf>

#include "bookforge/domain/decimal.hpp"
#include "bookforge/lab/generator.hpp"
#include "bookforge/lab/recovery_lab.hpp"
#include "bookforge/lab/trace.hpp"
#include "bookforge/replay/timeline_json.hpp"

namespace bf::portable {
namespace {

constexpr std::uint64_t kMaxInputsListed = 500;
constexpr std::uint64_t kMaxSteps = 100'000;

struct Refused : std::runtime_error {
    Refused(const char* what, const std::string& detail) : std::runtime_error(detail), code(what) {}
    const char* code;
};
[[noreturn]] void refuse(const std::string& detail) { throw Refused("invalid_command", detail); }

// An answer crosses to the page in one piece, so its size has a limit. A refused step has still moved.
class Answer : public std::streambuf {
public:
    std::string text;

private:
    std::streamsize xsputn(const char* s, std::streamsize n) override {
        const auto size = static_cast<std::size_t>(n);
        if (size > kMaxAnswerBytes - text.size()) throw Refused("answer_too_large", "the answer exceeds " + std::to_string(kMaxAnswerBytes) + " bytes; ask for less at a time");
        text.append(s, size);
        return n;
    }
    int_type overflow(int_type c) override {
        const char byte = traits_type::to_char_type(c);
        xsputn(&byte, 1);
        return c;
    }
};

template <class T>
T must(Result<T> r) {
    if (!r) throw Refused(to_string(r.error().code), r.error().detail);
    return std::move(*r);
}

class Words {
public:
    explicit Words(std::string_view line) {
        while (!line.empty()) {
            const auto end = std::min(line.find(' '), line.size());
            const auto word = line.substr(0, end);
            line.remove_prefix(std::min(end + 1, line.size()));
            if (word.empty()) continue;
            if (operation.empty()) {
                operation = word;
                continue;
            }
            const auto eq = word.find('=');
            if (eq == std::string_view::npos) refuse("expected key=value, found " + std::string(word));
            words_.push_back({word.substr(0, eq), word.substr(eq + 1), false});
        }
    }
    // Each accessor marks what it read, so finish() can refuse a misspelled key.
    std::vector<std::string> all(std::string_view key) {
        std::vector<std::string> out;
        for (auto& w : words_)
            if (w.key == key) {
                w.used = true;
                out.emplace_back(w.value);
            }
        return out;
    }
    std::optional<std::string> maybe(std::string_view key) {
        auto found = all(key);
        if (found.size() > 1) refuse(std::string(key) + " was given twice");
        if (found.empty()) return std::nullopt;
        return std::move(found.front());
    }
    std::string text(std::string_view key) {
        auto v = maybe(key);
        if (!v || v->empty()) refuse(std::string(key) + " is required");
        return *v;
    }
    std::uint64_t number(std::string_view key, std::optional<std::uint64_t> fallback, std::uint64_t most = ~std::uint64_t{0}) {
        const auto v = maybe(key);
        if (!v && fallback) return *fallback;
        if (!v) refuse(std::string(key) + " is required");
        const auto n = parse_u64(*v);
        if (!n || *n > most) refuse(std::string(key) + " must be a whole number up to " + std::to_string(most));
        return *n;
    }
    std::vector<std::string> rest() {
        std::vector<std::string> out;
        for (auto& w : words_)
            if (!w.used) {
                w.used = true;
                out.push_back(std::string(w.key) + '=' + std::string(w.value));
            }
        return out;
    }
    void finish() {
        if (const auto left = rest(); !left.empty()) refuse("unknown word " + left.front());
    }
    std::string_view operation;

private:
    struct Word {
        std::string_view key, value;
        bool used;
    };
    std::vector<Word> words_;
};

std::string json_text(std::string_view s) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out = "\"";
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') (out += '\\') += c;
        else if (u < 0x20 || u >= 0x7F) ((out += "\\u00") += kHex[u >> 4U]) += kHex[u & 15U];
        else out += c;
    }
    return out + '"';
}

const char* kind_name(replay::InputKind k) {
    switch (k) {
        case replay::InputKind::Datagram: return "datagram";
        case replay::InputKind::Retransmit: return "retransmit";
        case replay::InputKind::Snapshot: return "snapshot";
        case replay::InputKind::Timer: return "timer";
        case replay::InputKind::Session: return "session";
        case replay::InputKind::Rebuild: return "rebuild";
        case replay::InputKind::Loss: return "loss";
    }
    return "unknown";
}

void describe(std::ostream& out, const std::vector<Kernel>& kernels) {
    out << "{\"api\":" << kApiVersion << ",\"events\":\"BFEV0001\",\"journal\":\"BFJRNL01\",\"address_bits\":" << sizeof(void*) * 8 << ",\"kernels\":[";
    for (std::size_t i = 0; i < kernels.size(); ++i) out << (i == 0 ? "\"" : ",\"") << kernels[i].name << '"';
    out << "]}";
}

void generate(std::ostream& out, Words& w) {
    const auto path = w.text("out");
    const auto seed = w.number("seed", std::nullopt);
    const auto events = w.number("events", std::nullopt, 2'000'000);
    lab::WorkloadParams params;
    for (const auto& word : w.rest()) must(params.set(word));
    const auto made = must(lab::generate(params, seed, events));
    must(write_event_file(path, made.file));
    const auto state = to_json(made.final_book);
    out << "{\"events\":" << made.file.events.size() << ",\"prefill\":" << made.file.prefill << ",\"live_orders\":" << made.live_orders << ",\"final_state_crc32\":" << crc32(state.data(), state.size()) << '}';
}

void kernel(std::ostream& out, Words& w, const std::vector<Kernel>& kernels) {
    const auto name = w.text("name");
    const auto path = w.text("trace");
    const auto reps = static_cast<std::uint32_t>(w.number("reps", 0, 100));
    w.finish();
    const auto k = std::ranges::find_if(kernels, [&](const Kernel& x) { return name == x.name; });
    if (k == kernels.end()) refuse("no kernel " + name);
    const auto file = must(lab::load_trace(path));
    const auto r = k->run(file, reps);
    if (!r.diverged.empty()) throw Refused("diverged", name + " differs from the reference at " + r.diverged);
    out << "{\"kernel\":" << json_text(name) << ",\"events\":" << file.events.size() << ",\"measured\":" << file.events.size() - file.prefill << ",\"outcomes_crc32\":" << r.outcomes_crc
        << ",\"final_state_crc32\":" << r.final_crc << ",\"pass_ns\":[";
    for (std::size_t i = 0; i < r.pass_ns.size(); ++i) out << (i == 0 ? "" : ",") << static_cast<std::uint64_t>(r.pass_ns[i]);
    out << "]}";
}

void lab_run(std::ostream& out, Words& w) {
    std::vector<EventFile> files;
    for (const auto& path : w.all("trace")) files.push_back(must(read_event_file(path)));
    lab::RecoveryLabOptions o;
    o.seed = w.number("seed", 1);
    o.pack = w.number("pack", 6);
    o.burst = w.number("burst", 0);
    o.faults = w.all("fault");
    o.journal = w.maybe("journal").value_or("");
    w.finish();
    must(lab::run_recovery_lab(files, o, out));
}

void info(std::ostream& out, const replay::Timeline& t) {
    std::uint64_t bytes = 0;
    std::uint64_t dropped = 0;
    for (const auto& s : t.journal().segments()) {
        bytes += s.bytes;
        dropped += s.dropped_bytes;
    }
    out << "{\"inputs\":" << t.size() << ",\"bytes\":" << bytes << ",\"interrupted_tail_bytes\":" << dropped << ",\"checkpoints\":" << t.checkpoints().size() << ",\"partitions\":[";
    const auto& partitions = t.journal().config().partitions;
    for (std::size_t p = 0; p < partitions.size(); ++p) {
        out << (p == 0 ? "[" : ",[");
        for (std::size_t i = 0; i < partitions[p].instruments.size(); ++i) {
            const auto& symbol = partitions[p].instruments[i].symbol;
            const std::string_view padded(symbol.data(), symbol.size());
            out << (i == 0 ? "" : ",") << json_text(padded.substr(0, padded.find_last_not_of(' ') + 1));
        }
        out << ']';
    }
    out << "]}";
}

void seek(std::ostream& out, Words& w, replay::Timeline& t) {
    replay::SeekReport r;
    if (const auto position = w.maybe("position")) {
        const auto n = parse_u64(*position);
        if (!n || *n > t.size()) refuse("position must be a whole number up to " + std::to_string(t.size()));
        r = must(t.seek(*n));
    } else if (w.maybe("time")) {
        r = must(t.seek_time(w.number("time", std::nullopt)));
    } else {
        const auto name = w.text("session");
        wire::Session session{};
        if (name.size() > session.size()) refuse("a session name has at most 10 characters");
        std::ranges::copy(name, session.begin());
        r = must(t.seek_message(static_cast<std::size_t>(w.number("partition", 0, 255)), session, w.number("sequence", std::nullopt)));
    }
    w.finish();
    out << "{\"position\":" << t.position() << ",\"at_ns\":" << t.now_ns() << ",\"replayed\":" << r.replayed << ",\"from_checkpoint\":" << (r.restored ? "true" : "false") << '}';
}

void step(std::ostream& out, Words& w, replay::Timeline& t) {
    const auto count = w.number("count", 1, kMaxSteps);
    const auto until = w.maybe("until");
    if (until && *until != "change") refuse("until accepts only change");
    w.finish();
    for (std::uint64_t i = 0; i < count && must(t.step()); ++i) {
        bool changed = false;
        for (std::size_t p = 0; p < t.partitions(); ++p) changed |= !t.partition(p).transitions.empty();
        write_transitions(out, t);
        if (changed && until) break;
    }
    write_state(out, t, false);
}

void inputs(std::ostream& out, Words& w, replay::Timeline& t) {
    const auto from = w.number("from", std::nullopt);
    const auto count = w.number("count", 100, kMaxInputsListed);
    w.finish();
    out << "{\"total\":" << t.size() << ",\"items\":[";
    for (std::uint64_t i = from; i < t.size() && i - from < count; ++i) {
        const auto x = must(t.input(i));
        out << (i == from ? "" : ",") << "{\"ordinal\":" << i << ",\"at_ns\":" << x.at_ns << ",\"kind\":\"" << kind_name(x.kind) << "\",\"partition\":" << static_cast<int>(x.partition)
            << ",\"line\":" << static_cast<int>(x.line) << ",\"bytes\":" << x.bytes.size() << '}';
    }
    out << "]}";
}

}  // namespace

std::string Session::call(std::string_view command) {
    Answer answer;
    std::ostream out(&answer);
    out.exceptions(std::ios::badbit);  // lets the limit above reach the handlers below
    const auto problem = [](const char* code, const std::string& message) { return "{\"error\":{\"code\":" + json_text(code) + ",\"message\":" + json_text(message) + "}}"; };
    try {
        Words w(command);
        const auto opened = [&]() -> replay::Timeline& {
            if (!timeline_) throw Refused("nothing_open", "open a journal first");
            return *timeline_;
        };
        if (w.operation == "describe") w.finish(), describe(out, kernels_);
        else if (w.operation == "generate") generate(out, w);
        else if (w.operation == "kernel") kernel(out, w, kernels_);
        else if (w.operation == "lab") lab_run(out, w);
        else if (w.operation == "states") {
            const auto file = must(lab::load_trace(w.text("trace")));
            const bool every = w.number("every", 0, 1) == 1;
            w.finish();
            must(lab::write_states(out, file, every));
        } else if (w.operation == "open") {
            const auto dir = w.text("journal");
            w.finish();
            timeline_.reset();
            timeline_.emplace(must(replay::Timeline::open(dir)));
            info(out, *timeline_);
        } else if (w.operation == "close") {
            w.finish();
            timeline_.reset();
            out << "{}";
        } else if (w.operation == "info") w.finish(), info(out, opened());
        else if (w.operation == "seek") seek(out, w, opened());
        else if (w.operation == "step") step(out, w, opened());
        else if (w.operation == "inputs") inputs(out, w, opened());
        else if (w.operation == "state") {
            const bool books = w.number("books", 0, 1) == 1;
            w.finish();
            write_state(out, opened(), books);
        } else if (w.operation == "digest") {
            w.finish();
            const auto bytes = opened().state();
            out << "{\"position\":" << opened().position() << ",\"bytes\":" << bytes.size() << ",\"crc32\":" << crc32(bytes.data(), bytes.size()) << '}';
        } else refuse("unknown operation " + std::string(w.operation));
    } catch (const Refused& e) {
        return problem(e.code, e.what());
    } catch (const std::bad_alloc&) {
        return problem("insufficient_memory", "this needs more memory than is available here");
    } catch (const std::exception& e) {
        return problem("internal", e.what());
    }
    return std::move(answer.text);
}

}  // namespace bf::portable
