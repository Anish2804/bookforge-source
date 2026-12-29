// A journal whose disk work happens on a thread of its own.
//
// JournalWriter syncs inside append() when a segment is full, which holds its caller for as long as
// the disk takes. Here append() copies the input into a fixed ring and returns. One worker feeds a
// JournalWriter from that ring in the same order, so files and crash guarantees are the same.
//
// An input is safe only when durable() covers it. What the ring still holds is lost in a crash, like
// the buffer of a JournalWriter. append() waits in two cases, both counted as stalls: the ring is
// full, or the input is larger than half of it. Used from one thread.
#pragma once
#include <filesystem>
#include <memory>

#include "bookforge/replay/journal.hpp"

namespace bf::replay {

struct BackgroundOptions {
    WriterOptions writer{};  // lossless only: a mode that drops has no need of a thread
    std::size_t ring_bytes = std::size_t{1} << 24U;  // rounded up to a power of two
    int cpu = -1;  // where the worker runs; -1 keeps the affinity of the creating thread
};

class BackgroundJournal {
public:
    static Result<BackgroundJournal> create(const std::filesystem::path& dir, const JournalConfig& config, BackgroundOptions options = {});
    static Result<BackgroundJournal> resume(const std::filesystem::path& dir, BackgroundOptions options = {});
    BackgroundJournal(BackgroundJournal&&) noexcept;
    BackgroundJournal& operator=(BackgroundJournal&&) noexcept;
    // Writes out what was appended, without a commit.
    ~BackgroundJournal();

    // Returns the input's ordinal. A failure of the worker shows in a later call, and is final.
    Result<std::uint64_t> append(const Input& input);
    // Asks for everything appended so far to be made durable, without waiting.
    Result<bool> request_commit();
    // Inputs that survive a crash.
    [[nodiscard]] std::uint64_t durable() const noexcept;
    // Everything appended so far survives a crash once this returns.
    Result<bool> commit();
    // Commits, marks the segment complete and ends the worker.
    Result<bool> close();

    [[nodiscard]] std::uint64_t next() const noexcept;
    [[nodiscard]] std::uint64_t stalls() const noexcept;

private:
    struct Shared;
    explicit BackgroundJournal(std::unique_ptr<Shared> shared) noexcept;
    static Result<BackgroundJournal> start(Result<JournalWriter> writer, const BackgroundOptions& options);
    std::unique_ptr<Shared> shared_;
};

}  // namespace bf::replay
