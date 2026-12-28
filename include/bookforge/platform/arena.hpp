// One contiguous, prefaulted mapping per book. All capacity is committed at construction, so the
// timed path neither allocates nor takes first-touch page faults.
#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>

namespace bf {

enum class PagePolicy : std::uint8_t { Ordinary, Huge };

template <class T>
constexpr std::uint64_t array_bytes(std::uint64_t n) noexcept {
    return (n * sizeof(T) + 63) / 64 * 64;  // every array starts on its own cache line
}

class Arena {
public:
    Arena(std::uint64_t bytes, PagePolicy policy);  // throws std::bad_alloc, also for a size this target cannot address
    ~Arena();
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    // Zero-filled storage. Aborts if a component under-reported its bytes(); that is a coding error.
    template <class T>
    T* take(std::uint64_t n) {  // the constructor has checked that the sum fits
        static_assert(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T> && alignof(T) <= 64);
        return static_cast<T*>(take_raw(static_cast<std::size_t>(array_bytes<T>(n))));
    }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] std::size_t used() const noexcept { return used_; }
    [[nodiscard]] std::span<const std::byte> bytes() const noexcept { return {base_, used_}; }
    // Bytes the kernel reports as backed by huge pages right now. A hint alone proves nothing.
    [[nodiscard]] std::size_t huge_backed_bytes() const;

private:
    void* take_raw(std::size_t bytes);
    std::byte* base_ = nullptr;
    std::size_t size_ = 0;
    std::size_t used_ = 0;
    void* map_ = nullptr;
    std::size_t map_size_ = 0;
};

}  // namespace bf
