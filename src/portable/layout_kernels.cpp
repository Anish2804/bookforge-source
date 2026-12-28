// Compiled once per id policy (BF_IDS): 6 price, 3 queue and 2 record policies each.
#include "bookforge/book/layout/book.hpp"
#include "kernel_run.hpp"

#define BF_JOIN2(a, b) a##b
#define BF_JOIN(a, b) BF_JOIN2(a, b)
#define BF_TEXT2(a) #a
#define BF_TEXT(a) BF_TEXT2(a)
#define BF_KERNEL(P, Q, R) entry<layout::Book<layout::BF_IDS, layout::P, layout::Q, layout::R>>("cand_" BF_TEXT(BF_IDS) "_" #P "_" #Q "_" #R),
#define BF_RECORDS(P, Q) BF_KERNEL(P, Q, JoinedRecords) BF_KERNEL(P, Q, SplitRecords)
#define BF_QUEUES(P) BF_RECORDS(P, LinkedQueue) BF_RECORDS(P, ChunkedQueue) BF_RECORDS(P, TotalsOnly)

namespace bf::portable {
namespace {
template <class B>
Kernel entry(const char* name) {
    return {name, run_kernel<B>, B::component_bytes, observe_kernel<B>};
}
}  // namespace

std::vector<Kernel> BF_JOIN(kernels_, BF_IDS)() {
    return {BF_QUEUES(DenseScan) BF_QUEUES(BitmapScan) BF_QUEUES(BitmapTree) BF_QUEUES(SortedPrices) BF_QUEUES(CentredScan) BF_QUEUES(CentredTree)};
}
}  // namespace bf::portable
