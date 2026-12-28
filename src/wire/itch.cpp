#include "bookforge/wire/itch.hpp"

#include <algorithm>
#include <string_view>

namespace bf::wire {
namespace {

// Total length by type, from the specification's field tables. 0 marks an unsupported type.
constexpr std::size_t length_of(char type) noexcept {
    switch (type) {
        case 'S': return 12;
        case 'R': return 39;
        case 'H': return 25;
        case 'Y': return 20;
        case 'L': return 26;
        case 'V': return 35;
        case 'W': return 12;
        case 'K': return 28;
        case 'A': return 36;
        case 'F': return 40;
        case 'E': return 31;
        case 'C': return 36;
        case 'X': return 23;
        case 'D': return 19;
        case 'U': return 35;
        case 'P': return 44;
        case 'Q': return 40;
        case 'B': return 19;
        case 'I': return 50;
        case 'N': return 20;
        default: return 0;
    }
}
Symbol symbol_at(Bytes b, std::size_t at) noexcept {
    Symbol s;
    for (std::size_t i = 0; i < s.size(); ++i) s[i] = text(b, at + i);
    return s;
}
void put_symbol(std::span<std::byte> out, std::size_t at, const Symbol& s) noexcept {
    for (std::size_t i = 0; i < s.size(); ++i) out[at + i] = static_cast<std::byte>(s[i]);
}
void put_header(std::span<std::byte> out, char type, std::uint64_t locate, std::uint64_t ns) noexcept {
    std::fill(out.begin(), out.end(), std::byte{0});
    out[0] = static_cast<std::byte>(type);
    store<2>(out, 1, locate);
    store<6>(out, 5, ns);
}

}  // namespace

const char* to_string(ItchError e) noexcept {
    switch (e) {
        case ItchError::None: return "none";
        case ItchError::Empty: return "empty";
        case ItchError::UnsupportedType: return "unsupported_type";
        case ItchError::WrongLength: return "wrong_length";
        case ItchError::BadSide: return "bad_side";
        case ItchError::BadStatus: return "bad_status";
        case ItchError::BadSystemCode: return "bad_system_code";
        case ItchError::BadPrintable: return "bad_printable";
        case ItchError::PriceOutOfRange: return "price_out_of_range";
        case ItchError::BadTimestamp: return "bad_timestamp";
        case ItchError::ZeroLocate: return "zero_locate";
    }
    return "unknown";
}

ItchError decode_itch(Bytes b, std::uint64_t seq, ItchMessage& out) noexcept {
    if (b.empty()) return ItchError::Empty;
    ItchMessage m;
    m.type = text(b, 0);
    const std::size_t length = length_of(m.type);
    if (length == 0) return ItchError::UnsupportedType;
    if (b.size() != length) return ItchError::WrongLength;

    m.locate = static_cast<std::uint16_t>(load<2>(b, 1));
    const std::uint64_t ns = load<6>(b, 5);
    if (ns >= kNanosPerDay) return ItchError::BadTimestamp;
    Event& e = m.event;
    e.seq = {seq};
    e.exchange_ns = {ns};
    e.instrument = {m.locate};

    bool price_ok = true;
    const auto price_at = [&](std::size_t at) {
        const std::uint64_t raw = load<4>(b, at);
        price_ok = price_ok && raw <= kMaxItchPrice;
        return PriceTicks{static_cast<std::int32_t>(price_ok ? raw : 0)};
    };
    const auto quantity_at = [&](std::size_t at) { return Quantity{static_cast<std::uint32_t>(load<4>(b, at))}; };
    const auto named = [&](std::size_t at) {
        m.symbol = symbol_at(b, at);
        m.has_symbol = true;
    };

    switch (m.type) {
        case 'A':
        case 'F': {
            const char side = text(b, 19);
            if (side != 'B' && side != 'S') return ItchError::BadSide;
            m.effect = Effect::Book;
            e.kind = EventKind::Add;
            e.order_id = {load<8>(b, 11)};
            e.side = side == 'B' ? Side::Bid : Side::Ask;
            e.quantity = quantity_at(20);
            named(24);
            e.price = price_at(32);
            break;
        }
        case 'C': {
            const char printable = text(b, 31);
            if (printable != 'Y' && printable != 'N') return ItchError::BadPrintable;
            m.printable = printable == 'Y';
            m.execution_price = price_at(32);
            [[fallthrough]];
        }
        case 'E':
            m.effect = Effect::Book;
            e.kind = EventKind::Reduce;
            e.reason = ReduceReason::Execute;
            e.order_id = {load<8>(b, 11)};
            e.quantity = quantity_at(19);
            m.match = load<8>(b, 23);
            break;
        case 'X':
            m.effect = Effect::Book;
            e.kind = EventKind::Reduce;
            e.reason = ReduceReason::Cancel;
            e.order_id = {load<8>(b, 11)};
            e.quantity = quantity_at(19);
            break;
        case 'D':
            m.effect = Effect::Book;
            e.kind = EventKind::Delete;
            e.order_id = {load<8>(b, 11)};
            break;
        case 'U':
            m.effect = Effect::Book;
            e.kind = EventKind::Replace;
            e.order_id = {load<8>(b, 11)};
            e.new_order_id = {load<8>(b, 19)};
            e.quantity = quantity_at(27);
            e.price = price_at(31);
            break;
        case 'P':
            m.effect = Effect::Trade;
            e.kind = EventKind::Trade;
            e.quantity = quantity_at(20);
            named(24);
            e.price = price_at(32);
            m.match = load<8>(b, 36);
            break;
        case 'H': {
            m.effect = Effect::Status;
            e.kind = EventKind::Status;
            named(11);
            switch (text(b, 19)) {
                case 'H':
                case 'P': e.status = TradingStatus::Halted; break;
                case 'Q': e.status = TradingStatus::QuoteOnly; break;
                case 'T': e.status = TradingStatus::Trading; break;
                default: return ItchError::BadStatus;
            }
            break;
        }
        case 'S':
            m.effect = Effect::System;
            m.code = text(b, 11);
            if (std::string_view("OSQMEC").find(m.code) == std::string_view::npos) return ItchError::BadSystemCode;
            break;
        case 'R':
            m.effect = Effect::Directory;
            named(11);
            break;
        case 'Q':
            m.effect = Effect::Report;
            named(19);
            m.match = load<8>(b, 31);
            break;
        case 'B':
            m.effect = Effect::Report;
            m.match = load<8>(b, 11);
            break;
        default: m.effect = Effect::Info; break;
    }
    if (!price_ok) return ItchError::PriceOutOfRange;
    // S, V, W and K always carry locate 0. Everything else names a security.
    if (m.locate == 0 && m.effect != Effect::System && m.effect != Effect::Info) return ItchError::ZeroLocate;
    out = m;
    return ItchError::None;
}

Bytes encode_itch(const Event& e, const Symbol& symbol, std::span<std::byte, kMaxItchMessage> out) noexcept {
    const auto header = [&](char type) { put_header(out, type, e.instrument.v, e.exchange_ns.v); };
    const auto done = [&](char type) { return Bytes(out).first(length_of(type)); };
    switch (e.kind) {
        case EventKind::Add:
            header('A');
            store<8>(out, 11, e.order_id.v);
            out[19] = static_cast<std::byte>(e.side == Side::Bid ? 'B' : 'S');
            store<4>(out, 20, e.quantity.v);
            put_symbol(out, 24, symbol);
            store<4>(out, 32, static_cast<std::uint32_t>(e.price.v));
            return done('A');
        case EventKind::Reduce: {
            const char type = e.reason == ReduceReason::Execute ? 'E' : 'X';
            header(type);
            store<8>(out, 11, e.order_id.v);
            store<4>(out, 19, e.quantity.v);
            if (type == 'E') store<8>(out, 23, e.seq.v);  // the generator's match number
            return done(type);
        }
        case EventKind::Delete:
            header('D');
            store<8>(out, 11, e.order_id.v);
            return done('D');
        case EventKind::Replace:
            header('U');
            store<8>(out, 11, e.order_id.v);
            store<8>(out, 19, e.new_order_id.v);
            store<4>(out, 27, e.quantity.v);
            store<4>(out, 31, static_cast<std::uint32_t>(e.price.v));
            return done('U');
        case EventKind::Trade:
            header('P');
            out[19] = static_cast<std::byte>('B');  // always B since 07/14/2014
            store<4>(out, 20, e.quantity.v);
            put_symbol(out, 24, symbol);
            store<4>(out, 32, static_cast<std::uint32_t>(e.price.v));
            store<8>(out, 36, e.seq.v);
            return done('P');
        case EventKind::Status: {
            if (e.status != TradingStatus::Trading && e.status != TradingStatus::Halted && e.status != TradingStatus::QuoteOnly) return {};
            header('H');
            put_symbol(out, 11, symbol);
            out[19] = static_cast<std::byte>(e.status == TradingStatus::Trading ? 'T' : e.status == TradingStatus::Halted ? 'H' : 'Q');
            for (std::size_t i = 20; i < 25; ++i) out[i] = std::byte{' '};
            return done('H');
        }
        default: return {};
    }
}

Bytes encode_directory(std::uint16_t locate, const Symbol& symbol, std::uint64_t ns, std::span<std::byte, kMaxItchMessage> out) noexcept {
    put_header(out, 'R', locate, ns);
    std::fill(out.begin() + 11, out.begin() + 39, std::byte{' '});
    put_symbol(out, 11, symbol);
    store<4>(out, 21, 100);  // round lot
    out[25] = static_cast<std::byte>('N');
    out[29] = static_cast<std::byte>('T');  // authenticity: test, never live
    store<4>(out, 34, 0);
    return Bytes(out).first(length_of('R'));
}

Bytes encode_system(char code, std::uint64_t ns, std::span<std::byte, kMaxItchMessage> out) noexcept {
    put_header(out, 'S', 0, ns);
    out[11] = static_cast<std::byte>(code);
    return Bytes(out).first(length_of('S'));
}

Directory::Check Directory::observe(const ItchMessage& m) noexcept {
    if (m.locate == 0) return Check::Ok;
    const Symbol& known = symbols_[m.locate];
    if (m.effect == Effect::Directory && known == Symbol{}) bind(m.locate, m.symbol);
    if (known == Symbol{}) return Check::Unlisted;
    return m.has_symbol && m.symbol != known ? Check::Mismatch : Check::Ok;
}

}  // namespace bf::wire
