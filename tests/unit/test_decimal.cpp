#include "bftest.hpp"
#include "bookforge/domain/decimal.hpp"
using namespace bf;

TEST(u64_accepts_full_range) {
    auto max = parse_u64("18446744073709551615");
    REQUIRE(max.has_value());
    CHECK_EQ(*max, 18446744073709551615ULL);
    CHECK_EQ(*parse_u64("0"), 0ULL);
}
TEST(u64_rejects_overflow_instead_of_wrapping) {
    for (auto text : {"18446744073709551616", "99999999999999999999", "100000000000000000000"}) {
        auto r = parse_u64(text);
        REQUIRE(!r.has_value());
        CHECK_EQ(r.error().code, ErrorCode::NumericOverflow);
    }
}
TEST(u64_rejects_malformed_text) {
    for (auto text : {"", "-1", "+1", " 1", "1 ", "01", "1.0", "0x1", "1e3"}) CHECK(!parse_u64(text).has_value());
}
TEST(price_converts_exactly) {
    CHECK_EQ(parse_price("123.45", 2, 1)->v, 12345);
    CHECK_EQ(parse_price("123.45", 2, 5)->v, 2469);
    CHECK_EQ(parse_price("-0.05", 2, 1)->v, -5);
    CHECK_EQ(parse_price("7", 2, 1)->v, 700);
    CHECK_EQ(parse_price("1.2300", 2, 1)->v, 123);
}
TEST(price_never_rounds) {
    CHECK_EQ(parse_price("1.231", 2, 1).error().code, ErrorCode::InexactPrice);
    CHECK_EQ(parse_price("1.23", 2, 5).error().code, ErrorCode::InexactPrice);
}
TEST(price_bounds_are_signed_32_bit) {
    CHECK_EQ(parse_price("2147483647", 0, 1)->v, 2147483647);
    CHECK_EQ(parse_price("-2147483648", 0, 1)->v, std::numeric_limits<std::int32_t>::min());
    CHECK_EQ(parse_price("2147483648", 0, 1).error().code, ErrorCode::NumericOverflow);
    CHECK_EQ(parse_price("-2147483649", 0, 1).error().code, ErrorCode::NumericOverflow);
    CHECK_EQ(parse_price("99999999999999999999", 4, 1).error().code, ErrorCode::NumericOverflow);
}
TEST(price_rejects_malformed_text) {
    for (auto text : {"", ".", "1.", ".5", "--1", "1.2.3", "1,5", "nan", "-"}) CHECK(!parse_price(text, 2, 1).has_value());
    CHECK(!parse_price("1", 2, 0).has_value());
}
TEST(a_tick_must_be_usable) {
    CHECK(!parse_price("1", 0, 0).has_value());
    CHECK(!parse_price("1", 10, 1).has_value());
    CHECK(!parse_price("99999999999999999999", 0, 1).has_value());
    CHECK(!parse_price("99999999999999999", 9, 1).has_value());
}
BFTEST_MAIN()
