#include "bookforge/platform/arena.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <new>
#include <string>

namespace bf {

Arena::Arena(std::uint64_t bytes, PagePolicy policy) {
    constexpr std::uint64_t kLargest = sizeof(std::size_t) == 8 ? std::uint64_t{1} << 40U : std::uint64_t{1} << 30U;
    constexpr std::size_t kHuge = std::size_t{2} << 20U;
    const std::size_t page = policy == PagePolicy::Huge ? kHuge : static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));
    if (bytes == 0 || bytes > kLargest) throw std::bad_alloc();
    size_ = (static_cast<std::size_t>(bytes) + page - 1) / page * page;
    map_size_ = size_ + (policy == PagePolicy::Huge ? kHuge : 0);  // slack to align to 2 MiB
    map_ = ::mmap(nullptr, map_size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map_ == MAP_FAILED) throw std::bad_alloc();
    const auto address = reinterpret_cast<std::uintptr_t>(map_);
    base_ = static_cast<std::byte*>(map_) + ((address + page - 1) / page * page - address);
    // Opt out explicitly for ordinary pages, so a host with THP=always cannot blur the comparison.
    ::madvise(base_, size_, policy == PagePolicy::Huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
    for (std::size_t i = 0; i < size_; i += 4096) *const_cast<volatile std::byte*>(base_ + i) = std::byte{0};
}

Arena::~Arena() { ::munmap(map_, map_size_); }

void* Arena::take_raw(std::size_t bytes) {
    if (bytes > size_ - used_) {
        std::fputs("bookforge: arena size does not match component bytes()\n", stderr);
        std::abort();
    }
    void* p = base_ + used_;
    used_ += bytes;
    return p;
}

std::size_t Arena::huge_backed_bytes() const {
    std::ifstream smaps("/proc/self/smaps");
    const auto lo = reinterpret_cast<std::uintptr_t>(base_);
    std::string line;
    bool inside = false;
    std::size_t kib = 0;
    while (std::getline(smaps, line)) {
        unsigned long begin = 0, end = 0;
        if (std::sscanf(line.c_str(), "%lx-%lx ", &begin, &end) == 2) inside = begin < lo + size_ && end > lo;
        unsigned long n = 0;
        if (inside && std::sscanf(line.c_str(), "AnonHugePages: %lu kB", &n) == 1) kib += n;
    }
    return kib * 1024;
}

}  // namespace bf
