// Sequential big-endian encoding for the project's own files.
#pragma once
#include <array>
#include <vector>

#include "bookforge/wire/bytes.hpp"

namespace bf::wire {

class ByteWriter {
public:
    template <std::size_t N>
    void put(std::uint64_t v) {
        const std::size_t at = out.size();
        out.resize(at + N);
        store<N>(out, at, v);
    }
    template <std::size_t N>
    void text(const std::array<char, N>& s) {
        for (const char c : s) out.push_back(static_cast<std::byte>(c));
    }
    void raw(Bytes b) { out.insert(out.end(), b.begin(), b.end()); }
    std::vector<std::byte> out;
};

// Reading past the end yields zeros and clears ok(), so a decoder may check once per record.
// A count that sizes an allocation must go through has() first.
class ByteReader {
public:
    explicit ByteReader(Bytes b) : left_(b) {}
    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] bool done() const noexcept { return ok_ && left_.empty(); }
    [[nodiscard]] bool has(std::uint64_t count, std::size_t each) const noexcept { return ok_ && count <= left_.size() / each; }
    template <std::size_t N>
    std::uint64_t get() noexcept {
        const Bytes b = raw(N);
        return ok_ ? load<N>(b, 0) : 0;
    }
    template <std::size_t N>
    std::array<char, N> text() noexcept {
        std::array<char, N> s{};
        const Bytes b = raw(N);
        for (std::size_t i = 0; i < b.size(); ++i) s[i] = wire::text(b, i);
        return s;
    }
    Bytes raw(std::uint64_t n) noexcept {
        if (!ok_ || n > left_.size()) {
            ok_ = false;
            return {};
        }
        const Bytes b = left_.first(static_cast<std::size_t>(n));
        left_ = left_.subspan(b.size());
        return b;
    }

private:
    Bytes left_;
    bool ok_ = true;
};

}  // namespace bf::wire
