#include "bookforge/domain/decimal.hpp"

#include <limits>

namespace bf {

const char* to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::MalformedNumber: return "malformed_number";
        case ErrorCode::NumericOverflow: return "numeric_overflow";
        case ErrorCode::InexactPrice: return "inexact_price";
        case ErrorCode::MalformedJson: return "malformed_json";
        case ErrorCode::UnknownField: return "unknown_field";
        case ErrorCode::MissingField: return "missing_field";
        case ErrorCode::UnsupportedSchema: return "unsupported_schema";
        case ErrorCode::UnsupportedKind: return "unsupported_kind";
        case ErrorCode::InvalidField: return "invalid_field";
        case ErrorCode::MalformedFile: return "malformed_file";
        case ErrorCode::IoError: return "io_error";
        case ErrorCode::InvalidConfig: return "invalid_config";
        case ErrorCode::InsufficientMemory: return "insufficient_memory";
    }
    return "unknown_error";
}

namespace {
constexpr bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

// value = value * 10 + digit, reporting overflow.
bool push_digit(std::uint64_t& value, char c) noexcept {
    std::uint64_t scaled = 0;
    if (__builtin_mul_overflow(value, std::uint64_t{10}, &scaled)) return false;
    return !__builtin_add_overflow(scaled, static_cast<std::uint64_t>(c - '0'), &value);
}
}  // namespace

Result<std::uint64_t> parse_u64(std::string_view text) {
    if (text.empty() || (text.size() > 1 && text.front() == '0')) return fail(ErrorCode::MalformedNumber, std::string(text));
    std::uint64_t value = 0;
    bool overflow = false;
    for (const char c : text) {
        if (!is_digit(c)) return fail(ErrorCode::MalformedNumber, std::string(text));
        overflow = overflow || !push_digit(value, c);
    }
    if (overflow) return fail(ErrorCode::NumericOverflow, std::string(text));
    return value;
}

Result<PriceTicks> parse_price(std::string_view text, unsigned tick_decimals, std::uint32_t tick) {
    if (tick == 0 || tick_decimals > 9) return fail(ErrorCode::InvalidConfig, "tick");
    const std::string original(text);
    const bool negative = !text.empty() && text.front() == '-';
    if (negative) text.remove_prefix(1);
    const auto dot = text.find('.');
    const auto whole = text.substr(0, dot);
    const auto fraction = dot == std::string_view::npos ? std::string_view{} : text.substr(dot + 1);
    if (whole.empty() || (dot != std::string_view::npos && fraction.empty())) return fail(ErrorCode::MalformedNumber, original);

    for (const char c : whole)
        if (!is_digit(c)) return fail(ErrorCode::MalformedNumber, original);
    for (const char c : fraction)
        if (!is_digit(c)) return fail(ErrorCode::MalformedNumber, original);

    std::uint64_t units = 0;
    bool overflow = false;
    for (const char c : whole) overflow = overflow || !push_digit(units, c);
    for (std::size_t i = 0; i < tick_decimals; ++i)
        overflow = overflow || !push_digit(units, i < fraction.size() ? fraction[i] : '0');
    if (overflow) return fail(ErrorCode::NumericOverflow, original);
    for (std::size_t i = tick_decimals; i < fraction.size(); ++i)
        if (fraction[i] != '0') return fail(ErrorCode::InexactPrice, original);
    if (units % tick != 0) return fail(ErrorCode::InexactPrice, original);

    const std::uint64_t ticks = units / tick;
    const std::uint64_t limit = std::uint64_t{std::numeric_limits<std::int32_t>::max()} + (negative ? 1U : 0U);
    if (ticks > limit) return fail(ErrorCode::NumericOverflow, original);
    const auto magnitude = static_cast<std::int64_t>(ticks);
    return PriceTicks{static_cast<std::int32_t>(negative ? -magnitude : magnitude)};
}

}  // namespace bf
