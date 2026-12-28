#pragma once
#include <array>
#include <chrono>
#include <optional>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/portable/kernels.hpp"

namespace bf::portable {

template <class B>
constexpr bool keeps_orders() {
    if constexpr (requires { B::kOrdered; }) return B::kOrdered;
    else return true;
}

template <class B>
KernelRun run_kernel(const EventFile& f, std::uint32_t repetitions) {
    KernelRun out;
    ReferenceBook reference(f.config);
    std::optional<B> book;
    book.emplace(f.config);
    constexpr std::size_t kCheckpoint = 1024;
    for (std::size_t i = 0; i < f.events.size(); ++i) {
        const Event& e = f.events[i];
        const Outcome got = book->apply(e);
        if (got != reference.apply(e) || book->top(Side::Bid) != reference.top(Side::Bid) || book->top(Side::Ask) != reference.top(Side::Ask)) {
            out.diverged = "event " + std::to_string(i);
            return out;
        }
        const std::array<std::uint8_t, 2> outcome{static_cast<std::uint8_t>(got.code), got.changed};
        out.outcomes_crc = crc32(outcome.data(), outcome.size(), out.outcomes_crc);
        if ((i + 1) % kCheckpoint != 0 && i + 1 != f.events.size()) continue;
        auto expected = reference.export_canonical();
        if constexpr (!keeps_orders<B>()) expected = without_orders(std::move(expected));
        if (book->export_canonical() != expected || !book->validate().empty()) {
            out.diverged = "state after event " + std::to_string(i);
            return out;
        }
    }
    const std::string state = to_json(book->export_canonical());
    out.final_crc = crc32(state.data(), state.size());

    using Clock = std::chrono::steady_clock;
    const auto measured = std::span(f.events).subspan(static_cast<std::size_t>(f.prefill));
    std::uint64_t sink = 0;
    for (std::uint32_t r = 0; r < repetitions; ++r) {
        book.emplace(f.config);
        for (const Event& e : std::span(f.events).first(static_cast<std::size_t>(f.prefill))) book->apply(e);
        const auto start = Clock::now();
        for (const Event& e : measured) {
            const Outcome o = book->apply(e);
            sink = sink * 31 + (static_cast<std::uint64_t>(o.code) << 8U | o.changed);
        }
        const auto stop = Clock::now();
        *const_cast<volatile std::uint64_t*>(&sink) = sink;  // keeps the pass from being removed
        out.pass_ns.push_back(std::chrono::duration<double, std::nano>(stop - start).count());
    }
    return out;
}

// Applies the events before `at` and then observes the one there.
template <class B>
MemoryUpdate observe_kernel(const EventFile& f, std::size_t at) {
    B book(f.config);
    for (std::size_t i = 0; i < at; ++i) book.apply(f.events[i]);
    const auto arena = book.arena().bytes();
    MemoryObserver observer(arena);
    book.regions([&](const char* name, const auto* first, std::uint64_t count, const char* fields) { observer.region(name, first, sizeof *first, count, fields); });
    book.lookups(f.events[at], [&](const char* role, const auto* element) { observer.lookup(role, element); });
    const Outcome outcome = book.apply(f.events[at]);
    return observer.finish(outcome);
}

}  // namespace bf::portable
