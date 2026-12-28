#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>

#include "bftest.hpp"
#include "bookforge/domain/event_file.hpp"
#include "bookforge/domain/event_json.hpp"
using namespace bf;

static const std::string kReduce =
    R"({"schema":"bf.event.v1","partition":"P","session":"DEMO000001","seq":"105","event_id":"P/105","instrument":"ALFA","kind":"reduce","reason":"cancel","order_id":"9001","quantity":"20","exchange_ns":"91000","clock_domain":"scenario-1"})";

static std::string with(std::string s, const std::string& from, const std::string& to) {
    const auto at = s.find(from);
    return at == std::string::npos ? "NOT FOUND" : s.replace(at, from.size(), to);
}
static ErrorCode code_of(const std::string& line) {
    auto r = parse_event_json(line);
    CHECK(!r.has_value());
    return r.has_value() ? ErrorCode::IoError : r.error().code;
}

TEST(parses_the_specified_example) {
    auto r = parse_event_json(kReduce);
    REQUIRE(r.has_value());
    CHECK_EQ(r->event.seq.v, 105U);
    CHECK_EQ(r->event.order_id.v, 9001U);
    CHECK_EQ(r->event.quantity.v, 20U);
    CHECK(r->event.reason == ReduceReason::Cancel);
    CHECK_EQ(r->instrument, std::string("ALFA"));
}
TEST(json_round_trips) {
    auto r = parse_event_json(kReduce);
    REQUIRE(r.has_value());
    auto again = parse_event_json(to_json(*r));
    REQUIRE(again.has_value());
    CHECK(again->event == r->event);
    CHECK_EQ(again->clock_domain, r->clock_domain);
}
TEST(large_ids_are_not_rounded) {
    auto r = parse_event_json(with(kReduce, "9001", "18446744073709551615"));
    REQUIRE(r.has_value());
    CHECK_EQ(r->event.order_id.v, 18446744073709551615ULL);
}
TEST(rejects_schema_violations) {
    CHECK(code_of(with(kReduce, "\"20\"", "20")) == ErrorCode::MalformedJson);
    CHECK(code_of(with(kReduce, "bf.event.v1", "bf.event.v2")) == ErrorCode::UnsupportedSchema);
    CHECK(code_of(with(kReduce, "\"kind\":\"reduce\"", "\"kind\":\"melt\"")) == ErrorCode::UnsupportedKind);
    CHECK(code_of(with(kReduce, "\"reason\":\"cancel\",", "")) == ErrorCode::MissingField);
    CHECK(code_of(with(kReduce, "\"reason\"", "\"price\":\"5\",\"reason\"")) == ErrorCode::UnknownField);
    CHECK(code_of(with(kReduce, "\"seq\":\"105\"", "\"seq\":\"105\",\"seq\":\"106\"")) == ErrorCode::MalformedJson);
    CHECK(code_of(with(kReduce, "\"20\"", "\"4294967296\"")) == ErrorCode::NumericOverflow);
    CHECK(code_of(with(kReduce, ",\"clock_domain\":\"scenario-1\"", "")) == ErrorCode::MissingField);
    CHECK(code_of(kReduce + "x") == ErrorCode::MalformedJson);
    CHECK(code_of("") == ErrorCode::MalformedJson);
}
TEST(shape_rejects_inapplicable_fields) {
    Event e = make_delete(1, 7);
    CHECK(validate_shape(e) == nullptr);
    e.price = {5};
    CHECK(validate_shape(e) != nullptr);
    e = make_add(1, 7, Side::Ask, 5, 5);
    CHECK(validate_shape(e) == nullptr);
    e.reason = ReduceReason::Execute;
    CHECK(validate_shape(e) != nullptr);
    e = make_reduce(1, 7, 5, ReduceReason::None);
    CHECK(validate_shape(e) != nullptr);
    CHECK(validate_shape(Event{}) != nullptr);
}

