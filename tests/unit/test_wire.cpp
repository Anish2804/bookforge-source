#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "bftest.hpp"
#include "bookforge/wire/itch.hpp"
#include "bookforge/wire/mold.hpp"
using namespace bf;
using namespace bf::wire;

// Fixtures are written by hand from the specification's offset tables. Spaces separate fields.
static std::vector<std::byte> hex(std::string_view text) {
    std::vector<std::byte> out;
    int high = -1;
    for (const char c : text) {
        if (c == ' ') continue;
        const int v = c <= '9' ? c - '0' : c - 'A' + 10;
        if (high < 0) high = v;
        else {
            out.push_back(static_cast<std::byte>(high * 16 + v));
            high = -1;
        }
    }
    return out;
}
static const std::string kStock = "53494D4120202020";  // "SIMA    "
static ItchMessage decoded(const std::string& text) {
    ItchMessage m;
    const auto bytes = hex(text);
    CHECK_EQ(std::string(to_string(decode_itch(bytes, 7, m))), std::string("none"));
    return m;
}
static ItchError refused(const std::string& text) {
    ItchMessage m;
    m.type = '?';
    const auto bytes = hex(text);
    const auto e = decode_itch(bytes, 7, m);
    CHECK_EQ(m.type, '?');  // an error leaves the output untouched
    return e;
}

