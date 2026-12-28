#include "bookforge/wire/mold.hpp"

#include <algorithm>
#include <limits>

namespace bf::wire {
namespace {
void read_session(Bytes b, Session& out) noexcept {
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = text(b, i);
}
void write_header(std::span<std::byte> out, const Session& session, std::uint64_t first, std::uint16_t count) noexcept {
    std::transform(session.begin(), session.end(), out.begin(), [](char c) { return static_cast<std::byte>(c); });
    store<8>(out, 10, first);
    store<2>(out, 18, count);
}
}  // namespace

const char* to_string(FrameError e) noexcept {
    switch (e) {
        case FrameError::None: return "none";
        case FrameError::ShortHeader: return "short_header";
        case FrameError::TruncatedBlock: return "truncated_block";
        case FrameError::TrailingBytes: return "trailing_bytes";
        case FrameError::SequenceOverflow: return "sequence_overflow";
    }
    return "unknown";
}

FrameError parse_frame(Bytes datagram, Frame& out) noexcept {
    if (datagram.size() < kMoldHeader) return FrameError::ShortHeader;
    Frame f;
    read_session(datagram, f.session);
    f.first = load<8>(datagram, 10);
    const auto count = static_cast<std::uint16_t>(load<2>(datagram, 18));
    f.blocks = datagram.subspan(kMoldHeader);
    if (count == 0 || count == kEndOfSession) {
        if (!f.blocks.empty()) return FrameError::TrailingBytes;
        f.kind = count == 0 ? FrameKind::Heartbeat : FrameKind::EndOfSession;
    } else {
        if (f.first > std::numeric_limits<std::uint64_t>::max() - count) return FrameError::SequenceOverflow;
        std::size_t at = 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (f.blocks.size() - at < 2) return FrameError::TruncatedBlock;
            const auto length = static_cast<std::size_t>(load<2>(f.blocks, at));
            if (f.blocks.size() - at - 2 < length) return FrameError::TruncatedBlock;
            at += 2 + length;
        }
        if (at != f.blocks.size()) return FrameError::TrailingBytes;
        f.count = count;
    }
    out = f;
    return FrameError::None;
}

FrameError parse_request(Bytes datagram, RetransmitRequest& out) noexcept {
    if (datagram.size() < kMoldHeader) return FrameError::ShortHeader;
    if (datagram.size() > kMoldHeader) return FrameError::TrailingBytes;
    RetransmitRequest r;
    read_session(datagram, r.session);
    r.first = load<8>(datagram, 10);
    r.count = static_cast<std::uint16_t>(load<2>(datagram, 18));
    if (r.first > std::numeric_limits<std::uint64_t>::max() - r.count) return FrameError::SequenceOverflow;
    out = r;
    return FrameError::None;
}

void write_request(const RetransmitRequest& r, std::span<std::byte, kMoldHeader> out) noexcept { write_header(out, r.session, r.first, r.count); }

bool FrameWriter::append(Bytes message) noexcept {
    // 0xFFFF is reserved for end of session, so a data frame holds at most 0xFFFE messages.
    if (count_ == kEndOfSession - 1 || message.size() > 0xFFFF || buffer_.size() < used_ + 2 + message.size()) return false;
    store<2>(buffer_, used_, message.size());
    std::copy(message.begin(), message.end(), buffer_.begin() + static_cast<std::ptrdiff_t>(used_ + 2));
    used_ += 2 + message.size();
    ++count_;
    return true;
}

Bytes FrameWriter::control(FrameKind kind, std::uint64_t next_expected) noexcept {
    begin(next_expected);
    return seal(kind == FrameKind::EndOfSession ? kEndOfSession : std::uint16_t{0});
}

Bytes FrameWriter::seal(std::uint16_t count) noexcept {
    if (buffer_.size() < kMoldHeader) return {};
    write_header(buffer_, session_, first_, count);
    return buffer_.first(used_);
}

}  // namespace bf::wire
