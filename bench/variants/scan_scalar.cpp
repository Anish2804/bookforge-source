#include "avx2_bits.hpp"
#include "bookforge/book/layout/book.hpp"
#include "kernel.hpp"
using namespace bf::layout;
int main(int argc, char** argv) { return bf::bench::main<Book<DirectIds, LadderPrices<FlatBits>, LinkedQueue, SplitRecords>>(argc, argv); }
