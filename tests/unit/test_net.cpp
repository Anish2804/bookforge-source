#include "bftest.hpp"
#include "bookforge/net/local_link.hpp"
#include "bookforge/net/udp.hpp"
#include "udp_batch.hpp"

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
using namespace bf;
using namespace bf::net;

static std::vector<std::byte> payload(std::size_t n) { return std::vector<std::byte>(n, std::byte{0x5A}); }
static bool readable(const UdpReceiver& r, int timeout_ms) {
    const auto poller = Poller::create();
    std::array<std::uint32_t, 4> tags{};
    if (!poller || !poller->add(r.fd(), 7)) return false;
    const auto ready = poller->wait(timeout_ms, tags);
    return ready && ready->size() == 1 && tags[0] == 7;
}
static void delivers(const char* address) {
    const auto receiver = UdpReceiver::open({address, 0}, 1 << 16);
    REQUIRE(receiver.has_value());
    CHECK(receiver->local().port != 0);
    const auto sender = UdpSender::connect(receiver->local());
    REQUIRE(sender.has_value());
    std::vector<std::byte> buffer(100);
    const auto idle = receiver->receive(buffer);
    CHECK(idle.has_value() && !idle->has_value());
    CHECK(sender->send(payload(40)));
    CHECK(sender->send(payload(101)));
    CHECK(readable(*receiver, 1000));
    const auto whole = receiver->receive(buffer);
    REQUIRE(whole.has_value() && whole->has_value());
    CHECK((*whole)->size == 40 && !(*whole)->truncated);
    CHECK(readable(*receiver, 1000));
    const auto cut = receiver->receive(buffer);
    REQUIRE(cut.has_value() && cut->has_value());
    CHECK((*cut)->size == 100 && (*cut)->truncated);
}
TEST(unicast_preserves_boundaries_and_reports_truncation) { delivers("127.0.0.1"); }
TEST(multicast_reaches_a_local_member) { delivers("239.255.77.9"); }
TEST(a_batch_takes_what_is_waiting_and_keeps_order_and_length) {
    const auto receiver = UdpReceiver::open({}, 1 << 16);
    REQUIRE(receiver.has_value());
    const auto sender = UdpSender::connect(receiver->local());
    REQUIRE(sender.has_value());
    BatchReceiver batch(4, 100);
    const auto idle = batch.receive(*receiver);
    CHECK(idle.has_value() && idle->empty());
    for (const std::size_t n : {10U, 0U, 101U, 30U, 100U}) CHECK(sender->send(payload(n)));
    CHECK(readable(*receiver, 1000));
    const auto first = batch.receive(*receiver);
    REQUIRE(first.has_value() && first->size() == 4);
    CHECK((*first)[0].bytes.size() == 10 && (*first)[1].bytes.empty() && (*first)[3].bytes.size() == 30);
    CHECK((*first)[2].truncated && (*first)[2].bytes.size() == 100);
    CHECK(!(*first)[0].truncated && !(*first)[3].truncated && std::ranges::equal((*first)[3].bytes, payload(30)));
    const auto rest = batch.receive(*receiver);
    REQUIRE(rest.has_value() && rest->size() == 1);
    CHECK((*rest)[0].bytes.size() == 100 && !(*rest)[0].truncated);  // nothing is left over from the batch before
    CHECK(batch.receive(*receiver)->empty());
}
TEST(an_endpoint_is_an_address_and_a_port) {
    const auto e = parse_endpoint("192.0.2.7:9000");
    REQUIRE(e.has_value());
    CHECK(e->address == "192.0.2.7" && e->port == 9000);
    for (const char* bad : {"", "192.0.2.7", "192.0.2.7:", "192.0.2.7:0", "192.0.2.7:65536", "192.0.2.7:9x"}) CHECK(!parse_endpoint(bad).has_value());
}
TEST(kernel_drops_are_counted) {
    const auto receiver = UdpReceiver::open({}, 4096);
    REQUIRE(receiver.has_value());
    const auto sender = UdpSender::connect(receiver->local());
    REQUIRE(sender.has_value());
    for (int i = 0; i < 200; ++i) CHECK(sender->send(payload(1000)));
    std::vector<std::byte> buffer(1400);
    std::uint32_t received = 0;
    for (;;) {
        const auto got = receiver->receive(buffer);
        if (!got || !*got) break;
        ++received;
    }
    const auto drops = receiver->kernel_drops();
    REQUIRE(drops.has_value());
    CHECK(*drops > 0);
    CHECK_EQ(received + *drops, 200U);
}
TEST(bad_addresses_fail_cleanly) {
    CHECK(!UdpReceiver::open({"localhost", 0}, 4096).has_value());
    CHECK(!UdpSender::connect({"300.1.1.1", 9}).has_value());
    CHECK(!UdpReceiver::open({"192.0.2.1", 0}, 4096).has_value());  // not a local address
}
TEST(a_local_link_never_waits_for_its_receiver) {
    const std::string path = "/tmp/bf-link-" + std::to_string(::getpid());
    CHECK(!LocalLink::connect(path).has_value());  // nobody there
    CHECK(!LocalLink::connect(std::string(200, 'x')).has_value());
    sockaddr_un at{};
    at.sun_family = AF_UNIX;
    std::memcpy(at.sun_path, path.c_str(), path.size() + 1);
    std::optional<UniqueFd> receiver(UniqueFd(::socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK, 0)));
    REQUIRE(::bind(receiver->get(), reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0);
    const auto link = LocalLink::connect(path);
    REQUIRE(link.has_value());
    CHECK(link->send("one view"));
    std::array<char, 64> buffer{};
    CHECK_EQ(::recv(receiver->get(), buffer.data(), buffer.size(), 0), 8);
    int taken = 0;
    while (taken < 100'000 && link->send("a view that nobody reads")) ++taken;
    CHECK(taken < 100'000);  // refused, not blocked
    receiver.reset();
    CHECK(!link->send("after the receiver left"));
    ::unlink(path.c_str());
}
BFTEST_MAIN()
