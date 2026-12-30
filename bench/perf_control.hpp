// Switches the counting of an outside `perf stat --delay=-1 --control=fifo:CONTROL,ACK` on and off
// around a measured loop. The measured program needs no privilege and opens no counter itself.
#pragma once
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <stdexcept>
#include <string>
#include <string_view>

#include "bookforge/net/udp.hpp"

namespace bf::bench {

class PerfControl {
public:
    PerfControl(const std::string& control, const std::string& ack)
        : control_(::open(control.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC)), ack_(::open(ack.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) {
        if (control_.get() < 0 || ack_.get() < 0) throw std::runtime_error("perf does not listen on the control files");
    }
    void enable() const { command("enable\n"); }
    void disable() const { command("disable\n"); }

private:
    void command(std::string_view text) const {
        if (::write(control_.get(), text.data(), text.size()) != static_cast<ssize_t>(text.size())) throw std::runtime_error("cannot write to perf");
        // perf answers "ack\n", in some versions followed by a zero byte that then precedes the next answer.
        std::string answer;
        while (!answer.ends_with('\n')) {
            pollfd p{ack_.get(), POLLIN, 0};
            char c = 0;
            if (::poll(&p, 1, 5000) != 1 || ::read(ack_.get(), &c, 1) != 1) throw std::runtime_error("perf did not acknowledge");
            if (c != '\0') answer += c;
        }
        if (answer != "ack\n") throw std::runtime_error("perf answered " + answer);
    }
    net::UniqueFd control_, ack_;
};

}  // namespace bf::bench
