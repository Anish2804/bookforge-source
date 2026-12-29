// Append-only record of every input a set of partitions received.
//
// A journal is a directory of numbered segments. Each starts with a header that repeats the full
// configuration, holds checksummed records, and ends with an End record once it is complete.
//
// Durability: commit() syncs the records and only then writes a Commit marker, so a readable marker
// proves that everything before it reached the disk. After a crash, damage behind the last marker
// is an interrupted write and is dropped. Damage before a marker or inside a completed segment is
// corruption, and reading stops with an error. Existing bytes are never modified: a restarted
// writer opens a new segment.
#pragma once
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "bookforge/domain/result.hpp"
#include "bookforge/recovery/partition.hpp"

namespace bf::replay {

struct PartitionConfig {
    wire::Session session{};
    std::uint64_t first = 1;
    std::vector<recovery::InstrumentConfig> instruments;
};
struct JournalConfig {
    std::uint64_t id = 0;  // chosen by the creator; ties checkpoints to their journal
    recovery::RecoveryLimits limits;
    std::vector<PartitionConfig> partitions;
};

enum class InputKind : std::uint8_t {
    Datagram = 1,
    Retransmit,
    Snapshot,
    Timer,
    Session,  // trusted transition: bytes hold the session, attempt its first sequence
    Rebuild,
    Loss      // sampled journals only: attempt counts the inputs dropped here
};
struct Input {
    InputKind kind{};
    std::uint8_t partition = 0;
    std::uint8_t line = 0;
    std::uint64_t at_ns = 0;  // never decreases
    std::uint64_t attempt = 0;
    wire::Bytes bytes;
};

enum class CaptureMode : std::uint8_t {
    Lossless = 1,  // a full buffer makes append() write it out before returning; stalls are counted
    Sampled = 2    // a full buffer drops inputs and records how many; such a journal cannot be replayed
};
struct WriterOptions {
    CaptureMode mode = CaptureMode::Lossless;
    std::size_t segment_bytes = 1U << 23U;  // each new segment costs several disk syncs
    std::size_t buffer_bytes = 1U << 16U;
};
inline constexpr std::size_t kMaxInputBytes = 1U << 26U;
inline constexpr const char* kUnacceptableInput = "input has an unknown kind, runs back in time or is too large";
[[nodiscard]] inline bool acceptable(const Input& input, std::uint64_t last_at_ns) noexcept {
    return input.kind >= InputKind::Datagram && input.kind <= InputKind::Rebuild && input.at_ns >= last_at_ns && input.bytes.size() <= kMaxInputBytes;
}

// Closes on destruction.
class File {
public:
    File() = default;
    explicit File(int fd) noexcept : fd_(fd) {}
    File(File&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    File& operator=(File&& other) noexcept {
        std::swap(fd_, other.fd_);
        return *this;
    }
    ~File();
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_ = -1;
};

class JournalWriter {
public:
    // The directory must not hold a journal yet.
    static Result<JournalWriter> create(const std::filesystem::path& dir, const JournalConfig& config, WriterOptions options = {});
    // Continues after the last readable input of an existing journal.
    static Result<JournalWriter> resume(const std::filesystem::path& dir, WriterOptions options = {});

    // Returns the input's ordinal. After any error the writer refuses further work.
    Result<std::uint64_t> append(const Input& input);
    // Everything appended so far survives a crash once this returns.
    Result<bool> commit();
    // Commits and marks the segment complete.
    Result<bool> close();
    // Sampled mode: writes the buffer out, making room. Lossless mode does this by itself.
    Result<bool> drain();

    [[nodiscard]] std::uint64_t next() const noexcept { return next_; }
    [[nodiscard]] std::uint64_t last_at() const noexcept { return last_at_; }
    [[nodiscard]] std::uint64_t stalls() const noexcept { return stalls_; }
    [[nodiscard]] std::uint64_t dropped() const noexcept { return dropped_; }

private:
    JournalWriter() = default;
    Result<bool> open_segment();
    Result<bool> seal();
    void encode(std::uint8_t kind, const Input& input, std::uint64_t ordinal);
    Result<bool> broken(const std::string& what);

    std::filesystem::path dir_;
    std::vector<std::byte> config_;
    WriterOptions options_;
    File file_;
    std::vector<std::byte> buffer_;
    std::uint32_t segment_ = 0;
    std::uint64_t segment_first_ = 0;
    std::size_t written_ = 0;
    std::uint64_t next_ = 0;
    std::uint64_t last_at_ = 0;
    std::uint64_t stalls_ = 0;
    std::uint64_t dropped_ = 0;
    std::uint64_t unreported_ = 0;
    bool failed_ = false;
};

struct SegmentInfo {
    std::uint32_t number = 0;
    std::uint64_t first = 0;
    std::uint64_t count = 0;
    std::uint64_t bytes = 0;
    bool complete = false;
    std::uint64_t dropped_bytes = 0;  // unreadable tail of an interrupted write
};

class Journal {
public:
    // Checks headers, continuity and every unfinished segment. Completed segments are checked in
    // full when first read.
    static Result<Journal> open(const std::filesystem::path& dir);

    [[nodiscard]] const JournalConfig& config() const noexcept { return config_; }
    [[nodiscard]] CaptureMode mode() const noexcept { return mode_; }
    [[nodiscard]] std::uint64_t size() const noexcept { return size_; }
    [[nodiscard]] const std::vector<SegmentInfo>& segments() const noexcept { return segments_; }
    [[nodiscard]] const std::filesystem::path& directory() const noexcept { return dir_; }

    // The bytes stay valid until an input of another segment is read.
    Result<Input> read(std::uint64_t ordinal);
    // Checksum of the stored record; identifies an input when a checkpoint is matched to it.
    Result<std::uint32_t> checksum(std::uint64_t ordinal);
    // Number of inputs received at or before a time.
    Result<std::uint64_t> count_until(std::uint64_t at_ns);

private:
    Journal() = default;
    Result<bool> load(std::uint64_t ordinal);
    std::filesystem::path dir_;
    JournalConfig config_;
    CaptureMode mode_{};
    std::uint64_t size_ = 0;
    std::vector<SegmentInfo> segments_;
    std::size_t loaded_ = ~std::size_t{0};
    std::vector<std::byte> bytes_;
    std::vector<std::size_t> offsets_;
};

// File helpers shared with checkpoints.
Result<std::vector<std::byte>> read_file(const std::filesystem::path& path);
// Readers see the old file or the complete new one, also after a crash.
Result<bool> publish_file(const std::filesystem::path& path, wire::Bytes bytes);

}  // namespace bf::replay
