#include "bookforge/domain/event_json.hpp"

#include <array>
#include <optional>
#include <vector>

#include "bookforge/domain/decimal.hpp"

namespace bf {
namespace {

using Field = std::pair<std::string, std::string>;

void skip_space(std::string_view& s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) s.remove_prefix(1);
}
bool take(std::string_view& s, char c) {
    skip_space(s);
    if (s.empty() || s.front() != c) return false;
    s.remove_prefix(1);
    return true;
}
bool take_string(std::string_view& s, std::string& out) {
    if (!take(s, '"')) return false;
    out.clear();
    while (!s.empty()) {
        const char c = s.front();
        s.remove_prefix(1);
        if (c == '"') return true;
        if (static_cast<unsigned char>(c) < 0x20) return false;
        if (c != '\\') {
            out.push_back(c);
            continue;
        }
        // Only the escapes this schema can need. \u is rejected rather than half-supported.
        if (s.empty() || (s.front() != '"' && s.front() != '\\' && s.front() != '/')) return false;
        out.push_back(s.front());
        s.remove_prefix(1);
    }
    return false;
}

Result<std::vector<Field>> parse_flat_object(std::string_view s) {
    std::vector<Field> fields;
    if (s.size() > 4096) return fail(ErrorCode::MalformedJson, "line exceeds 4096 bytes");
    if (!take(s, '{')) return fail(ErrorCode::MalformedJson, "expected {");
    if (!take(s, '}')) {
        do {
            Field f;
            if (!take_string(s, f.first)) return fail(ErrorCode::MalformedJson, "expected string key");
            if (!take(s, ':')) return fail(ErrorCode::MalformedJson, "expected :");
            if (!take_string(s, f.second)) return fail(ErrorCode::MalformedJson, "value of " + f.first + " must be a string");
            for (const auto& seen : fields)
                if (seen.first == f.first) return fail(ErrorCode::MalformedJson, "duplicate field " + f.first);
            fields.push_back(std::move(f));
        } while (take(s, ','));
        if (!take(s, '}')) return fail(ErrorCode::MalformedJson, "expected }");
    }
    skip_space(s);
    if (!s.empty()) return fail(ErrorCode::MalformedJson, "trailing data");
    return fields;
}

template <std::size_t N>
std::optional<unsigned> index_in(const std::array<const char*, N>& names, std::string_view text) {
    for (std::size_t i = 0; i < N; ++i)
        if (text == names[i]) return static_cast<unsigned>(i);
    return std::nullopt;
}
constexpr std::array<const char*, 10> kKinds{"",      "add",    "reduce", "delete",    "replace",
                                             "clear", "status", "trade",  "heartbeat", "session_change"};
constexpr std::array<const char*, 2> kSides{"bid", "ask"};
constexpr std::array<const char*, 3> kReasons{"", "cancel", "execute"};
constexpr std::array<const char*, 5> kStatuses{"", "trading", "halted", "quote_only", "closed"};

// Fields each kind requires beyond the common envelope. Anything else is rejected.
std::vector<std::string_view> required_fields(EventKind k) {
    switch (k) {
        case EventKind::Add: return {"instrument", "order_id", "side", "price", "quantity"};
        case EventKind::Reduce: return {"instrument", "order_id", "reason", "quantity"};
        case EventKind::Delete: return {"instrument", "order_id"};
        case EventKind::Replace: return {"instrument", "order_id", "new_order_id", "price", "quantity"};
        case EventKind::Clear: return {"instrument"};
        case EventKind::Status: return {"instrument", "status"};
        case EventKind::Trade: return {"instrument", "price", "quantity"};
        default: return {};
    }
}

std::string quoted(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out + '"';
}

}  // namespace

