// Test helper: appends predictable inputs to a journal and prints "ack N" once N inputs are durable.
// Killed or starved of disk space from outside, it shows what a commit is worth.
//   journal_writer DIR COUNT COMMIT_EVERY [--resume] [--file-limit BYTES] [--sampled] [--background]
// With --background the disk is left to a second thread, commits are only asked for, and an
// acknowledgement follows whenever durable() has moved.
#include <sys/resource.h>

#include <csignal>
#include <iostream>
#include <string>

#include "bookforge/domain/decimal.hpp"
#include "bookforge/replay/background_journal.hpp"
using namespace bf;
using namespace bf::replay;

namespace {
int refuse(const Error& e) {
    std::cerr << e.detail << '\n';
    return 3;
}
Input input(std::uint64_t n, std::vector<std::byte>& bytes) {
    bytes.assign(n * 7 % 200, static_cast<std::byte>(n));
    return {.kind = InputKind::Datagram, .partition = 0, .line = static_cast<std::uint8_t>(n % 2), .at_ns = n * 10, .attempt = n, .bytes = bytes};
}
int in_background(Result<BackgroundJournal> journal, std::uint64_t count, std::uint64_t every) {
    if (!journal) return refuse(journal.error());
    std::vector<std::byte> bytes;
    std::uint64_t acknowledged = journal->durable();
    while (journal->next() < count) {
        if (const auto r = journal->append(input(journal->next(), bytes)); !r) return refuse(r.error());
        if (journal->next() % every == 0)
            if (const auto r = journal->request_commit(); !r) return refuse(r.error());
        if (const auto now = journal->durable(); now != acknowledged) std::cout << "ack " << (acknowledged = now) << std::endl;
    }
    if (const auto r = journal->close(); !r) return refuse(r.error());
    std::cout << "closed " << journal->durable() << " dropped 0 stalls " << journal->stalls() << std::endl;
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    const auto count = parse_u64(argv[2]);
    const auto every = parse_u64(argv[3]);
    if (!count || !every || *every == 0) return 2;
    bool resume = false, background = false;
    WriterOptions options{.segment_bytes = 16'384, .buffer_bytes = 2048};
    for (int i = 4; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--resume") resume = true;
        else if (arg == "--background") background = true;
        else if (arg == "--sampled") options.mode = CaptureMode::Sampled;
        else if (arg == "--file-limit" && i + 1 < argc) {
            const auto bytes = parse_u64(argv[++i]);
            if (!bytes) return 2;
            const rlimit limit{*bytes, *bytes};
            if (setrlimit(RLIMIT_FSIZE, &limit) != 0) return 2;
            std::signal(SIGXFSZ, SIG_IGN);  // the write then fails like one on a full disk
        } else return 2;
    }
    JournalConfig config{.id = 42, .limits = {}, .partitions = {{.session = {'T'}, .first = 1, .instruments = {}}}};
    if (background) {
        const BackgroundOptions behind{.writer = options, .ring_bytes = 1U << 16U};
        return in_background(resume ? BackgroundJournal::resume(argv[1], behind) : BackgroundJournal::create(argv[1], config, behind), *count, *every);
    }
    auto writer = resume ? JournalWriter::resume(argv[1], options) : JournalWriter::create(argv[1], config, options);
    if (!writer) return refuse(writer.error());
    std::vector<std::byte> bytes;
    while (writer->next() < *count) {
        const std::uint64_t n = writer->next();
        const auto appended = writer->append(input(n, bytes));
        if (!appended) return refuse(appended.error());
        if (options.mode == CaptureMode::Sampled && *appended == n && writer->next() == n) {
            if (writer->dropped() % 50 == 0 && !writer->drain()) return 3;
            continue;
        }
        if (writer->next() % *every == 0) {
            if (const auto r = writer->commit(); !r) return refuse(r.error());
            std::cout << "ack " << writer->next() << std::endl;
        }
    }
    if (const auto r = writer->close(); !r) return 3;
    std::cout << "closed " << writer->next() << " dropped " << writer->dropped() << " stalls " << writer->stalls() << std::endl;
    return 0;
}
