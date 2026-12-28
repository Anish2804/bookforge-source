#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>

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
BFTEST_MAIN()
