#include "bookforge/replay/journal.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <system_error>

#include "bookforge/domain/event_file.hpp"
#include "bookforge/wire/codec.hpp"

namespace bf::replay {
namespace fs = std::filesystem;
namespace {
// segment  magic[8] number[4] first[8] mode[1] config_size[4] config crc32[4]
// record   sync[4] size[4] kind[1] partition[1] line[1] zero[1] ordinal[8] at[8] attempt[8] bytes crc32[4]
// Checksums cover everything before them, except the record's sync mark.
constexpr std::array<char, 8> kMagic{'B', 'F', 'J', 'R', 'N', 'L', '0', '1'};
constexpr std::size_t kHeadFixed = 25;
constexpr std::uint32_t kSync = 0xBF4A5231;
constexpr std::size_t kPrefix = 36;
constexpr std::size_t kOverhead = kPrefix + 4;
constexpr std::uint8_t kCommit = 100;
constexpr std::uint8_t kEnd = 101;

std::string reason(const std::string& what, const fs::path& path) { return what + ' ' + path.filename().string() + ": " + std::generic_category().message(errno); }
fs::path segment_path(const fs::path& dir, std::uint32_t number) {
    std::string digits = std::to_string(number);
    digits.insert(0, digits.size() < 8 ? 8 - digits.size() : 0, '0');
    return dir / ("segment-" + digits + ".bfj");
}
bool write_all(int fd, wire::Bytes b) noexcept {
    while (!b.empty()) {
        const ssize_t n = ::write(fd, b.data(), b.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        b = b.subspan(static_cast<std::size_t>(n));
    }
    return true;
}
// A new name is durable only once its directory has been synced.
bool sync_directory(const fs::path& dir) noexcept {
    const File f(::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    return f.get() >= 0 && ::fsync(f.get()) == 0;
}

std::vector<std::byte> encode_config(const JournalConfig& c) {
    wire::ByteWriter w;
    w.put<8>(c.id);
    const auto& l = c.limits;
    for (const std::uint64_t v : {std::uint64_t{l.window}, l.line_wait_ns, l.retransmit_timeout_ns, l.snapshot_timeout_ns, l.silence_ns, std::uint64_t{l.retransmit_attempts},
                                  std::uint64_t{l.snapshot_attempts}, std::uint64_t{l.request_messages}, std::uint64_t{l.executions_kept}})
        w.put<8>(v);
    w.put<1>(c.partitions.size());
    for (const auto& p : c.partitions) {
        w.text(p.session);
        w.put<8>(p.first);
        w.put<2>(p.instruments.size());
        for (const auto& i : p.instruments) {
            w.text(i.symbol);
            w.put<4>(i.book.max_orders);
            w.put<4>(static_cast<std::uint32_t>(i.book.price_lo.v));
            w.put<4>(static_cast<std::uint32_t>(i.book.price_hi.v));
            w.put<8>(i.book.id_lo.v);
            w.put<8>(i.book.id_hi.v);
        }
    }
    return std::move(w.out);
}
Result<JournalConfig> decode_config(wire::Bytes bytes) {
    wire::ByteReader r(bytes);
    JournalConfig c;
    c.id = r.get<8>();
    auto& l = c.limits;
    const std::uint64_t window = r.get<8>();
    if (window > (1U << 24U)) return fail(ErrorCode::InvalidConfig, "journal limits exceed what this build accepts");
    l.window = static_cast<std::size_t>(window);
    for (std::uint64_t* v : {&l.line_wait_ns, &l.retransmit_timeout_ns, &l.snapshot_timeout_ns, &l.silence_ns}) *v = r.get<8>();
    l.retransmit_attempts = static_cast<std::uint32_t>(r.get<8>());
    l.snapshot_attempts = static_cast<std::uint32_t>(r.get<8>());
    l.request_messages = static_cast<std::uint16_t>(r.get<8>());
    l.executions_kept = static_cast<std::uint32_t>(r.get<8>());
    if (l.executions_kept > (1U << 24U)) return fail(ErrorCode::InvalidConfig, "journal limits exceed what this build accepts");
    c.partitions.resize(static_cast<std::size_t>(r.get<1>()));
    for (auto& p : c.partitions) {
        p.session = r.text<10>();
        p.first = r.get<8>();
        const auto count = r.get<2>();
        if (!r.has(count, 36)) return fail(ErrorCode::MalformedFile, "journal configuration is cut short");
        p.instruments.resize(static_cast<std::size_t>(count));
        for (auto& i : p.instruments) {
            i.symbol = r.text<8>();
            i.book.max_orders = static_cast<std::uint32_t>(r.get<4>());
            i.book.price_lo = {static_cast<std::int32_t>(static_cast<std::uint32_t>(r.get<4>()))};
            i.book.price_hi = {static_cast<std::int32_t>(static_cast<std::uint32_t>(r.get<4>()))};
            i.book.id_lo = {r.get<8>()};
            i.book.id_hi = {r.get<8>()};
            if (const char* problem = i.book.problem()) return fail(ErrorCode::InvalidConfig, problem);
        }
    }
    if (!r.done() || c.partitions.empty()) return fail(ErrorCode::MalformedFile, "journal configuration does not decode");
    return c;
}

struct Header {
    std::uint32_t number = 0;
    std::uint64_t first = 0;
    CaptureMode mode{};
    wire::Bytes config;
    std::size_t size = 0;
};
bool parse_header(wire::Bytes b, Header& h) {
    wire::ByteReader r(b);
    const auto magic = r.text<8>();
    h.number = static_cast<std::uint32_t>(r.get<4>());
    h.first = r.get<8>();
    const auto mode = r.get<1>();
    h.config = r.raw(r.get<4>());
    h.size = kHeadFixed + h.config.size() + 4;
    const auto crc = r.get<4>();
    if (!r.ok() || magic != kMagic || (mode != 1 && mode != 2) || crc != crc32(b.data(), h.size - 4)) return false;
    h.mode = static_cast<CaptureMode>(mode);
    return true;
}

struct RecordView {
    std::uint8_t kind = 0;
    std::uint64_t ordinal = 0;
    Input input;
    std::size_t size = 0;
    std::uint32_t crc = 0;
};
bool parse_record(wire::Bytes b, std::size_t at, RecordView& out) {
    wire::ByteReader r(b.subspan(at));
    if (r.get<4>() != kSync) return false;
    const auto size = r.get<4>();
    out.kind = static_cast<std::uint8_t>(r.get<1>());
    out.input.partition = static_cast<std::uint8_t>(r.get<1>());
    out.input.line = static_cast<std::uint8_t>(r.get<1>());
    const auto zero = r.get<1>();
    out.ordinal = r.get<8>();
    out.input.at_ns = r.get<8>();
    out.input.attempt = r.get<8>();
    out.input.bytes = r.raw(size);
    out.crc = static_cast<std::uint32_t>(r.get<4>());
    if (!r.ok() || zero != 0) return false;
    out.size = kOverhead + static_cast<std::size_t>(size);
    if (crc32(b.data() + at + 4, out.size - 8) != out.crc) return false;
    out.input.kind = static_cast<InputKind>(out.kind);
    return (out.kind >= 1 && out.kind <= static_cast<std::uint8_t>(InputKind::Loss)) || out.kind == kCommit || out.kind == kEnd;
}

struct Scan {
    std::vector<std::size_t> offsets;
    std::size_t end = 0;       // first byte that is not part of a valid record
    bool complete = false;
    std::string corruption;
};
Scan scan(wire::Bytes b, const Header& h) {
    Scan s;
    std::size_t at = h.size;
    RecordView v;
    while (!s.complete && at < b.size() && parse_record(b, at, v) && v.ordinal == h.first + s.offsets.size()) {
        if (v.kind == kEnd) {
            s.complete = true;
            if (v.input.attempt != s.offsets.size()) s.corruption = "the end marker counts other records";
        } else if (v.kind != kCommit) {
            s.offsets.push_back(at);
        }
        at += v.size;
    }
    s.end = at;
    if (s.complete && at != b.size()) s.corruption = "data follows the end marker";
    if (s.complete || at == b.size()) return s;
    // Something unreadable follows. A marker behind it proves it was once safely on disk.
    for (std::size_t i = at; i + kOverhead <= b.size(); ++i)
        if (wire::load<4>(b, i) == kSync && parse_record(b, i, v) && (v.kind == kCommit || v.kind == kEnd)) {
            s.corruption = "committed data at byte " + std::to_string(at) + " is damaged";
            break;
        }
    return s;
}
}  // namespace

File::~File() {
    if (fd_ >= 0) ::close(fd_);
}

Result<std::vector<std::byte>> read_file(const fs::path& path) {
    std::error_code e;  // set for anything that is not a regular file, before open() could block on it
    const auto size = fs::file_size(path, e);
    if (e) return fail(ErrorCode::IoError, "cannot read " + path.filename().string() + ": " + e.message());
    const File f(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (f.get() < 0) return fail(ErrorCode::IoError, reason("cannot open", path));
    std::vector<std::byte> out(static_cast<std::size_t>(size));
    std::size_t used = 0;
    while (used < out.size()) {
        const ssize_t n = ::read(f.get(), out.data() + used, out.size() - used);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return fail(ErrorCode::IoError, reason("cannot read", path));
        if (n == 0) break;
        used += static_cast<std::size_t>(n);
    }
    out.resize(used);
    return out;
}

Result<bool> publish_file(const fs::path& path, wire::Bytes bytes) {
    fs::path partial = path;
    partial += ".partial";
    {
        const File f(::open(partial.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644));
        if (f.get() < 0 || !write_all(f.get(), bytes) || ::fsync(f.get()) != 0) return fail(ErrorCode::IoError, reason("cannot write", partial));
    }
    if (std::rename(partial.c_str(), path.c_str()) != 0 || !sync_directory(path.parent_path())) return fail(ErrorCode::IoError, reason("cannot publish", path));
    return true;
}

Result<JournalWriter> JournalWriter::create(const fs::path& dir, const JournalConfig& config, WriterOptions options) {
    std::error_code e;
    fs::create_directories(dir, e);
    if (e) return fail(ErrorCode::IoError, "cannot create " + dir.string() + ": " + e.message());
    if (fs::exists(segment_path(dir, 0))) return fail(ErrorCode::InvalidConfig, "the directory already holds a journal");
    JournalWriter w;
    w.dir_ = dir;
    w.config_ = encode_config(config);
    w.options_ = options;
    if (const auto checked = decode_config(w.config_); !checked) return fail(checked.error().code, checked.error().detail);
    if (const auto r = w.open_segment(); !r) return fail(r.error().code, r.error().detail);
    return w;
}

Result<JournalWriter> JournalWriter::resume(const fs::path& dir, WriterOptions options) {
    auto journal = Journal::open(dir);
    if (!journal) return fail(journal.error().code, journal.error().detail);
    JournalWriter w;
    w.dir_ = dir;
    w.config_ = encode_config(journal->config());
    w.options_ = options;
    w.options_.mode = journal->mode();
    w.next_ = journal->size();
    // The previous writer may have died before syncing its tail. What follows relies on it.
    const auto tail = segment_path(dir, journal->segments().back().number);
    const File last_segment(::open(tail.c_str(), O_RDONLY | O_CLOEXEC));
    if (last_segment.get() < 0 || ::fdatasync(last_segment.get()) != 0) return fail(ErrorCode::IoError, reason("cannot sync", tail));
    w.segment_ = journal->segments().back().number + 1;
    if (w.next_ > 0) {
        const auto last = journal->read(w.next_ - 1);
        if (!last) return fail(last.error().code, last.error().detail);
        w.last_at_ = last->at_ns;
    }
    if (const auto r = w.open_segment(); !r) return fail(r.error().code, r.error().detail);
    return w;
}

Result<bool> JournalWriter::broken(const std::string& what) {
    failed_ = true;
    return fail(ErrorCode::IoError, reason(what, segment_path(dir_, segment_)));
}

Result<bool> JournalWriter::open_segment() {
    const auto path = segment_path(dir_, segment_);
    wire::ByteWriter w;
    w.text(kMagic);
    w.put<4>(segment_);
    w.put<8>(next_);
    w.put<1>(static_cast<std::uint8_t>(options_.mode));
    w.put<4>(config_.size());
    w.raw(config_);
    w.put<4>(crc32(w.out.data(), w.out.size()));
    // The header is published whole, so no crash can leave a segment without one.
    if (auto r = publish_file(path, w.out); !r) {
        failed_ = true;
        return r;
    }
    file_ = File(::open(path.c_str(), O_WRONLY | O_APPEND | O_CLOEXEC));
    if (file_.get() < 0) return broken("cannot open");
    segment_first_ = next_;
    written_ = w.out.size();
    return true;
}

void JournalWriter::encode(std::uint8_t kind, const Input& input, std::uint64_t ordinal) {
    wire::ByteWriter w;
    w.out = std::move(buffer_);
    const std::size_t start = w.out.size();
    w.put<4>(kSync);
    w.put<4>(input.bytes.size());
    w.put<1>(kind);
    w.put<1>(input.partition);
    w.put<1>(input.line);
    w.put<1>(0);
    w.put<8>(ordinal);
    w.put<8>(input.at_ns);
    w.put<8>(input.attempt);
    w.raw(input.bytes);
    w.put<4>(crc32(w.out.data() + start + 4, w.out.size() - start - 4));
    buffer_ = std::move(w.out);
}

Result<bool> JournalWriter::drain() {
    if (failed_) return fail(ErrorCode::IoError, "the journal writer stopped after an earlier error");
    if (!write_all(file_.get(), buffer_)) return broken("cannot append to");
    // Starts write-back now, so commit() has less left to wait for. It promises nothing: only the
    // syncs in commit() and seal() do, and they also report any error of this write-back.
#ifndef __EMSCRIPTEN__  // its headers declare the call, but nothing implements it
    (void)::sync_file_range(file_.get(), 0, 0, SYNC_FILE_RANGE_WRITE);
#endif
    written_ += buffer_.size();
    buffer_.clear();
    return true;
}

Result<std::uint64_t> JournalWriter::append(const Input& input) {
    if (failed_) return fail(ErrorCode::IoError, "the journal writer stopped after an earlier error");
    if (input.kind < InputKind::Datagram || input.kind > InputKind::Rebuild || input.at_ns < last_at_ || input.bytes.size() > kMaxInputBytes)
        return fail(ErrorCode::InvalidField, "input has an unknown kind, runs back in time or is too large");
    const std::size_t size = kOverhead + input.bytes.size();
    if (!buffer_.empty() && buffer_.size() + size > options_.buffer_bytes) {
        if (options_.mode == CaptureMode::Sampled) {
            ++dropped_;
            ++unreported_;
            return next_;
        }
        ++stalls_;
        if (const auto r = drain(); !r) return fail(r.error().code, r.error().detail);
    }
    if (next_ > segment_first_ && written_ + buffer_.size() + size > options_.segment_bytes) {
        if (const auto r = seal(); !r) return fail(r.error().code, r.error().detail);
        ++segment_;
        if (const auto r = open_segment(); !r) return fail(r.error().code, r.error().detail);
    }
    last_at_ = input.at_ns;
    if (unreported_ != 0) encode(static_cast<std::uint8_t>(InputKind::Loss), {.at_ns = input.at_ns, .attempt = std::exchange(unreported_, 0), .bytes = {}}, next_++);
    encode(static_cast<std::uint8_t>(input.kind), input, next_);
    return next_++;
}

Result<bool> JournalWriter::commit() {
    if (auto r = drain(); !r) return r;
    if (::fdatasync(file_.get()) != 0) return broken("cannot sync");
    encode(kCommit, {.at_ns = last_at_, .bytes = {}}, next_);
    if (auto r = drain(); !r) return r;
    if (::fdatasync(file_.get()) != 0) return broken("cannot sync");
    return true;
}

Result<bool> JournalWriter::seal() {
    if (auto r = drain(); !r) return r;
    if (::fdatasync(file_.get()) != 0) return broken("cannot sync");
    encode(kEnd, {.at_ns = last_at_, .attempt = next_ - segment_first_, .bytes = {}}, next_);
    if (auto r = drain(); !r) return r;
    if (::fdatasync(file_.get()) != 0) return broken("cannot sync");
    return true;
}

Result<bool> JournalWriter::close() {
    auto r = seal();
    failed_ = true;  // nothing may follow the end marker
    return r;
}

Result<Journal> Journal::open(const fs::path& dir) {
    Journal j;
    j.dir_ = dir;
    std::vector<std::byte> config;
    for (std::uint32_t number = 0; fs::exists(segment_path(dir, number)); ++number) {
        const auto name = segment_path(dir, number).filename().string();
        const auto bytes = read_file(segment_path(dir, number));
        if (!bytes) return fail(bytes.error().code, bytes.error().detail);
        Header h;
        if (!parse_header(*bytes, h) || h.number != number) return fail(ErrorCode::MalformedFile, name + ": damaged header");
        if (number == 0) {
            auto c = decode_config(h.config);
            if (!c) return fail(c.error().code, name + ": " + c.error().detail);
            j.config_ = std::move(*c);
            j.mode_ = h.mode;
            config.assign(h.config.begin(), h.config.end());
        } else if (!std::ranges::equal(config, h.config) || h.mode != j.mode_) {
            return fail(ErrorCode::InvalidConfig, name + ": belongs to a journal with another configuration");
        }
        SegmentInfo info{.number = number, .first = h.first, .bytes = bytes->size()};
        RecordView end;
        if (bytes->size() >= h.size + kOverhead && parse_record(*bytes, bytes->size() - kOverhead, end) && end.kind == kEnd) {
            info.complete = true;
            info.count = end.input.attempt;
            if (end.ordinal != h.first + info.count) return fail(ErrorCode::MalformedFile, name + ": the end marker contradicts the header");
        } else {
            const Scan s = scan(*bytes, h);
            if (!s.corruption.empty()) return fail(ErrorCode::MalformedFile, name + ": " + s.corruption);
            info.count = s.offsets.size();
            info.dropped_bytes = bytes->size() - s.end;
        }
        if (h.first != j.size_) return fail(ErrorCode::MalformedFile, name + ": starts at input " + std::to_string(h.first) + ", expected " + std::to_string(j.size_));
        j.size_ += info.count;
        j.segments_.push_back(info);
    }
    if (j.segments_.empty()) return fail(ErrorCode::IoError, "no journal in " + dir.string());
    // A later segment that does not follow means one was lost, not that the journal is short.
    for (const auto& entry : fs::directory_iterator(dir)) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("segment-") && name.ends_with(".bfj") && name > segment_path(dir, j.segments_.back().number).filename().string())
            return fail(ErrorCode::MalformedFile, "a segment before " + name + " is missing");
    }
    return j;
}

Result<bool> Journal::load(std::uint64_t ordinal) {
    if (ordinal >= size_) return fail(ErrorCode::InvalidField, "input " + std::to_string(ordinal) + " is past the end of the journal");
    const auto after = std::ranges::upper_bound(segments_, ordinal, {}, &SegmentInfo::first);
    // Empty segments share their first ordinal with the next one; upper_bound lands behind them all.
    const auto index = static_cast<std::size_t>(after - segments_.begin()) - 1;
    if (index == loaded_) return true;
    loaded_ = ~std::size_t{0};
    const auto path = segment_path(dir_, segments_[index].number);
    auto bytes = read_file(path);
    if (!bytes) return fail(bytes.error().code, bytes.error().detail);
    bytes_ = std::move(*bytes);
    Header h;
    if (!parse_header(bytes_, h)) return fail(ErrorCode::MalformedFile, path.filename().string() + ": damaged header");
    Scan s = scan(bytes_, h);
    if (!s.corruption.empty() || s.offsets.size() != segments_[index].count)
        return fail(ErrorCode::MalformedFile, path.filename().string() + ": " + (s.corruption.empty() ? "holds fewer valid records than it declares" : s.corruption));
    offsets_ = std::move(s.offsets);
    loaded_ = index;
    return true;
}

Result<Input> Journal::read(std::uint64_t ordinal) {
    if (const auto r = load(ordinal); !r) return fail(r.error().code, r.error().detail);
    RecordView v;
    parse_record(bytes_, offsets_[static_cast<std::size_t>(ordinal - segments_[loaded_].first)], v);  // validated by load()
    return v.input;
}

Result<std::uint32_t> Journal::checksum(std::uint64_t ordinal) {
    if (const auto r = load(ordinal); !r) return fail(r.error().code, r.error().detail);
    RecordView v;
    parse_record(bytes_, offsets_[static_cast<std::size_t>(ordinal - segments_[loaded_].first)], v);
    return v.crc;
}

Result<std::uint64_t> Journal::count_until(std::uint64_t at_ns) {
    std::uint64_t low = 0;
    std::uint64_t high = size_;
    while (low < high) {
        const std::uint64_t middle = low + (high - low) / 2;
        const auto input = read(middle);
        if (!input) return fail(input.error().code, input.error().detail);
        if (input->at_ns <= at_ns) low = middle + 1;
        else high = middle;
    }
    return low;
}
}  // namespace bf::replay
