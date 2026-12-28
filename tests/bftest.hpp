// Minimal test harness: self-registration, non-fatal checks, and failure on zero tests.
#pragma once
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace bftest {
struct Case {
    const char* name;
    void (*fn)();
};
inline std::vector<Case>& cases() {
    static std::vector<Case> c;
    return c;
}
inline int& failures() {
    static int n = 0;
    return n;
}
inline long& checks() {
    static long n = 0;
    return n;
}
struct Register {
    Register(const char* name, void (*fn)()) { cases().push_back({name, fn}); }
};
template <class T>
std::string show(const T& v) {
    if constexpr (requires(std::ostream& o) { o << v; }) {
        std::ostringstream o;
        o << v;
        return o.str();
    } else if constexpr (requires { v.v; }) {
        return std::to_string(v.v);
    } else if constexpr (std::is_enum_v<T>) {
        return "enum " + std::to_string(static_cast<long>(v));
    } else {
        return "<value>";
    }
}
inline void report(const char* file, int line, const std::string& what) {
    ++failures();
    std::cerr << file << ':' << line << ": " << what << '\n';
}
inline int run(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : "";
    int ran = 0;
    int failed = 0;
    for (const auto& c : cases()) {
        if (std::strstr(c.name, filter) == nullptr) continue;
        const int before = failures();
        c.fn();
        ++ran;
        const bool ok = failures() == before;
        failed += ok ? 0 : 1;
        if (!ok) std::cerr << "FAILED " << c.name << '\n';
    }
    std::cout << "BFTEST {\"tests\":" << ran << ",\"failed\":" << failed << ",\"checks\":" << checks() << "}\n";
    if (ran == 0) std::cerr << "no tests matched\n";
    return (failed == 0 && ran > 0) ? 0 : 1;
}
// True when every value up to `last` has a name of its own and the value after it has none.
template <class E>
bool names_are_distinct(E last) {
    const auto count = static_cast<unsigned>(last) + 1;
    std::set<std::string> names;
    for (unsigned i = 0; i <= count; ++i) names.insert(to_string(static_cast<E>(i)));
    return names.size() == count + 1;
}
}  // namespace bftest

#define BF_CAT2(a, b) a##b
#define BF_CAT(a, b) BF_CAT2(a, b)
#define TEST(name)                                                  \
    static void name();                                             \
    static const bftest::Register BF_CAT(reg_, name){#name, &name}; \
    static void name()
#define CHECK(cond)                                                                 \
    do {                                                                            \
        ++bftest::checks();                                                         \
        if (!(cond)) bftest::report(__FILE__, __LINE__, "CHECK failed: " #cond);    \
    } while (false)
#define CHECK_EQ(a, b)                                                                                   \
    do {                                                                                                 \
        ++bftest::checks();                                                                              \
        const auto bf_a = (a);                                                                           \
        const auto bf_b = (b);                                                                           \
        if (!(bf_a == bf_b))                                                                             \
            bftest::report(__FILE__, __LINE__,                                                           \
                           "CHECK_EQ(" #a ", " #b "): " + bftest::show(bf_a) + " vs " + bftest::show(bf_b)); \
    } while (false)
#define REQUIRE(cond)                                                                \
    do {                                                                             \
        ++bftest::checks();                                                          \
        if (!(cond)) {                                                               \
            bftest::report(__FILE__, __LINE__, "REQUIRE failed: " #cond);            \
            return;                                                                  \
        }                                                                            \
    } while (false)
#define BFTEST_MAIN() \
    int main(int argc, char** argv) { return bftest::run(argc, argv); }
