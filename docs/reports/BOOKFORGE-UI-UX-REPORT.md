# Page

https://anish2804.github.io/bookforge-demo/ shows recorded evidence and runs the C++ engine in the browser. Design and structure: [the page](../web.md).

## What the redesign changed

- The order book shows both sides, what each event changed and the life of an order.
- The memory inspector draws a cache line byte by byte.
- The first screen states the problem, shows the path of a message with measured times, and answers six questions with target, verdict and file. Missed targets stand beside the met ones.
- The evidence screen adds the tail, the second layout rule, processor counters, scaling and the journal.
- The navigation has three groups.
- Two faults went with it: a wrong message about the best price, and playback at two frames per second in WebKit.

## Measured

| Target | Result |
|---|---|
| Lighthouse, desktop and mobile | 100 and 99 |
| Lighthouse accessibility | 100 |
| Largest element within 2.5 s | 2.17 s, simulated phone |
| Layout shift at most 0.1 | 0 |
| Interaction within 200 ms | 32 ms |
| 60 frames per second | 60, also with the processor slowed four times |
| Lowest text contrast 4.5 to 1 | 5.5 light, 6.2 dark |

Every screen is checked at seven widths from 320 px, in both themes, with keyboard alone, reduced motion and forced colours.

## Gaps

- No screen reader user and no phone. The [review](../results/accessibility-review.md) lists what was done by hand.
- No test with visitors who do not know the project.
- Speeds measured in a browser belong to the visitor's machine and are marked so. Three kinds of layout cannot run there.
- Playing the page beside the native engine slows the engine's tail. Close it for timing.
