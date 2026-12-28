// B1: sorted contiguous price baseline with an open-addressed id table and intrusive FIFO.
#include "../kernel.hpp"
#include "bookforge/book/layout/book.hpp"
using namespace bf::layout;
int main(int argc, char** argv) { return bf::bench::main<Book<OpenIds, SortedPrices, LinkedQueue, JoinedRecords>>(argc, argv); }
