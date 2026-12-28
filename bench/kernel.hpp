// Measurement driver shared by every baseline and candidate, so all of them run identical work.
//
//   describe TRACE                         sizes for the trace's declared profile
//   verify   TRACE [--checkpoint N]        differential check against the reference book
//   run      TRACE --mode throughput|latency|openloop [options]
//   screen   TRACE --configs PAGES:PREFETCH,... --reps R --ns-per-tick X
//            short comparable passes over run-time variants of one binary, in the order given
//
// Timed region: Book::apply() on decoded, in-memory events after the opening state is built.
// Parsing, construction, prefill, validation and reporting are outside it. Every timed run checks
// its final state against the reference before it reports a number.
#pragma once
#include <sched.h>
#include <sys/resource.h>

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <new>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/platform/arena.hpp"
#include "bookforge/platform/histogram.hpp"
#include "bookforge/platform/tsc.hpp"

inline std::uint64_t bf_allocations = 0;  // counts every operator new in this single-threaded process

// Replacement allocation functions must be non-inline: this header belongs to exactly one TU.
void* operator new(std::size_t n) {
    ++bf_allocations;
    if (void* p = std::malloc(n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace bf::bench {

enum class Prefetch { None, Next, Window };

struct Options {
    std::string mode = "throughput";
    std::uint64_t reps = 1;
    std::uint64_t cpu = ~std::uint64_t{0};
    std::uint64_t checkpoint = 4096;
    std::uint64_t rate = 0;   // open loop: offered events per second
    std::uint64_t limit = 0;  // 0 = every measured event
    PagePolicy pages = PagePolicy::Ordinary;
    Prefetch prefetch = Prefetch::None;
    std::string histogram;
    std::string configs;
    double ns_per_tick = 0;  // screening reuses one calibration per campaign
};

inline CanonicalBook strip_orders(CanonicalBook b) {
    for (auto* side : {&b.bids, &b.asks})
        for (auto& level : *side) level.orders.clear();
    return b;
}
template <class B>
constexpr bool ordered() {
    if constexpr (requires { B::kOrdered; }) return B::kOrdered;
    else return true;
}
template <class B>
B make_book(const BookConfig& c, PagePolicy pages) {
    if constexpr (std::is_constructible_v<B, const BookConfig&, PagePolicy>) return B(c, pages);
    else return B(c);
}

// Hints use only events already decoded into the current in-memory batch.
template <Prefetch P, class B>
inline void hint(const B& book, const Event* events, std::size_t i, std::size_t n) noexcept {
    if constexpr (requires { book.prefetch_id(events[0]); }) {
        if constexpr (P == Prefetch::Next) {
            if (i + 1 < n) book.prefetch_id(events[i + 1]);
        } else if constexpr (P == Prefetch::Window) {
            if (i + 8 < n) book.prefetch_id(events[i + 8]);
            if (i + 4 < n) book.prefetch_order(events[i + 4]);
        }
    }
}

struct Sample {
    std::uint64_t ticks = 0;  // whole measured pass
    std::uint64_t allocations = 0;
    long faults = 0, switches = 0;
    std::uint64_t stalls = 0, stalled_ticks = 0, longest_stall = 0;  // open loop only
    std::uint64_t sink = 0;
};

template <Prefetch P, class B>
Sample timed_pass(B& book, const Event* events, std::size_t n, const Options& o, double ns_per_tick, Histogram& hist) {
    Sample s;
    rusage before{}, after{};
    const std::uint64_t allocations = bf_allocations;
    getrusage(RUSAGE_SELF, &before);
    std::uint64_t sink = 0;
    const auto consume = [&sink](Outcome out) { sink = sink * 31 + (static_cast<std::uint64_t>(out.code) << 8U | out.changed); };
    const std::uint64_t start = tsc_begin();
    if (o.mode == "throughput") {
        for (std::size_t i = 0; i < n; ++i) {
            hint<P>(book, events, i, n);
            consume(book.apply(events[i]));
        }
    } else if (o.mode == "latency") {
        for (std::size_t i = 0; i < n; ++i) {
            // Hints are work this design needs, so their cost belongs inside the measured interval.
            const std::uint64_t t = tsc_begin();
            hint<P>(book, events, i, n);
            const Outcome out = book.apply(events[i]);
            hist.record(tsc_end() - t);
            consume(out);
        }
    } else {
        // Arrivals follow the trace's own gaps scaled to the offered rate, independent of
        // completions. Latency runs from intended arrival, so queueing delay is never omitted.
        const double span_ns = static_cast<double>(events[n - 1].exchange_ns.v - events[0].exchange_ns.v);
        const double scale = static_cast<double>(n - 1) / static_cast<double>(o.rate) * 1e9 / span_ns / ns_per_tick;
        const std::uint64_t first = events[0].exchange_ns.v;
        // The loop reads the clock continuously, so a jump between reads is time this thread did not
        // run (interrupt, preemption, SMI). It is reported beside the latency, never removed from it.
        const auto threshold = static_cast<std::uint64_t>(5'000 / ns_per_tick);
        std::uint64_t last = start;
        const auto observe = [&](std::uint64_t now) {
            if (now - last > threshold) {
                ++s.stalls;
                s.stalled_ticks += now - last;
                s.longest_stall = std::max(s.longest_stall, now - last);
            }
            last = now;
        };
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint64_t due = start + static_cast<std::uint64_t>(static_cast<double>(events[i].exchange_ns.v - first) * scale);
            for (std::uint64_t now = __rdtsc();; now = __rdtsc()) {
                observe(now);
                if (now >= due) break;
                _mm_pause();
            }
            consume(book.apply(events[i]));
            const std::uint64_t done = tsc_end();
            observe(done);
            hist.record(done - due);
        }
    }
    s.ticks = tsc_end() - start;
    getrusage(RUSAGE_SELF, &after);
    s.allocations = bf_allocations - allocations;
    s.faults = after.ru_minflt + after.ru_majflt - before.ru_minflt - before.ru_majflt;
    s.switches = after.ru_nvcsw + after.ru_nivcsw - before.ru_nvcsw - before.ru_nivcsw;
    s.sink = sink;
    return s;
}

template <class B>
int describe(const EventFile& f) {
    std::size_t bytes = 0;
    if constexpr (requires { B::required_bytes(f.config); }) bytes = B::required_bytes(f.config);
    std::printf("{\"required_bytes\":%zu,\"sizeof_book\":%zu,\"ordered\":%s,\"max_orders\":%u,\"price_span\":%u,\"id_span\":\"%llu\"}\n", bytes, sizeof(B),
                ordered<B>() ? "true" : "false", f.config.max_orders, f.config.price_span(),
                static_cast<unsigned long long>(f.config.id_hi.v - f.config.id_lo.v + 1));
    return 0;
}

template <class B>
int verify(const EventFile& f, const Options& o) {
    ReferenceBook ref(f.config);
    B book = make_book<B>(f.config, o.pages);
    const auto diverged = [&](std::size_t i, const char* what) {
        std::printf("{\"verdict\":\"DIVERGED\",\"ordinal\":%zu,\"what\":\"%s\"}\n", i, what);
        return 1;
    };
    std::size_t full = 0;
    for (std::size_t i = 0; i < f.events.size(); ++i) {
        const Event& e = f.events[i];
        if (book.apply(e) != ref.apply(e)) return diverged(i, "outcome");
        if (book.top(Side::Bid) != ref.top(Side::Bid) || book.top(Side::Ask) != ref.top(Side::Ask)) return diverged(i, "top");
        if (e.price.v != 0 && book.quantity_at(e.side, e.price) != ref.quantity_at(e.side, e.price)) return diverged(i, "quantity_at");
        // The opening state is add-only, so a wrong add persists: comparing at each doubling finds it.
        const bool on_grid = (i + 1) % o.checkpoint == 0;
        const bool due = i < f.prefill ? on_grid && std::has_single_bit((i + 1) / o.checkpoint) : on_grid;
        if (!due && i + 1 != f.prefill && i + 1 != f.events.size()) continue;
        ++full;
        auto expected = ref.export_canonical();
        if constexpr (!ordered<B>()) expected = strip_orders(std::move(expected));
        const auto actual = book.export_canonical();
        if (actual != expected) return diverged(i, "canonical state");
        if (const auto problem = book.validate(); !problem.empty()) return diverged(i, problem.c_str());
        // The checker is only worth trusting if a wrong state would be caught.
        if (!expected.bids.empty()) {
            ++expected.bids.front().quantity.v;
            if (actual == expected) return diverged(i, "comparison is blind");
        }
    }
    std::printf("{\"verdict\":\"MATCH\",\"events\":%zu,\"full_state_comparisons\":%zu}\n", f.events.size(), full);
    return 0;
}

template <class B>
Sample dispatch(B& book, const Event* events, std::size_t n, const Options& o, double scale, Histogram& hist);

template <class B>
int run(const EventFile& f, const Options& o) {
    const TscCalibration cal = calibrate_tsc();
    if (!cal.usable) {
        std::fputs("bench: no usable invariant TSC\n", stderr);
        return 3;
    }
    const Event* events = f.events.data() + f.prefill;
    std::size_t n = f.events.size() - f.prefill;
    if (o.limit != 0) n = std::min<std::size_t>(n, o.limit);
    if (n < 2 || (o.mode == "openloop" && o.rate == 0)) return 2;

    ReferenceBook ref(f.config);
    for (std::size_t i = 0; i < f.prefill + n; ++i) ref.apply(f.events[i]);
    CanonicalBook expected = ref.export_canonical();
    if constexpr (!ordered<B>()) expected = strip_orders(std::move(expected));

    Histogram hist;
    std::printf("{\"mode\":\"%s\",\"events\":%zu,\"prefill\":%llu,\"ns_per_tick\":%.9f,\"calibration_spread_ppm\":%.2f,"
                "\"empty_bracket_ticks\":{\"p50\":%llu,\"p99\":%llu,\"max\":%llu},\"reps\":[",
                o.mode.c_str(), n, static_cast<unsigned long long>(f.prefill), cal.ns_per_tick, cal.spread_ppm,
                static_cast<unsigned long long>(cal.empty_p50), static_cast<unsigned long long>(cal.empty_p99),
                static_cast<unsigned long long>(cal.empty_max));
    std::size_t bytes = 0, huge = 0;
    std::uint64_t recentres = 0;
    for (std::uint64_t r = 0; r < o.reps; ++r) {
        B book = make_book<B>(f.config, o.pages);
        for (std::size_t i = 0; i < f.prefill; ++i) book.apply(f.events[i]);
        Sample s;
        s = dispatch(book, events, n, o, cal.ns_per_tick, hist);
        if (book.export_canonical() != expected) {
            std::fputs("bench: final state differs from the reference; timing discarded\n", stderr);
            return 1;
        }
        bytes = book.bytes_used();
        if constexpr (requires { book.arena(); }) huge = book.arena().huge_backed_bytes();
        if constexpr (requires { book.recentres(); }) recentres = book.recentres();
        std::printf("%s{\"ns\":%.0f,\"allocations\":%llu,\"page_faults\":%ld,\"context_switches\":%ld,\"stalls\":%llu,\"stalled_ns\":%.0f,\"longest_stall_ns\":%.0f,\"sink\":\"%llu\"}", r == 0 ? "" : ",",
                    static_cast<double>(s.ticks) * cal.ns_per_tick, static_cast<unsigned long long>(s.allocations), s.faults, s.switches,
                    static_cast<unsigned long long>(s.stalls), static_cast<double>(s.stalled_ticks) * cal.ns_per_tick,
                    static_cast<double>(s.longest_stall) * cal.ns_per_tick,
                    static_cast<unsigned long long>(s.sink));
    }
    std::printf("],\"book_bytes\":%zu,\"huge_backed_bytes\":%zu,\"recentres\":%llu", bytes, huge, static_cast<unsigned long long>(recentres));
    if (hist.count() != 0) {
        std::printf(",\"samples\":%llu,\"quantiles_ticks\":{", static_cast<unsigned long long>(hist.count()));
        const char* sep = "";
        for (const auto& [name, q] : {std::pair{"p50", 50'000U}, {"p95", 95'000U}, {"p99", 99'000U}, {"p99.9", 99'900U}, {"p99.99", 99'990U}}) {
            std::printf("%s\"%s\":%llu", sep, name, static_cast<unsigned long long>(hist.quantile(q)));
            sep = ",";
        }
        std::printf(",\"max\":%llu}", static_cast<unsigned long long>(hist.max()));
        if (!o.histogram.empty()) {
            std::ofstream out(o.histogram);
            hist.write_csv(out);
            if (!out.flush()) return 2;
        }
    }
    std::puts("}");
    return 0;
}

template <class B>
Sample dispatch(B& book, const Event* events, std::size_t n, const Options& o, double scale, Histogram& hist) {
    switch (o.prefetch) {
        case Prefetch::None: return timed_pass<Prefetch::None>(book, events, n, o, scale, hist);
        case Prefetch::Next: return timed_pass<Prefetch::Next>(book, events, n, o, scale, hist);
        case Prefetch::Window: return timed_pass<Prefetch::Window>(book, events, n, o, scale, hist);
    }
    std::abort();
}

inline bool parse_variant(const std::string& pages, const std::string& prefetch, Options& o) {
    if ((pages != "ordinary" && pages != "huge") || (prefetch != "none" && prefetch != "next" && prefetch != "window")) return false;
    o.pages = pages == "huge" ? PagePolicy::Huge : PagePolicy::Ordinary;
    o.prefetch = prefetch == "none" ? Prefetch::None : prefetch == "next" ? Prefetch::Next : Prefetch::Window;
    return true;
}

template <class B>
int screen(const EventFile& f, Options o) {
    if (o.ns_per_tick <= 0 || f.events.size() - f.prefill < 2) return 2;
    const Event* events = f.events.data() + f.prefill;
    const std::size_t n = f.events.size() - f.prefill;
    ReferenceBook ref(f.config);
    for (const Event& e : f.events) ref.apply(e);
    CanonicalBook expected = ref.export_canonical();
    if constexpr (!ordered<B>()) expected = strip_orders(std::move(expected));
    std::printf("{\"events\":%zu,\"variants\":[", n);
    const char* sep = "";
    for (std::size_t at = 0; at < o.configs.size();) {
        const std::size_t end = std::min(o.configs.find(',', at), o.configs.size());
        const std::string item = o.configs.substr(at, end - at);
        at = end + 1;
        const std::size_t colon = item.find(':');
        if (colon == std::string::npos || !parse_variant(item.substr(0, colon), item.substr(colon + 1), o)) return 2;
        Histogram hist;
        std::uint64_t allocations = 0;
        std::size_t bytes = 0, huge = 0;
        std::printf("%s{\"config\":\"%s\",\"ns_per_event\":[", sep, item.c_str());
        sep = ",";
        for (std::uint64_t r = 0; r <= o.reps; ++r) {  // the last pass records per-event latency
            o.mode = r == o.reps ? "latency" : "throughput";
            B book = make_book<B>(f.config, o.pages);
            for (std::size_t i = 0; i < f.prefill; ++i) book.apply(f.events[i]);
            const Sample s = dispatch(book, events, n, o, o.ns_per_tick, hist);
            if (r == 0 && book.export_canonical() != expected) return 1;
            allocations += s.allocations;
            bytes = book.bytes_used();
            if constexpr (requires { book.arena(); })
                if (r == 0 && o.pages == PagePolicy::Huge) huge = book.arena().huge_backed_bytes();
            if (r < o.reps) std::printf("%s%.3f", r == 0 ? "" : ",", static_cast<double>(s.ticks) * o.ns_per_tick / static_cast<double>(n));
        }
        std::printf("],\"allocations\":%llu,\"book_bytes\":%zu,\"huge_backed_bytes\":%zu", static_cast<unsigned long long>(allocations), bytes, huge);
        for (const auto& [name, q] : {std::pair{"p50", 50'000U}, {"p95", 95'000U}, {"p99", 99'000U}, {"p99.9", 99'900U}})
            std::printf(",\"%s\":%.1f", name, static_cast<double>(hist.quantile(q)) * o.ns_per_tick);
        std::printf("}");
    }
    std::puts("]}");
    return 0;
}

template <class B>
int main(int argc, char** argv) {
    const auto usage = [](const char* why) {
        std::fprintf(stderr, "bench: %s\n", why);
        return 2;
    };
    if (argc < 3) return usage("expected describe|verify|run TRACE");
#if defined(__AVX2__)
    if (!__builtin_cpu_supports("avx2") || !__builtin_cpu_supports("bmi2")) return usage("this build needs AVX2 and BMI2");
#endif
    const std::string command = argv[1];
    Options o;
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (i + 1 >= argc) return usage("missing option value");
        const std::string value = argv[++i];
        const auto number = parse_u64(value);
        std::uint64_t* target = arg == "--reps" ? &o.reps : arg == "--cpu" ? &o.cpu : arg == "--checkpoint" ? &o.checkpoint
                              : arg == "--rate" ? &o.rate : arg == "--limit" ? &o.limit : nullptr;
        if (target != nullptr) {
            if (!number) return usage("invalid number");
            *target = *number;
        } else if (arg == "--mode" && (value == "throughput" || value == "latency" || value == "openloop")) o.mode = value;
        else if (arg == "--pages" && (value == "ordinary" || value == "huge")) o.pages = value == "huge" ? PagePolicy::Huge : PagePolicy::Ordinary;
        else if (arg == "--prefetch" && (value == "none" || value == "next" || value == "window"))
            o.prefetch = value == "none" ? Prefetch::None : value == "next" ? Prefetch::Next : Prefetch::Window;
        else if (arg == "--configs") o.configs = value;
        else if (arg == "--ns-per-tick") o.ns_per_tick = std::strtod(value.c_str(), nullptr);
        else if (arg == "--histogram") o.histogram = value;
        else return usage("unrecognized option");
    }
    if (o.reps == 0 || o.checkpoint == 0) return usage("counts must be positive");
    if (o.cpu != ~std::uint64_t{0}) {
        cpu_set_t set;
        CPU_ZERO(&set);
        if (o.cpu >= CPU_SETSIZE) return usage("cpu out of range");
        CPU_SET(o.cpu, &set);
        if (sched_setaffinity(0, sizeof set, &set) != 0) return usage("cannot pin to the requested cpu");
    }
    const auto file = read_event_file(argv[2]);
    if (!file) return usage(file.error().detail.c_str());
    if (command == "describe") return describe<B>(*file);
    if (command == "verify") return verify<B>(*file, o);
    if (command == "screen") return screen<B>(*file, o);
    if (command == "run") return run<B>(*file, o);
    return usage("unknown command");
}

}  // namespace bf::bench
