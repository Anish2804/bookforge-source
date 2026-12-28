// bf_gen: writes a deterministic synthetic workload.
//   bf_gen --out FILE --seed N --events N key=value...      (keys: bf::lab::WorkloadParams)
#include <iostream>

#include "bookforge/domain/decimal.hpp"
#include "bookforge/lab/generator.hpp"

int main(int argc, char** argv) {
    const auto die = [](const std::string& m) {
        std::cerr << "bf_gen: " << m << '\n';
        return 2;
    };
    bf::lab::WorkloadParams params;
    std::string out;
    std::uint64_t seed = 0, events = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--out" && i + 1 < argc) out = argv[++i];
        else if ((arg == "--seed" || arg == "--events") && i + 1 < argc) {
            const auto n = bf::parse_u64(argv[++i]);
            if (!n) return die("invalid " + arg);
            (arg == "--seed" ? seed : events) = *n;
        } else if (const auto r = params.set(arg); !r) return die(r.error().detail);
    }
    if (out.empty()) return die("--out is required");
    const auto w = bf::lab::generate(params, seed, events);
    if (!w) return die(w.error().detail);
    if (const auto r = bf::write_event_file(out, w->file); !r) return die(r.error().detail);
    const auto state = bf::to_json(w->final_book);
    std::cout << "{\"events\":" << w->file.events.size() << ",\"prefill\":" << w->file.prefill << ",\"live_orders\":" << w->live_orders
              << ",\"id_hi\":\"" << w->file.config.id_hi.v << "\",\"final_state_crc32\":" << bf::crc32(state.data(), state.size()) << ",\"mix\":{";
    const char* sep = "";
    for (const auto& [name, n] : w->counts) {
        std::cout << sep << '"' << name << "\":" << n;
        sep = ",";
    }
    std::cout << "}}\n";
    return std::cout.flush() ? 0 : 2;
}
