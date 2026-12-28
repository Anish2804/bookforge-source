#include "bookforge/net/udp.hpp"

#include <arpa/inet.h>
#include <linux/sock_diag.h>
#include <netinet/in.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <system_error>

namespace bf::net {
namespace {

auto system_failure(const char* what) { return fail(ErrorCode::IoError, std::string(what) + ": " + std::generic_category().message(errno)); }

Result<sockaddr_in> resolve(const Endpoint& e) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(e.port);
    if (::inet_pton(AF_INET, e.address.c_str(), &a.sin_addr) != 1) return fail(ErrorCode::InvalidConfig, "not an IPv4 address: " + e.address);
    return a;
}
bool is_multicast(const sockaddr_in& a) noexcept { return (ntohl(a.sin_addr.s_addr) >> 28U) == 0xEU; }
const sockaddr* generic(const sockaddr_in& a) noexcept { return reinterpret_cast<const sockaddr*>(&a); }

template <class T>
bool set(int fd, int level, int name, const T& value) noexcept {
    return ::setsockopt(fd, level, name, &value, sizeof value) == 0;
}

}  // namespace

void UniqueFd::reset() noexcept {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

Result<UdpReceiver> UdpReceiver::open(const Endpoint& at, int receive_buffer_bytes) {
    const auto address = resolve(at);
    if (!address) return fail(address.error().code, address.error().detail);
    UniqueFd fd(::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (fd.get() < 0) return system_failure("socket");
    if (!set(fd.get(), SOL_SOCKET, SO_RCVBUF, receive_buffer_bytes)) return system_failure("SO_RCVBUF");
    // Binding to the group address keeps unrelated datagrams for the same port out.
    if (::bind(fd.get(), generic(*address), sizeof *address) != 0) return system_failure("bind");
    if (is_multicast(*address)) {
        ip_mreq join{};
        join.imr_multiaddr = address->sin_addr;
        join.imr_interface.s_addr = htonl(INADDR_LOOPBACK);
        if (!set(fd.get(), IPPROTO_IP, IP_ADD_MEMBERSHIP, join)) return system_failure("IP_ADD_MEMBERSHIP");
    }
    sockaddr_in bound{};
    socklen_t length = sizeof bound;
    if (::getsockname(fd.get(), reinterpret_cast<sockaddr*>(&bound), &length) != 0) return system_failure("getsockname");
    return UdpReceiver(std::move(fd), Endpoint{at.address, ntohs(bound.sin_port)});
}

Result<std::optional<Datagram>> UdpReceiver::receive(std::span<std::byte> buffer) const {
    // MSG_TRUNC makes the return value the real datagram length, which exposes truncation.
    const ssize_t n = ::recv(fd_.get(), buffer.data(), buffer.size(), MSG_TRUNC);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return std::optional<Datagram>{};
        return system_failure("recv");
    }
    const auto size = static_cast<std::size_t>(n);
    return std::optional<Datagram>{Datagram{std::min(size, buffer.size()), size > buffer.size()}};
}

Result<std::uint32_t> UdpReceiver::kernel_drops() const {
    std::array<std::uint32_t, SK_MEMINFO_VARS> info{};
    socklen_t length = sizeof info;
    if (::getsockopt(fd_.get(), SOL_SOCKET, SO_MEMINFO, info.data(), &length) != 0) return system_failure("SO_MEMINFO");
    return info[SK_MEMINFO_DROPS];
}

Result<UdpSender> UdpSender::connect(const Endpoint& to) {
    const auto address = resolve(to);
    if (!address) return fail(address.error().code, address.error().detail);
    UniqueFd fd(::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
    if (fd.get() < 0) return system_failure("socket");
    if (is_multicast(*address)) {
        in_addr loopback{};
        loopback.s_addr = htonl(INADDR_LOOPBACK);
        const int ttl = 0;
        const int loop = 1;
        if (!set(fd.get(), IPPROTO_IP, IP_MULTICAST_IF, loopback) || !set(fd.get(), IPPROTO_IP, IP_MULTICAST_TTL, ttl) ||
            !set(fd.get(), IPPROTO_IP, IP_MULTICAST_LOOP, loop))
            return system_failure("multicast options");
    }
    if (::connect(fd.get(), generic(*address), sizeof *address) != 0) return system_failure("connect");
    return UdpSender(std::move(fd));
}

bool UdpSender::send(wire::Bytes datagram) const noexcept {
    ssize_t n = 0;
    do n = ::send(fd_.get(), datagram.data(), datagram.size(), 0);
    while (n < 0 && errno == EINTR);
    return n == static_cast<ssize_t>(datagram.size());
}

Result<Poller> Poller::create() {
    UniqueFd fd(::epoll_create1(EPOLL_CLOEXEC));
    if (fd.get() < 0) return system_failure("epoll_create1");
    return Poller(std::move(fd));
}
Result<bool> Poller::add(int fd, std::uint32_t tag) const {
    epoll_event e{};
    e.events = EPOLLIN;
    e.data.u32 = tag;
    if (::epoll_ctl(fd_.get(), EPOLL_CTL_ADD, fd, &e) != 0) return system_failure("epoll_ctl");
    return true;
}
Result<std::span<const std::uint32_t>> Poller::wait(int timeout_ms, std::span<std::uint32_t> tags) const {
    std::array<epoll_event, 16> events{};
    const int limit = static_cast<int>(std::min(tags.size(), events.size()));
    const int n = ::epoll_wait(fd_.get(), events.data(), limit, timeout_ms);
    if (n < 0 && errno != EINTR) return system_failure("epoll_wait");
    const auto ready = static_cast<std::size_t>(std::max(n, 0));
    for (std::size_t i = 0; i < ready; ++i) tags[i] = events[i].data.u32;
    return std::span<const std::uint32_t>(tags.first(ready));
}

}  // namespace bf::net
