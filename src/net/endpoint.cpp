#include "bookforge/domain/decimal.hpp"
#include "bookforge/net/udp.hpp"

namespace bf::net {

Result<Endpoint> parse_endpoint(std::string_view text) {
    const auto colon = text.rfind(':');
    const auto port = parse_u64(colon == std::string_view::npos ? std::string_view{} : text.substr(colon + 1));
    if (!port || *port == 0 || *port > 65'535) return fail(ErrorCode::InvalidConfig, "not ADDRESS:PORT: " + std::string(text));
    return Endpoint{std::string(text.substr(0, colon)), static_cast<std::uint16_t>(*port)};
}

}  // namespace bf::net
