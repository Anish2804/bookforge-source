# The page

A static site: nine screens over two sources. Recorded native results come as JSON files made from `evidence/`. Everything interactive runs in the [browser build](portable.md) of the engine. A [local service](service.md) adds a third source when it serves the page itself.

```bash
tools/bf web build          # build/web; needs Node 22 or later and the browser build
tools/bf web serve          # http://127.0.0.1:8734/, static files only
tools/bf service run        # the same page, with the live engine after sign-in
tools/bf test browser       # Chromium, Firefox and WebKit; needs npx playwright install once
tools/bf web audit          # Lighthouse medians, frame pacing, view age, input delay
```

## Modes

| Mode | Shows | Never shows |
|---|---|---|
| Explore in browser | Sessions generated and replayed on the reader's device | A native ranking. Browser timings are labelled as such |
| Measured native runs | Recorded campaigns, each with commit, command, machine and file | A number for an untested processor, or a zero for a missing result |
| Live local engine | Jobs and streamed runs of the service that served the page | Anything before sign-in. An address or a reload does not restore this mode |

Workloads reserved for the final test are listed but cannot be generated here, so that nobody picks a layout by looking at them.

## Structure

| Part | Holds |
|---|---|
| `web/src/lib/engine.ts` | The only access to the worker. Restarting it raises a generation, and everything that lived in the old module is made again from its settings |
| `web/src/lib/recording.ts` | The open recording and the position in it. One move is in flight, only the newest request waits, so a fast scrub skips positions instead of queueing them |
| `web/src/lib/live.ts` | The service client: sign-in, jobs, progress |
| `web/src/lib/settings.ts` | Screen, mode, session, seed, layout and event. They are also the address, so a link reopens the same view |
| `web/src/ui/` | Controls, SVG charts, canvas lanes. No chart or component library |
| `tools/bflib/web.py` | Turns evidence into `bf.web.v1` files, builds, serves, tests |

Runtime dependencies are React and React DOM. The page refuses data files of another schema and an engine of another version.

## Design

- Colour belongs to the data. Blue is the bid and line A, amber the ask and a repair. Controls and selections are drawn in ink.
- The navigation has two main groups: the engine at work, and the search for its layout.
- A missed target stands in the same table as a met one, with its file.
- Changes of a price level come from comparing the book before and after the event. A level that only moved into the ten shown is not reported as a change.
- The page column, sections and the replay are flex columns. As nested grids they were measured again at every level, and playback in WebKit fell from 25 to 2 frames per second. It now draws 60. A browser test requires at least 8, which leaves room for a loaded machine.

## Failures

Each of these has a browser test, and each message states the reason and a next step: engine files missing, files of two builds, crashed worker, no connection, unknown schema, missing and damaged results, damaged recording, impossible fault, invalid seed, no drawing surface, blocked storage, wrong address, wrong token, lost service. A damaged recording leaves the open one in place.

## Measured

[evidence/P14](../evidence/P14/) holds the current run. The targets are LCP 2.5 s, CLS 0.1, interaction 200 ms, 60 frames per second on a desktop, 30 with a processor slowed four times, view age 250 ms, 250 KiB of initial JavaScript.

Every gate run met them. The brief also asks for a desktop frame time of 16.7 ms at p95: the runs measured 16.7 or 16.8 ms with no frame missed in ten seconds, and the audit accepts 16.8, because a 60 Hz frame lasts 16.67 ms and the browser's timestamps are coarser than the difference.

View age has two parts: from asking for a position to having it, and from having it to the frame that shows it. The page shows both for the current visit under *System and methods*. Playback speed is a choice of the reader and says nothing about the engine's speed.

## Accessibility

Automated: the axe rules for WCAG 2.2 A and AA plus best practice, on every screen, in both modes and themes, at seven widths from 320 px (400% zoom of 1280); keyboard order, visible focus, target size, reduced motion, forced colours. The manual review is in [accessibility-review.md](results/accessibility-review.md).

Charts are SVG with a text summary, a table, a CSV file and arrow keys that read out points. Canvas drawings carry the same state as text next to them. State is always a word and a shape, never only a colour.

## Limits

- Tested with headless desktop engines. No phone and no screen reader was used.
- The static site needs a web server, because browsers refuse workers and modules from `file:`.
- `frame-ancestors` needs a response header. A host that cannot send headers still gets the rest of the policy from the page itself.
