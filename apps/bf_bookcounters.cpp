// bf_bookcounters TRACE.bfev --book B2|LAYOUT --control FIFO --ack FIFO [--cpu N] [--reps N]
//
// Lets an outside `perf stat --delay=-1 --control=fifo:FIFO,FIFO` count hardware events for the
// mutations alone: counting is switched on after the opening state is built and off before the
// final state is checked. This program needs no privilege and opens no counter itself.
// It is separate from the kernel's own main() so that measuring programs stay as they were judged.
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include "bookforge/book/hand_ladder.hpp"
#include "bookforge/book/layout/book.hpp"
#include "bookforge/net/udp.hpp"
#include "kernel.hpp"

namespace {
using namespace bf;

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class PerfControl {
public:
    PerfControl(const std::string& control, const std::string& ack)
        : control_(::open(control.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC)), ack_(::open(ack.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) {
        if (control_.get() < 0 || ack_.get() < 0) throw Failure("perf does not listen on the control files");
    }
    void enable() const { command("enable\n"); }
    void disable() const { command("disable\n"); }

private:
    void command(std::string_view text) const {
        if (::write(control_.get(), text.data(), text.size()) != static_cast<ssize_t>(text.size())) throw Failure("cannot write to perf");
        // perf answers "ack\n", in some versions followed by a zero byte that then precedes the next answer.
        std::string answer;
        while (!answer.ends_with('\n')) {
            pollfd p{ack_.get(), POLLIN, 0};
            char c = 0;
            if (::poll(&p, 1, 5000) != 1 || ::read(ack_.get(), &c, 1) != 1) throw Failure("perf did not acknowledge");
            if (c != '\0') answer += c;
        }
        if (answer != "ack\n") throw Failure("perf answered " + answer);
    }
    net::UniqueFd control_, ack_;
};

struct Options {
    std::string trace, book, control, ack;
    std::uint64_t cpu = ~std::uint64_t{0}, reps = 1;
};

template <class B>
void count(const Options& o, bench::Prefetch prefetch, PagePolicy pages) {
    const auto file = read_event_file(o.trace);
    if (!file) throw Failure(file.error().detail);
    const TscCalibration cal = calibrate_tsc();
    const std::size_t n = file->events.size() - file->prefill;
    ReferenceBook reference(file->config);
    for (const Event& e : file->events) reference.apply(e);
    const CanonicalBook expected = reference.export_canonical();
    const PerfControl perf(o.control, o.ack);
    bench::Options run;
    run.prefetch = prefetch;
    Histogram unused;
    double ns = 0;
    for (std::uint64_t r = 0; r < o.reps; ++r) {
        B book = bench::make_book<B>(file->config, pages);
        for (std::size_t i = 0; i < file->prefill; ++i) book.apply(file->events[i]);
        perf.enable();
        const bench::Sample s = bench::dispatch(book, file->events.data() + file->prefill, n, run, cal.ns_per_tick, unused);
        perf.disable();
        if (book.export_canonical() != expected) throw Failure("the final state differs from the reference; counts discarded");
        ns += static_cast<double>(s.ticks) * cal.ns_per_tick;
    }
    std::printf("{\"book\":\"%s\",\"events\":%llu,\"ns\":%.0f}\n", o.book.c_str(), static_cast<unsigned long long>(n) * o.reps, ns);
}

int main_checked(int argc, char** argv) {
    const auto usage = [](const char* problem) { return std::fprintf(stderr, "bf_bookcounters: %s\n", problem), 2; };
    if (argc < 2 || argc % 2 != 0) return usage("expected TRACE.bfev --book NAME --control FIFO --ack FIFO [--cpu N] [--reps N]");
    Options o;
    o.trace = argv[1];
    for (int i = 2; i < argc; i += 2) {
        const std::string name = argv[i], value = argv[i + 1];
        const auto n = parse_u64(value);
        if (name == "--book") o.book = value;
        else if (name == "--control") o.control = value;
        else if (name == "--ack") o.ack = value;
        else if (name == "--cpu" && n && *n < CPU_SETSIZE) o.cpu = *n;
        else if (name == "--reps" && n && *n > 0) o.reps = *n;
        else return usage(("invalid option " + name).c_str());
    }
    if (o.cpu != ~std::uint64_t{0}) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(o.cpu, &set);
        if (sched_setaffinity(0, sizeof set, &set) != 0) return usage("cannot pin to the requested cpu");
    }
    using namespace layout;
    // The layouts frozen for the known workloads; page and prefetch policy are part of their identity.
    constexpr auto kNext = bench::Prefetch::Next;
    constexpr auto kHuge = PagePolicy::Huge;
    if (o.book == "B2") count<HandLadder>(o, bench::Prefetch::None, PagePolicy::Ordinary);
    else if (o.book == "L023") count<Book<DirectIds, DenseScan, LinkedQueue, SplitRecords>>(o, kNext, kHuge);
    else if (o.book == "L167") count<Book<DirectIds, BitmapScan, LinkedQueue, SplitRecords>>(o, kNext, kHuge);
    else if (o.book == "L239") count<Book<DirectIds, CentredScan, LinkedQueue, SplitRecords>>(o, kNext, kHuge);
    else if (o.book == "L455") count<Book<OpenIds, BitmapScan, LinkedQueue, SplitRecords>>(o, kNext, kHuge);
    else return usage("unknown book");
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return main_checked(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "bf_bookcounters: %s\n", e.what());
        return 1;
    }
}
