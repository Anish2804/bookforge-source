# 15. Root for perf alone, and a live view the engine never waits for

Date: 2026-12-29. Status: accepted.

## Counters

The kernel refuses hardware counters to ordinary users on this machine. Lowering `perf_event_paranoid` would open them to every program, so it stays.

`tools/bf bench counters` asks sudo for `/usr/bin/perf` only. `perf` starts the measured program through `setpriv` as the user again, without a way to gain privileges. The program tells `perf` through two named pipes when the mutations begin and end, so building the book and checking it are not counted.

The counted loop is the one of `bench/kernel.hpp`, in a program of its own. Changing the kernel would have changed all binaries the search was judged with.

`tools/bf bench engine-counters` does the same for the complete engine, in a mode of the released `bf_enginebench`: the same calls as the closed loop, without a clock per message. The audit accepts counts only from the program that exists now, so a change to the engine asks for a new run by the owner.

The [result](../../evidence/P11/book-counters/summary.md) compares complete designs. The layouts of the search run with the huge pages and prefetching they were frozen with, B2 with neither, so a difference belongs to the design as a whole.

Rejected: a lower setting, even for a short time; running the benchmark as root; a privileged container, which goes around the setting; sampling with a timer, which gives no cycles.

## Live view

The observer's thread sends the newest sampled view to a Unix datagram socket of the local service. Datagrams on a non-blocking socket fit the observer's rule: when the receiver is slow, stopped or absent, the view is refused and counted, and the engine goes on.

Rejected: a pipe or stream, where a stalled reader leaves half a message; shared memory, which needs a versioned layout and restart rules for a view that changes 20 times a second; a network port, which other users could reach.
