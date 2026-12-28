# Wire profile

Checked against two Nasdaq documents: [MoldUDP64 V 1.00](https://nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf) and [TotalView-ITCH 5.0, 03/06/2015](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf). This is a documented subset for research, not a certified feed handler.

## MoldUDP64

All integers are big-endian.

| Field | Offset | Bytes |
|---|---:|---:|
| Session | 0 | 10 |
| Sequence of first message | 10 | 8 |
| Message count | 18 | 2 |
| Blocks: length, then data | 20 | 2 + length each |

Count 0 is a heartbeat and 65535 ends the session. Both carry the next expected sequence, which is how a lost tail is noticed. A request packet uses the same 20 bytes, with the count meaning messages wanted.

A datagram is validated whole before any message is exposed. Refused: short header, a block past the end, bytes left over, control frames with a body, and sequence wrap-around.

## ITCH 5.0

Every message starts with type (1 byte), stock locate (2), tracking number (2) and nanoseconds since midnight (6). Lengths must match exactly. Prices keep their four implied decimals: one tick is 0.0001, and the maximum is 2,000,000,000.

| Type | Bytes | Meaning here | Fields used (offset) |
|---|---:|---|---|
| A, F | 36, 40 | Add | order 11, side 19, shares 20, stock 24, price 32. F's participant ID is ignored |
| E | 31 | Reduce, execution | order 11, shares 19, match 23 |
| C | 36 | Reduce, execution | as E, plus printable 31 and execution price 32. The resting price does not move |
| X | 23 | Reduce, cancel | order 11, shares 19 |
| D | 19 | Delete | order 11 |
| U | 35 | Replace, loses priority | old order 11, new order 19, shares 27, price 31 |
| P | 44 | Trade report, book unchanged | shares 20, stock 24, price 32, match 36 |
| Q, B | 40, 19 | Trade history only | match 31 (Q), 11 (B) |
| H | 25 | Status: H and P halted, Q quote only, T trading | stock 11, state 19 |
| R | 39 | Binds locate to stock | stock 11 |
| S | 12 | Session events O S Q M E C | code 11 |
| I K L N V W Y | 50 28 26 20 35 12 20 | Length-checked, otherwise ignored: none changes displayed orders | none |

**Unknown types are refused.** Later revisions add messages this document does not define. Such a message could change the book, so the caller must stop trusting it rather than skip ahead.

**Identity.** Locate codes are assigned per day, so the directory is cleared with the session. An add whose stock disagrees with its locate is reported as a mismatch.

## Merging two lines

- Identity is the message sequence, not the packet. Lines may pack messages differently.
- Delivery is in order and at most once. Early messages wait in a bounded ring that stores the full sequence, so two sequences sharing a slot cannot be confused.
- Delivered bytes stay in the ring for comparison. If two copies differ before delivery, neither is used until a trusted repair arrives. If the first was already delivered, the conflict is reported as too late to prevent.
- A message too far ahead to hold is counted and stays missing. Nothing in the ring is overwritten to make room.

## Laboratory

`tools/bf lab network --scenario dual-line` sends one synthetic session over two real UDP sockets, unicast and multicast, with seeded loss, duplication, reordering and cut datagrams. The receiver never sees the fault schedule. The gate checks that datagrams sent equal datagrams received plus kernel drops, that delivery stops exactly at the first message lost on both lines, and that the book equals the clean trace at that point.

Limits: traffic stays on loopback (multicast TTL 0), so it does not reproduce exchange network conditions. This lab has no repair server, so a message lost on both lines ends delivery. [Recovery](recovery.md) covers what happens next.
