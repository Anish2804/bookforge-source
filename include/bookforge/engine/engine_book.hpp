// The book the engine runs on: layout L167, which the frozen selection (evidence/P07) chose for the
// balanced workload under both objectives. Prefetching is not part of it: the engine applies each
// message as it is decoded and has no look-ahead.
#pragma once
#include "bookforge/book/layout/book.hpp"

namespace bf::engine {

class EngineBook : public layout::Book<layout::DirectIds, layout::BitmapScan, layout::LinkedQueue, layout::SplitRecords> {
public:
    explicit EngineBook(const BookConfig& c) : Book(c, PagePolicy::Huge) {}
};

}  // namespace bf::engine
