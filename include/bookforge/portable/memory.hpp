// What one update does to the storage of a layout. Changes are observed by comparing the arena
// before and after. Lookups are inferred from the lookup algorithm; no hardware counter is read,
// so nothing here says whether an access hit a cache.
#pragma once
#include <iosfwd>
#include <span>
#include <string>
#include <vector>

#include "bookforge/book/contract.hpp"

namespace bf::portable {

struct MemoryUpdate {
    struct Region {
        std::string name;
        std::string fields;  // "field:bytes ..." of one element
        std::uint64_t offset = 0;
        std::uint64_t element = 0;
        std::uint64_t count = 0;
    };
    struct Touch {
        std::string role;  // field name of a change, purpose of a lookup
        std::size_t region = 0;
        std::uint64_t index = 0;
        std::uint64_t offset = 0;  // from the start of the arena
        std::uint64_t bytes = 0;
        std::uint64_t before = 0, after = 0;  // changes only
    };
    Outcome outcome;
    std::uint64_t arena_bytes = 0;
    std::uint64_t changed_fields = 0;  // all of them, also those beyond the listed ones
    std::uint64_t changed_lines = 0;   // distinct 64-byte lines with a changed byte
    std::vector<Region> regions;
    std::vector<Touch> lookups;
    std::vector<Touch> changes;
};

class MemoryObserver {
public:
    explicit MemoryObserver(std::span<const std::byte> arena);
    void region(const char* name, const void* first, std::size_t element, std::uint64_t count, const char* fields);
    void lookup(const char* role, const void* element);
    // Call after the update.
    [[nodiscard]] MemoryUpdate finish(Outcome outcome);

private:
    [[nodiscard]] MemoryUpdate::Touch locate(std::uint64_t offset) const;
    std::span<const std::byte> arena_;
    std::vector<std::byte> before_;
    MemoryUpdate update_;
};

void write_memory(std::ostream& out, const MemoryUpdate& u);

}  // namespace bf::portable
