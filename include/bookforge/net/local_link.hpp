// Datagrams to one program on this machine through a Unix socket. Sending never blocks: when the
// receiver is slow, stopped or gone, the datagram is refused and the caller counts it.
#pragma once
#include <string>
#include <string_view>

#include "bookforge/net/udp.hpp"

namespace bf::net {

class LocalLink {
public:
    [[nodiscard]] static Result<LocalLink> connect(const std::string& path);
    [[nodiscard]] bool send(std::string_view datagram) const noexcept;

private:
    explicit LocalLink(UniqueFd fd) : fd_(std::move(fd)) {}
    UniqueFd fd_;
};

}  // namespace bf::net
