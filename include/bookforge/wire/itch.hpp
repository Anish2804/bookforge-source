// Checked subset of Nasdaq TotalView-ITCH 5.0 (specification dated 03/06/2015).
//
// Every message type that document defines is recognized and length-checked. Types it does not
// define are refused: an unknown message might change displayed state, so the caller must treat
// the book as uncertain rather than skip it. docs/wire-profile.md holds the full support matrix.
#pragma once
#include <array>
#include <bit>
#include <vector>

#include "bookforge/domain/event.hpp"
#include "bookforge/wire/bytes.hpp"

namespace bf::wire {

using Symbol = std::array<char, 8>;
inline constexpr std::size_t kMaxItchMessage = 50;
inline constexpr std::uint32_t kMaxItchPrice = 2'000'000'000;  // 200,000.0000
inline constexpr std::uint64_t kNanosPerDay = 86'400'000'000'000;

// What a message means for a displayed book.
enum class Effect : std::uint8_t {
    Book,       // event changes orders
    Status,     // event carries a trading status
    Trade,      // P: event reports an execution of non-displayed interest; the book is untouched
    Report,     // Q, B: trade history only; no event
    System,     // S: `code` holds the event code; no event
    Directory,  // R: binds `locate` to `symbol`; no event
    Info        // I K L N V W Y: administrative; no event
};

enum class ItchError : std::uint8_t { None, Empty, UnsupportedType, WrongLength, BadSide, BadStatus, BadSystemCode, BadPrintable, PriceOutOfRange, BadTimestamp, ZeroLocate };
const char* to_string(ItchError e) noexcept;

struct ItchMessage {
    Event event;                // meaningful for Book, Status and Trade
    Effect effect = Effect::Info;
    char type = 0;
    char code = 0;              // S event code
    bool printable = true;      // false only for a non-printable C execution
    std::uint16_t locate = 0;
    bool has_symbol = false;    // the message names its stock as well as its locate code
    Symbol symbol{};
    std::uint64_t match = 0;    // E, C, P, Q, B
    PriceTicks execution_price; // C: differs from the resting order's price, which does not move
};

// `seq` becomes event.seq. Prices keep the wire's four implied decimals: one tick is 0.0001.
[[nodiscard]] ItchError decode_itch(Bytes message, std::uint64_t seq, ItchMessage& out) noexcept;

// Writes the ITCH form of an event into `out` and returns its bytes. Empty when the event has no
// ITCH form. Trades, statuses and adds need the instrument's symbol.
[[nodiscard]] Bytes encode_itch(const Event& e, const Symbol& symbol, std::span<std::byte, kMaxItchMessage> out) noexcept;
[[nodiscard]] Bytes encode_directory(std::uint16_t locate, const Symbol& symbol, std::uint64_t ns, std::span<std::byte, kMaxItchMessage> out) noexcept;
[[nodiscard]] Bytes encode_system(char code, std::uint64_t ns, std::span<std::byte, kMaxItchMessage> out) noexcept;

// Locate codes are assigned per trading day, so a directory lives and dies with one session.
class Directory {
public:
    enum class Check : std::uint8_t { Ok, Unlisted, Mismatch };
    Directory() : symbols_(1U << 16U) {}
    // Observes any decoded message. A directory message binds its locate; rebinding is a mismatch.
    Check observe(const ItchMessage& m) noexcept;
    void bind(std::uint16_t locate, const Symbol& symbol) noexcept {
        symbols_[locate] = symbol;
        const std::uint64_t bit = std::uint64_t{1} << (locate % 64U);
        if (symbol == Symbol{}) listed_[locate / 64U] &= ~bit;
        else listed_[locate / 64U] |= bit;
    }
    // Visits (locate, symbol) in locate order.
    template <class F>
    void for_each(F&& f) const {
        for (std::size_t w = 0; w < listed_.size(); ++w)
            for (std::uint64_t left = listed_[w]; left != 0; left &= left - 1) {
                const std::size_t i = w * 64 + static_cast<std::size_t>(std::countr_zero(left));
                f(static_cast<std::uint16_t>(i), symbols_[i]);
            }
    }
    void clear() noexcept {
        symbols_.assign(symbols_.size(), Symbol{});
        listed_.fill(0);
    }

private:
    std::vector<Symbol> symbols_;  // all-zero marks an unlisted locate
    std::array<std::uint64_t, 1024> listed_{};  // one bit per listed locate: a session uses few of the 65,536
};

}  // namespace bf::wire
