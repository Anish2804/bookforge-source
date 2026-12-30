// bf_enginebench: the engine as deployed, from datagram bytes to published view.
//
//   bf_enginebench TRACE.bfev load    [--rate N] [--path direct|ring] [--observer off|wake|counters|sampled|stalled] [--live SOCKET]
//   bf_enginebench TRACE.bfev tail    --rate N --start N --hole-ns N --limit-ns N   load, with every late message charged to a cause;
//                                 --book control serves the schedule with plain memory accesses and no engine
//   bf_enginebench TRACE.bfev udp     --rate N [--receive N]    up to N datagrams per system call; 1 uses recv()
//                                 [--via ADDRESS:PORT --listen ADDRESS:PORT]   send to bf_reflect on another machine, which
//                                 returns everything to --listen, so that one clock times both crossings
//   bf_enginebench TRACE.bfev drain   --backlog N [--receive N]   the time to catch up with N datagrams the kernel holds
//   bf_enginebench TRACE.bfev scale   --cpus A,B,...        one partition and one thread per CPU
//   bf_enginebench TRACE.bfev journal --dir NEW_DIRECTORY [--rate N] [--path ring]   record every input, committing at intervals;
//                                 ring leaves the disk to a second thread, on the second of --cpus
//   bf_enginebench TRACE.bfev burst   --rate N --burst-rate N --burst-messages N --burst-every N [--virtual 1]
//   bf_enginebench A.bfev,B.bfev,... stream [--laps N] [--rate N]   one trace in memory at a time
//   bf_enginebench TRACE.bfev count   --control FIFO --ack FIFO   closed loop without a clock per message, for an outside `perf stat`
//   bf_enginebench TRACE.bfev memory
//   bf_enginebench TRACE.bfev idle                          event-driven wait with no traffic
// Options: --book engine|hand|control, --batch MESSAGES_PER_DATAGRAM, --reps N, --cpus LIST, --histogram FILE
//
// Rates are messages per second. Arrivals follow a fixed schedule that never waits for completions,
// and latency runs from the scheduled arrival of a datagram to the return of publish(). A datagram
// is published once, after its last message, so all its messages share one latency.
// `burst` raises the arrival rate for the first messages of every --burst-every. With --virtual the
// arrivals are not offered: measured service times are queued against the schedule by arithmetic.
// --cpus gives the engine's CPU first, then the producer's, then the observer's.
// --live makes the sampling observer send its newest view to a local viewer 20 times a second.
// Prints one JSON object. A run whose final book differs from the reference reports nothing.
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>

#include <barrier>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <optional>
#include <thread>

#include "bookforge/book/hand_ladder.hpp"
#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/engine/engine_book.hpp"
#include "bookforge/engine/publisher.hpp"
#include "bookforge/net/local_link.hpp"
#include "bookforge/net/udp.hpp"
#include "perf_control.hpp"
#include "udp_batch.hpp"
#include "bookforge/platform/delay_blame.hpp"
#include "bookforge/platform/histogram.hpp"
#include "bookforge/platform/tsc.hpp"
#include "bookforge/replay/background_journal.hpp"

static thread_local std::uint64_t allocations = 0;
[[gnu::noinline]] void* operator new(std::size_t n) {
    ++allocations;
    if (void* p = std::malloc(n == 0 ? 1 : n)) return p;
    throw std::bad_alloc();
}
// The analyzer does not follow the shared stop state inside std::jthread and sees a second release.
[[gnu::noinline]] void operator delete(void* p) noexcept { std::free(p); }  // NOLINT(clang-analyzer-cplusplus.NewDelete)
[[gnu::noinline]] void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {
using namespace bf;
constexpr wire::Session kSession{'B', 'E', 'N', 'C', 'H'};
constexpr wire::Symbol kSymbol{'S', 'I', 'M', 'A'};
constexpr std::size_t kMaxDatagram = 1400;

struct Options {
    std::string mode, path = "direct", observer = "off", book = "engine", histogram, dir, live, control, ack;
    std::optional<net::Endpoint> via, listen;
    std::uint64_t rate = 0, batch = 1, reps = 1, laps = 1, receive = 1, backlog = 0, burst_rate = 0, burst_messages = 0, burst_every = 0, start = 0, hole_ns = 0, limit_ns = 0;
    bool simulated = false;
    std::vector<int> cpus;
};
struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};
void pin(int cpu) {
    cpu_set_t set;
    CPU_ZERO(&set);
    if (cpu < 0 || cpu >= CPU_SETSIZE) throw Failure("cpu out of range");
    CPU_SET(static_cast<std::size_t>(cpu), &set);
    if (pthread_setaffinity_np(pthread_self(), sizeof set, &set) != 0) throw Failure("cannot pin to cpu " + std::to_string(cpu));
}

// Datagrams packed back to back, as a receive buffer would hold them.
class Frames {
public:
    void add(wire::Bytes f) {
        bytes_.insert(bytes_.end(), f.begin(), f.end());
        ends_.push_back(bytes_.size());
    }
    [[nodiscard]] std::size_t count() const noexcept { return ends_.size(); }
    [[nodiscard]] std::size_t bytes() const noexcept { return bytes_.size(); }
    wire::Bytes operator[](std::size_t i) const noexcept {
        const std::size_t from = i == 0 ? 0 : ends_[i - 1];
        return {bytes_.data() + from, ends_[i] - from};
    }

private:
    std::vector<std::byte> bytes_;
    std::vector<std::size_t> ends_;
};
struct Input {
    BookConfig config;
    Frames opening, timed;
    std::uint64_t messages = 0;  // timed ones
    std::uint64_t next = 0;      // expected cursor at the end
    CanonicalBook expected;
    std::uint32_t opening_orders = 0;
};
Input prepare(const std::string& path, std::uint64_t batch, const wire::Session& session = kSession) {
    const auto file = read_event_file(path);
    if (!file) throw Failure(file.error().detail);
    Input in;
    in.config = file->config;
    ReferenceBook reference(file->config);
    std::array<std::byte, wire::kMaxItchMessage> m{};
    std::array<std::byte, kMaxDatagram> scratch{};
    wire::FrameWriter w(scratch, session);
    w.begin(1);
    if (!w.append(wire::encode_directory(1, kSymbol, 1, m))) throw Failure("the directory message does not fit");
    in.opening.add(w.finish());
    std::uint64_t seq = 2;
    const auto pack = [&](std::size_t from, std::size_t to, std::uint64_t most, Frames& out) {
        for (std::size_t i = from; i < to;) {
            w.begin(seq);
            while (i < to && w.count() < most) {
                Event e = file->events[i];
                e.instrument = {1};
                e.exchange_ns.v %= wire::kNanosPerDay;
                if (!w.append(wire::encode_itch(e, kSymbol, m))) break;
                reference.apply(file->events[i]);
                ++i;
                ++seq;
            }
            if (w.count() == 0) throw Failure("a message does not fit a datagram");
            out.add(w.finish());
        }
    };
    pack(0, file->prefill, 64, in.opening);
    in.opening_orders = reference.live_orders();
    pack(file->prefill, file->events.size(), batch, in.timed);
    in.messages = file->events.size() - file->prefill;
    in.next = seq;
    in.expected = reference.export_canonical();
    if (in.messages < 2) throw Failure("the trace has no timed events");
    return in;
}

