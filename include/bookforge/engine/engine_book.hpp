// The book the engine runs on: layout L167, which the frozen selection (evidence/P07) chose for the
// balanced workload under both objectives. Prefetching is not part of it: the engine applies each
// message as it is decoded and has no look-ahead.
#pragma once
#include "bookforge/book/layout/book.hpp"
#include "bookforge/book/layout/packed_ids.hpp"

namespace bf::engine {

class EngineBook : public layout::Book<layout::PackedIds, layout::BitmapScan, layout::LinkedQueue, layout::SplitRecords> {
public:
    // Address space one book maps: rounded up to huge pages, plus one to align them.
    static std::uint64_t reserved_bytes(const BookConfig& c) noexcept { return required_bytes(c) + (std::uint64_t{4} << 20U); }
    explicit EngineBook(const BookConfig& c) : Book(c, PagePolicy::Huge) {}
};

}  // namespace bf::engine
