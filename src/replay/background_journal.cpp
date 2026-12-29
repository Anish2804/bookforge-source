#include "bookforge/replay/background_journal.hpp"

#include <pthread.h>
#include <sched.h>

#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <system_error>
#include <thread>

#include "bookforge/concurrent/spsc_ring.hpp"

namespace bf::replay {
namespace {
enum class Task : std::uint8_t { Append, AppendOutside, Commit, Close, Skip };
// Lies in the ring in front of an input's bytes. Every entry starts at a multiple of its alignment.
struct Entry {
    std::uint64_t at_ns = 0, attempt = 0, bytes = 0;
    const std::byte* outside = nullptr;  // AppendOutside: the caller waits, so its bytes stay in place
    Task task{};
    InputKind kind{};
    std::uint8_t partition = 0, line = 0;
};
constexpr std::size_t kAlign = alignof(Entry);
constexpr std::size_t round_up(std::size_t n) noexcept { return (n + kAlign - 1) / kAlign * kAlign; }
constexpr int kReleaseEvery = 64;  // entries between two wake-ups of a caller that waits for room
}  // namespace

struct BackgroundJournal::Shared {
    Shared(JournalWriter w, std::size_t ring_bytes) : writer(std::move(w)), ring(std::bit_ceil(std::max(ring_bytes, std::size_t{4096}))), next(writer.next()), durable(0) {}

    // ---- Caller's side
    void wake() {
        {
            const std::lock_guard lock(mutex);
            awake = true;
        }
        work.notify_one();
        unannounced = 0;
    }
    // Room for `need` contiguous bytes. Waits for the worker when there is none.
    std::byte* claim(std::size_t need) {
        const std::uint64_t at = tail.load(std::memory_order_relaxed);
        const std::size_t offset = at & (ring.size() - 1);
        const std::size_t skip = ring.size() - offset < need ? ring.size() - offset : 0;
        const auto fits = [&] { return at + skip + need - head_seen <= ring.size(); };
        const auto look = [&] {
            head_seen = head.load(std::memory_order_acquire);  // pairs with the worker's store: the room is free to reuse
            return fits();
        };
        if (!fits() && !look()) {
            ++stalls;
            wake();
            std::unique_lock lock(mutex);
            progress.wait(lock, look);
        }
        if (skip != 0) {
            // Too short for an entry: the worker knows that nothing fits there and skips it unread.
            if (skip >= sizeof(Entry)) {
                const Entry e{.task = Task::Skip};
                std::memcpy(ring.data() + offset, &e, sizeof e);
            }
            tail.store(at + skip, std::memory_order_release);
        }
        return ring.data() + ((at + skip) & (ring.size() - 1));
    }
    void put(const Entry& e, wire::Bytes bytes) {
        const std::size_t need = round_up(sizeof e + bytes.size());
        std::byte* to = claim(need);
        std::memcpy(to, &e, sizeof e);
        if (!bytes.empty()) std::memcpy(to + sizeof e, bytes.data(), bytes.size());
        tail.store(tail.load(std::memory_order_relaxed) + need, std::memory_order_release);
        unannounced += need;
    }
    Result<bool> healthy() {
        if (!failed.load(std::memory_order_acquire)) return true;
        const std::lock_guard lock(mutex);
        return fail(problem.code, problem.detail);
    }

    // ---- Worker's side
    void run() {
        std::uint64_t at = 0;
        for (bool open = true; open;) {
            {
                std::unique_lock lock(mutex);
                work.wait(lock, [&] { return awake; });
                awake = false;
            }
            int taken = 0;
            while (open && at != tail.load(std::memory_order_acquire)) {
                const std::size_t offset = at & (ring.size() - 1);
                Entry e{.task = Task::Skip};
                if (ring.size() - offset >= sizeof e) std::memcpy(&e, ring.data() + offset, sizeof e);
                if (e.task == Task::Skip) {
                    at += ring.size() - offset;
                } else {
                    open = e.task != Task::Close;
                    perform(e, ring.data() + offset + sizeof e);
                    at += round_up(sizeof e + (e.task == Task::Append ? e.bytes : 0));
                }
                head.store(at, std::memory_order_release);
                if (++taken % kReleaseEvery == 0 || e.task != Task::Append) release();
            }
            release();
        }
    }
    void release() {
        { const std::lock_guard lock(mutex); }  // a caller between its check and its wait must not miss this
        progress.notify_all();
    }
    void perform(const Entry& e, const std::byte* inside) {
        if (failed.load(std::memory_order_relaxed)) return;
        const auto settle = [&](const auto& result) {
            if (result) return true;
            {
                const std::lock_guard lock(mutex);
                problem = result.error();
            }
            failed.store(true, std::memory_order_release);
            return false;
        };
        if (e.task == Task::Commit || e.task == Task::Close) {
            const std::uint64_t covered = writer.next();
            if (settle(e.task == Task::Commit ? writer.commit() : e.attempt != 0 ? writer.close() : writer.drain()) && (e.task == Task::Commit || e.attempt != 0))
                durable.store(covered, std::memory_order_release);
            return;
        }
        settle(writer.append({.kind = e.kind, .partition = e.partition, .line = e.line, .at_ns = e.at_ns, .attempt = e.attempt,
                              .bytes = {e.task == Task::Append ? inside : e.outside, static_cast<std::size_t>(e.bytes)}}));
    }