template <class Book>
class Engine {
public:
    Engine(const Input& in, engine::ObserverFeed* observer) : partition_(0, kSession, 1, {{kSymbol, in.config}}, {}), publisher_(1, observer) {
        for (std::size_t i = 0; i < in.opening.count(); ++i) partition_.on_datagram(0, 1, in.opening[i]);
        publisher_.publish(partition_);
        partition_.transitions.clear();
    }
    void take(std::uint64_t now, wire::Bytes datagram) {
        partition_.on_datagram(0, now, datagram);
        publisher_.publish(partition_);
    }
    [[nodiscard]] const recovery::Partition<Book>& partition() const { return partition_; }
    [[nodiscard]] engine::InstrumentView view() const {
        engine::InstrumentView v;
        if (!publisher_.view(0).try_load(v)) throw Failure("no view although nobody writes");
        return v;
    }
    void check(const Input& in) const {
        engine::InstrumentView v;
        const bool ok = partition_.view().state == recovery::FeedState::Ready && partition_.view().next == in.next && partition_.book(0).export_canonical() == in.expected &&
                        publisher_.view(0).try_load(v) && v.next == in.next;
        if (!ok) throw Failure("the final state differs from the reference; timing discarded");
    }

private:
    recovery::Partition<Book> partition_;
    engine::Publisher publisher_;
};

struct Rep {
    std::uint64_t ticks = 0, allocations = 0, offered = 0, dropped = 0, received = 0;
};

// Tells a local viewer what the engine published. Only the observer's thread, or the main thread
// after the timed part, uses it, so the partition never waits for a viewer.
class LiveLink {
public:
    explicit LiveLink(const std::string& path) : link_(connect(path)), engine_(static_cast<std::uint64_t>(::getpid())) {}
    void show(const engine::InstrumentView& v, const engine::ObserverFeed& feed) {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_ < std::chrono::milliseconds(50)) return;
        last_ = now;
        if (!send(v, feed, false)) ++refused_;
    }
    // The last view has to arrive, so this one waits for the viewer, at most two seconds.
    void end(const engine::InstrumentView& v, const engine::ObserverFeed& feed) {
        const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!send(v, feed, true)) {
            if (std::chrono::steady_clock::now() > give_up) throw Failure("the viewer did not take the last view");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    [[nodiscard]] std::uint64_t sent() const noexcept { return sent_; }
    [[nodiscard]] std::uint64_t refused() const noexcept { return refused_; }

private:
    static net::LocalLink connect(const std::string& path) {
        auto link = net::LocalLink::connect(path);
        if (!link) throw Failure(link.error().detail);
        return std::move(*link);
    }
    bool send(const engine::InstrumentView& v, const engine::ObserverFeed& feed, bool ended) {
        const auto side = [](const LevelView& l, std::array<char, 64>& out) {
            if (l.orders == 0) std::snprintf(out.data(), out.size(), "null");
            else std::snprintf(out.data(), out.size(), "[%lld,%llu]", static_cast<long long>(l.price.v), static_cast<unsigned long long>(l.quantity.v));
        };
        std::array<char, 64> bid{}, ask{};
        side(v.bid, bid);
        side(v.ask, ask);
        const std::uint64_t sequence = sent_ + refused_ + 1;
        const double wall_ms = std::chrono::duration<double, std::milli>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::array<char, 640> text{};
        const int size = std::snprintf(text.data(), text.size(),
                                       "{\"schema\":\"bf.live.v1\",\"engine\":%llu,\"sequence\":%llu,\"sent_ms\":%.3f,\"next\":%llu,\"generation\":%llu,\"state\":\"%s\",\"bid\":%s,\"ask\":%s,"
                                       "\"offered\":%llu,\"dropped\":%llu,\"refused\":%llu,\"ended\":%s}",
                                       static_cast<unsigned long long>(engine_), static_cast<unsigned long long>(sequence), wall_ms, static_cast<unsigned long long>(v.next),
                                       static_cast<unsigned long long>(v.generation), recovery::to_string(v.state), bid.data(), ask.data(), static_cast<unsigned long long>(feed.offered.load()),
                                       static_cast<unsigned long long>(feed.dropped.load()), static_cast<unsigned long long>(refused_), ended ? "true" : "false");
        if (size <= 0 || static_cast<std::size_t>(size) >= text.size()) throw Failure("a view does not fit its message");
        if (!link_.send({text.data(), static_cast<std::size_t>(size)})) return false;
        ++sent_;
        return true;
    }
    net::LocalLink link_;
    std::uint64_t engine_, sent_ = 0, refused_ = 0;
    std::chrono::steady_clock::time_point last_;
};

// Drains samples the way a viewer does: wake, take what is there, sleep. Without a feed it only
// wakes, which shows what a second active core costs by itself.
class Observer {
public:
    Observer(engine::ObserverFeed* feed, bool stalled, int cpu, LiveLink* live)
        : live_(live), thread_([feed, stalled, cpu, this](const std::stop_token& stop) {
              pin(cpu);
              while (!stop.stop_requested()) {
                  if (feed != nullptr && !stalled) drain(*feed);
                  std::this_thread::sleep_for(std::chrono::milliseconds(1));
              }
              if (feed != nullptr) drain(*feed);
          }) {}
    std::uint64_t finish() {
        thread_.request_stop();
        thread_.join();
        return received_;
    }

private:
    void drain(engine::ObserverFeed& feed) {
        while (feed.ring.front() != nullptr) {
            newest_ = *feed.ring.front();
            ++received_;
            feed.ring.pop();
        }
        if (live_ != nullptr && received_ != 0) live_->show(newest_, feed);
    }
    LiveLink* live_;
    engine::InstrumentView newest_{};
    std::uint64_t received_ = 0;
    std::jthread thread_;
};

struct Slot {
    std::uint64_t due = 0;
    std::uint32_t size = 0;
    std::array<std::byte, kMaxDatagram> bytes;
};
int cpu_at(const Options& o, std::size_t i) {
    if (i >= o.cpus.size()) throw Failure("--cpus names too few CPUs for this mode");
    return o.cpus[i];
}

