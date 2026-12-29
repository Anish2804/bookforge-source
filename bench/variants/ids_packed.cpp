#include "bookforge/book/layout/packed_ids.hpp"
#include "bookforge/book/layout/book.hpp"
#include "kernel.hpp"
using namespace bf::layout;
int main(int argc, char** argv) { return bf::bench::main<Book<PackedIds, BitmapScan, LinkedQueue, SplitRecords>>(argc, argv); }
