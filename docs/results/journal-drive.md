# What the journal does on a tired drive

The gate of 30 December 2026 missed the journal's drain target for the first time: 0.48 times 1 M messages/s in the worst of five repetitions, against 1.63 to 2.02 in the seven gate runs before. The first repetition took 0.41 s, the other four 1.8 to 2.1 s.

One-off experiments on the same day on the i5-1135G7 with a Micron MTFDHBA512QFD, ext4, 1 M messages (92 MB of journal) per run, a commit every 20,000.

## Not the code

The build from before the background journal (`0df9bbc`), the current one and plain writes of the same bytes with one sync per commit took turns.

| Drive | Runs of each | Build `0df9bbc` | Current build | Plain writes |
|---|---:|---:|---:|---:|
| Rested | 8 | 0.34 to 0.44 s | 0.36 to 0.46 s | 0.17 to 0.24 s |
| After 0.75 GiB more of steady writing | 3 | 2.00 to 2.12 s | 1.95 to 2.21 s | 1.47 to 1.49 s |

- The median sync rises from about 3 to about 30 ms for all three. The second row repeats the time of the gate.
- This fits a flash drive whose fast area is full. Its state cannot be read without root, so the size of that area is not known. About 2.5 GB in two minutes were enough here.
- The drive recovers by itself. The next gate, four hours later, gave 1.99 times. The benchmark of the background journal, within ten minutes of the missed one, ran at the usual speed.
- On a rested drive the current build takes about 0.03 s longer. The benchmark now reads the clock once more per message.

## What an engine notices

The background journal at a fixed rate, 1 M messages per run.

| Drive | Messages/s | Appends that waited | Longest append | Until a commit is safe, median |
|---|---:|---:|---:|---:|
| Tired | 1,000,000 | 8,006 to 11,848 | 51 to 61 ms | 354 to 358 ms |
| Tired | 250,000 | 0 | 0.01 to 0.02 ms | 12 to 41 ms |

Three runs at the higher rate, two at the lower one. The ring holds 16 MiB. Once the disk has fallen behind by that much, `append` waits, because a journal that may lose nothing has no other choice.

## The benchmark meets it as well

The gate of the afternoon of 30 December, on the source of 0.2.2, met the drain target with 1.92 times and missed the limit for appends. The background journal of `bench io`, 12 blocks of 2 M messages each:

| Blocks | Appends that waited | Longest append | Until a commit is safe, median |
|---|---:|---:|---:|
| First | 15,193 | 54 ms | 55 ms |
| Second | 26,627 | 62 ms | 354 ms |
| Other ten | 0 | 0.01 to 0.05 ms | 4.7 to 5.9 ms |

The two slow runs follow each other with no other journal run between them, and the second has the commit time of the tired drive above. This fits one slow period of the drive. Its state was not recorded, so this is an inference. The next gate, three hours later, had no append above 0.14 ms in any block. The limit stays missed, because the feed does not choose the state of the drive.

## What this means

- The drain target is **missed**. It holds only while the drive is rested.
- The limit of the background journal, no append above 1 ms, is **missed** for the same reason. It was met on a rested drive and not in the gate described above.
- A larger ring delays the wait and does not remove it. A feed of 1 M messages/s for more than a few gigabytes needs a drive with that write rate at all times.
