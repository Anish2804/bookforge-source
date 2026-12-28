// Result<T>: std::expected where the standard library offers it, otherwise a minimal equivalent.
// Clang 18 with libstdc++ 13 does not expose std::expected, so the fallback is exercised in CI.
#pragma once
#include <string>
#include <utility>
#include <variant>
#include <version>
#if defined(__cpp_lib_expected)
#include <expected>
#endif

namespace bf {

enum class ErrorCode : unsigned char {
    MalformedNumber,
    NumericOverflow,
    InexactPrice,
    MalformedJson,
    UnknownField,
    MissingField,
    UnsupportedSchema,
    UnsupportedKind,
    InvalidField,
    MalformedFile,
    IoError,
    InvalidConfig,
    InsufficientMemory,
};

const char* to_string(ErrorCode code) noexcept;

struct Error {
    ErrorCode code;
    std::string detail;
};

#if defined(__cpp_lib_expected)
template <class T>
using Result = std::expected<T, Error>;
inline auto fail(ErrorCode code, std::string detail = {}) {
    return std::unexpected<Error>(Error{code, std::move(detail)});
}
#else
struct Failure {
    Error error;
};
template <class T>
class Result {
    std::variant<T, Error> value_;

public:
    Result(T value) : value_(std::in_place_index<0>, std::move(value)) {}
    Result(Failure f) : value_(std::in_place_index<1>, std::move(f.error)) {}
    [[nodiscard]] bool has_value() const noexcept { return value_.index() == 0; }
    explicit operator bool() const noexcept { return has_value(); }
    T& operator*() noexcept { return *std::get_if<0>(&value_); }
    const T& operator*() const noexcept { return *std::get_if<0>(&value_); }
    T* operator->() noexcept { return std::get_if<0>(&value_); }
    const T* operator->() const noexcept { return std::get_if<0>(&value_); }
    [[nodiscard]] const Error& error() const noexcept { return *std::get_if<1>(&value_); }
};
inline Failure fail(ErrorCode code, std::string detail = {}) {
    return Failure{Error{code, std::move(detail)}};
}
#endif

}  // namespace bf
