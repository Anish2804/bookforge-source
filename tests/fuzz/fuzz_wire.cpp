// Datagram framing, message decoding and retransmission requests.
#include "fuzz.hpp"

#include "bookforge/wire/itch.hpp"
#include "bookforge/wire/mold.hpp"
using namespace bf;

static void check_message(std::uint64_t seq, wire::Bytes message) {
    wire::ItchMessage m;
    if (wire::decode_itch(message, seq, m) != wire::ItchError::None) return;
    if (m.effect != wire::Effect::Book && m.effect != wire::Effect::Status && m.effect != wire::Effect::Trade) return;
    PROPERTY(m.event.seq.v == seq);
    PROPERTY(validate_shape(m.event) == nullptr);
    std::array<std::byte, wire::kMaxItchMessage> out{};
    const auto again = wire::encode_itch(m.event, m.symbol, out);
    if (again.empty()) return;  // no ITCH form, for example an execution identified only by its match number
    wire::ItchMessage twice;
    PROPERTY(wire::decode_itch(again, seq, twice) == wire::ItchError::None);
    PROPERTY(twice.event == m.event);
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const auto in = fuzz::bytes(data, size);
    wire::Frame f;
    if (wire::parse_frame(in, f) == wire::FrameError::None) {
        std::size_t covered = wire::kMoldHeader;
        std::uint64_t expected = f.first;
        fuzz::Buffer buffer(size);
        wire::FrameWriter w(buffer, f.session);
        w.begin(f.first);
        f.for_each([&](std::uint64_t seq, wire::Bytes message) {
            PROPERTY(seq == expected++);
            covered += 2 + message.size();
            PROPERTY(w.append(message));
            check_message(seq, message);
        });
        PROPERTY(covered == size);
        const auto again = f.kind == wire::FrameKind::Data ? w.finish() : w.control(f.kind, f.first);
        PROPERTY(std::ranges::equal(again, in));
    }
    wire::RetransmitRequest r;
    if (wire::parse_request(in, r) == wire::FrameError::None) {
        std::array<std::byte, wire::kMoldHeader> out{};
        wire::write_request(r, out);
        PROPERTY(std::ranges::equal(out, in));
    }
    check_message(1, in);
    return 0;
}
