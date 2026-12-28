#include "bookforge/lab/generator.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>

#include "bookforge/domain/decimal.hpp"

namespace bf::lab {
namespace {

__extension__ typedef unsigned __int128 Wide;

struct Rng {  // splitmix64
    std::uint64_t state;
    std::uint64_t next() noexcept {
        std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }
    std::uint64_t below(std::uint64_t n) noexcept {
        return static_cast<std::uint64_t>((static_cast<Wide>(next()) * n) >> 64U);
    }
};
struct LiveOrder {
    std::uint64_t id;
    Side side;
};

class Generator {
public:
    Generator(const WorkloadParams& p, std::uint64_t seed)
        : p_(p), rng_{seed}, half_width_(p["half_width"]), near_(p["near"] != 0), lo_(static_cast<std::int64_t>(p["price_lo"])),
          hi_(static_cast<std::int64_t>(p["price_hi"])), mid_((lo_ + hi_) / 2),
          book_({static_cast<std::uint32_t>(p["max_orders"]), {static_cast<std::int32_t>(lo_)}, {static_cast<std::int32_t>(hi_)}, {1}, {~0ULL}}) {
        live_.reserve(static_cast<std::size_t>(p["max_orders"]));
    }

    EventFile run(std::uint64_t events) {
        EventFile file;
        file.events.reserve(static_cast<std::size_t>(p_["live"] + events));
        while (live_.size() < p_["live"]) emit(file, add());
        file.prefill = file.events.size();
        for (std::uint64_t i = 0; i < events; ++i) emit(file, choose());
        file.config = {static_cast<std::uint32_t>(p_["max_orders"]), {static_cast<std::int32_t>(lo_)}, {static_cast<std::int32_t>(hi_)}, {1}, {1}};
        // The declared ID bound is the next power of two above the last assigned ID.
        std::uint64_t bound = 1;
        while (bound < last_id_ && bound < (1ULL << 63U)) bound <<= 1U;
        file.config.id_hi = {bound};
        return file;
    }
    const ReferenceBook& book() const { return book_; }
    std::map<std::string, std::uint64_t> counts;

private:
    std::uint64_t new_id() { return last_id_ += 1 + (p_["id_stride"] > 1 ? rng_.below(2 * p_["id_stride"] - 1) : 0); }

    std::int32_t price(Side side) {
        std::int64_t distance = 0;
        if (p_["far_permille"] != 0 && rng_.below(1000) < p_["far_permille"]) {
            distance = static_cast<std::int64_t>(rng_.below(p_["far_ticks"]));
            ++counts["far_prices"];
        } else {
            distance = static_cast<std::int64_t>(rng_.below(half_width_));
            // Taking the smallest of three draws concentrates flow at the touch.
            if (near_) distance = std::min({distance, static_cast<std::int64_t>(rng_.below(half_width_)), static_cast<std::int64_t>(rng_.below(half_width_))});
        }
        const std::int64_t raw = side == Side::Bid ? mid_ - distance : mid_ + 1 + distance;
        return static_cast<std::int32_t>(std::clamp(raw, side == Side::Bid ? lo_ : mid_ + 1, side == Side::Bid ? mid_ : hi_));
    }
    std::uint32_t quantity() { return static_cast<std::uint32_t>(1 + rng_.below(10)) * 100U; }

    Event add() {
        // Each draw is its own statement here and in replace. Inside an argument list the compiler picks
        // the order, and a seed would name different data in different builds.
        const auto side = static_cast<Side>(rng_.below(2));
        const auto size = quantity();
        const auto at = price(side);
        const auto e = make_add(0, new_id(), side, at, size);
        where_[e.order_id.v] = live_.size();
        live_.push_back({e.order_id.v, side});
        ++counts["add"];
        return e;
    }
    void forget(std::uint64_t id) {
        const auto it = where_.find(id);
        const std::size_t i = it->second;
        where_.erase(it);
        if (i + 1 != live_.size()) {
            live_[i] = live_.back();
            where_[live_[i].id] = i;
        }
        live_.pop_back();
    }

