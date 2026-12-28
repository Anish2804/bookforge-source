// Moves a set of partitions to any point of a journal, forwards or backwards.
//
// Position n means the first n inputs have been applied. A seek restores the nearest checkpoint at
// or before the target and replays the rest, so it always ends in the state a full replay reaches.
// Checkpoints hold complete state and may lie inside an open gap. They and the index are caches: a
// damaged or foreign one is skipped, and the journal alone is enough to rebuild them.
#pragma once
#include <optional>

#include "bookforge/engine/engine_book.hpp"
#include "bookforge/replay/journal.hpp"

namespace bf::replay {

using Engine = recovery::Partition<engine::EngineBook>;

struct Cursor {
    wire::Session session{};
    std::uint64_t next = 0;
    friend bool operator==(const Cursor&, const Cursor&) = default;
};
struct CheckpointInfo {
    std::uint64_t ordinal = 0;
    std::uint64_t at_ns = 0;
    std::uint64_t bytes = 0;
    std::vector<Cursor> cursors;  // by partition
    friend bool operator==(const CheckpointInfo&, const CheckpointInfo&) = default;
};
struct SeekReport {
    std::uint64_t from = 0;      // position the replay started at
    std::uint64_t replayed = 0;
    bool restored = false;       // from a checkpoint, rather than from here or from the start
    std::uint32_t skipped = 0;   // checkpoints that failed validation
};

class Timeline {
public:
    // A journal declares the size of its books, so a few bytes could ask for any amount of memory.
    static constexpr std::uint64_t kMemoryLimit = std::uint64_t{2} << 30U;
    static Result<Timeline> open(const std::filesystem::path& dir, std::uint64_t memory_limit = kMemoryLimit);

    [[nodiscard]] std::uint64_t position() const noexcept { return position_; }
    [[nodiscard]] std::uint64_t size() const noexcept { return journal_.size(); }
    [[nodiscard]] std::uint64_t now_ns() const noexcept { return now_ns_; }  // time of the last applied input
    [[nodiscard]] const Journal& journal() const noexcept { return journal_; }
    [[nodiscard]] const Engine& partition(std::size_t i) const noexcept { return *partitions_[i]; }
    [[nodiscard]] std::size_t partitions() const noexcept { return partitions_.size(); }
    [[nodiscard]] const std::vector<CheckpointInfo>& checkpoints() const noexcept { return checkpoints_; }
    [[nodiscard]] bool index_rebuilt() const noexcept { return index_rebuilt_; }

    // Applies the next input. False at the end. Transitions it caused stay readable until the next one.
    Result<bool> step();
    Result<Input> peek() { return journal_.read(position_); }
    Result<Input> input(std::uint64_t ordinal) { return journal_.read(ordinal); }
    Result<SeekReport> seek(std::uint64_t position);
    // After every input received at or before a time.
    Result<SeekReport> seek_time(std::uint64_t at_ns);
    // To the first position where a message of that session has been applied. Fails when the
    // recorded partition never applied it.
    Result<SeekReport> seek_message(std::size_t partition, const wire::Session& session, std::uint64_t sequence);

    // Replays the whole journal and publishes a checkpoint every `every` inputs, then the index.
    Result<bool> write_checkpoints(std::uint64_t every);
    // Complete state of all partitions. Equal bytes mean equal state.
    [[nodiscard]] std::vector<std::byte> state() const;

private:
    explicit Timeline(Journal journal) : journal_(std::move(journal)) {}
    void restart();
    Result<bool> restore(const CheckpointInfo& c);
    Result<bool> read_index();
    Result<bool> write_index() const;
    Result<bool> scan_checkpoints();
    [[nodiscard]] std::filesystem::path checkpoint_path(std::uint64_t ordinal) const;

    Journal journal_;
    std::vector<std::unique_ptr<Engine>> partitions_;
    std::vector<CheckpointInfo> checkpoints_;
    std::uint64_t position_ = 0;
    std::uint64_t now_ns_ = 0;
    bool index_rebuilt_ = false;
};

}  // namespace bf::replay
