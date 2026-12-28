// bf_profile: prints the statistics of one workload.
//   bf_profile TRACE.bfev
#include <iostream>

#include "bookforge/lab/profile.hpp"

int main(int argc, char** argv) {
    if (argc != 2) return std::cerr << "usage: bf_profile TRACE.bfev\n", 2;
    const auto file = bf::read_event_file(argv[1]);
    if (!file) return std::cerr << "bf_profile: " << file.error().detail << '\n', 2;
    bf::lab::write_profile(std::cout, *file);
    return std::cout.flush() ? 0 : 2;
}
