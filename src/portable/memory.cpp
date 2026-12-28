#include "bookforge/portable/memory.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <ostream>
#include <stdexcept>
#include <string_view>

namespace bf::portable {
namespace {

constexpr std::uint64_t kLine = 64;
constexpr std::size_t kMaxListed = 200;                  // a sorted index can shift thousands of keys
constexpr std::size_t kMaxArena = std::size_t{128} << 20U;  // two copies are held

struct Field {
    std::string_view name;
    std::uint64_t at = 0;
    std::uint64_t bytes = 0;
};
// "name:bytes name:bytes"; a name may contain spaces.
std::vector<Field> parse_fields(std::string_view text) {
    std::vector<Field> out;
    std::uint64_t at = 0;
    while (!text.empty()) {
        const auto colon = text.find(':');
        const auto end = std::min(text.find(' ', colon), text.size());
        std::uint64_t bytes = 0;
        for (const char c : text.substr(colon + 1, end - colon - 1)) bytes = bytes * 10 + static_cast<std::uint64_t>(c - '0');
        out.push_back({text.substr(0, colon), at, bytes});
        at += bytes;
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}
std::uint64_t value(const std::byte* p, std::uint64_t bytes) {
    std::uint64_t v = 0;
    std::memcpy(&v, p, static_cast<std::size_t>(std::min<std::uint64_t>(bytes, 8)));
    return v;
}
void write_touches(std::ostream& out, const std::vector<MemoryUpdate::Touch>& touches, bool values) {
    for (std::size_t i = 0; i < touches.size(); ++i) {
        const auto& t = touches[i];
        out << (i == 0 ? "" : ",") << "{\"role\":\"" << t.role << "\",\"region\":" << t.region << ",\"index\":" << t.index << ",\"offset\":" << t.offset << ",\"bytes\":" << t.bytes;
        // Strings, because an order id or an occupancy word can exceed 2^53.
        if (values) out << ",\"before\":\"" << t.before << "\",\"after\":\"" << t.after << '"';
        out << '}';
    }
}

}  // namespace

MemoryObserver::MemoryObserver(std::span<const std::byte> arena) : arena_(arena) {
    if (arena.size() > kMaxArena) throw std::bad_alloc();
    before_.assign(arena.begin(), arena.end());
    update_.arena_bytes = arena.size();
}

void MemoryObserver::region(const char* name, const void* first, std::size_t element, std::uint64_t count, const char* fields) {
    const auto offset = static_cast<std::uint64_t>(static_cast<const std::byte*>(first) - arena_.data());
    const auto parsed = parse_fields(fields);
    if (parsed.empty() || parsed.back().at + parsed.back().bytes != element || offset + element * count > arena_.size()) throw std::logic_error(std::string("the description of ") + name + " does not fit its storage");
    update_.regions.push_back({name, fields, offset, element, count});
}

MemoryUpdate::Touch MemoryObserver::locate(std::uint64_t offset) const {
    for (std::size_t i = 0; i < update_.regions.size(); ++i) {
        const auto& r = update_.regions[i];
        if (offset >= r.offset && offset < r.offset + r.element * r.count) return {{}, i, (offset - r.offset) / r.element, offset, r.element, 0, 0};
    }
    throw std::logic_error("an address lies outside every described array");
}

void MemoryObserver::lookup(const char* role, const void* element) {
    auto t = locate(static_cast<std::uint64_t>(static_cast<const std::byte*>(element) - arena_.data()));
    t.role = role;
    update_.lookups.push_back(std::move(t));
}

MemoryUpdate MemoryObserver::finish(Outcome outcome) {
    update_.outcome = outcome;
    const auto differing = [&](std::uint64_t at, std::uint64_t bytes) {
        std::uint64_t n = 0;
        for (std::uint64_t i = at; i < at + bytes; ++i) n += arena_[static_cast<std::size_t>(i)] != before_[static_cast<std::size_t>(i)];
        return n;
    };
    std::uint64_t unexplained = 0;  // changed bytes not yet attributed to a described array
    for (std::size_t line = 0; line < arena_.size(); line += kLine) {
        const std::size_t bytes = std::min<std::size_t>(kLine, arena_.size() - line);
        if (std::memcmp(arena_.data() + line, before_.data() + line, bytes) == 0) continue;
        ++update_.changed_lines;
        unexplained += differing(line, bytes);
    }
    for (std::size_t i = 0; i < update_.regions.size(); ++i) {
        const auto& r = update_.regions[i];
        const auto fields = parse_fields(r.fields);
        for (std::uint64_t k = 0; k < r.count; ++k) {
            const std::uint64_t at = r.offset + k * r.element;
            const auto* now = arena_.data() + at;
            const auto* then = before_.data() + at;
            if (std::memcmp(now, then, static_cast<std::size_t>(r.element)) == 0) continue;
            for (const auto& f : fields) {
                if (std::memcmp(now + f.at, then + f.at, static_cast<std::size_t>(f.bytes)) == 0) continue;
                ++update_.changed_fields;
                unexplained -= differing(at + f.at, f.bytes);
                if (update_.changes.size() < kMaxListed) update_.changes.push_back({std::string(f.name), i, k, at + f.at, f.bytes, value(then + f.at, f.bytes), value(now + f.at, f.bytes)});
            }
        }
    }
    if (unexplained != 0) throw std::logic_error("the update changed bytes outside every described array");
    return std::move(update_);
}

void write_memory(std::ostream& out, const MemoryUpdate& u) {
    out << "{\"outcome\":\"" << kOutcomeNames[static_cast<std::size_t>(u.outcome.code)] << "\",\"changed\":" << static_cast<int>(u.outcome.changed) << ",\"arena_bytes\":" << u.arena_bytes
        << ",\"changed_fields\":" << u.changed_fields << ",\"changed_lines\":" << u.changed_lines << ",\"regions\":[";
    for (std::size_t i = 0; i < u.regions.size(); ++i) {
        const auto& r = u.regions[i];
        out << (i == 0 ? "" : ",") << "{\"name\":\"" << r.name << "\",\"fields\":\"" << r.fields << "\",\"offset\":" << r.offset << ",\"element\":" << r.element << ",\"count\":" << r.count << '}';
    }
    out << "],\"lookups\":[";
    write_touches(out, u.lookups, false);
    out << "],\"changes\":[";
    write_touches(out, u.changes, true);
    out << "]}";
}

}  // namespace bf::portable
