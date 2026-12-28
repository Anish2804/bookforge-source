# Browser build

The reference book, all 108 distinct layout programs, both hand-written baselines, the recovery laboratory and time travel, compiled to WebAssembly from the native sources. It runs in a dedicated worker and needs no server beyond static files.

## Build and check

Emscripten 7.0.5 goes into the repository folder (1.6 GB, ignored by git) and changes nothing outside it:

```bash
git clone --branch 7.0.5 --depth 1 https://github.com/emscripten-core/emsdk .tools/emsdk
.tools/emsdk/emsdk install 7.0.5 && .tools/emsdk/emsdk activate 7.0.5
tools/bf build --preset wasm      # build/wasm/wasm holds the files to serve
tools/bf test wasm-parity
tools/bf export demo.bfa          # the burst demonstration; --journal DIR and --trace FILE choose others
```

## One interpreter, two builds

`bf::portable::Session` takes a line of text and returns JSON; `include/bookforge/portable/session.hpp` lists the commands. `bf_portable` is the native build of it, `wasm/module.cpp` the browser build. The gate sends identical commands to both and requires identical bytes:

| Compared | Also checked against |
|---|---|
| Golden traces, every state | expectations computed by hand |
| 100 random traces, every state | the Python oracle |
| Generated files for all ten workloads | |
| 110 kernels on five workloads, every outcome | the reference book, inside each build |
| 19 recovery scenarios: report, journal files, seeks, states | |
| 95 views of a trace: book, trade tape, heatmap, profile | the reference state export |
| 3,132 storage updates of single events in all 108 layouts | the arena before and after, compared byte by byte |
| Memory of all 108 layouts under six configurations | the Python registry's model |
| 617 readiness decisions, each under four pause policies | the rules restated in Python |
| 31 refused commands, with their messages | |

The C++ unit tests also run as WebAssembly, except those for sockets, threads and measurement.

## Files served together

| File | Role |
|---|---|
| `client.mjs` | The page's side: `Client.start()`, `open(buffer)`, `ask(command)`, `text(command)`, `read(path)` for downloads, `close()` |
| `worker.mjs` | One request at a time. Answers move as transferred buffers of at most 16 MiB |
| `runtime.mjs` | Owns the module. After a trap it refuses further work, because its memory can no longer be trusted |
| `archive.mjs` | Reads archives |
| `bookforge.mjs`, `bookforge.wasm` | Compiler output |

At most 64 requests may wait. Closing, or a crash, rejects all of them. A content security policy of `script-src 'self' 'wasm-unsafe-eval'` is enough.

## Versions

The page, its worker, the module and an archive each state an API version; the last two also state their event and journal formats. Any difference is refused with `version_mismatch` before a file is written. Raise `kApiVersion` and `API` together when a command changes meaning.

## Archives

`bf.archive.v1` is one file: `BFARCH01`, header length, SHA-256 of the header, JSON header, then the files. The header lists each file's path, size and SHA-256. All of it is checked before the first file is unpacked, and paths cannot leave the archive's directory. The checksums detect damage. They do not prove who made the archive.

`layouts.json` in each archive lists all 864 registered layouts with the kernel that runs each one, or the reason a browser cannot.

## Not available in a browser

| Missing | Why |
|---|---|
| Huge-page layouts | A page cannot choose its page size |
| Prefetching layouts | WebAssembly has no prefetch instruction |
| Vectorized occupancy scan | Written for AVX2 |
| Feed over sockets, threaded engine, cycle counter | No counterpart in this build. Line arrivals are simulated and nothing is received from a network |

A module may use 1 GiB. A layout that needs more, such as a direct ID table over a wide range, answers `insufficient_memory`.

## Measurements

Recorded by the gate in `evidence/P13/wasm-parity.json`, with headless Chromium, Firefox and WebKit over loopback on one laptop. They describe that browser and are not evidence about native latency. Firefox and WebKit round their clock to 1 ms; the resolution is recorded beside the numbers. No real network was involved, and phones were not tested.
