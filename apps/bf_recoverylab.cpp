// bf_recoverylab: command line of the recovery laboratory. bookforge/lab/recovery_lab.hpp describes faults.
//   bf_recoverylab ALFA.bfev BETA.bfev GAMMA.bfev [--seed N] [--pack N] [--log FILE] [--fault SPEC]...
//                 [--journal DIR] [--burst PERCENT]
#include <fstream>
#include <iostream>

#include "bookforge/domain/decimal.hpp"
#include "bookforge/lab/recovery_lab.hpp"

int main(int argc, char** argv) {
    const auto die = [](const std::string& message) {
        std::cerr << "bf_recoverylab: " << message << '\n';
        return 2;
    };
    if (argc < 4 || argc % 2 != 0) return die("expected ALFA.bfev BETA.bfev GAMMA.bfev and option pairs");
    std::vector<bf::EventFile> files;
    for (int i = 1; i < 4; ++i) {
        auto f = bf::read_event_file(argv[i]);
        if (!f) return die(f.error().detail);
        files.push_back(std::move(*f));
    }
    bf::lab::RecoveryLabOptions o;
    std::ofstream log;
    for (int i = 4; i < argc; i += 2) {
        const std::string option = argv[i];
        const std::string value = argv[i + 1];
        const auto number = bf::parse_u64(value);
        if (option == "--fault") o.faults.push_back(value);
        else if (option == "--log") log.open(value);
        else if (option == "--journal") o.journal = value;
        else if (option == "--burst" && number) o.burst = *number;
        else if (option == "--seed" && number) o.seed = *number;
        else if (option == "--pack" && number) o.pack = *number;
        else return die("invalid option " + option);
    }
    if (!log) return die("cannot write the log");
    if (log.is_open()) o.log = &log;
    if (const auto r = bf::lab::run_recovery_lab(files, o, std::cout); !r) return die(r.error().detail);
    if (log.is_open() && !log.flush()) return die("cannot write the log");
    return std::cout.flush() ? 0 : 2;
}