    Event choose() {
        drift();
        const std::uint64_t live = live_.size();
        const std::uint64_t target = p_["live"];
        // Hold occupancy inside a band around the target without distorting the mix within it.
        const std::uint64_t slack = std::max<std::uint64_t>(4, std::min(target / 50, p_["max_orders"] - target));
        std::uint64_t roll = rng_.below(1000);
        const bool must_add = live == 0 || live + slack <= target;
        const bool must_remove = live >= target + slack || live >= p_["max_orders"];
        if (must_add || (!must_remove && roll < p_["add"])) return add();
        const std::uint64_t others = 1000 - p_["add"];
        roll = rng_.below(others);
        const auto within = [&roll](std::uint64_t share) {
            if (roll < share) return true;
            roll -= share;
            return false;
        };
        // The book is non-empty here (an empty one must add) and live_ mirrors it, so both lookups succeed.
        // NOLINTBEGIN(bugprone-unchecked-optional-access)
        if (within(p_["execute_full"])) {
            const auto side = static_cast<Side>(rng_.below(2));
            auto front = book_.front(side);
            if (!front) front = book_.front(side == Side::Bid ? Side::Ask : Side::Bid);
            const auto remaining_front = book_.order(*front)->remaining.v;
            forget(front->v);
            ++counts["execute_full"];
            return make_reduce(0, front->v, remaining_front, ReduceReason::Execute);
        }
        const std::size_t pick = static_cast<std::size_t>(rng_.below(live_.size()));
        const std::uint64_t id = live_[pick].id;
        const std::uint32_t remaining = book_.order({id})->remaining.v;
        // NOLINTEND(bugprone-unchecked-optional-access)
        if (within(p_["delete"])) {
            forget(id);
            ++counts["delete"];
            return make_delete(0, id);
        }
        if (within(p_["cancel_full"])) {
            forget(id);
            ++counts["cancel_full"];
            return make_reduce(0, id, remaining, ReduceReason::Cancel);
        }
        if (within(p_["reduce"]) && remaining > 1) {
            ++counts["reduce"];
            const auto why = rng_.below(2) == 0 ? ReduceReason::Cancel : ReduceReason::Execute;
            return make_reduce(0, id, static_cast<std::uint32_t>(1 + rng_.below(remaining - 1)), why);
        }
        ++counts["replace"];
        live_[pick].id = new_id();
        where_.erase(id);
        where_[live_[pick].id] = pick;
        const auto size = quantity();
        const auto at = price(live_[pick].side);
        return make_replace(0, id, live_[pick].id, at, size);
    }
    // The mid price may only move into an empty touch, so the book never crosses.
    void drift() {
        if (rng_.below(64) != 0) return;
        const bool up = rng_.below(2) == 0;
        const auto top = book_.top(up ? Side::Ask : Side::Bid);
        if (up && mid_ + 2 <= hi_ && (!top || top->price.v > mid_ + 1)) ++mid_;
        if (!up && mid_ - 1 >= lo_ && (!top || top->price.v < mid_)) --mid_;
    }

    void emit(EventFile& file, Event e) {
        const std::uint64_t n = file.events.size();
        const bool burst = p_["burst_every"] != 0 && n % p_["burst_every"] < p_["burst_length"];
        const std::uint64_t mean = burst ? std::max<std::uint64_t>(1, p_["mean_gap_ns"] / 10) : p_["mean_gap_ns"];
        clock_ += 1 + rng_.below(2 * mean);
        e.seq = {n + 1};
        e.exchange_ns = {clock_};
        if (book_.apply(e).code != OutcomeCode::Applied) throw std::logic_error("generated an illegal event at " + std::to_string(n));
        file.events.push_back(e);
    }

    const WorkloadParams& p_;
    Rng rng_;
    std::uint64_t half_width_;
    bool near_;
    std::int64_t lo_, hi_, mid_;
    ReferenceBook book_;
    std::vector<LiveOrder> live_;
    std::unordered_map<std::uint64_t, std::size_t> where_;  // order id -> index in live_
    std::uint64_t last_id_ = 0, clock_ = 0;
};

}  // namespace

Result<bool> WorkloadParams::set(std::string_view assignment) {
    const auto eq = assignment.find('=');
    const auto it = eq == std::string_view::npos ? values.end() : values.find(std::string(assignment.substr(0, eq)));
    if (it == values.end()) return fail(ErrorCode::InvalidConfig, "unrecognized argument " + std::string(assignment));
    const auto n = parse_u64(assignment.substr(eq + 1));
    if (!n) return fail(ErrorCode::InvalidConfig, "invalid value " + std::string(assignment));
    it->second = *n;
    return true;
}

Result<Workload> generate(const WorkloadParams& p, std::uint64_t seed, std::uint64_t events) {
    const auto invalid = [](const std::string& why) { return fail(ErrorCode::InvalidConfig, why); };
    const std::uint64_t mix = p["add"] + p["delete"] + p["execute_full"] + p["cancel_full"] + p["reduce"] + p["replace"];
    if (events == 0 || events > 100'000'000) return invalid("events must be in [1, 1e8]");
    if (mix != 1000) return invalid("event mix must sum to 1000 permille");
    if (p["live"] == 0 || p["live"] > p["max_orders"] || p["max_orders"] >= (1ULL << 31U)) return invalid("need 0 < live <= max_orders < 2^31");
    if (p["half_width"] == 0 || p["price_lo"] == 0 || p["price_hi"] > (1ULL << 30U) || p["price_hi"] < p["price_lo"] + 4) return invalid("invalid price range");
    if (p["id_stride"] == 0 || p["mean_gap_ns"] == 0 || p["id_stride"] > (1ULL << 32U)) return invalid("id_stride and mean_gap_ns must be positive");
    if (p["far_permille"] != 0 && p["far_ticks"] == 0) return invalid("far_ticks required");
    Generator g(p, seed);
    Workload out{.file = g.run(events), .counts = std::move(g.counts), .live_orders = g.book().live_orders(), .final_book = g.book().export_canonical()};
    if (const auto problem = g.book().validate(); !problem.empty()) return invalid("reference invariant: " + problem);
    return out;
}

}  // namespace bf::lab
