#include "bookforge/net/local_link.hpp"

#include <sys/socket.h>
#include <sys/un.h>

#include <cerrno>
#include <cstring>
#include <system_error>

namespace bf::net {

Result<LocalLink> LocalLink::connect(const std::string& path) {
    sockaddr_un to{};
    to.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof to.sun_path) return fail(ErrorCode::InvalidConfig, "the socket path is empty or too long");
    std::memcpy(to.sun_path, path.c_str(), path.size() + 1);
    UniqueFd fd(::socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (fd.get() < 0 || ::connect(fd.get(), reinterpret_cast<const sockaddr*>(&to), sizeof to) != 0)
        return fail(ErrorCode::IoError, "nothing receives at " + path + ": " + std::generic_category().message(errno));
    return LocalLink(std::move(fd));
}

bool LocalLink::send(std::string_view datagram) const noexcept {
    return ::send(fd_.get(), datagram.data(), datagram.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(datagram.size());
}

}  // namespace bf::net