TEST(add_order_fields) {
    const auto m = decoded("41 0001 0002 000000000100 0000000000002329 42 00000064 " + kStock + " 000F4240");
    CHECK(m.effect == Effect::Book);
    CHECK(m.event.kind == EventKind::Add);
    CHECK_EQ(m.event.seq.v, 7U);
    CHECK_EQ(m.locate, 1U);
    CHECK_EQ(m.event.exchange_ns.v, 256U);
    CHECK_EQ(m.event.order_id.v, 9001U);
    CHECK(m.event.side == Side::Bid);
    CHECK_EQ(m.event.quantity.v, 100U);
    CHECK_EQ(m.event.price.v, 1000000);  // 100.0000
    CHECK(validate_shape(m.event) == nullptr);
    const auto attributed = decoded("46 0001 0002 000000000100 0000000000002329 53 00000064 " + kStock + " 000F4240 4E534451");
    CHECK(attributed.event.side == Side::Ask);
}
TEST(executions_reduce_the_order_and_keep_its_price) {
    const auto e = decoded("45 0001 0000 000000000001 0000000000002329 0000001E 0000000000000005");
    CHECK(e.event.kind == EventKind::Reduce && e.event.reason == ReduceReason::Execute);
    CHECK_EQ(e.event.quantity.v, 30U);
    CHECK_EQ(e.match, 5U);
    const auto c = decoded("43 0001 0000 000000000001 0000000000002329 0000001E 0000000000000005 4E 000F4241");
    CHECK(c.event.kind == EventKind::Reduce);
    CHECK(!c.printable);
    CHECK_EQ(c.execution_price.v, 1000001);
    CHECK_EQ(c.event.price.v, 0);  // the event carries no price, so a book cannot move the order
    CHECK(validate_shape(c.event) == nullptr);
}
TEST(cancel_delete_replace_fields) {
    const auto x = decoded("58 0001 0000 000000000001 0000000000002329 0000000A");
    CHECK(x.event.reason == ReduceReason::Cancel);
    CHECK_EQ(x.event.quantity.v, 10U);
    CHECK(decoded("44 0001 0000 000000000001 0000000000002329").event.kind == EventKind::Delete);
    const auto u = decoded("55 0001 0000 000000000001 0000000000002329 000000000000232A 00000032 000F4242");
    CHECK_EQ(u.event.order_id.v, 9001U);
    CHECK_EQ(u.event.new_order_id.v, 9002U);
    CHECK_EQ(u.event.quantity.v, 50U);
    CHECK_EQ(u.event.price.v, 1000002);
}
TEST(reports_never_carry_a_book_change) {
    const auto p = decoded("50 0001 0000 000000000001 0000000000000000 42 00000064 " + kStock + " 000F4240 0000000000000009");
    CHECK(p.effect == Effect::Trade);
    CHECK(!changes_book(p.event.kind));
    const auto q = decoded("51 0001 0000 000000000001 0000000000000064 " + kStock + " 000F4240 0000000000000009 4F");
    CHECK(q.effect == Effect::Report);
    const auto b = decoded("42 0001 0000 000000000001 0000000000000009");
    CHECK(b.effect == Effect::Report);
    CHECK_EQ(b.match, 9U);
}
TEST(session_directory_and_status) {
    CHECK_EQ(decoded("53 0000 0000 000000000001 43").code, 'C');
    const std::string directory = "52 0001 0000 000000000001 " + kStock + " 51 4E 00000064 4E 43 5A20 54 4E 4E 31 4E 00000000 4E";
    const auto r = decoded(directory);
    CHECK(r.effect == Effect::Directory);
    CHECK_EQ(std::string(r.symbol.data(), r.symbol.size()), std::string("SIMA    "));
    CHECK(decoded("48 0001 0000 000000000001 " + kStock + " 50 20 4C554450").event.status == TradingStatus::Halted);
    CHECK(decoded("48 0001 0000 000000000001 " + kStock + " 51 20 20202020").event.status == TradingStatus::QuoteOnly);
    CHECK(decoded("48 0001 0000 000000000001 " + kStock + " 54 20 20202020").event.status == TradingStatus::Trading);
}
TEST(malformed_messages_are_refused_with_a_reason) {
    CHECK(refused("") == ItchError::Empty);
    CHECK(refused("4A 0001") == ItchError::UnsupportedType);  // J exists only in later revisions
    CHECK(refused("44 0001 0000 000000000001 00000000000023") == ItchError::WrongLength);
    CHECK(refused("44 0001 0000 000000000001 0000000000002329 00") == ItchError::WrongLength);
    CHECK(refused("41 0001 0002 000000000100 0000000000002329 43 00000064 " + kStock + " 000F4240") == ItchError::BadSide);
    CHECK(refused("41 0001 0002 000000000100 0000000000002329 42 00000064 " + kStock + " 77359401") == ItchError::PriceOutOfRange);
    CHECK(refused("41 0000 0002 000000000100 0000000000002329 42 00000064 " + kStock + " 000F4240") == ItchError::ZeroLocate);
    CHECK(refused("44 0001 0000 4E94914F0000 0000000000002329") == ItchError::BadTimestamp);  // exactly 24 hours
    CHECK(refused("48 0001 0000 000000000001 " + kStock + " 5A 20 20202020") == ItchError::BadStatus);
    CHECK(refused("53 0000 0000 000000000001 5A") == ItchError::BadSystemCode);
    CHECK(refused("43 0001 0000 000000000001 0000000000002329 0000001E 0000000000000005 58 000F4241") == ItchError::BadPrintable);
}
TEST(encoding_inverts_decoding) {
    const Symbol symbol{'S', 'I', 'M', 'A', ' ', ' ', ' ', ' '};
    std::array<std::byte, kMaxItchMessage> out{};
    Event status = make_simple(4, EventKind::Status);
    status.status = TradingStatus::Halted;
    Event trade = make_simple(5, EventKind::Trade);
    trade.price = {3};
    trade.quantity = {4};
    for (Event e : {make_add(1, 5, Side::Ask, 2'000'000'000, 0xFFFFFFFF), make_reduce(2, ~0ULL, 7, ReduceReason::Cancel), make_reduce(2, 5, 7, ReduceReason::Execute),
                    make_delete(3, 5), make_replace(4, 5, 6, 0, 1), status, trade}) {
        e.instrument = {65535};
        e.exchange_ns = {kNanosPerDay - 1};
        ItchMessage m;
        CHECK(decode_itch(encode_itch(e, symbol, out), e.seq.v, m) == ItchError::None);
        CHECK(m.event == e);
    }
    CHECK(encode_itch(make_simple(1, EventKind::Clear), symbol, out).empty());
    ItchMessage m;
    CHECK(decode_itch(encode_directory(9, symbol, 1, out), 1, m) == ItchError::None && m.symbol == symbol && m.locate == 9);
    CHECK(decode_itch(encode_system('O', 1, out), 1, m) == ItchError::None && m.code == 'O');
}
TEST(directory_binds_a_locate_once) {
    std::array<std::byte, kMaxItchMessage> out{};
    const Symbol a{'A'};
    const Symbol b{'B'};
    const auto message = [&](Bytes bytes) {
        ItchMessage m;
        CHECK(decode_itch(bytes, 1, m) == ItchError::None);
        return m;
    };
    Event add = make_add(1, 5, Side::Ask, 1, 1);
    add.instrument = {3};
    Directory d;
    CHECK(d.observe(message(encode_itch(add, a, out))) == Directory::Check::Unlisted);
    CHECK(d.observe(message(encode_directory(3, a, 0, out))) == Directory::Check::Ok);
    CHECK(d.observe(message(encode_itch(add, a, out))) == Directory::Check::Ok);
    CHECK(d.observe(message(encode_itch(add, b, out))) == Directory::Check::Mismatch);
    CHECK(d.observe(message(encode_directory(3, b, 0, out))) == Directory::Check::Mismatch);
    CHECK(d.observe(message(encode_system('O', 0, out))) == Directory::Check::Ok);
    d.clear();
    CHECK(d.observe(message(encode_itch(add, a, out))) == Directory::Check::Unlisted);
}

static const std::string kHeader = "44454D4F303030303031 0000000000000065 ";  // DEMO000001, sequence 101
static FrameError frame_error(const std::string& text) {
    Frame f;
    return parse_frame(hex(text), f);
}
TEST(frame_exposes_numbered_messages) {
    const auto bytes = hex(kHeader + "0003 0002 AABB 0000 0001 CC");
    Frame f;
    REQUIRE(parse_frame(bytes, f) == FrameError::None);
    CHECK(f.kind == FrameKind::Data);
    CHECK_EQ(std::string(f.session.data(), 10), std::string("DEMO000001"));
    std::vector<std::pair<std::uint64_t, std::size_t>> seen;
    f.for_each([&](std::uint64_t seq, Bytes b) { seen.emplace_back(seq, b.size()); });
    CHECK(seen == (std::vector<std::pair<std::uint64_t, std::size_t>>{{101, 2}, {102, 0}, {103, 1}}));
}
TEST(control_frames_hold_no_messages) {
    Frame f;
    REQUIRE(parse_frame(hex(kHeader + "FFFF"), f) == FrameError::None);
    CHECK(f.kind == FrameKind::EndOfSession);
    int visited = 0;
    f.for_each([&](std::uint64_t, Bytes) { ++visited; });
    CHECK_EQ(visited, 0);
    REQUIRE(parse_frame(hex(kHeader + "0000"), f) == FrameError::None);
    CHECK(f.kind == FrameKind::Heartbeat);
    CHECK_EQ(f.first, 101U);
    CHECK(frame_error(kHeader + "0000 00") == FrameError::TrailingBytes);
    CHECK(frame_error(kHeader + "FFFF 0001 AA") == FrameError::TrailingBytes);
}
TEST(malformed_frames_are_refused_whole) {
    CHECK(frame_error("") == FrameError::ShortHeader);
    CHECK(frame_error(kHeader + "00") == FrameError::ShortHeader);
    CHECK(frame_error(kHeader + "0001") == FrameError::TruncatedBlock);
    CHECK(frame_error(kHeader + "0001 00") == FrameError::TruncatedBlock);
    CHECK(frame_error(kHeader + "0001 0003 AABB") == FrameError::TruncatedBlock);
    CHECK(frame_error(kHeader + "0002 0001 AA") == FrameError::TruncatedBlock);
    CHECK(frame_error(kHeader + "0001 0001 AA BB") == FrameError::TrailingBytes);
    CHECK(frame_error("44454D4F303030303031 FFFFFFFFFFFFFFFF 0001 0000") == FrameError::SequenceOverflow);
}
TEST(writer_and_parser_agree) {
    std::array<std::byte, 32> buffer{};
    const Session session{'D', 'E', 'M', 'O', '0', '0', '0', '0', '0', '1'};
    FrameWriter w(buffer, session);
    w.begin(101);
    CHECK(w.append(hex("AABB")));
    CHECK(w.append(hex("CC")));
    CHECK(!w.append(hex("0102030405")));  // 27 bytes used, 7 more needed
    CHECK(std::ranges::equal(w.finish(), hex(kHeader + "0002 0002 AABB 0001 CC")));
    CHECK(std::ranges::equal(w.control(FrameKind::EndOfSession, 101), hex(kHeader + "FFFF")));
}
TEST(request_round_trip) {
    std::array<std::byte, kMoldHeader> out{};
    write_request({{'D', 'E', 'M', 'O', '0', '0', '0', '0', '0', '1'}, 101, 5}, out);
    CHECK(std::ranges::equal(out, hex(kHeader + "0005")));
    RetransmitRequest r;
    CHECK(parse_request(out, r) == FrameError::None);
    CHECK_EQ(r.first, 101U);
    CHECK_EQ(r.count, 5U);
    CHECK(parse_request(hex(kHeader + "0005 00"), r) == FrameError::TrailingBytes);
    CHECK(parse_request(hex(kHeader), r) == FrameError::ShortHeader);
}
TEST(every_refusal_has_a_name) {
    CHECK(bftest::names_are_distinct(ItchError::ZeroLocate));
    CHECK(bftest::names_are_distinct(FrameError::SequenceOverflow));
}
TEST(messages_without_a_book_effect_are_accepted_at_their_exact_length) {
    for (const auto& [type, length] : {std::pair{"59", 20}, {"4C", 26}, {"56", 35}, {"57", 12}, {"4B", 28}, {"49", 50}, {"4E", 20}}) {
        std::string text = std::string(type) + "0000" + "0000" + "000000000001";
        text.resize(static_cast<std::size_t>(length) * 2, '0');
        CHECK(decoded(text).effect == Effect::Info);
        CHECK(refused(text + "00") == ItchError::WrongLength);
        CHECK(refused(text.substr(0, text.size() - 2)) == ItchError::WrongLength);
    }
}
TEST(what_the_format_cannot_carry_is_not_encoded) {
    const Symbol symbol{'S', 'I', 'M', 'A', ' ', ' ', ' ', ' '};
    std::array<std::byte, kMaxItchMessage> out{};
    for (const auto s : {TradingStatus::None, TradingStatus::Trading, TradingStatus::Halted, TradingStatus::QuoteOnly, TradingStatus::Closed}) {
        Event e = make_simple(1, EventKind::Status);
        e.status = s;
        e.instrument = {1};
        const auto bytes = encode_itch(e, symbol, out);
        CHECK_EQ(bytes.empty(), s == TradingStatus::None || s == TradingStatus::Closed);
        ItchMessage m;
        if (!bytes.empty()) CHECK(decode_itch(bytes, 1, m) == ItchError::None && m.event.status == s);
    }
}
TEST(frame_limits_hold) {
    const Session session{'D'};
    std::vector<std::byte> room(200'000);
    FrameWriter w(room, session);
    w.begin(1);
    CHECK(!w.append(Bytes(room).first(0x10000)));
    int appended = 0;
    while (w.append({})) ++appended;
    CHECK_EQ(appended, 0xFFFE);  // one more would read as the end of the session
    std::array<std::byte, kMoldHeader - 1> small{};
    CHECK(FrameWriter(small, session).control(FrameKind::Heartbeat, 1).empty());
    RetransmitRequest r;
    CHECK(parse_request(hex("44454D4F303030303031 FFFFFFFFFFFFFFFF 0001"), r) == FrameError::SequenceOverflow);
}
BFTEST_MAIN()
