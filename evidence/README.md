# Evidence

Recorded results. Every figure in the documentation and on the page comes from here. The files are written by `tools/bf` and not by hand.

## A record

Each JSON file has the phase, the command, the time in UTC, the commit and whether the sources had uncommitted changes, followed by the result. `verify.json` says whether the gate of the phase passed and for which sources.

A measurement also has a directory. It holds the protocol, the raw outcome of every run, the machine without private details, the commands, a readable `summary.md` and checksums. Medians, ratios and intervals can be recomputed from the outcomes, and `tools/bf evidence audit` does so for the main ones.

## Phases

| Phase | Checks |
|---|---|
| [P00](P00/) | Machine, tools and lab inventory |
| [P01](P01/) | Command line and build. The first test was seen failing |
| [P02](P02/) | Data generator and the owner's lab files |
| [P03](P03/) | Two independent references agree |
| [P04](P04/) | Clock calibration and the hand-written baselines |
| [P05](P05/) | Layout registry, every layout against the reference |
| [P06](P06/) | The race between layouts |
| [P07](P07/) | The frozen choice on unseen workloads. Judged once and not repeated |
| [P08](P08/) | Wire format and the two-line network |
| [P09](P09/) | Recovery and who may act |
| [P10](P10/) | Journal, crashes, seeking |
| [P11](P11/) | Engine: latency, scaling, observers, journal, hardware counters |
| [P12](P12/) | Service, load, restore |
| [P13](P13/) | Browser build equal to the native one |
| [P14](P14/) | Page in three browsers, page speed |
| [P15](P15/) | Fuzzing, soak, sanitizers, overload, security |
| [P16](P16/) | Package, installation, rollback |
| [P17](P17/) | Documentation and the public page |
| [P18](P18/) | Final audit |

`tools/bf verify PNN` runs a gate again and replaces its files. Earlier results stay in git. P02 needs the lab files, P17 and P18 the published page.

## Limits

All timings come from one laptop with synthetic data. A missed target is recorded like a met one. The checksums show accidental changes. They do not prove who made the files.
