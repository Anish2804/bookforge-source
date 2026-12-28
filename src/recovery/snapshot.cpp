#include "bookforge/recovery/snapshot.hpp"

#include <algorithm>

#include "bookforge/domain/event_file.hpp"

namespace bf::recovery {
namespace {
constexpr std::array<char, 8> kMagic{'B', 'F', 'S', 'N', 'A', 'P', '0', '1'};
constexpr std::size_t kHeader = 48;
constexpr std::size_t kInstrument = 19;
constexpr std::size_t kLevel = 16;
constexpr std::size_t kOrder = 12;
constexpr std::size_t kChecksum = 4;

class Writer {
public:
    template <std::size_t N>
    void put(std::uint64_t v) {
        const std::size_t at = out.size();
        out.resize(at + N);
        wire::store<N>(out, at, v);
    }
    template <std::size_t N>
    void text(const std::array<char, N>& s) {
        for (const char c : s) out.push_back(static_cast<std::byte>(c));
    }
    std::vector<std::byte> out;
};

// Callers check has() before get(), once per fixed-size record.
class Reader {
public:
    explicit Reader(wire::Bytes b) : left_(b) {}
    [[nodiscard]] bool has(std::size_t n) const noexcept { return left_.size() >= n; }
    [[nodiscard]] bool has(std::uint64_t count, std::size_t each) const noexcept { return count <= left_.size() / each; }
    template <std::size_t N>
    std::uint64_t get() noexcept {
        const auto v = wire::load<N>(left_, 0);
        left_ = left_.subspan(N);
        return v;
    }
    template <std::size_t N>
    std::array<char, N> text() noexcept {
        std::array<char, N> s;
        for (std::size_t i = 0; i < N; ++i) s[i] = wire::text(left_, i);
        left_ = left_.subspan(N);
        return s;
    }

private:
    wire::Bytes left_;
};

void put_levels(Writer& w, const std::vector<CanonicalLevel>& levels, Detail detail) {
    for (const auto& level : levels) {
        w.put<4>(static_cast<std::uint32_t>(level.price.v));
        w.put<8>(level.quantity.v);
        w.put<4>(level.orders.size());
        if (detail == Detail::Aggregate) continue;
        for (const auto& o : level.orders) {
            w.put<8>(o.id.v);
            w.put<4>(o.remaining.v);
        }
    }
}

bool read_levels(Reader& r, std::uint64_t count, Side side, std::vector<CanonicalLevel>& out) {
    if (!r.has(count, kLevel)) return false;
    out.resize(static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (!r.has(kLevel)) return false;
        auto& level = out[i];
        level.price = {static_cast<std::int32_t>(static_cast<std::uint32_t>(r.get<4>()))};
        level.quantity = {r.get<8>()};
        const auto orders = r.get<4>();
        if (i > 0 && (side == Side::Bid ? out[i - 1].price <= level.price : out[i - 1].price >= level.price)) return false;
        if (orders == 0 || !r.has(orders, kOrder)) return false;
        level.orders.resize(static_cast<std::size_t>(orders));
        std::uint64_t total = 0;
        for (auto& o : level.orders) {
            o.id = {r.get<8>()};
            o.remaining = {static_cast<std::uint32_t>(r.get<4>())};
            if (o.remaining.v == 0) return false;
            total += o.remaining.v;
        }
        if (total != level.quantity.v) return false;
    }
    return true;
}
}  // namespace

const char* to_string(SnapshotError e) noexcept {
    switch (e) {
        case SnapshotError::None: return "none";
        case SnapshotError::Truncated: return "truncated";
        case SnapshotError::BadMagic: return "bad_magic";
        case SnapshotError::BadChecksum: return "bad_checksum";
        case SnapshotError::AggregateOnly: return "aggregate_only";
        case SnapshotError::Malformed: return "malformed";
        case SnapshotError::WrongPartition: return "wrong_partition";
        case SnapshotError::WrongSession: return "wrong_session";
        case SnapshotError::TooOld: return "too_old";
        case SnapshotError::InstrumentMismatch: return "instrument_mismatch";
        case SnapshotError::Inconsistent: return "inconsistent";
        case SnapshotError::Superseded: return "superseded";
    }
    return "unknown";
}

std::vector<std::byte> encode_snapshot(const Snapshot& s, Detail detail) {
    Writer w;
    w.text(kMagic);
    w.put<2>(s.partition);
    w.put<1>(static_cast<std::uint8_t>(detail));
    w.put<1>(0);
    w.text(s.session);
    w.put<8>(s.next);
    w.put<8>(s.generation);
    w.put<8>(s.exchange_ns);
    w.put<2>(s.instruments.size());
    for (const auto& i : s.instruments) {
        w.put<2>(i.locate);
        w.text(i.symbol);
        w.put<1>(static_cast<std::uint8_t>(i.status));
        w.put<4>(i.book.bids.size());
        w.put<4>(i.book.asks.size());
        put_levels(w, i.book.bids, detail);
        put_levels(w, i.book.asks, detail);
    }
    w.put<4>(crc32(w.out.data(), w.out.size()));
    return std::move(w.out);
}

SnapshotError decode_snapshot(wire::Bytes bytes, Snapshot& out) {
    if (bytes.size() < kHeader + kChecksum) return SnapshotError::Truncated;
    const auto body = bytes.first(bytes.size() - kChecksum);
    Reader r(body);
    if (r.text<8>() != kMagic) return SnapshotError::BadMagic;
    if (crc32(body.data(), body.size()) != wire::load<4>(bytes, body.size())) return SnapshotError::BadChecksum;
    Snapshot s;
    s.partition = static_cast<std::uint16_t>(r.get<2>());
    const auto detail = r.get<1>();
    if (detail == static_cast<std::uint8_t>(Detail::Aggregate)) return SnapshotError::AggregateOnly;
    if (detail != static_cast<std::uint8_t>(Detail::Orders) || r.get<1>() != 0) return SnapshotError::Malformed;
    s.session = r.text<10>();
    s.next = r.get<8>();
    s.generation = r.get<8>();
    s.exchange_ns = r.get<8>();
    const auto count = r.get<2>();
    if (!r.has(count, kInstrument)) return SnapshotError::Malformed;
    s.instruments.resize(static_cast<std::size_t>(count));
    for (std::size_t i = 0; i < s.instruments.size(); ++i) {
        if (!r.has(kInstrument)) return SnapshotError::Malformed;
        auto& instrument = s.instruments[i];
        instrument.locate = static_cast<std::uint16_t>(r.get<2>());
        instrument.symbol = r.text<8>();
        const auto status = r.get<1>();
        const auto bids = r.get<4>();
        const auto asks = r.get<4>();
        if (instrument.locate == 0 || (i > 0 && instrument.locate <= s.instruments[i - 1].locate)) return SnapshotError::Malformed;
        if (status > static_cast<std::uint8_t>(TradingStatus::Closed)) return SnapshotError::Malformed;
        instrument.status = static_cast<TradingStatus>(status);
        if (!read_levels(r, bids, Side::Bid, instrument.book.bids) || !read_levels(r, asks, Side::Ask, instrument.book.asks)) return SnapshotError::Malformed;
    }
    if (r.has(1)) return SnapshotError::Malformed;
    out = std::move(s);
    return SnapshotError::None;
}
}  // namespace bf::recovery
