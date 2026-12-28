#include "bookforge/book/hand_ladder.hpp"
#include "kernel_run.hpp"

namespace bf::portable {
std::vector<Kernel> kernels_DirectIds();
std::vector<Kernel> kernels_OpenIds();
std::vector<Kernel> kernels_PagedIds();

std::vector<Kernel> kernels() {
    std::vector<Kernel> all{{"B0", run_kernel<ReferenceBook>}, {"B2", run_kernel<HandLadder>}};
    for (auto* family : {kernels_DirectIds, kernels_OpenIds, kernels_PagedIds})
        for (const Kernel& k : family()) all.push_back(k);
    return all;
}
}  // namespace bf::portable
