# 9. The browser runs the native sources, and equality is tested on bytes

Status: accepted

## Decision

1. The browser build compiles the same sources. A JavaScript port would be a second implementation to verify.
2. Both builds sit behind one text interpreter. Any behaviour can then be compared by sending the same line twice, without a binding per function.
3. Sizes in the layouts are 64-bit on every platform. With `size_t`, a size that overflows 32 bits would have wrapped into a small, wrong allocation.
4. Recordings travel in a container of our own. It is read in one pass, needs no library, and can be checked completely before use.
5. Layouts that depend on huge pages or prefetching are marked unsupported. They would run and give correct answers, but under a name that promises something the browser did not do.

## Found by the comparison

The workload generator drew random numbers inside a function's argument list. C++ leaves that order open; GCC and Clang choose differently, so one seed named two different traces. The draws are now separate statements in the order GCC used, and existing datasets keep their bytes.

## Rejected

- **Threads in WebAssembly.** They require cross-origin isolation headers that common static hosts do not send. The worker already keeps the page responsive.
- **One export per C++ function.** Each would need its own marshalling and its own parity test.
- **Reporting storage per kernel from the browser.** The value is rounded to the page size, 64 KiB there and 4 KiB natively. The registry holds the native figures.
