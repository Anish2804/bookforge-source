// Makes a partition's state visible to other threads after each input.
//
// Strategies read the latest view of an instrument. Observers get a sampled stream through a
// bounded ring: when it is full the sample is dropped and counted, so no observer can delay the
// partition. `ordinal` counts publications, which lets a reader measure what it did not see.
#pragma once
#include <memory>

#include "bookforge/concurrent/published.hpp"
#include "bookforge/recovery/partition.hpp"

namespace bf::engine {

struct InstrumentView {
    std::uint64_t ordinal = 0;
    std::uint64_t next = 0;  // first sequence not applied
    std::uint64_t generation = 0;
    std::uint64_t exchange_ns = 0;
    LevelView bid{}, ask{};  // count 0: that side is empty
    std::uint16_t instrument = 0;
    recovery::FeedState state{};
    TradingStatus status{};
};

struct ObserverFeed {
    explicit ObserverFeed(std::size_t capacity, std::uint32_t every) : ring(capacity), sample_every(every < 1 ? 1 : every) {}
    SpscRing<InstrumentView> ring;
    std::uint32_t sample_every;                // publications per sample
    std::atomic<std::uint64_t> offered{0};     // written by the partition's thread only
    std::atomic<std::uint64_t> dropped{0};
};

class Publisher {
public:
    explicit Publisher(std::size_t instruments, ObserverFeed* observer = nullptr)
        : views_(std::make_unique<Published<InstrumentView>[]>(instruments)), instruments_(instruments), observer_(observer) {}

    template <class Book>
    void publish(const recovery::Partition<Book>& p) noexcept {
        ++ordinal_;
        const bool sample = observer_ != nullptr && ordinal_ % observer_->sample_every == 0;
        const recovery::PartitionView& v = p.view();
        for (std::size_t i = 0; i < instruments_; ++i) {
            const Book& b = p.book(i);
            const InstrumentView out{ordinal_, v.next, v.generation, v.exchange_ns, b.top(Side::Bid).value_or(LevelView{}), b.top(Side::Ask).value_or(LevelView{}),
                                     static_cast<std::uint16_t>(i), v.state, v.status[i]};
            views_[i].store(out);
            if (sample) offer(out);
        }
    }
    // Readable from any thread.
    [[nodiscard]] const Published<InstrumentView>& view(std::size_t instrument) const noexcept { return views_[instrument]; }

private:
    void offer(const InstrumentView& v) noexcept {
        const auto bump = [](std::atomic<std::uint64_t>& n) { n.store(n.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed); };
        bump(observer_->offered);
        if (InstrumentView* slot = observer_->ring.claim()) {
            *slot = v;
            observer_->ring.publish();
        } else {
            bump(observer_->dropped);
        }
    }
    std::unique_ptr<Published<InstrumentView>[]> views_;
    std::size_t instruments_;
    ObserverFeed* observer_;
    std::uint64_t ordinal_ = 0;
};

}  // namespace bf::engine
