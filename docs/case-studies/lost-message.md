# Case study: one lost message, followed to the message number

**Question.** When a message is lost for good, can the book be made right again, and is every consumer then safe?

**Short answer.** The book, yes, after 7.5 ms in this run. A consumer that counts trades needs another 1.0 ms, and a system that forgets this acts on wrong counts.

## The run

Synthetic data, two partitions. P carries ALFA and BETA, Q carries GAMMA. Message 4,425 of P is lost on both lines, and the retransmission server never answers. Time is simulated, so the run gives the same result every time.

```bash
build/release/bf_recoverylab ALFA.bfev BETA.bfev GAMMA.bfev --seed 1 --fault lose:0:ab:4425:1 --fault dropreq:0:9
```

`tools/bf test recovery` creates the input files and runs this and 18 other scenarios. The page plays a similar fault under **Recovery**.

| Time (ms) | State of P | Next message | What happened |
|---:|---|---:|---|
| 1.015 | READY | 4 | First packet, nothing missing |
| 9.875 | SUSPECT | 4,424 | A later packet shows that something is missing |
| 10.400 | REPAIRING | 4,424 | First request for a retransmission |
| 12.400 | REPAIRING | 4,424 | No answer, second request |
| 14.400 | REPAIRING | 4,424 | No answer, third request |
| 16.400 | REBUILDING | 4,424 | Three attempts used, a snapshot is requested |
| 17.400 | READY | 8,195 | Snapshot applied, waiting messages applied after it |
| 26.818 | STOPPED | 12,405 | End of session |

The fault description names message 4,425 and the engine reports 4,424. The packet that carried it began one message earlier, and a lost packet takes all its messages along.

While P was not ready, 3,771 messages waited. Q never left READY.

## Who had to wait

| Consumer | Needs | Paused |
|---|---|---:|
| Best price of ALFA | P | 7.53 ms |
| Best price of GAMMA | Q | none |
| Spread of ALFA and GAMMA | P and Q | 7.53 ms |
| ALFA trades of the last 2 ms | P with full trade history | 8.54 ms |

A rule that stops everyone would also have paused GAMMA for 7.53 ms.

## The trap

The snapshot says which orders exist now. It says nothing about the trades that happened in between. A rule that checks only the book lets the trade counter act 452 times on an incomplete count. The rule that also checks history allowed none.

This also shows how a comparison can mislead: without the history check, the faster restart looks like an improvement. It is lost information.

## How it is checked

`reference/recovery.py` reads only the packet log. It works out what a receiver could have known at each step and compares every allowed decision with the published truth. It shares no code with the engine. Over all scenarios and seeds it found no unsafe permission in 11,760,640 evaluations.

## Limits

One virtual thread, synthetic data, a protocol subset. The pause of 7.5 ms is set by the configured timeouts, three attempts of 2 ms, and not by computing. The computing part of a repair is measured apart in [recovery](../recovery.md#evidence).

## Next test

Repair the trade history from late messages, so the counter need not wait for a full window.
