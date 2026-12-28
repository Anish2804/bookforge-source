#include "bftest.hpp"
#include "bookforge/net/udp.hpp"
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
BFTEST_MAIN()
