// bf_wire: decodes a file of recorded MoldUDP64 datagrams and prints one line per finding.
//   bf_wire CAPTURE      records are a 4-byte big-endian length followed by that many bytes
// Output lines match reference/itch.py byte for byte; the wire gate compares them.
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

#include "bookforge/wire/itch.hpp"
#include "bookforge/wire/mold.hpp"

namespace {
void print(std::uint64_t seq, bf::wire::Bytes bytes) {
    bf::wire::ItchMessage m;
    std::cout << seq;
    if (const auto e = bf::wire::decode_itch(bytes, seq, m); e != bf::wire::ItchError::None) {
        std::cout << " error " << bf::wire::to_string(e) << '\n';
        return;
    }
    const bf::Event& e = m.event;
    std::cout << ' ' << m.type << " locate=" << m.locate << " ns=" << e.exchange_ns.v;
    if (m.effect == bf::wire::Effect::Book || m.effect == bf::wire::Effect::Status || m.effect == bf::wire::Effect::Trade)
        std::cout << " kind=" << static_cast<int>(e.kind) << " id=" << e.order_id.v << " new=" << e.new_order_id.v << " side=" << static_cast<int>(e.side)
                  << " price=" << e.price.v << " qty=" << e.quantity.v << " reason=" << static_cast<int>(e.reason) << " status=" << static_cast<int>(e.status);
    if (m.code != 0) std::cout << " code=" << m.code;
    if (m.has_symbol) {
        std::cout << " symbol=" << std::hex;
        for (const char c : m.symbol) std::cout << (static_cast<unsigned>(static_cast<unsigned char>(c)) >> 4U) << (static_cast<unsigned>(c) & 0xFU);
        std::cout << std::dec;
    }
    if (m.match != 0) std::cout << " match=" << m.match;
    if (m.type == 'C') std::cout << " printable=" << m.printable << " at=" << m.execution_price.v;
    std::cout << '\n';
}
}  // namespace

int main(int argc, char** argv) {
    std::ifstream in(argc == 2 ? argv[1] : "", std::ios::binary);
    if (!in) {
        std::cerr << "usage: bf_wire CAPTURE\n";
        return 2;
    }
    const std::vector<char> raw{std::istreambuf_iterator<char>(in), {}};
    const auto file = std::as_bytes(std::span(raw));
    for (std::size_t at = 0; at < file.size();) {
        if (file.size() - at < 4 || file.size() - at - 4 < bf::wire::load<4>(file, at)) {
            std::cerr << "bf_wire: capture ends inside a record\n";
            return 2;
        }
        const auto length = static_cast<std::size_t>(bf::wire::load<4>(file, at));
        bf::wire::Frame f;
        const auto error = bf::wire::parse_frame(file.subspan(at + 4, length), f);
        at += 4 + length;
        if (error != bf::wire::FrameError::None) std::cout << "frame error " << bf::wire::to_string(error) << '\n';
        else {
            std::cout << "frame " << static_cast<int>(f.kind) << " first=" << f.first << " count=" << f.count << '\n';
            f.for_each(print);
        }
    }
    return std::cout.flush() ? 0 : 2;
}
