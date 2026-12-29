// bf_reflect: returns every datagram, so that a network between two machines can be timed on one clock.
//
//   bf_reflect --listen ADDRESS:PORT --to ADDRESS:PORT [--quiet-s N]
//
// Run it on the second machine, with `bf_enginebench TRACE udp --via THIS --listen THAT` on the first.
// It sends only to --to, whoever wrote to it, and ends after --quiet-s seconds without traffic
// (default 30). Prints one JSON object. Exit status 1 when the kernel dropped or a send failed.
#include <array>
#include <cstdio>
#include <optional>
#include <string>

#include "bookforge/domain/decimal.hpp"
#include "bookforge/net/udp.hpp"
using namespace bf;

namespace {
int refuse(const std::string& why) { return std::fprintf(stderr, "bf_reflect: %s\n", why.c_str()), 2; }
}  // namespace

int main(int argc, char** argv) {
    std::optional<net::Endpoint> listen, to;
    std::uint64_t quiet_s = 30;
    for (int i = 1; i < argc; i += 2) {
        const std::string name = argv[i];
        if (i + 1 == argc) return refuse("a value is missing after " + name);
        if (name == "--quiet-s") {
            const auto n = parse_u64(argv[i + 1]);
            if (!n || *n == 0 || *n > 3600) return refuse("--quiet-s takes 1 to 3600");
            quiet_s = *n;
        } else if (name == "--listen" || name == "--to") {
            auto e = net::parse_endpoint(argv[i + 1]);
            if (!e) return refuse(e.error().detail);
            (name == "--to" ? to : listen) = std::move(*e);
        } else return refuse("unknown option " + name);
    }
    if (!listen || !to) return refuse("needs --listen and --to");
    const auto receiver = net::UdpReceiver::open(*listen, 1 << 22);
    if (!receiver) return refuse(receiver.error().detail);
    const auto sender = net::UdpSender::connect(*to);
    if (!sender) return refuse(sender.error().detail);
    const auto poller = net::Poller::create();
    if (!poller) return refuse(poller.error().detail);
    if (const auto added = poller->add(receiver->fd(), 0); !added) return refuse(added.error().detail);

    std::array<std::byte, 65'536> buffer;  // larger than any datagram, so nothing is cut
    std::array<std::uint32_t, 1> tags{};
    std::uint64_t returned = 0, failed = 0;
    for (;;) {
        const auto ready = poller->wait(static_cast<int>(quiet_s * 1000), tags);
        if (!ready) return refuse(ready.error().detail);
        if (ready->empty()) break;
        // Keeps polling for a while after each datagram: a sleep in between would be timed as network.
        for (int idle = 0; idle < 200'000; ++idle) {
            const auto got = receiver->receive(buffer);
            if (!got) return refuse(got.error().detail);
            if (const auto& datagram = *got) {
                idle = 0;
                ++(sender->send(wire::Bytes(buffer).first(datagram->size)) ? returned : failed);
            }
        }
    }
    const auto drops = receiver->kernel_drops();
    if (!drops) return refuse(drops.error().detail);
    std::printf("{\"returned\":%llu,\"failed\":%llu,\"kernel_drops\":%u}\n", static_cast<unsigned long long>(returned), static_cast<unsigned long long>(failed), *drops);
    return failed != 0 || *drops != 0 ? 1 : 0;
}
