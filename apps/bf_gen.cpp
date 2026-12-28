// bf_gen: deterministic synthetic L3 workload generator. Every emitted event is legal by
// construction because it is applied to the reference book as it is produced.
//   bf_gen --out FILE --seed N --events N key=value...      (keys: see Params)
// Integer arithmetic only, so a seed yields the same bytes on every platform.
#include <algorithm>
#include <iostream>
#include <map>
#include <unordered_map>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/decimal.hpp"
#include "bookforge/domain/event_file.hpp"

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
struct Params {
    std::map<std::string, std::uint64_t> values{
        {"live", 0}, {"max_orders", 0}, {"half_width", 0}, {"near", 0}, {"far_permille", 0}, {"far_ticks", 0},
        {"id_stride", 1}, {"price_lo", 0}, {"price_hi", 0}, {"add", 0}, {"delete", 0}, {"execute_full", 0},
        {"cancel_full", 0}, {"reduce", 0}, {"replace", 0}, {"mean_gap_ns", 1000}, {"burst_every", 0}, {"burst_length", 0}};
    std::uint64_t operator[](const char* k) const { return values.at(k); }
};

struct LiveOrder {
    std::uint64_t id;
    bf::Side side;
};

class Generator {
public:
    Generator(const Params& p, std::uint64_t seed)
        : p_(p), rng_{seed}, half_width_(p["half_width"]), near_(p["near"] != 0), lo_(static_cast<std::int64_t>(p["price_lo"])),
          hi_(static_cast<std::int64_t>(p["price_hi"])), mid_((lo_ + hi_) / 2),
          book_({static_cast<std::uint32_t>(p["max_orders"]), {static_cast<std::int32_t>(lo_)}, {static_cast<std::int32_t>(hi_)}, {1}, {~0ULL}}) {
        live_.reserve(p["max_orders"]);
    }

    bf::EventFile run(std::uint64_t events) {
        bf::EventFile file;
        file.events.reserve(p_["live"] + events);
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
    const bf::ReferenceBook& book() const { return book_; }
    std::map<std::string, std::uint64_t> counts;

private:
    std::uint64_t new_id() { return last_id_ += 1 + (p_["id_stride"] > 1 ? rng_.below(2 * p_["id_stride"] - 1) : 0); }

    std::int32_t price(bf::Side side) {
        std::int64_t distance = 0;
        if (p_["far_permille"] != 0 && rng_.below(1000) < p_["far_permille"]) {
            distance = static_cast<std::int64_t>(rng_.below(p_["far_ticks"]));
            ++counts["far_prices"];
        } else {
            distance = static_cast<std::int64_t>(rng_.below(half_width_));
            // Taking the smallest of three draws concentrates flow at the touch.
            if (near_) distance = std::min({distance, static_cast<std::int64_t>(rng_.below(half_width_)), static_cast<std::int64_t>(rng_.below(half_width_))});
        }
        const std::int64_t raw = side == bf::Side::Bid ? mid_ - distance : mid_ + 1 + distance;
        return static_cast<std::int32_t>(std::clamp(raw, side == bf::Side::Bid ? lo_ : mid_ + 1, side == bf::Side::Bid ? mid_ : hi_));
    }
    std::uint32_t quantity() { return static_cast<std::uint32_t>(1 + rng_.below(10)) * 100U; }

    bf::Event add() {
        const auto side = static_cast<bf::Side>(rng_.below(2));
        const auto e = bf::make_add(0, new_id(), side, price(side), quantity());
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

    bf::Event choose() {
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
            const auto side = static_cast<bf::Side>(rng_.below(2));
            auto front = book_.front(side);
            if (!front) front = book_.front(side == bf::Side::Bid ? bf::Side::Ask : bf::Side::Bid);
            const auto remaining_front = book_.order(*front)->remaining.v;
            forget(front->v);
            ++counts["execute_full"];
            return bf::make_reduce(0, front->v, remaining_front, bf::ReduceReason::Execute);
        }
        const std::size_t pick = static_cast<std::size_t>(rng_.below(live_.size()));
        const std::uint64_t id = live_[pick].id;
        const std::uint32_t remaining = book_.order({id})->remaining.v;
        // NOLINTEND(bugprone-unchecked-optional-access)
        if (within(p_["delete"])) {
            forget(id);
            ++counts["delete"];
            return bf::make_delete(0, id);
        }
        if (within(p_["cancel_full"])) {
            forget(id);
            ++counts["cancel_full"];
            return bf::make_reduce(0, id, remaining, bf::ReduceReason::Cancel);
        }
        if (within(p_["reduce"]) && remaining > 1) {
            ++counts["reduce"];
            const auto why = rng_.below(2) == 0 ? bf::ReduceReason::Cancel : bf::ReduceReason::Execute;
            return bf::make_reduce(0, id, static_cast<std::uint32_t>(1 + rng_.below(remaining - 1)), why);
        }
        ++counts["replace"];
        live_[pick].id = new_id();
        where_.erase(id);
        where_[live_[pick].id] = pick;
        return bf::make_replace(0, id, live_[pick].id, price(live_[pick].side), quantity());
    }
    // The mid price may only move into an empty touch, so the book never crosses.
    void drift() {
        if (rng_.below(64) != 0) return;
        const bool up = rng_.below(2) == 0;
        const auto top = book_.top(up ? bf::Side::Ask : bf::Side::Bid);
        if (up && mid_ + 2 <= hi_ && (!top || top->price.v > mid_ + 1)) ++mid_;
        if (!up && mid_ - 1 >= lo_ && (!top || top->price.v < mid_)) --mid_;
    }

    void emit(bf::EventFile& file, bf::Event e) {
        const std::uint64_t n = file.events.size();
        const bool burst = p_["burst_every"] != 0 && n % p_["burst_every"] < p_["burst_length"];
        const std::uint64_t mean = burst ? std::max<std::uint64_t>(1, p_["mean_gap_ns"] / 10) : p_["mean_gap_ns"];
        clock_ += 1 + rng_.below(2 * mean);
        e.seq = {n + 1};
        e.exchange_ns = {clock_};
        if (book_.apply(e).code != bf::OutcomeCode::Applied) throw std::logic_error("generated an illegal event at " + std::to_string(n));
        file.events.push_back(e);
    }

    const Params& p_;
    Rng rng_;
    std::uint64_t half_width_;
    bool near_;
    std::int64_t lo_, hi_, mid_;
    bf::ReferenceBook book_;
    std::vector<LiveOrder> live_;
    std::unordered_map<std::uint64_t, std::size_t> where_;  // order id -> index in live_
    std::uint64_t last_id_ = 0, clock_ = 0;
};

}  // namespace

