// Journals, checkpoints and the index as an attacker or a failing disk would leave them. Anything that
// opens must read, step and seek without harm, and a seek must end where a full replay ends.
#include "fuzz.hpp"

#include "bookforge/replay/timeline.hpp"
using namespace bf;
namespace fs = std::filesystem;

// Layout from src/replay/journal.cpp: repairs header and record checksums where the lengths allow it.
static void repair(fuzz::Buffer& b) {
    if (b.size() < 29) return;
    const auto config = wire::load<4>(b, 21);
    if (config > b.size() - 29) return;
    std::size_t at = 25 + static_cast<std::size_t>(config);
    const std::span<std::byte> all(b);
    fuzz::seal(all.first(at), all.subspan(at).first<4>());
    at += 4;
    while (b.size() - at >= 40) {
        const auto size = wire::load<4>(b, at + 4);
        if (size > b.size() - at - 40) return;
        const auto body = 32 + static_cast<std::size_t>(size);
        fuzz::seal(all.subspan(at + 4, body), all.subspan(at + 4 + body).first<4>());
        at += body + 8;
    }
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    // flags[1] length of each part[3 x 2], then segment 0, segment 1, checkpoint
    if (size < 7) return 0;
    const auto all = fuzz::bytes(data, size);
    const auto flags = data[0];
    auto rest = all.subspan(7);
    const auto part = [&](std::size_t i) {
        const auto n = std::min<std::size_t>(static_cast<std::size_t>(wire::load<2>(all, 1 + 2 * i)), rest.size());
        fuzz::Buffer b(rest.begin(), rest.begin() + static_cast<std::ptrdiff_t>(n));
        rest = rest.subspan(n);
        return b;
    };
    const auto dir = fuzz::scratch() / "journal";
    fs::remove_all(dir);
    fs::create_directory(dir);
    auto first = part(0), second = part(1), checkpoint = part(2);
    if ((flags & 1U) == 0) repair(first), repair(second);
    fuzz::put_file(dir / "segment-00000000.bfj", first);
    if (!second.empty()) fuzz::put_file(dir / "segment-00000001.bfj", second);
    if (checkpoint.size() > 24) {
        if ((flags & 2U) == 0) fuzz::seal(std::span(checkpoint).first(checkpoint.size() - 4), std::span(checkpoint).last<4>());
        std::string name = std::to_string(wire::load<8>(checkpoint, 16));
        name.insert(0, name.size() < 12 ? 12 - name.size() : 0, '0');
        fuzz::put_file(dir / ("checkpoint-" + name + ".bfc"), checkpoint);
    }
    constexpr std::uint64_t kMemory = 64U << 20U;  // keeps one input from costing seconds of page clearing
    auto t = replay::Timeline::open(dir, kMemory);
    if (!t) return 0;
    while (true) {
        const auto r = t->step();
        if (!r || !*r) break;
    }
    const auto reached = t->position();
    const auto expected = t->state();
    if ((flags & 4U) == 0) fs::remove_all(dir / "index.bfi");
    // A sealed checkpoint can hold a false but well-formed state, so equality is asked only of our own.
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.path().extension() == ".bfc") {
            (void)t->seek(reached / 2);
            (void)t->seek(reached);
            fs::remove(entry.path());
        }
    auto again = replay::Timeline::open(dir, kMemory);
    PROPERTY(again.has_value());
    if (reached == again->size()) {
        PROPERTY(again->write_checkpoints(3).has_value());
        PROPERTY(again->seek(reached / 2).has_value() && again->seek(reached).has_value());
        PROPERTY(again->state() == expected);
    }
    return 0;
}
