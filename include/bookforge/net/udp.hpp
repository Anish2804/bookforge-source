// Nonblocking IPv4 UDP. Endpoints default to the loopback interface and multicast uses TTL 0, so
// traffic leaves the host only when a caller names another machine's unicast address.
#pragma once
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "bookforge/domain/result.hpp"
#include "bookforge/wire/bytes.hpp"

namespace bf::net {

class UniqueFd {
public:
    UniqueFd() = default;
    explicit UniqueFd(int fd) noexcept : fd_(fd) {}
    UniqueFd(UniqueFd&& o) noexcept : fd_(std::exchange(o.fd_, -1)) {}
    UniqueFd& operator=(UniqueFd&& o) noexcept {
        if (this != &o) {
            reset();
            fd_ = std::exchange(o.fd_, -1);
        }
        return *this;
    }
    ~UniqueFd() { reset(); }
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    void reset() noexcept;
    int fd_ = -1;
};

struct Endpoint {
    std::string address = "127.0.0.1";
    std::uint16_t port = 0;  // 0 lets the kernel choose; read it back with local()
};

// "ADDRESS:PORT". The address is checked when a socket uses it.
[[nodiscard]] Result<Endpoint> parse_endpoint(std::string_view text);

struct Datagram {
    std::size_t size = 0;    // bytes written to the buffer
    bool truncated = false;  // the datagram was longer than the buffer
};

class UdpReceiver {
public:
    // A multicast address joins that group on loopback.
    [[nodiscard]] static Result<UdpReceiver> open(const Endpoint& at, int receive_buffer_bytes);
    // nullopt when no datagram is waiting.
    [[nodiscard]] Result<std::optional<Datagram>> receive(std::span<std::byte> buffer) const;
    [[nodiscard]] const Endpoint& local() const noexcept { return local_; }
    // Datagrams the kernel discarded on this socket, for example because its buffer was full.
    [[nodiscard]] Result<std::uint32_t> kernel_drops() const;
    [[nodiscard]] int fd() const noexcept { return fd_.get(); }

private:
    UdpReceiver(UniqueFd fd, Endpoint local) : fd_(std::move(fd)), local_(std::move(local)) {}
    UniqueFd fd_;
    Endpoint local_;
};

class UdpSender {
public:
    [[nodiscard]] static Result<UdpSender> connect(const Endpoint& to);
    [[nodiscard]] bool send(wire::Bytes datagram) const noexcept;  // blocking; false on error

private:
    explicit UdpSender(UniqueFd fd) : fd_(std::move(fd)) {}
    UniqueFd fd_;
};

class Poller {
public:
    [[nodiscard]] static Result<Poller> create();
    [[nodiscard]] Result<bool> add(int fd, std::uint32_t tag) const;
    // Tags of readable sockets; empty after the timeout. An interrupted wait counts as a timeout.
    [[nodiscard]] Result<std::span<const std::uint32_t>> wait(int timeout_ms, std::span<std::uint32_t> tags) const;

private:
    explicit Poller(UniqueFd fd) : fd_(std::move(fd)) {}
    UniqueFd fd_;
};

}  // namespace bf::net