    JournalWriter writer;  // the worker's alone once it runs
    std::vector<std::byte> ring;
    std::uint64_t next, last_at = 0, stalls = 0, head_seen = 0, unannounced = 0;  // the caller's
    bool closed = false;
    alignas(kCacheLine) std::atomic<std::uint64_t> tail{0};
    alignas(kCacheLine) std::atomic<std::uint64_t> head{0};
    std::atomic<std::uint64_t> durable;
    std::atomic<bool> failed{false};
    alignas(kCacheLine) std::mutex mutex;
    std::condition_variable work, progress;
    bool awake = false;  // under mutex, as is the error
    Error problem{};
    std::thread worker;
};

BackgroundJournal::BackgroundJournal(std::unique_ptr<Shared> shared) noexcept : shared_(std::move(shared)) {}
BackgroundJournal::BackgroundJournal(BackgroundJournal&&) noexcept = default;
BackgroundJournal& BackgroundJournal::operator=(BackgroundJournal&& other) noexcept {
    std::swap(shared_, other.shared_);
    return *this;
}
BackgroundJournal::~BackgroundJournal() {
    if (!shared_ || !shared_->worker.joinable()) return;
    shared_->put({.task = Task::Close}, {});
    shared_->wake();
    shared_->worker.join();
}

Result<BackgroundJournal> BackgroundJournal::start(Result<JournalWriter> writer, const BackgroundOptions& options) {
    if (!writer) return fail(writer.error().code, writer.error().detail);
    auto shared = std::make_unique<Shared>(std::move(*writer), options.ring_bytes);
    shared->last_at = shared->writer.last_at();
    shared->durable.store(shared->next, std::memory_order_relaxed);  // resume() synced what it found
    try {
        shared->worker = std::thread([s = shared.get()] { s->run(); });
    } catch (const std::system_error& e) {
        return fail(ErrorCode::IoError, std::string("cannot start the journal's thread: ") + e.what());
    }
    BackgroundJournal journal(std::move(shared));
    if (options.cpu >= 0) {
        cpu_set_t set;
        CPU_ZERO(&set);
        if (options.cpu < CPU_SETSIZE) CPU_SET(static_cast<std::size_t>(options.cpu), &set);
        if (pthread_setaffinity_np(journal.shared_->worker.native_handle(), sizeof set, &set) != 0)
            return fail(ErrorCode::InvalidConfig, "cannot run the journal's thread on cpu " + std::to_string(options.cpu));
    }
    return journal;
}
Result<BackgroundJournal> BackgroundJournal::create(const std::filesystem::path& dir, const JournalConfig& config, BackgroundOptions options) {
    if (options.writer.mode != CaptureMode::Lossless) return fail(ErrorCode::InvalidConfig, "a background journal is lossless");
    return start(JournalWriter::create(dir, config, options.writer), options);
}
Result<BackgroundJournal> BackgroundJournal::resume(const std::filesystem::path& dir, BackgroundOptions options) {
    if (options.writer.mode != CaptureMode::Lossless) return fail(ErrorCode::InvalidConfig, "a background journal is lossless");
    return start(JournalWriter::resume(dir, options.writer), options);
}

Result<std::uint64_t> BackgroundJournal::append(const Input& input) {
    Shared& s = *shared_;
    if (s.closed) return fail(ErrorCode::IoError, "the journal is closed");
    if (auto ok = s.healthy(); !ok) return fail(ok.error().code, ok.error().detail);
    if (!acceptable(input, s.last_at)) return fail(ErrorCode::InvalidField, kUnacceptableInput);
    Entry e{.at_ns = input.at_ns, .attempt = input.attempt, .bytes = input.bytes.size(), .task = Task::Append, .kind = input.kind, .partition = input.partition, .line = input.line};
    if (sizeof e + input.bytes.size() <= s.ring.size() / 2) {
        s.put(e, input.bytes);
        // The worker may sleep on a little work: nothing promises that it is on disk before a commit.
        if (s.unannounced >= s.ring.size() / 8) s.wake();
    } else {
        e.task = Task::AppendOutside;
        e.outside = input.bytes.data();
        s.put(e, {});
        ++s.stalls;
        s.wake();
        const std::uint64_t through = s.tail.load(std::memory_order_relaxed);
        std::unique_lock lock(s.mutex);
        s.progress.wait(lock, [&] { return s.head.load(std::memory_order_acquire) >= through; });
    }
    s.last_at = input.at_ns;
    return s.next++;
}

Result<bool> BackgroundJournal::request_commit() {
    if (shared_->closed) return fail(ErrorCode::IoError, "the journal is closed");
    if (auto ok = shared_->healthy(); !ok) return ok;
    shared_->put({.task = Task::Commit}, {});
    shared_->wake();
    return true;
}

Result<bool> BackgroundJournal::commit() {
    if (auto asked = request_commit(); !asked) return asked;
    const std::uint64_t through = shared_->tail.load(std::memory_order_relaxed);
    {
        std::unique_lock lock(shared_->mutex);
        shared_->progress.wait(lock, [&] { return shared_->head.load(std::memory_order_acquire) >= through; });
    }
    return shared_->healthy();
}

Result<bool> BackgroundJournal::close() {
    if (shared_->closed) return fail(ErrorCode::IoError, "the journal is closed");
    shared_->closed = true;
    shared_->put({.attempt = 1, .task = Task::Close}, {});
    shared_->wake();
    shared_->worker.join();
    return shared_->healthy();
}

std::uint64_t BackgroundJournal::durable() const noexcept { return shared_->durable.load(std::memory_order_acquire); }
std::uint64_t BackgroundJournal::next() const noexcept { return shared_->next; }
std::uint64_t BackgroundJournal::stalls() const noexcept { return shared_->stalls; }

}  // namespace bf::replay