Result<EventEnvelope> parse_event_json(std::string_view line) {
    auto parsed = parse_flat_object(line);
    if (!parsed) return fail(parsed.error().code, parsed.error().detail);
    auto& fields = *parsed;
    auto find = [&](std::string_view name) -> const std::string* {
        for (const auto& f : fields)
            if (f.first == name) return &f.second;
        return nullptr;
    };

    const auto* schema = find("schema");
    if (schema == nullptr) return fail(ErrorCode::MissingField, "schema");
    if (*schema != "bf.event.v1") return fail(ErrorCode::UnsupportedSchema, *schema);
    const auto* kind_text = find("kind");
    if (kind_text == nullptr) return fail(ErrorCode::MissingField, "kind");
    const auto kind = index_in(kKinds, *kind_text);
    if (!kind || *kind == 0) return fail(ErrorCode::UnsupportedKind, *kind_text);

    EventEnvelope out;
    out.event.kind = static_cast<EventKind>(*kind);

    std::vector<std::string_view> required{"partition", "session", "seq", "event_id"};
    for (const auto f : required_fields(out.event.kind)) required.push_back(f);
    const bool timed = find("exchange_ns") != nullptr;
    if (timed) required.push_back("clock_domain");  // a time without a clock domain is meaningless
    for (const auto name : required) {
        const auto* value = find(name);
        if (value == nullptr) return fail(ErrorCode::MissingField, std::string(name));
        if (value->empty()) return fail(ErrorCode::InvalidField, std::string(name));
    }
    for (const auto& f : fields) {
        bool known = f.first == "schema" || f.first == "kind" || f.first == "exchange_ns";
        for (const auto name : required) known = known || f.first == name;
        if (!known) return fail(ErrorCode::UnknownField, f.first);
    }

    const auto copy_if_present = [&](std::string_view name, std::string& into) {
        if (const auto* v = find(name)) into = *v;
    };
    copy_if_present("partition", out.partition);
    copy_if_present("session", out.session);
    copy_if_present("event_id", out.event_id);
    copy_if_present("instrument", out.instrument);
    copy_if_present("clock_domain", out.clock_domain);

    auto number = [&](std::string_view name, std::uint64_t max, std::uint64_t& into) -> std::optional<Error> {
        const auto* text = find(name);
        if (text == nullptr) return std::nullopt;
        auto r = parse_u64(*text);
        if (!r) return Error{r.error().code, std::string(name)};
        if (*r > max) return Error{ErrorCode::NumericOverflow, std::string(name)};
        into = *r;
        return std::nullopt;
    };
    constexpr auto kMax64 = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t quantity = 0;
    for (auto error : {number("seq", kMax64, out.event.seq.v), number("order_id", kMax64, out.event.order_id.v),
                       number("new_order_id", kMax64, out.event.new_order_id.v),
                       number("exchange_ns", kMax64, out.event.exchange_ns.v),
                       number("quantity", std::numeric_limits<std::uint32_t>::max(), quantity)})
        if (error) return fail(error->code, error->detail);
    out.event.quantity.v = static_cast<std::uint32_t>(quantity);

    if (const auto* v = find("price")) {
        auto price = parse_price(*v, 0, 1);  // canonical events carry integer ticks
        if (!price) return fail(price.error().code, "price");
        out.event.price = *price;
    }
    if (const auto* v = find("side")) {
        const auto side = index_in(kSides, *v);
        if (!side) return fail(ErrorCode::InvalidField, "side");
        out.event.side = static_cast<Side>(*side);
    }
    if (const auto* v = find("reason")) {
        const auto reason = index_in(kReasons, *v);
        if (!reason) return fail(ErrorCode::InvalidField, "reason");
        out.event.reason = static_cast<ReduceReason>(*reason);
    }
    if (const auto* v = find("status")) {
        const auto status = index_in(kStatuses, *v);
        if (!status) return fail(ErrorCode::InvalidField, "status");
        out.event.status = static_cast<TradingStatus>(*status);
    }
    if (const char* problem = validate_shape(out.event)) return fail(ErrorCode::InvalidField, problem);
    return out;
}

std::string to_json(const EventEnvelope& env) {
    const Event& e = env.event;
    std::string s = "{\"schema\":\"bf.event.v1\"";
    auto put = [&s](const char* name, const std::string& value) {
        s += std::string(",\"") + name + "\":" + quoted(value);
    };
    put("partition", env.partition);
    put("session", env.session);
    put("seq", std::to_string(e.seq.v));
    put("event_id", env.event_id);
    put("kind", kKinds[static_cast<std::size_t>(e.kind)]);
    for (const auto f : required_fields(e.kind)) {
        if (f == "instrument") put("instrument", env.instrument);
        if (f == "order_id") put("order_id", std::to_string(e.order_id.v));
        if (f == "new_order_id") put("new_order_id", std::to_string(e.new_order_id.v));
        if (f == "side") put("side", kSides[index_of(e.side)]);
        if (f == "reason") put("reason", kReasons[static_cast<std::size_t>(e.reason)]);
        if (f == "status") put("status", kStatuses[static_cast<std::size_t>(e.status)]);
        if (f == "price") put("price", std::to_string(e.price.v));
        if (f == "quantity") put("quantity", std::to_string(e.quantity.v));
    }
    if (!env.clock_domain.empty()) {
        put("exchange_ns", std::to_string(e.exchange_ns.v));
        put("clock_domain", env.clock_domain);
    }
    return s + "}";
}

}  // namespace bf
