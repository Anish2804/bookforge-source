// The snapshot format is canonical, so an accepted snapshot must encode to the bytes it came from.
#include "fuzz.hpp"

#include "bookforge/recovery/snapshot.hpp"
using namespace bf;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    recovery::Snapshot s;
    const auto raw = fuzz::bytes(data, size);
    (void)recovery::decode_snapshot(raw, s);
    fuzz::Buffer sealed(raw.begin(), raw.end());
    sealed.resize(size + 4);
    fuzz::seal(std::span(sealed).first(size), std::span(sealed).last<4>());
    if (recovery::decode_snapshot(sealed, s) == recovery::SnapshotError::None) PROPERTY(recovery::encode_snapshot(s) == sealed);
    return 0;
}
