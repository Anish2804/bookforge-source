// The command interpreter the browser module exposes. Paths are replaced by prepared files, so no
// input can name anything outside the scratch directory; everything else is the fuzzer's choice.
#include "fuzz.hpp"

#include "bookforge/lab/generator.hpp"
#include "bookforge/portable/session.hpp"
using namespace bf;

static const std::string& prepared(const char* name) {
    static const std::string trace = [] {
        lab::WorkloadParams p;
        for (const char* v : {"live=20", "max_orders=64", "half_width=20", "near=10", "price_lo=1", "price_hi=500", "add=400", "delete=200", "execute_full=100", "cancel_full=100", "reduce=100", "replace=100"}) PROPERTY(p.set(v).has_value());
        const auto made = lab::generate(p, 7, 200);
        PROPERTY(made.has_value());
        const auto path = (fuzz::scratch() / "t.bfev").string();
        PROPERTY(write_event_file(path, made->file).has_value());
        return path;
    }();
    static const std::string journal = [] {
        portable::Session s;
        const auto dir = (fuzz::scratch() / "j").string();
        const auto answer = s.call("lab trace=" + trace + " trace=" + trace + " trace=" + trace + " fault=lose:0:ab:50:3 journal=" + dir);
        PROPERTY(answer.find("\"error\"") == std::string::npos);
        return dir;
    }();
    static const std::string out = (fuzz::scratch() / "out.bfev").string();
    return name[0] == 't' ? trace : name[0] == 'j' ? journal : out;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    portable::Session session;
    std::string_view text(reinterpret_cast<const char*>(data), size);
    for (int lines = 0; !text.empty() && lines < 20; ++lines) {
        const auto end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        std::string command;
        while (!line.empty()) {
            const auto stop = std::min(line.find(' '), line.size());
            const std::string word(line.substr(0, stop));
            line.remove_prefix(std::min(stop + 1, line.size()));
            const auto key = word.substr(0, word.find('='));
            if (key == "events" && word.size() > 11) return 0;  // legal but slow: up to two million events
            command += key == "trace" || key == "journal" || key == "out" ? key + "=" + prepared(key.c_str()) : word;
            command += ' ';
        }
        if (command.starts_with("lab ")) continue;  // would refuse: the journal exists
        const auto answer = session.call(command);
        PROPERTY(!answer.empty());
        PROPERTY(answer.find("\"code\":\"internal\"") == std::string::npos);
        PROPERTY(answer.size() <= portable::kMaxAnswerBytes + 1024);
    }
    return 0;
}
