#include "bookforge/replay/timeline.hpp"

#include <algorithm>

#include "bookforge/domain/event_file.hpp"
#include "bookforge/wire/codec.hpp"

namespace bf::replay {
namespace fs = std::filesystem;
namespace {
// checkpoint  magic[8] journal[8] ordinal[8] at[8] last_record_crc[4] partitions[1] { session[10] next[8] } state crc32[4]
// index       magic[8] journal[8] count[4] { ordinal[8] at[8] bytes[8] partitions[1] { session[10] next[8] } } crc32[4]
constexpr std::array<char, 8> kCheckpointMagic{'B', 'F', 'C', 'K', 'P', 'T', '0', '1'};
constexpr std::array<char, 8> kIndexMagic{'B', 'F', 'I', 'N', 'D', 'X', '0', '1'};

bool sealed(wire::Bytes b) noexcept { return b.size() >= 4 && crc32(b.data(), b.size() - 4) == wire::load<4>(b, b.size() - 4); }
void seal(wire::ByteWriter& w) { w.put<4>(crc32(w.out.data(), w.out.size())); }

void put_cursors(wire::ByteWriter& w, const std::vector<Cursor>& cursors) {
    w.put<1>(cursors.size());
    for (const auto& c : cursors) {
        w.text(c.session);
        w.put<8>(c.next);
    }
}
std::vector<Cursor> get_cursors(wire::ByteReader& r) {
    std::vector<Cursor> cursors(static_cast<std::size_t>(r.get<1>()));
    for (auto& c : cursors) {
        c.session = r.text<10>();
        c.next = r.get<8>();
    }
    return cursors;
}
struct CheckpointHead {
    std::uint64_t journal = 0;
    CheckpointInfo info;
    std::uint32_t last_crc = 0;
};
bool get_head(wire::ByteReader& r, CheckpointHead& h) {
    const auto magic = r.text<8>();
    h.journal = r.get<8>();
    h.info.ordinal = r.get<8>();
    h.info.at_ns = r.get<8>();
    h.last_crc = static_cast<std::uint32_t>(r.get<4>());
    h.info.cursors = get_cursors(r);
    return r.ok() && magic == kCheckpointMagic;
}
bool fits(const JournalConfig& config, std::uint64_t limit) {
    std::uint64_t used = 0;
    const auto add = [&](std::uint64_t bytes) {  // saturates one step past the limit, so nothing can wrap
        used = bytes > limit || used > limit - bytes ? limit + 1 : used + bytes;
        return used <= limit;
    };
    return std::ranges::all_of(config.partitions, [&](const PartitionConfig& p) {
        return add(Engine::fixed_bytes(config.limits)) &&
               std::ranges::all_of(p.instruments, [&](const recovery::InstrumentConfig& i) { return add(Engine::instrument_bytes(i, config.limits)); });
    });
}
}  // namespace

Result<Timeline> Timeline::open(const fs::path& dir, std::uint64_t memory_limit) {
    auto journal = Journal::open(dir);
    if (!journal) return fail(journal.error().code, journal.error().detail);
    if (journal->mode() != CaptureMode::Lossless) return fail(ErrorCode::UnsupportedKind, "a sampled journal may lack inputs, so no state can be derived from it");
    if (!fits(journal->config(), memory_limit)) return fail(ErrorCode::InsufficientMemory, "the books this journal declares need more than " + std::to_string(memory_limit >> 20U) + " MiB");
    Timeline t(std::move(*journal));
    t.restart();
    const auto read = t.read_index();
    if (!read) return fail(read.error().code, read.error().detail);
    return t;
}

void Timeline::restart() {
    partitions_.clear();
    const auto& config = journal_.config();
    for (std::size_t i = 0; i < config.partitions.size(); ++i) {
        const auto& p = config.partitions[i];
        partitions_.push_back(std::make_unique<Engine>(static_cast<std::uint16_t>(i), p.session, p.first, p.instruments, config.limits));
    }
    position_ = now_ns_ = 0;
}

fs::path Timeline::checkpoint_path(std::uint64_t ordinal) const {
    std::string digits = std::to_string(ordinal);
    digits.insert(0, digits.size() < 12 ? 12 - digits.size() : 0, '0');
    return journal_.directory() / ("checkpoint-" + digits + ".bfc");
}

Result<bool> Timeline::step() {
    if (position_ == journal_.size()) return false;
    const auto input = journal_.read(position_);
    if (!input) return fail(input.error().code, input.error().detail);
    if (input->partition >= partitions_.size() || input->line >= feed::kLines) return fail(ErrorCode::InvalidField, "input " + std::to_string(position_) + " names an unknown partition or line");
    Engine& p = *partitions_[input->partition];
    for (auto& each : partitions_) {
        each->requests.clear();  // the answers, if any, are in the journal
        each->transitions.clear();
    }
    switch (input->kind) {
        case InputKind::Datagram: p.on_datagram(input->line, input->at_ns, input->bytes); break;
        case InputKind::Retransmit: p.on_retransmit(input->attempt, input->at_ns, input->bytes); break;
        case InputKind::Snapshot: p.on_snapshot(input->attempt, input->at_ns, input->bytes); break;
        case InputKind::Timer: p.on_timer(input->at_ns); break;
        case InputKind::Session: {
            wire::ByteReader r(input->bytes);
            const auto session = r.text<10>();
            if (!r.done()) return fail(ErrorCode::InvalidField, "input " + std::to_string(position_) + " holds no session name");
            p.begin_session(session, input->attempt, input->at_ns);
            break;
        }
        case InputKind::Rebuild: p.rebuild(input->at_ns); break;
        case InputKind::Loss: return fail(ErrorCode::UnsupportedKind, "inputs were dropped before " + std::to_string(position_));
    }
    ++position_;
    now_ns_ = input->at_ns;
    return true;
}

Result<SeekReport> Timeline::seek(std::uint64_t target) {
    if (target > journal_.size()) return fail(ErrorCode::InvalidField, "the journal ends at " + std::to_string(journal_.size()));
    SeekReport report;
    auto candidate = std::ranges::upper_bound(checkpoints_, target, {}, &CheckpointInfo::ordinal);
    bool intact = position_ <= target;  // whether the current state can simply be carried forward
    while (candidate != checkpoints_.begin()) {
        --candidate;
        if (intact && candidate->ordinal <= position_) break;
        const auto restored = restore(*candidate);
        if (restored) {
            report.restored = intact = true;
            break;
        }
        intact = false;
        ++report.skipped;
    }
    if (!intact) restart();
    report.from = position_;
    while (position_ < target)
        if (const auto r = step(); !r) return fail(r.error().code, r.error().detail);
    report.replayed = position_ - report.from;
    return report;
}

Result<SeekReport> Timeline::seek_time(std::uint64_t at_ns) {
    const auto position = journal_.count_until(at_ns);
    if (!position) return fail(position.error().code, position.error().detail);
    return seek(*position);
}

Result<SeekReport> Timeline::seek_message(std::size_t partition, const wire::Session& session, std::uint64_t sequence) {
    if (partition >= partitions_.size()) return fail(ErrorCode::InvalidField, "no such partition");
    // Within a session the cursor never falls, so the first checkpoint past the message bounds the search.
    const auto reached = [&](const Cursor& c) { return c.session == session && c.next > sequence; };
    const auto past = std::ranges::find_if(checkpoints_, [&](const CheckpointInfo& c) { return reached(c.cursors[partition]); });
    std::uint64_t start = 0;
    if (past != checkpoints_.end()) {
        if (past != checkpoints_.begin()) start = std::prev(past)->ordinal;
    } else {
        for (const auto& c : checkpoints_)
            if (c.cursors[partition].session == session) start = c.ordinal;
    }
    auto report = seek(start);
    if (!report) return report;
    while (!reached({partitions_[partition]->view().session, partitions_[partition]->view().next})) {
        const auto r = step();
        if (!r) return fail(r.error().code, r.error().detail);
        if (!*r) return fail(ErrorCode::InvalidField, "message " + std::to_string(sequence) + " was never applied in that session");
        ++report->replayed;
    }
    return report;
}

std::vector<std::byte> Timeline::state() const {
    wire::ByteWriter w;
    for (const auto& p : partitions_) p->save(w);
    return std::move(w.out);
}

Result<bool> Timeline::write_checkpoints(std::uint64_t every) {
    if (every == 0) return fail(ErrorCode::InvalidField, "the checkpoint interval must be positive");
    restart();
    checkpoints_.clear();
    while (position_ < journal_.size()) {
        const auto stop = std::min(journal_.size(), position_ + every);
        while (position_ < stop)
            if (auto r = step(); !r) return r;
        CheckpointInfo info{.ordinal = position_, .at_ns = now_ns_, .bytes = 0, .cursors = {}};
        for (const auto& p : partitions_) info.cursors.push_back({p->view().session, p->view().next});
        const auto last = journal_.checksum(position_ - 1);
        if (!last) return fail(last.error().code, last.error().detail);
        wire::ByteWriter w;
        w.text(kCheckpointMagic);
        w.put<8>(journal_.config().id);
        w.put<8>(info.ordinal);
        w.put<8>(info.at_ns);
        w.put<4>(*last);
        put_cursors(w, info.cursors);
        for (const auto& p : partitions_) p->save(w);
        seal(w);
        if (auto r = publish_file(checkpoint_path(position_), w.out); !r) return r;
        info.bytes = w.out.size();
        checkpoints_.push_back(std::move(info));
    }
    return scan_checkpoints();  // earlier checkpoints at other intervals stay usable
}

Result<bool> Timeline::restore(const CheckpointInfo& c) {
    const auto path = checkpoint_path(c.ordinal);
    const auto refuse = [&](const char* why) { return fail(ErrorCode::MalformedFile, path.filename().string() + ": " + why); };
    const auto bytes = read_file(path);
    if (!bytes) return fail(bytes.error().code, bytes.error().detail);
    if (!sealed(*bytes)) return refuse("damaged");
    wire::ByteReader r(wire::Bytes(*bytes).first(bytes->size() - 4));
    CheckpointHead h;
    if (!get_head(r, h) || h.info.ordinal != c.ordinal) return refuse("not a checkpoint for this position");
    if (h.journal != journal_.config().id || h.info.cursors.size() != partitions_.size()) return refuse("belongs to another journal");
    if (c.ordinal == 0 || c.ordinal > journal_.size()) return refuse("lies outside the journal");
    const auto last = journal_.checksum(c.ordinal - 1);
    if (!last) return fail(last.error().code, last.error().detail);
    if (*last != h.last_crc) return refuse("was taken from different inputs");
    for (auto& p : partitions_)
        if (!p->load(r)) return refuse("state does not decode");
    if (!r.done()) return refuse("has bytes left over");
    position_ = c.ordinal;
    now_ns_ = h.info.at_ns;
    return true;
}

Result<bool> Timeline::write_index() const {
    wire::ByteWriter w;
    w.text(kIndexMagic);
    w.put<8>(journal_.config().id);
    w.put<4>(checkpoints_.size());
    for (const auto& c : checkpoints_) {
        w.put<8>(c.ordinal);
        w.put<8>(c.at_ns);
        w.put<8>(c.bytes);
        put_cursors(w, c.cursors);
    }
    seal(w);
    return publish_file(journal_.directory() / "index.bfi", w.out);
}

Result<bool> Timeline::read_index() {
    const auto path = journal_.directory() / "index.bfi";
    std::size_t files = 0;
    for (const auto& entry : fs::directory_iterator(journal_.directory())) files += entry.path().extension() == ".bfc" ? 1U : 0U;
    if (files == 0) return true;
    std::error_code missing;
    if (fs::exists(path, missing)) {
        const auto bytes = read_file(path);
        if (bytes && sealed(*bytes)) {
            wire::ByteReader r(wire::Bytes(*bytes).first(bytes->size() - 4));
            const bool ours = r.text<8>() == kIndexMagic && r.get<8>() == journal_.config().id;
            const auto count = r.get<4>();
            bool good = ours && count == files && r.has(count, 25);
            for (std::uint64_t i = 0; good && i < count; ++i) {
                CheckpointInfo c{.ordinal = r.get<8>(), .at_ns = r.get<8>(), .bytes = r.get<8>(), .cursors = get_cursors(r)};
                const auto size = fs::file_size(checkpoint_path(c.ordinal), missing);
                good = r.ok() && !missing && size == c.bytes && c.cursors.size() == partitions_.size() && (checkpoints_.empty() || checkpoints_.back().ordinal < c.ordinal);
                checkpoints_.push_back(std::move(c));
            }
            if (good && r.done()) return true;
        }
    }
    index_rebuilt_ = true;
    return scan_checkpoints();
}

// Lists checkpoints from their own headers. Unreadable or foreign files are left out, not deleted.
Result<bool> Timeline::scan_checkpoints() {
    checkpoints_.clear();
    for (const auto& entry : fs::directory_iterator(journal_.directory())) {
        if (entry.path().extension() != ".bfc") continue;
        const auto bytes = read_file(entry.path());
        if (!bytes || !sealed(*bytes)) continue;
        wire::ByteReader r(wire::Bytes(*bytes).first(bytes->size() - 4));
        CheckpointHead h;
        if (!get_head(r, h) || h.journal != journal_.config().id || h.info.ordinal > journal_.size() || h.info.cursors.size() != partitions_.size()) continue;
        if (entry.path() != checkpoint_path(h.info.ordinal)) continue;
        h.info.bytes = bytes->size();
        checkpoints_.push_back(std::move(h.info));
    }
    std::ranges::sort(checkpoints_, {}, &CheckpointInfo::ordinal);
    return write_index();
}
}  // namespace bf::replay
