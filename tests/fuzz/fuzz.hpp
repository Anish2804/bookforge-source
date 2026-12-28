// Shared by the fuzz targets. A broken property aborts, so the fuzzer keeps the input that broke it.
#pragma once
#include <fuzzer/FuzzedDataProvider.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#include "bookforge/domain/event_file.hpp"
#include "bookforge/wire/bytes.hpp"

#define PROPERTY(condition)                                                              \
    do {                                                                                 \
        if (!(condition)) {                                                              \
            std::fprintf(stderr, "%s:%d: property broken: %s\n", __FILE__, __LINE__, #condition); \
            std::abort();                                                                \
        }                                                                                \
    } while (false)

namespace fuzz {
using Buffer = std::vector<std::byte>;

inline bf::wire::Bytes bytes(const std::uint8_t* data, std::size_t size) { return std::as_bytes(std::span(data, size)); }
inline Buffer take(FuzzedDataProvider& in, std::size_t most) {
    const auto v = in.ConsumeBytes<std::uint8_t>(in.ConsumeIntegralInRange<std::size_t>(0, most));
    const auto b = std::as_bytes(std::span(v));
    return {b.begin(), b.end()};
}
// Random bytes never carry a valid checksum. Repairing it lets the fuzzer reach the code behind.
inline void seal(std::span<std::byte> covered, std::span<std::byte, 4> crc) { bf::wire::store<4>(crc, 0, bf::crc32(covered.data(), covered.size())); }

// One private directory per process, in memory where possible.
inline const std::filesystem::path& scratch() {
    static const struct Dir {
        std::filesystem::path path;
        Dir() {
            const char* root = std::filesystem::exists("/dev/shm") ? "/dev/shm" : "/tmp";
            std::string pattern = std::string(root) + "/bf-fuzz-XXXXXX";
            if (mkdtemp(pattern.data()) == nullptr) std::abort();
            path = pattern;
        }
        ~Dir() { std::filesystem::remove_all(path); }
        Dir(const Dir&) = delete;
        Dir& operator=(const Dir&) = delete;
    } dir;
    return dir.path;
}
inline void put_file(const std::filesystem::path& p, bf::wire::Bytes b) {
    std::ofstream(p, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
}  // namespace fuzz

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);