template <class Book>
Rep load(const Input& in, const Options& o, double ticks_per_message, Histogram& latency, Histogram& wait, LiveLink* live, bool last) {
    std::optional<engine::ObserverFeed> feed;
    // `counters` never reaches a sample: it pays for the bookkeeping only.
    if (o.observer != "off" && o.observer != "wake") feed.emplace(4096, o.observer == "counters" ? std::numeric_limits<std::uint32_t>::max() : 16);
    Engine<Book> engine(in, feed ? &*feed : nullptr);
    std::optional<Observer> observer;
    if (o.observer != "off" && o.observer != "counters") observer.emplace(feed ? &*feed : nullptr, o.observer == "stalled", cpu_at(o, 2), live);
    const std::size_t n = in.timed.count();
    const double interval = ticks_per_message * static_cast<double>(o.batch);
    const auto due_at = [&](std::uint64_t start, std::size_t i) { return start + static_cast<std::uint64_t>(interval * static_cast<double>(i)); };
    Rep r;
    if (o.path == "direct") {
        const std::uint64_t before = allocations;
        const std::uint64_t start = tsc_begin() + 10'000;
        for (std::size_t i = 0; i < n; ++i) {
            std::uint64_t due = due_at(start, i);
            if (interval == 0) due = tsc_begin();
            else while (__rdtsc() < due) _mm_pause();
            engine.take(i + 2, in.timed[i]);
            latency.record(tsc_end() - due);
        }
        r.ticks = tsc_end() - start;
        r.allocations = allocations - before;
    } else {
        SpscRing<Slot> ring(1024);
        std::atomic<std::uint64_t> start{0};
        std::jthread producer([&] {
            pin(cpu_at(o, 1));
            const std::uint64_t t = tsc_begin() + 10'000;
            start.store(t, std::memory_order_release);
            for (std::size_t i = 0; i < n; ++i) {
                std::uint64_t due = due_at(t, i);
                if (interval == 0) due = tsc_begin();
                else while (__rdtsc() < due) _mm_pause();
                Slot* slot = nullptr;
                while ((slot = ring.claim()) == nullptr) _mm_pause();  // authoritative input is never dropped
                const auto f = in.timed[i];
                slot->due = due;
                slot->size = static_cast<std::uint32_t>(f.size());
                std::memcpy(slot->bytes.data(), f.data(), f.size());
                ring.publish();
            }
        });
        const std::uint64_t before = allocations;
        for (std::size_t i = 0; i < n; ++i) {
            const Slot* slot = nullptr;
            while ((slot = ring.front()) == nullptr) _mm_pause();
            wait.record(tsc_begin() - slot->due);
            engine.take(i + 2, {slot->bytes.data(), slot->size});
            latency.record(tsc_end() - slot->due);
            ring.pop();
        }
        r.ticks = tsc_end() - start.load(std::memory_order_acquire);
        r.allocations = allocations - before;
    }
    if (observer) r.received = observer->finish();
    if (feed) {
        r.offered = feed->offered.load();
        r.dropped = feed->dropped.load();
        if (observer && r.received + r.dropped != r.offered) throw Failure("observer samples do not reconcile");
    }
    engine.check(in);
    if (live != nullptr && feed && last) live->end(engine.view(), *feed);
    return r;
}

