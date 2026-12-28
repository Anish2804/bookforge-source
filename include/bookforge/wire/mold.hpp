// MoldUDP64 framing, checked against the Nasdaq specification V 1.00.
//
//   downstream  session[10] sequence[8] count[2] { length[2] data[length] } x count
//   request     session[10] sequence[8] count[2]
//
// Count 0 is a heartbeat and 0xFFFF ends the session. Both carry the next expected sequence and no
// message blocks. A frame is validated as a whole before any of its messages is exposed.
#pragma once
#include <array>

#include "bookforge/wire/bytes.hpp"

namespace bf::wire {

using Session = std::array<char, 10>;
inline constexpr std::size_t kMoldHeader = 20;
inline constexpr std::uint16_t kEndOfSession = 0xFFFF;

enum class FrameKind : std::uint8_t { Data, Heartbeat, EndOfSession };

enum class FrameError : std::uint8_t {
    None,
    ShortHeader,
    TruncatedBlock,   // a block runs past the end of the datagram
    TrailingBytes,    // bytes remain after the declared number of blocks
    SequenceOverflow  // first + count would wrap
};
const char* to_string(FrameError e) noexcept;

// Borrows the receive buffer: a Frame must not outlive it.
struct Frame {
    Session session{};
    std::uint64_t first = 0;  // for control frames, the next expected sequence
    std::uint16_t count = 0;  // number of message blocks; 0 for control frames
    FrameKind kind = FrameKind::Data;
    Bytes blocks;

    // Visits (sequence, message) in order.
    template <class F>
    void for_each(F&& f) const {
        std::size_t at = 0;
        for (std::uint64_t i = 0; i < count; ++i) {
            const auto length = static_cast<std::size_t>(load<2>(blocks, at));
            f(first + i, blocks.subspan(at + 2, length));
            at += 2 + length;
        }
    }
};

[[nodiscard]] FrameError parse_frame(Bytes datagram, Frame& out) noexcept;

struct RetransmitRequest {
    Session session{};
    std::uint64_t first = 0;
    std::uint16_t count = 0;
};
[[nodiscard]] FrameError parse_request(Bytes datagram, RetransmitRequest& out) noexcept;
void write_request(const RetransmitRequest& r, std::span<std::byte, kMoldHeader> out) noexcept;

// Packs consecutive messages into one caller-owned buffer.
class FrameWriter {
public:
    FrameWriter(std::span<std::byte> buffer, const Session& session) noexcept : buffer_(buffer), session_(session) {}

    void begin(std::uint64_t first) noexcept {
        first_ = first;
        count_ = 0;
        used_ = kMoldHeader;
    }
    // False when the message does not fit; the frame is unchanged and can be finished.
    [[nodiscard]] bool append(Bytes message) noexcept;
    [[nodiscard]] std::uint16_t count() const noexcept { return count_; }
    [[nodiscard]] Bytes finish() noexcept { return seal(count_); }
    [[nodiscard]] Bytes control(FrameKind kind, std::uint64_t next_expected) noexcept;

private:
    Bytes seal(std::uint16_t count) noexcept;
    std::span<std::byte> buffer_;
    Session session_;
    std::uint64_t first_ = 0;
    std::uint16_t count_ = 0;
    std::size_t used_ = kMoldHeader;
};

}  // namespace bf::wire
