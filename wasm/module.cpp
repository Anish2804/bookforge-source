// The browser build of bf::portable::Session: text in, text out. The answer stays valid until the next call.
#include <emscripten/emscripten.h>

#include "bookforge/portable/session.hpp"

namespace {
std::string answer;
}

extern "C" {
EMSCRIPTEN_KEEPALIVE const char* bf_call(const char* command) {
    static bf::portable::Session session;
    answer = session.call(command);
    return answer.data();
}
EMSCRIPTEN_KEEPALIVE std::size_t bf_answer_size() { return answer.size(); }
}