void print_quantiles(const char* name, const Histogram& h) {
    std::printf(",\"%s\":{\"samples\":%llu,\"ticks\":{", name, static_cast<unsigned long long>(h.count()));
    for (const auto& [label, q] : {std::pair{"p50", 50'000U}, {"p95", 95'000U}, {"p99", 99'000U}, {"p99.9", 99'900U}, {"p99.99", 99'990U}})
        std::printf("\"%s\":%llu,", label, static_cast<unsigned long long>(h.quantile(q)));
    std::printf("\"max\":%llu}}", static_cast<unsigned long long>(h.max()));
}
void write_histogram(const Options& o, const Histogram& h) {
    if (o.histogram.empty()) return;
    std::ofstream out(o.histogram);
    h.write_csv(out);
    if (!out.flush()) throw Failure("cannot write " + o.histogram);
}

template <class Book>
void run_load(const Input& in, const Options& o, const TscCalibration& cal) {
    Histogram latency, wait;
    pin(cpu_at(o, 0));
    const double per_message = o.rate == 0 ? 0 : 1e9 / static_cast<double>(o.rate) / cal.ns_per_tick;
    std::optional<LiveLink> live;
    if (!o.live.empty()) live.emplace(o.live);
    std::printf("\"datagrams\":%zu,\"mean_datagram_bytes\":%.1f,\"reps\":[", in.timed.count(), static_cast<double>(in.timed.bytes()) / static_cast<double>(in.timed.count()));
    for (std::uint64_t i = 0; i < o.reps; ++i) {
        const Rep r = load<Book>(in, o, per_message, latency, wait, live ? &*live : nullptr, i + 1 == o.reps);
        std::printf("%s{\"ns\":%.0f,\"allocations\":%llu,\"samples_offered\":%llu,\"samples_dropped\":%llu,\"samples_received\":%llu}", i == 0 ? "" : ",",
                    static_cast<double>(r.ticks) * cal.ns_per_tick, static_cast<unsigned long long>(r.allocations), static_cast<unsigned long long>(r.offered),
                    static_cast<unsigned long long>(r.dropped), static_cast<unsigned long long>(r.received));
    }
    std::printf("]");
    if (live) std::printf(",\"live\":{\"sent\":%llu,\"refused\":%llu,\"next\":%llu}", static_cast<unsigned long long>(live->sent()), static_cast<unsigned long long>(live->refused()), static_cast<unsigned long long>(in.next));
    print_quantiles("latency", latency);
    if (wait.count() != 0) print_quantiles("queue_wait", wait);
    write_histogram(o, latency);
}

// Counting covers the loop alone: the opening state is built before it and the final one checked after it.
template <class Book>
void run_count(const Input& in, const Options& o, const TscCalibration& cal) {
    pin(cpu_at(o, 0));
    const bench::PerfControl perf(o.control, o.ack);
    Engine<Book> engine(in, nullptr);
    const std::size_t n = in.timed.count();
    perf.enable();
    const std::uint64_t start = tsc_begin();
    for (std::size_t i = 0; i < n; ++i) engine.take(i + 2, in.timed[i]);
    const std::uint64_t ticks = tsc_end() - start;
    perf.disable();
    engine.check(in);
    std::printf("\"datagrams\":%zu,\"ns\":%.0f", n, static_cast<double>(ticks) * cal.ns_per_tick);
}

// How long this thread was ready but not running, and how often it was put aside, since it began.
struct Displaced {
    std::uint64_t waited_ns = 0;
    long times = 0;
};
Displaced displaced() {
    Displaced d;
    std::uint64_t ran = 0;
    std::ifstream stat("/proc/thread-self/schedstat");
    rusage usage{};
    if (!(stat >> ran >> d.waited_ns) || getrusage(RUSAGE_THREAD, &usage) != 0) throw Failure("the scheduler's statistics are not readable");
    d.times = usage.ru_nivcsw;
    return d;
}

// The direct path of load() with one more look at the clock per message, so that a stretch without
// progress is seen where it happens. load() stays as it is: its numbers have to remain comparable.
constexpr std::size_t kWindow = 10'000;  // messages over which a slower processor shows in the mean time of the work
template <class Work>
void time_tail(const Input& in, const Options& o, const TscCalibration& cal, Work&& work) {
    const std::size_t n = in.timed.count();
    if (o.rate == 0 || o.hole_ns == 0 || o.limit_ns == 0 || o.start >= n || n < kWindow) throw Failure("tail needs --rate, --hole-ns, --limit-ns and a --start inside the trace");
    pin(cpu_at(o, 0));
    const auto ticks = [&](std::uint64_t ns) { return static_cast<std::uint64_t>(static_cast<double>(ns) / cal.ns_per_tick); };
    const double interval = 1e9 / static_cast<double>(o.rate) / cal.ns_per_tick * static_cast<double>(o.batch);
    Histogram whole, start, rest;
    DelayBlame blame(ticks(o.hole_ns), ticks(o.limit_ns), o.start);
    const Displaced before = displaced();
    const std::uint64_t allocated = allocations;
    const std::uint64_t begin = tsc_begin() + 10'000;
    std::uint64_t seen = begin, work_ticks = 0, window = 0, slowest = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint64_t due = begin + static_cast<std::uint64_t>(interval * static_cast<double>(i));
        std::uint64_t now = __rdtsc();
        for (;; now = __rdtsc()) {
            blame.waited(now > seen ? now - seen : 0);
            seen = now;
            if (now >= due) break;
            blame.caught_up();
            _mm_pause();
        }
        work(i + 2, in.timed[i]);
        seen = tsc_end();
        const std::uint64_t latency = seen - due;
        blame.served(i, seen - now, latency);
        window += seen - now;
        if ((i + 1) % kWindow == 0) {
            work_ticks += window;
            slowest = std::max(slowest, window);
            window = 0;
        }
        whole.record(latency);
        (i < o.start ? start : rest).record(latency);
    }
    const std::uint64_t counted = allocations - allocated;
    const Displaced after = displaced();
    const auto us = [&](std::uint64_t t) { return static_cast<double>(t) * cal.ns_per_tick / 1000; };
    std::printf("\"datagrams\":%zu,\"ns\":%.0f,\"allocations\":%llu,\"put_aside\":%ld,\"put_aside_us\":%.1f,\"holes\":{", n, us(seen - begin) * 1000, static_cast<unsigned long long>(counted), after.times - before.times,
                static_cast<double>(after.waited_ns - before.waited_ns) / 1000);
    for (const std::size_t k : {0U, 1U})
        std::printf("%s\"%s\":{\"count\":%llu,\"us\":%.1f,\"longest_us\":%.1f}", k == 0 ? "" : ",", k == 0 ? "outside" : "inside", static_cast<unsigned long long>(blame.holes()[k]), us(blame.lost()[k]), us(blame.longest()[k]));
    std::printf("},\"late\":{\"start\":%llu,\"outside\":%llu,\"inside\":%llu,\"slow\":%llu}", static_cast<unsigned long long>(blame.late(Blame::Start)), static_cast<unsigned long long>(blame.late(Blame::Outside)),
                static_cast<unsigned long long>(blame.late(Blame::Inside)), static_cast<unsigned long long>(blame.late(Blame::Slow)));
    std::printf(",\"work_ns\":{\"mean\":%.1f,\"slowest_window\":%.1f}", us(work_ticks) * 1000 / static_cast<double>(n - n % kWindow), us(slowest) * 1000 / static_cast<double>(kWindow));
    print_quantiles("latency", whole);
    if (start.count() != 0) print_quantiles("start", start);
    print_quantiles("rest", rest);
    write_histogram(o, whole);
}
template <class Book>
void run_tail(const Input& in, const Options& o, const TscCalibration& cal) {
    Engine<Book> engine(in, nullptr);
    time_tail(in, o, cal, [&](std::uint64_t now, wire::Bytes datagram) { engine.take(now, datagram); });
    engine.check(in);
}
// About as long as a message, over about as much memory as a book, without any code of the engine.
void run_control(const Input& in, const Options& o, const TscCalibration& cal) {
    std::vector<std::uint64_t> memory(1U << 20U, 1);
    std::uint64_t x = 88172645463325252ULL;
    time_tail(in, o, cal, [&](std::uint64_t, wire::Bytes) {
        for (int k = 0; k < 7; ++k) {
            x ^= x << 13U;
            x ^= x >> 7U;
            x ^= x << 17U;
            memory[x % memory.size()] ^= x;
        }
    });
    if (std::ranges::all_of(memory, [](std::uint64_t v) { return v == 1; })) throw Failure("the control did no work");
}

// Sender and engine on different CPUs, joined by loopback or by a reflector elsewhere. The schedule is shared memory, so a
// datagram's intended time is known without sending it.
template <class Book>
void run_udp(const Input& in, const Options& o, const TscCalibration& cal) {
    if (o.rate == 0) throw Failure("udp needs --rate");
    Histogram latency, late;
    const double interval = 1e9 / static_cast<double>(o.rate) / cal.ns_per_tick * static_cast<double>(o.batch);
    const std::uint64_t offered = in.timed.count() * o.reps;
    std::uint64_t lost = 0, kernel = 0, calls = 0, empty = 0;
    double ns = 0;
    for (std::uint64_t rep = 0; rep < o.reps; ++rep) {
        auto receiver = net::UdpReceiver::open(o.listen.value_or(net::Endpoint{}), 1 << 22);
        if (!receiver) throw Failure(receiver.error().detail);
        auto sender = net::UdpSender::connect(o.via.value_or(receiver->local()));
        if (!sender) throw Failure(sender.error().detail);
        pin(cpu_at(o, 0));
        Engine<Book> engine(in, nullptr);
        const std::size_t n = in.timed.count();
        std::atomic<std::uint64_t> start{0};
        std::atomic<bool> sent{false}, failed{false};
        std::jthread source([&] {
            pin(cpu_at(o, 1));
            const std::uint64_t t = tsc_begin() + 100'000;
            start.store(t, std::memory_order_release);
            for (std::size_t i = 0; i < n; ++i) {
                const std::uint64_t due = t + static_cast<std::uint64_t>(interval * static_cast<double>(i));
                while (__rdtsc() < due) _mm_pause();
                late.record(__rdtsc() - due);
                if (!sender->send(in.timed[i])) failed.store(true);
            }
            sent.store(true, std::memory_order_release);
        });
        while (start.load(std::memory_order_acquire) == 0) _mm_pause();
        const std::uint64_t t = start.load();
        const std::uint64_t first = engine.partition().view().next;
        std::array<std::byte, 2048> buffer{};
        net::BatchReceiver batch(o.receive, 2048);
        std::uint64_t received = 0, quiet = 0;
        const auto take = [&](wire::Bytes bytes) {
            engine.take(received + 2, bytes);
            const std::uint64_t end = tsc_end();
            wire::Frame f;
            if (wire::parse_frame(bytes, f) != wire::FrameError::None) throw Failure("a datagram arrived damaged");
            const std::uint64_t index = (f.first - first) / o.batch;
            latency.record(end - (t + static_cast<std::uint64_t>(interval * static_cast<double>(index))));
            ++received;
        };
        while (received < n) {
            const std::uint64_t before = received;
            ++calls;
            if (o.receive == 1) {
                const auto got = receiver->receive(buffer);
                if (!got) throw Failure(got.error().detail);
                if (const auto& datagram = *got) take({buffer.data(), datagram->size});
            } else {
                const auto got = batch.receive(*receiver);
                if (!got) throw Failure(got.error().detail);
                for (const auto& datagram : *got) take(datagram.bytes);
            }
            if (received != before) continue;
            ++empty;
            const std::uint64_t now = __rdtsc();
            if (!sent.load(std::memory_order_acquire)) quiet = now;
            else if (static_cast<double>(now - quiet) * cal.ns_per_tick > 5e7) break;  // 50 ms after the last send
        }
        ns += static_cast<double>(tsc_end() - t) * cal.ns_per_tick;
        const auto drops = receiver->kernel_drops();
        if (failed.load() || !drops) throw Failure("the sender or the drop counter failed");
        lost += n - received;
        kernel += *drops;
        if (received == n) engine.check(in);
    }
    std::printf("\"datagrams\":%zu,\"offered\":%llu,\"lost\":%llu,\"kernel_drops\":%llu,\"reflected\":%s,\"receive\":%llu,\"filled_calls\":%llu,\"empty_calls\":%llu,\"ns\":%.0f", in.timed.count(), static_cast<unsigned long long>(offered),
                static_cast<unsigned long long>(lost), static_cast<unsigned long long>(kernel), o.via ? "true" : "false", static_cast<unsigned long long>(o.receive), static_cast<unsigned long long>(calls - empty),
                static_cast<unsigned long long>(empty), ns);
    print_quantiles("latency", latency);
    print_quantiles("sender_lateness", late);
    write_histogram(o, latency);
}

// One thread: loopback queues a datagram before send() returns, so the backlog is complete when the
// clock starts. What is timed is receiving, applying and publishing all of it.
template <class Book>
void run_drain(const Input& in, const Options& o, const TscCalibration& cal) {
    if (o.backlog == 0 || o.backlog > in.timed.count()) throw Failure("drain needs a --backlog no longer than the trace");
    auto receiver = net::UdpReceiver::open({}, 1 << 22);
    if (!receiver) throw Failure(receiver.error().detail);
    auto sender = net::UdpSender::connect(receiver->local());
    if (!sender) throw Failure(sender.error().detail);
    pin(cpu_at(o, 0));
    Engine<Book> engine(in, nullptr);
    std::array<std::byte, 2048> buffer{};
    net::BatchReceiver batch(o.receive, 2048);
    Histogram drains;
    std::uint64_t calls = 0, done = 0, ticks = 0;
    while (done < in.timed.count()) {
        const std::uint64_t until = std::min<std::uint64_t>(done + o.backlog, in.timed.count());
        const bool whole = until - done == o.backlog;
        for (std::uint64_t i = done; i < until; ++i)
            if (!sender->send(in.timed[i])) throw Failure("cannot send");
        const std::uint64_t start = tsc_begin();
        while (done < until) {
            const std::uint64_t before = done;
            ++calls;
            if (o.receive == 1) {
                const auto got = receiver->receive(buffer);
                if (!got) throw Failure(got.error().detail);
                if (const auto& datagram = *got) engine.take(++done + 1, {buffer.data(), datagram->size});
            } else {
                const auto got = batch.receive(*receiver);
                if (!got) throw Failure(got.error().detail);
                for (const auto& datagram : *got) engine.take(++done + 1, datagram.bytes);
            }
            if (done == before) throw Failure("the kernel dropped part of the backlog; use a shorter one");
        }
        const std::uint64_t took = tsc_end() - start;
        ticks += took;
        if (whole) drains.record(took);
    }
    engine.check(in);
    std::printf("\"datagrams\":%zu,\"backlog\":%llu,\"receive\":%llu,\"calls\":%llu,\"ns_per_datagram\":%.1f", in.timed.count(), static_cast<unsigned long long>(o.backlog),
                static_cast<unsigned long long>(o.receive), static_cast<unsigned long long>(calls), static_cast<double>(ticks) * cal.ns_per_tick / static_cast<double>(done));
    print_quantiles("drain", drains);
}

// Independent partitions share nothing but the last-level cache and memory: each worker has its own
// copy of the datagrams. Throughput runs from the common start to the last finish.
template <class Book>
void run_scale(const std::string& trace, const Options& o, const TscCalibration& cal) {
    const std::size_t workers = o.cpus.size();
    if (workers == 0) throw Failure("scale needs --cpus");
    struct alignas(kCacheLine) Worker {
        std::vector<std::uint64_t> begin, end;
        std::exception_ptr error;
    };
    std::vector<Worker> w(workers);
    std::uint64_t messages = 0;
    std::vector<Input> inputs;
    inputs.push_back(prepare(trace, o.batch));
    while (inputs.size() < workers) inputs.push_back(inputs.front());
    messages = inputs.front().messages;
    std::barrier together(static_cast<std::ptrdiff_t>(workers));
    {
        std::vector<std::jthread> threads;
        for (std::size_t k = 0; k < workers; ++k)
            threads.emplace_back([&, k] {
                const Input& in = inputs[k];
                try {
                    pin(o.cpus[k]);
                } catch (...) {
                    w[k].error = std::current_exception();
                }
                for (std::uint64_t rep = 0; rep < o.reps; ++rep) {
                    std::optional<Engine<Book>> engine(std::in_place, in, nullptr);
                    together.arrive_and_wait();
                    w[k].begin.push_back(tsc_begin());
                    for (std::size_t i = 0; i < in.timed.count(); ++i) engine->take(i + 2, in.timed[i]);
                    w[k].end.push_back(tsc_end());
                    try {
                        engine->check(in);
                    } catch (...) {
                        w[k].error = std::current_exception();
                    }
                }
            });
    }
    for (const auto& x : w)
        if (x.error) std::rethrow_exception(x.error);
    std::printf("\"workers\":%zu,\"reps\":[", workers);
    for (std::uint64_t rep = 0; rep < o.reps; ++rep) {
        std::uint64_t from = ~std::uint64_t{0}, to = 0;
        for (const auto& x : w) {
            from = std::min(from, x.begin[rep]);
            to = std::max(to, x.end[rep]);
        }
        std::printf("%s{\"messages_per_s\":%.0f,\"worker_ns\":[", rep == 0 ? "" : ",", static_cast<double>(messages * workers) / (static_cast<double>(to - from) * cal.ns_per_tick) * 1e9);
        for (std::size_t k = 0; k < workers; ++k) std::printf("%s%.0f", k == 0 ? "" : ",", static_cast<double>(w[k].end[rep] - w[k].begin[rep]) * cal.ns_per_tick);
        std::printf("]}");
    }
    std::printf("]");
}

// Times in ticks from the start. A datagram is waiting from its scheduled arrival until it is taken.
struct Bursts {
    std::uint64_t length, every;  // datagrams
    double fast, slow;            // ticks between arrivals
    [[nodiscard]] std::vector<std::uint64_t> arrivals(std::size_t n) const {
        std::vector<std::uint64_t> due(n);
        double at = 0;
        for (std::size_t i = 0; i < n; ++i) {
            due[i] = static_cast<std::uint64_t>(at);
            at += i % every < length ? fast : slow;
        }
        return due;
    }
};
void print_bursts(const Bursts& b, const std::vector<std::uint64_t>& due, const std::vector<std::uint64_t>& done, double ns_per_tick, bool& first) {
    std::size_t arrived = 0;
    for (std::size_t from = 0; from + b.every <= due.size(); from += b.every) {
        const std::size_t last = from + b.length - 1;
        std::size_t peak = 0;
        std::uint64_t worst = 0, drained = 0;
        for (std::size_t i = from; i < from + b.every; ++i) {
            while (arrived < due.size() && due[arrived] <= done[i]) ++arrived;
            peak = std::max(peak, arrived - i - 1);
            worst = std::max(worst, done[i] - due[i]);
            if (i >= last && arrived == i + 1 && drained == 0) drained = std::max(done[i], due[last] + 1) - due[last];
        }
        std::printf("%s{\"peak_backlog\":%zu,\"longest_wait_ns\":%.0f,\"drain_ns\":", first ? "" : ",", peak, static_cast<double>(worst) * ns_per_tick);
        if (drained == 0) std::printf("null}");  // still behind when the next burst began
        else std::printf("%.0f}", static_cast<double>(drained) * ns_per_tick);
        first = false;
    }
}
template <class Book>
void run_burst(const Input& in, const Options& o, const TscCalibration& cal) {
    const std::size_t n = in.timed.count();
    const auto ticks = [&](std::uint64_t rate) { return 1e9 / static_cast<double>(rate) / cal.ns_per_tick * static_cast<double>(o.batch); };
    if (o.rate == 0 || o.burst_rate < o.rate) throw Failure("burst needs --rate and a higher --burst-rate");
    const Bursts b{o.burst_messages / o.batch, o.burst_every / o.batch, ticks(o.burst_rate), ticks(o.rate)};
    if (b.length == 0 || b.every <= b.length || b.every > n) throw Failure("the bursts do not fit the trace");
    const auto due = b.arrivals(n);
    std::vector<std::uint64_t> done(n);
    pin(cpu_at(o, 0));
    bool first = true;
    std::printf("\"datagrams\":%zu,\"simulated\":%s,\"bursts\":[", n, o.simulated ? "true" : "false");
    for (std::uint64_t rep = 0; rep < o.reps; ++rep) {
        Engine<Book> engine(in, nullptr);
        const std::uint64_t start = tsc_begin() + (o.simulated ? 0 : 10'000);
        for (std::size_t i = 0; i < n; ++i) {
            if (!o.simulated) while (__rdtsc() < start + due[i]) _mm_pause();
            engine.take(i + 2, in.timed[i]);
            done[i] = tsc_end() - start;
        }
        engine.check(in);
        if (o.simulated) {
            std::uint64_t before = 0, clock = 0;
            for (std::size_t i = 0; i < n; ++i) {
                const std::uint64_t service = done[i] - std::exchange(before, done[i]);
                done[i] = clock = std::max(clock, due[i]) + service;
            }
        }
        print_bursts(b, due, done, cal.ns_per_tick, first);
    }
    std::printf("]");
}

// One engine lives through every segment. Each is a session of its own, so the change of session is
// the cost of cutting a long trace up; it is timed apart from the messages.
template <class Book>
void run_stream(const std::string& traces, const Options& o, const TscCalibration& cal) {
    std::vector<std::string> paths;
    std::stringstream list(traces);
    for (std::string item; std::getline(list, item, ',');) paths.push_back(item);
    BookConfig all;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto file = read_event_file(paths[i]);
        if (!file) throw Failure(file.error().detail);
        const BookConfig& c = file->config;
        if (i == 0) all = c;
        all.max_orders = std::max(all.max_orders, c.max_orders);
        all.price_lo = std::min(all.price_lo, c.price_lo), all.price_hi = std::max(all.price_hi, c.price_hi);
        all.id_lo = std::min(all.id_lo, c.id_lo), all.id_hi = std::max(all.id_hi, c.id_hi);
    }
    pin(cpu_at(o, 0));
    recovery::Partition<Book> partition(0, kSession, 1, {{kSymbol, all}}, {});
    engine::Publisher publisher(1);
    Histogram latency;
    const double interval = o.rate == 0 ? 0 : 1e9 / static_cast<double>(o.rate) / cal.ns_per_tick * static_cast<double>(o.batch);
    std::uint64_t messages = 0, segment = 0, counted = 0;
    double ns = 0;
    std::printf("\"segments\":[");
    for (std::uint64_t lap = 0; lap < o.laps; ++lap)
        for (const auto& path : paths) {
            wire::Session session = kSession;
            const std::string digits = std::to_string(++segment);
            std::ranges::copy(digits, session.end() - static_cast<std::ptrdiff_t>(digits.size()));
            const Input in = prepare(path, o.batch, session);
            std::uint64_t now = segment << 32U;  // later than anything the previous segment used
            const std::uint64_t change = tsc_begin();
            partition.begin_session(session, 1, now);
            for (std::size_t i = 0; i < in.opening.count(); ++i) partition.on_datagram(0, ++now, in.opening[i]);
            publisher.publish(partition);
            partition.transitions.clear();
            const std::uint64_t before = allocations;
            const std::uint64_t start = tsc_end();
            for (std::size_t i = 0; i < in.timed.count(); ++i) {
                const std::uint64_t due = start + static_cast<std::uint64_t>(interval * static_cast<double>(i));
                if (interval != 0) while (__rdtsc() < due) _mm_pause();
                partition.on_datagram(0, ++now, in.timed[i]);
                publisher.publish(partition);
                if (interval != 0) latency.record(tsc_end() - due);
            }
            const double took = static_cast<double>(tsc_end() - start) * cal.ns_per_tick;
            counted += allocations - before;
            engine::InstrumentView v;
            if (partition.view().state != recovery::FeedState::Ready || partition.view().next != in.next || partition.book(0).export_canonical() != in.expected || !publisher.view(0).try_load(v) || v.next != in.next)
                throw Failure("segment " + digits + " ends in another state than the reference; timing discarded");
            std::printf("%s{\"messages\":%llu,\"ns\":%.0f,\"change_ns\":%.0f,\"opening_orders\":%u}", segment == 1 ? "" : ",", static_cast<unsigned long long>(in.messages), took,
                        static_cast<double>(start - change) * cal.ns_per_tick, in.opening_orders);
            messages += in.messages;
            ns += took;
        }
    std::printf("],\"messages\":%llu,\"ns\":%.0f,\"allocations\":%llu", static_cast<unsigned long long>(messages), ns, static_cast<unsigned long long>(counted));
    if (latency.count() != 0) print_quantiles("latency", latency);
    write_histogram(o, latency);
}

// Without --rate the inputs come as fast as the journal takes them. With it they follow a schedule, and
// an append that waits for the disk shows how long the engine would have stood still.
template <class Journal>
void time_journal(const Input& in, const Options& o, const TscCalibration& cal, Journal& journal) {
    constexpr std::size_t kCommitEvery = 20'000;  // datagrams at risk between commits
    constexpr bool kBackground = std::is_same_v<Journal, replay::BackgroundJournal>;
    const auto must = [](const auto& r) {
        if (!r) throw Failure(r.error().detail);
    };
    const double interval = o.rate == 0 ? 0 : 1e9 / static_cast<double>(o.rate) / cal.ns_per_tick * static_cast<double>(o.batch);
    Histogram commits, appends, durable;
    struct Asked {
        std::uint64_t at, inputs;
    };
    std::deque<Asked> waiting;
    const std::uint64_t start = tsc_begin();
    for (std::size_t i = 0; i < in.timed.count(); ++i) {
        const std::uint64_t due = start + static_cast<std::uint64_t>(interval * static_cast<double>(i));
        while (__rdtsc() < due) _mm_pause();
        const std::uint64_t before = tsc_begin();
        must(journal.append({.kind = replay::InputKind::Datagram, .at_ns = i, .bytes = in.timed[i]}));
        appends.record(tsc_end() - before);
        const bool commit = (i + 1) % kCommitEvery == 0;
        const std::uint64_t t = tsc_begin();
        if constexpr (kBackground) {
            if (commit) {
                must(journal.request_commit());
                waiting.push_back({t, journal.next()});
            }
            while (!waiting.empty() && journal.durable() >= waiting.front().inputs) {
                durable.record(tsc_end() - waiting.front().at);
                waiting.pop_front();
            }
        } else if (commit) {
            must(journal.commit());
        }
        if (commit) commits.record(tsc_end() - t);
    }
    const double taken = static_cast<double>(tsc_end() - start) * cal.ns_per_tick;
    must(journal.close());
    const double ns = static_cast<double>(tsc_end() - start) * cal.ns_per_tick;
    std::uintmax_t bytes = 0;
    for (const auto& f : std::filesystem::directory_iterator(o.dir)) bytes += f.file_size();
    std::printf("\"datagrams\":%zu,\"input_bytes\":%zu,\"journal_bytes\":%ju,\"commit_every\":%zu,\"stalls\":%llu,\"taken_ns\":%.0f,\"ns\":%.0f", in.timed.count(), in.timed.bytes(), bytes, kCommitEvery,
                static_cast<unsigned long long>(journal.stalls()), taken, ns);
    if (commits.count() != 0) print_quantiles("commit", commits);
    if (durable.count() != 0) print_quantiles("until_durable", durable);
    print_quantiles("append", appends);
}
void run_journal(const Input& in, const Options& o, const TscCalibration& cal) {
    if (o.dir.empty()) throw Failure("journal needs --dir");
    const replay::JournalConfig config{.id = 1, .limits = {}, .partitions = {{kSession, 1, {{kSymbol, in.config}}}}};
    const auto run_with = [&](auto journal) {
        if (!journal) throw Failure(journal.error().detail);
        pin(cpu_at(o, 0));
        time_journal(in, o, cal, *journal);
    };
    if (o.path == "ring") run_with(replay::BackgroundJournal::create(o.dir, config, {.cpu = cpu_at(o, 1)}));
    else run_with(replay::JournalWriter::create(o.dir, config));
}

template <class Book>
std::size_t book_bytes(BookConfig c, std::uint64_t scale) {
    c.max_orders = static_cast<std::uint32_t>(c.max_orders * scale);
    c.id_hi.v = c.id_lo.v + c.id_span() * scale - 1;
    return Book::required_bytes(c);
}
template <class Book>
void run_memory(const Input& in) {
    // Orders and the id range grow together, prices stay: the slope is what one more order costs.
    const std::size_t one = book_bytes<Book>(in.config, 1), two = book_bytes<Book>(in.config, 2);
    std::printf("\"max_orders\":%u,\"id_span\":%llu,\"price_span\":%u,\"live_orders\":%u,\"book_bytes\":%zu,\"bytes_per_order_of_capacity\":%.1f,\"bytes_per_live_order\":%.1f,"
                "\"partition_books\":2",
                in.config.max_orders, static_cast<unsigned long long>(in.config.id_span()), in.config.price_span(), in.opening_orders, one,
                static_cast<double>(two - one) / in.config.max_orders, static_cast<double>(two - one) / in.opening_orders);
}

void run_idle(const Input& in, const Options& o) {
    pin(cpu_at(o, 0));
    auto receiver = net::UdpReceiver::open({}, 1 << 20);
    auto poller = net::Poller::create();
    if (!receiver || !poller || !poller->add(receiver->fd(), 0)) throw Failure("cannot open the idle socket");
    recovery::Partition<engine::EngineBook> partition(0, kSession, 1, {{kSymbol, in.config}}, {});
    partition.on_datagram(0, 1, in.opening[0]);
    const auto cpu_ns = [] {
        timespec t{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
        return static_cast<std::uint64_t>(t.tv_sec) * 1'000'000'000 + static_cast<std::uint64_t>(t.tv_nsec);
    };
    const auto wall = std::chrono::steady_clock::now();
    const std::uint64_t before = cpu_ns();
    std::array<std::uint32_t, 1> tags{};
    std::uint64_t wakes = 0, elapsed = 0;
    while (elapsed < 3'000'000'000) {
        constexpr std::uint64_t kLongest = 100'000'000;
        const std::uint64_t timer = partition.next_timer();
        const std::uint64_t sleep = timer == 0 ? kLongest : std::min(kLongest, timer - std::min(timer, elapsed));
        if (!poller->wait(static_cast<int>((sleep + 999'999) / 1'000'000), tags)) throw Failure("the wait failed");
        elapsed = static_cast<std::uint64_t>(std::chrono::nanoseconds(std::chrono::steady_clock::now() - wall).count());
        partition.on_timer(elapsed);
        ++wakes;
    }
    std::printf("\"wall_ns\":%llu,\"cpu_ns\":%llu,\"wakes\":%llu", static_cast<unsigned long long>(elapsed), static_cast<unsigned long long>(cpu_ns() - before), static_cast<unsigned long long>(wakes));
}

template <class Book>
void run(const std::string& trace, const Options& o, const TscCalibration& cal) {
    if (o.mode == "scale") return run_scale<Book>(trace, o, cal);
    if (o.mode == "stream") return run_stream<Book>(trace, o, cal);
    const Input in = prepare(trace, o.batch);
    std::printf("\"messages\":%llu,", static_cast<unsigned long long>(in.messages));
    if (o.book == "control") run_control(in, o, cal);
    else if (o.mode == "load") run_load<Book>(in, o, cal);
    else if (o.mode == "tail") run_tail<Book>(in, o, cal);
    else if (o.mode == "count") run_count<Book>(in, o, cal);
    else if (o.mode == "udp") run_udp<Book>(in, o, cal);
    else if (o.mode == "drain") run_drain<Book>(in, o, cal);
    else if (o.mode == "burst") run_burst<Book>(in, o, cal);
    else if (o.mode == "journal") run_journal(in, o, cal);
    else if (o.mode == "memory") run_memory<Book>(in);
    else run_idle(in, o);
}

int main_checked(int argc, char** argv) {
    const auto usage = [](const char* problem) { return std::fprintf(stderr, "bf_enginebench: %s\n", problem), 2; };
    if (argc < 3 || argc % 2 == 0) return usage("expected TRACE.bfev load|tail|udp|drain|scale|burst|stream|journal|count|memory|idle [--option value]...");
    Options o;
    o.mode = argv[2];
    const auto one_of = [](const std::string& v, std::initializer_list<const char*> allowed) { return std::ranges::find(allowed, v) != allowed.end(); };
    if (!one_of(o.mode, {"load", "tail", "udp", "drain", "scale", "burst", "stream", "journal", "count", "memory", "idle"})) return usage("unknown mode");
    for (int i = 3; i < argc; i += 2) {
        const std::string name = argv[i], value = argv[i + 1];
        const auto n = parse_u64(value);
        if (name == "--rate" && n) o.rate = *n;
        else if (name == "--batch" && n && *n > 0) o.batch = *n;
        else if (name == "--reps" && n && *n > 0) o.reps = *n;
        else if (name == "--receive" && n && *n > 0 && *n <= 1024) o.receive = *n;
        else if (name == "--backlog" && n) o.backlog = *n;
        else if (name == "--laps" && n && *n > 0) o.laps = *n;
        else if (name == "--burst-rate" && n) o.burst_rate = *n;
        else if (name == "--burst-messages" && n) o.burst_messages = *n;
        else if (name == "--burst-every" && n) o.burst_every = *n;
        else if (name == "--start" && n) o.start = *n;
        else if (name == "--hole-ns" && n) o.hole_ns = *n;
        else if (name == "--limit-ns" && n) o.limit_ns = *n;
        else if (name == "--virtual" && n && *n < 2) o.simulated = *n == 1;
        else if (name == "--path" && one_of(value, {"direct", "ring"})) o.path = value;
        else if (name == "--observer" && one_of(value, {"off", "wake", "counters", "sampled", "stalled"})) o.observer = value;
        else if (name == "--book" && one_of(value, {"engine", "hand", "control"})) o.book = value;
        else if (name == "--histogram") o.histogram = value;
        else if (name == "--dir") o.dir = value;
        else if (name == "--live") o.live = value;
        else if (name == "--control") o.control = value;
        else if (name == "--ack") o.ack = value;
        else if (name == "--via" || name == "--listen") {
            auto e = net::parse_endpoint(value);
            if (!e) return usage(e.error().detail.c_str());
            (name == "--via" ? o.via : o.listen) = std::move(*e);
        } else if (name == "--cpus") {
            std::stringstream list(value);
            for (std::string item; std::getline(list, item, ',');) {
                const auto cpu = parse_u64(item);
                if (!cpu || *cpu >= CPU_SETSIZE) return usage("invalid --cpus");
                o.cpus.push_back(static_cast<int>(*cpu));
            }
        } else return usage(("invalid option " + name).c_str());
    }
    if (!o.live.empty() && (o.mode != "load" || o.observer != "sampled")) return usage("--live needs load and --observer sampled");
    if (o.via.has_value() != o.listen.has_value() || (o.via && o.mode != "udp")) return usage("--via and --listen belong together and to udp");
    if ((o.mode == "count") != !o.control.empty() || o.control.empty() != o.ack.empty()) return usage("count needs --control and --ack, and no other mode takes them");
    if (o.book == "control" && o.mode != "tail") return usage("--book control needs tail");
    const auto cal = calibrate_tsc();
    if (!cal.usable) return usage("the time-stamp counter is not usable here");
    std::printf("{\"mode\":\"%s\",\"book\":\"%s\",\"batch\":%llu,\"rate\":%llu,\"path\":\"%s\",\"observer\":\"%s\",\"ns_per_tick\":%.9f,", o.mode.c_str(), o.book.c_str(),
                static_cast<unsigned long long>(o.batch), static_cast<unsigned long long>(o.rate), o.path.c_str(), o.observer.c_str(), cal.ns_per_tick);
    if (o.book == "engine") run<engine::EngineBook>(argv[1], o, cal);
    else run<HandLadder>(argv[1], o, cal);
    std::puts("}");
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    try {
        return main_checked(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "bf_enginebench: %s\n", e.what());
        return 1;
    }
}