int main(int argc, char** argv) {
    const auto die = [](const std::string& m) {
        std::cerr << "bf_gen: " << m << '\n';
        return 2;
    };
    Params params;
    std::string out;
    std::uint64_t seed = 0, events = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto number = [&](const std::string& text) { return bf::parse_u64(text); };
        if (arg == "--out" && i + 1 < argc) out = argv[++i];
        else if ((arg == "--seed" || arg == "--events") && i + 1 < argc) {
            const auto n = number(argv[++i]);
            if (!n) return die("invalid " + arg);
            (arg == "--seed" ? seed : events) = *n;
        } else {
            const auto eq = arg.find('=');
            const auto it = eq == std::string::npos ? params.values.end() : params.values.find(arg.substr(0, eq));
            if (it == params.values.end()) return die("unrecognized argument " + arg);
            const auto n = number(arg.substr(eq + 1));
            if (!n) return die("invalid value " + arg);
            it->second = *n;
        }
    }
    const auto& p = params;
    const std::uint64_t mix = p["add"] + p["delete"] + p["execute_full"] + p["cancel_full"] + p["reduce"] + p["replace"];
    if (out.empty() || events == 0 || events > 100'000'000) return die("--out and --events in [1, 1e8] are required");
    if (mix != 1000) return die("event mix must sum to 1000 permille");
    if (p["live"] == 0 || p["live"] > p["max_orders"] || p["max_orders"] >= (1ULL << 31U)) return die("need 0 < live <= max_orders < 2^31");
    if (p["half_width"] == 0 || p["price_lo"] == 0 || p["price_hi"] > (1ULL << 30U) || p["price_hi"] < p["price_lo"] + 4) return die("invalid price range");
    if (p["id_stride"] == 0 || p["mean_gap_ns"] == 0 || p["id_stride"] > (1ULL << 32U)) return die("id_stride and mean_gap_ns must be positive");
    if (p["far_permille"] != 0 && p["far_ticks"] == 0) return die("far_ticks required");

    Generator g(params, seed);
    const auto file = g.run(events);
    if (const auto problem = g.book().validate(); !problem.empty()) return die("reference invariant: " + problem);
    if (const auto r = bf::write_event_file(out, file); !r) return die(r.error().detail);
    const auto state = bf::to_json(g.book().export_canonical());
    std::cout << "{\"events\":" << file.events.size() << ",\"prefill\":" << file.prefill << ",\"live_orders\":" << g.book().live_orders()
              << ",\"id_hi\":\"" << file.config.id_hi.v << "\",\"final_state_crc32\":" << bf::crc32(state.data(), state.size()) << ",\"mix\":{";
    const char* sep = "";
    for (const auto& [name, n] : g.counts) {
        std::cout << sep << '"' << name << "\":" << n;
        sep = ",";
    }
    std::cout << "}}\n";
    return 0;
}