TEST(event_file_round_trip_and_corruption) {
    const auto path = (std::filesystem::temp_directory_path() / ("bf_test_" + std::to_string(::getpid()) + ".bfev")).string();
    EventFile f;
    f.config = {8, {-5}, {100}, {1}, {50}};
    f.events = {make_add(1, 7, Side::Bid, 5, 5), make_delete(2, 7)};
    REQUIRE(write_event_file(path, f).has_value());
    auto back = read_event_file(path);
    REQUIRE(back.has_value());
    CHECK(back->events == f.events);
    CHECK_EQ(back->config.price_lo.v, -5);

    std::string bytes;
    {
        std::ifstream in(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), {});
    }
    const auto rejects = [&](std::string damaged) {
        std::ofstream(path, std::ios::binary | std::ios::trunc) << damaged;
        return !read_event_file(path).has_value();
    };
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i >= 24 && i < 56 && !(i >= 36 && i < 40)) continue;  // config bounds: any in-range value is legal
        std::string damaged = bytes;
        damaged[i] = static_cast<char>(damaged[i] ^ 0x10);
        CHECK(rejects(damaged));
    }
    CHECK(rejects(bytes.substr(0, bytes.size() - 1)));
    CHECK(rejects(bytes + "x"));
    CHECK(rejects(bytes.substr(0, 10)));
    CHECK(!rejects(bytes));
    std::filesystem::remove(path);
}
TEST(every_kind_survives_a_json_round_trip) {
    const std::string head = R"({"schema":"bf.event.v1","partition":"p","session":"s","seq":"7","event_id":"e","kind":")";
    for (const std::string body : {R"(add","instrument":"X","order_id":"1","side":"ask","price":"-5","quantity":"9"})",
                                   R"(reduce","instrument":"X","order_id":"1","reason":"execute","quantity":"9"})",
                                   R"(delete","instrument":"X","order_id":"1"})",
                                   R"(replace","instrument":"X","order_id":"1","new_order_id":"2","price":"5","quantity":"9"})",
                                   R"(clear","instrument":"X"})", R"(status","instrument":"X","status":"halted"})",
                                   R"(trade","instrument":"X","price":"5","quantity":"9"})", R"(heartbeat"})", R"(session_change"})"}) {
        const auto parsed = parse_event_json(head + body);
        REQUIRE(parsed.has_value());
        CHECK_EQ(to_json(*parsed), head + body);
    }
}
TEST(json_strings_escape_and_reject) {
    const auto with_id = [](const std::string& id) {
        return parse_event_json(R"({"schema":"bf.event.v1","partition":"p","session":"s","seq":"7","event_id":")" + id + R"(","kind":"heartbeat"})");
    };
    const auto escaped = with_id(R"(a\"b\\c)");
    REQUIRE(escaped.has_value());
    CHECK_EQ(escaped->event_id, std::string(R"(a"b\c)"));
    const auto again = parse_event_json(to_json(*escaped));
    REQUIRE(again.has_value());
    CHECK_EQ(again->event_id, escaped->event_id);
    CHECK(!with_id(R"(a\u0041)").has_value());
    CHECK(!with_id("a\nb").has_value());
    CHECK(!parse_event_json(R"({"schema":"unterminated)").has_value());
    CHECK(!parse_event_json("{}").has_value());
    CHECK(!parse_event_json("").has_value());
}
TEST(fields_foreign_to_a_kind_are_rejected) {
    const auto rejects = [](Event e, auto change) {
        change(e);
        return validate_shape(e) != nullptr;
    };
    const Event beat = [] { Event e; e.kind = EventKind::Heartbeat; return e; }();
    CHECK(validate_shape(beat) == nullptr);
    CHECK(rejects(beat, [](Event& e) { e.order_id = {1}; }));
    CHECK(rejects(beat, [](Event& e) { e.new_order_id = {1}; }));
    CHECK(rejects(beat, [](Event& e) { e.price = {1}; }));
    CHECK(rejects(beat, [](Event& e) { e.quantity = {1}; }));
    CHECK(rejects(beat, [](Event& e) { e.side = Side::Ask; }));
    CHECK(rejects(beat, [](Event& e) { e.side = static_cast<Side>(2); }));
    CHECK(rejects(beat, [](Event& e) { e.reason = ReduceReason::Cancel; }));
    CHECK(rejects(beat, [](Event& e) { e.reason = static_cast<ReduceReason>(3); }));
    CHECK(rejects(beat, [](Event& e) { e.status = TradingStatus::Halted; }));
    CHECK(rejects(beat, [](Event& e) { e.status = static_cast<TradingStatus>(5); }));
    CHECK(rejects(beat, [](Event& e) { e.kind = static_cast<EventKind>(200); }));
}
TEST(error_codes_have_distinct_names) {
    std::set<std::string> names;
    for (int i = 0; i <= static_cast<int>(ErrorCode::InsufficientMemory); ++i) names.insert(to_string(static_cast<ErrorCode>(i)));
    CHECK_EQ(names.size(), static_cast<std::size_t>(ErrorCode::InsufficientMemory) + 1);
    CHECK(!names.contains("unknown_error"));
}
TEST(checksum_matches_the_published_vector_and_a_bitwise_version) {
    CHECK_EQ(crc32("123456789", 9), 0xCBF43926U);
    std::array<unsigned char, 80> data{};
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<unsigned char>(i * 37 + 11);
    for (std::size_t from = 0; from < 8; ++from)
        for (std::size_t size = 0; from + size <= data.size(); ++size) {
            std::uint32_t c = ~0U;
            for (std::size_t i = from; i < from + size; ++i) {
                c ^= data[i];
                for (int k = 0; k < 8; ++k) c = (c & 1U) != 0 ? 0xEDB88320U ^ (c >> 1U) : c >> 1U;
            }
            CHECK_EQ(crc32(data.data() + from, size), ~c);
            CHECK_EQ(crc32(data.data() + from + size / 2, size - size / 2, crc32(data.data() + from, size / 2)), ~c);
        }
}
TEST(every_violation_of_the_json_schema_is_named) {
    const auto code = [](const std::string& line) {
        const auto r = parse_event_json(line);
        return std::string(r ? "accepted" : to_string(r.error().code));
    };
    const std::string head = R"({"schema":"bf.event.v1","partition":"p","session":"s","seq":"7","event_id":"e","kind":")";
    const std::string good = head + R"(add","instrument":"X","order_id":"1","side":"ask","price":"5","quantity":"9"})";
    const auto with = [&](const std::string& from, const std::string& to) {
        std::string s = good;
        s.replace(s.find(from), from.size(), to);
        return code(s);
    };
    CHECK_EQ(code(good), std::string("accepted"));
    CHECK_EQ(code(" \t" + good + "\r\n"), std::string("accepted"));
    CHECK_EQ(code(good + "x"), std::string("malformed_json"));
    CHECK_EQ(code(good.substr(0, good.size() - 1)), std::string("malformed_json"));
    CHECK_EQ(code("{\"schema\""), std::string("malformed_json"));
    CHECK_EQ(code("{\"a\\"), std::string("malformed_json"));
    CHECK_EQ(code("{" + std::string(5000, ' ') + "}"), std::string("malformed_json"));
    CHECK_EQ(with("\"seq\"", "seq"), std::string("malformed_json"));
    CHECK_EQ(with("\"7\"", "7"), std::string("malformed_json"));
    CHECK_EQ(with("\"session\"", "\"partition\""), std::string("malformed_json"));
    CHECK_EQ(with("v1", "v2"), std::string("unsupported_schema"));
    CHECK_EQ(with("\"kind\"", "\"sort\""), std::string("missing_field"));
    CHECK_EQ(with("add", "burn"), std::string("unsupported_kind"));
    CHECK_EQ(with("add", ""), std::string("unsupported_kind"));
    CHECK_EQ(with("\"X\"", "\"\""), std::string("invalid_field"));
    CHECK_EQ(with("\"instrument\"", "\"ticker\""), std::string("missing_field"));
    CHECK_EQ(with("}", ",\"venue\":\"v\"}"), std::string("unknown_field"));
    CHECK_EQ(with("}", ",\"exchange_ns\":\"1\"}"), std::string("missing_field"));
    CHECK_EQ(with("}", ",\"exchange_ns\":\"1\",\"clock_domain\":\"utc\"}"), std::string("accepted"));
    CHECK_EQ(with("\"order_id\":\"1\"", "\"order_id\":\"one\""), std::string("malformed_number"));
    CHECK_EQ(with("\"9\"", "\"4294967296\""), std::string("numeric_overflow"));
    CHECK_EQ(with("\"9\"", "\"0\""), std::string("accepted"));  // refusing it is the book's decision
    CHECK_EQ(with("\"5\"", "\"5.5\""), std::string("inexact_price"));
    CHECK_EQ(with("ask", "buy"), std::string("invalid_field"));
    CHECK_EQ(code(head + R"(reduce","instrument":"X","order_id":"1","reason":"why","quantity":"9"})"), std::string("invalid_field"));
    CHECK_EQ(code(head + R"(status","instrument":"X","status":"open"})"), std::string("invalid_field"));
}
TEST(event_files_fail_cleanly_when_the_file_system_does) {
    const auto dir = std::filesystem::temp_directory_path() / ("bf_event_" + std::to_string(::getpid()));
    std::filesystem::create_directories(dir / "taken" / "inside");
    EventFile f;
    f.config = {8, {-5}, {100}, {1}, {50}};
    f.events = {make_add(1, 7, Side::Bid, 5, 5)};
    const auto failure = [](const auto& r) { return std::string(r ? "none" : to_string(r.error().code)); };
    CHECK_EQ(failure(read_event_file((dir / "absent").string())), std::string("io_error"));
    CHECK_EQ(failure(read_event_file(dir.string())), std::string("io_error"));
    CHECK_EQ(failure(write_event_file((dir / "absent" / "x").string(), f)), std::string("io_error"));
    CHECK_EQ(failure(write_event_file((dir / "taken").string(), f)), std::string("io_error"));
    // The checksum covers a record that no kind allows.
    f.events[0].reason = ReduceReason::Cancel;
    const auto path = (dir / "x").string();
    CHECK(write_event_file(path, f).has_value());
    CHECK_EQ(failure(read_event_file(path)), std::string("malformed_file"));
    f.config.max_orders = 0;
    CHECK(write_event_file(path, f).has_value());
    CHECK_EQ(failure(read_event_file(path)), std::string("invalid_config"));
    std::filesystem::remove_all(dir);
}
BFTEST_MAIN()
