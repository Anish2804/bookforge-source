// Takes every datagram that is waiting, up to a limit, with one system call.
// Kept beside the benchmarks: ADR 17 says why the engine receives one at a time.
#pragma once
#include <sys/socket.h>

#include <cerrno>
#include <system_error>
#include <vector>

#include "bookforge/net/udp.hpp"

namespace bf::net {

struct Received {
    wire::Bytes bytes;
    bool truncated = false;  // the datagram was longer than its buffer
};

class BatchReceiver {
public:
    BatchReceiver(std::size_t datagrams, std::size_t bytes_each);
    // Empty when nothing is waiting; never waits for more. The bytes stay valid until the next call.
    [[nodiscard]] Result<std::span<const Received>> receive(const UdpReceiver& from);

private:
    std::size_t bytes_each_;
    std::vector<std::byte> bytes_;
    std::vector<iovec> parts_;
    std::vector<mmsghdr> headers_;
    std::vector<Received> received_;
};

inline BatchReceiver::BatchReceiver(std::size_t datagrams, std::size_t bytes_each)
    : bytes_each_(bytes_each), bytes_(datagrams * bytes_each), parts_(datagrams), headers_(datagrams), received_(datagrams) {
    for (std::size_t i = 0; i < datagrams; ++i) {
        parts_[i] = {bytes_.data() + i * bytes_each, bytes_each};
        headers_[i].msg_hdr.msg_iov = &parts_[i];
        headers_[i].msg_hdr.msg_iovlen = 1;
    }
}

inline Result<std::span<const Received>> BatchReceiver::receive(const UdpReceiver& from) {
    const int n = ::recvmmsg(from.fd(), headers_.data(), static_cast<unsigned>(headers_.size()), MSG_DONTWAIT, nullptr);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return std::span<const Received>{};
        return fail(ErrorCode::IoError, "recvmmsg: " + std::generic_category().message(errno));
    }
    const auto count = static_cast<std::size_t>(n);
    for (std::size_t i = 0; i < count; ++i)
        received_[i] = {{bytes_.data() + i * bytes_each_, headers_[i].msg_len}, (headers_[i].msg_hdr.msg_flags & MSG_TRUNC) != 0};
    return std::span<const Received>(received_.data(), count);
}

}  // namespace bf::net
