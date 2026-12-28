// bf_portable: answers commands of bf::portable::Session from stdin, natively. An answer ends with a
// line holding a single dot. It is the native side of the browser parity gate.
#include <iostream>

#include "bookforge/portable/session.hpp"

int main() {
    std::ios::sync_with_stdio(false);
    bf::portable::Session session;
    for (std::string line; std::getline(std::cin, line);) {
        const auto answer = session.call(line);
        std::cout << answer << (answer.ends_with('\n') ? ".\n" : "\n.\n") << std::flush;
    }
    return 0;
}
