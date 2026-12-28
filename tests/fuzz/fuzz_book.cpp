// Arbitrary operation sequences on the engine book, the hand-written book and a layout that differs
// from the engine book in every policy. The readable reference decides.
#include "fuzz.hpp"

#include "bookforge/book/hand_ladder.hpp"
#include "bookforge/book/reference_book.hpp"
#include "bookforge/engine/engine_book.hpp"
using namespace bf;

using Contrast = layout::Book<layout::PagedIds, layout::CentredTree, layout::ChunkedQueue, layout::JoinedRecords>;

template <class Book>
static void same(const Book& b, const ReferenceBook& ref, const Event& e) {
    PROPERTY(b.live_orders() == ref.live_orders());
    for (const Side s : {Side::Bid, Side::Ask}) {
        LevelView x[4], y[4];
        const auto n = ref.depth(s, x);
        PROPERTY(b.top(s) == ref.top(s));
        PROPERTY(b.depth(s, y) == n && std::equal(x, x + n, y));
        PROPERTY(b.quantity_at(s, e.price) == ref.quantity_at(s, e.price));
    }
    for (const OrderId id : {e.order_id, e.new_order_id}) {
        PROPERTY(b.contains(id) == ref.contains(id));
        PROPERTY(b.order(id) == ref.order(id));
        PROPERTY(b.queue_ahead(id) == ref.queue_ahead(id));
    }
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    FuzzedDataProvider in(data, size);
    BookConfig c;
    c.max_orders = in.ConsumeIntegralInRange<std::uint32_t>(1, 96);
    c.price_lo = {in.ConsumeIntegralInRange<std::int32_t>(-100'000, 100'000)};
    c.price_hi = {c.price_lo.v + in.ConsumeIntegralInRange<std::int32_t>(0, 20'000)};
    c.id_lo = {in.ConsumeIntegralInRange<std::uint64_t>(0, 1000)};
    c.id_hi = {c.id_lo.v + in.ConsumeIntegralInRange<std::uint64_t>(0, 5000)};
    PROPERTY(c.problem() == nullptr);
    ReferenceBook ref(c);
    engine::EngineBook engine(c);
    HandLadder hand(c);
    Contrast contrast(c);
    // Small numbers around the bounds make orders meet; full-width values reach the refusals.
    const auto id = [&] { return in.ConsumeBool() ? c.id_lo.v + in.ConsumeIntegralInRange<std::uint64_t>(0, 63) : in.ConsumeIntegral<std::uint64_t>(); };
    const auto price = [&] { return in.ConsumeBool() ? c.price_lo.v + in.ConsumeIntegralInRange<std::int32_t>(-1, 200) : in.ConsumeIntegral<std::int32_t>(); };
    const auto quantity = [&] { return in.ConsumeBool() ? in.ConsumeIntegralInRange<std::uint32_t>(0, 9) : in.ConsumeIntegral<std::uint32_t>(); };
    for (std::uint64_t seq = 1; seq <= 2000 && in.remaining_bytes() > 0; ++seq) {
        Event e;
        switch (in.ConsumeIntegralInRange<int>(0, 7)) {
            case 0:
            case 1:
            case 2: e = make_add(seq, id(), in.ConsumeBool() ? Side::Bid : Side::Ask, price(), quantity()); break;
            case 3: e = make_reduce(seq, id(), quantity(), in.ConsumeBool() ? ReduceReason::Cancel : ReduceReason::Execute); break;
            case 4: e = make_delete(seq, id()); break;
            case 5:
            case 6: e = make_replace(seq, id(), id(), price(), quantity()); break;
            default: e = make_simple(seq, in.ConsumeIntegralInRange<int>(0, 15) == 0 ? EventKind::Clear : EventKind::Heartbeat); break;
        }
        const Outcome expected = ref.apply(e);
        PROPERTY(engine.apply(e) == expected);
        PROPERTY(hand.apply(e) == expected);
        PROPERTY(contrast.apply(e) == expected);
        same(engine, ref, e);
        same(hand, ref, e);
        same(contrast, ref, e);
    }
    const auto truth = ref.export_canonical();
    PROPERTY(engine.export_canonical() == truth && hand.export_canonical() == truth && contrast.export_canonical() == truth);
    PROPERTY(engine.validate().empty() && hand.validate().empty() && contrast.validate().empty());
    return 0;
}
