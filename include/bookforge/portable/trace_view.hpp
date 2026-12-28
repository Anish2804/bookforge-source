// Moves the reference book through one trace, so a page can show any event and what led to it.
#pragma once
#include <iosfwd>
#include <string>
#include <vector>

#include "bookforge/book/reference_book.hpp"
#include "bookforge/domain/event_file.hpp"

namespace bf::portable {

void write_event(std::ostream& out, const Event& e);

class TraceView {
public:
    TraceView(std::string name, EventFile file) : name_(std::move(name)), file_(std::move(file)), book_(file_.config) {}
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] const EventFile& file() const noexcept { return file_; }

    // The state after the first `at` events: levels with their orders, the last event and the
    // latest executions. Every order carries the sequence of the event that added it.
    void write_book(std::ostream& out, std::size_t at, std::size_t depth, std::size_t tape);
    // The best `depth` levels of each side at evenly spaced events.
    void write_heatmap(std::ostream& out, std::size_t from, std::size_t to, std::size_t columns, std::size_t depth);
    void write_events(std::ostream& out, std::size_t from, std::size_t count) const;

private:
    struct Execution {
        std::uint64_t seq;
        std::int32_t price;
        std::uint32_t quantity;
        Side side;  // of the resting order
    };
    void go(std::size_t at);

    std::string name_;
    EventFile file_;
    ReferenceBook book_;
    std::size_t at_ = 0;
    Outcome last_;
    std::vector<Execution> executions_;
};

}  // namespace bf::portable
