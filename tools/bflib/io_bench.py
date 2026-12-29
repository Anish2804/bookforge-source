"""P11: what the engine's thread pays for the disk and for receiving, each done in two ways."""

from __future__ import annotations

import hashlib
import json
import random
import statistics
import tempfile
from pathlib import Path

from .bench import QUANTILES, Campaign, machine, on_mains, paired_ratio, quietest_cpu
from .common import ARTIFACTS, BUILD, ROOT, BfError, evidence, redact, run
from .testing import build

TOOL = BUILD / "release/bf_enginebench"


def judge_journal(direct: list[dict], ring: list[dict], limit_ns: float) -> str:
    if any(a["content"] != b["content"] for a, b in zip(direct, ring, strict=True)):
        raise BfError("io: the two journals differ on disk")
    return "MET" if all(r["stalls"] == 0 and r["append"]["ticks"]["max"] * r["ns_per_tick"] < limit_ns for r in ring) else "MISSED"


def judge_receive(ratios: dict[int, dict]) -> str:
    return "MET" if all(r["ci95"][1] <= 1.05 if backlog == 1 else r["ci95"][1] < 1 for backlog, r in ratios.items()) else "MISSED"


def _content(directory: Path) -> str:
    digest = hashlib.sha256()
    for f in sorted(directory.iterdir()):
        digest.update(f.name.encode() + f.read_bytes())
    return digest.hexdigest()


def _spread(runs: list[dict], part: str) -> dict:
    ns = lambda q: [r[part]["ticks"][q] * r["ns_per_tick"] for r in runs]
    return {q: round(statistics.median(ns(q))) for q in QUANTILES} | {"max_median": round(statistics.median(ns("max"))), "max": round(max(ns("max")))}


def bench_io() -> dict:
    from .data import generate

    p = json.loads((ROOT / "configs/protocols/io-v1.json").read_text())
    journal, receive = p["journal"], p["receive"]
    build("release")
    build("forge")
    trace, meta = generate(p["workload"], p["seed"], p["events"])
    rng, rows = random.Random(p["order_seed"]), []
    subjects = [("journal", s) for s in journal["subjects"]] + [(b, n) for b in receive["backlogs"] for n in (1, receive["batch"])]
    runs: dict[tuple, list[dict]] = {s: [] for s in subjects}
    with machine(exclusive=True):
        c = Campaign("P11", "io", p)
        c.cli = ("bench", "io")

        def once(block: int, cpus: str, subject: tuple) -> dict:
            kind, how = subject
            with tempfile.TemporaryDirectory(dir=ARTIFACTS) as tmp:
                directory = Path(tmp) / "journal"
                argv = ["journal", "--dir", directory, "--path", how, "--rate", journal["rate_per_s"], "--cpus", cpus] if kind == "journal" else ["drain", "--backlog", kind, "--receive", how, "--cpus", cpus]
                command = [TOOL, trace, *argv]
                r = json.loads(run(command, capture=True, timeout=120).stdout)
                if kind == "journal":
                    if r["commit_every"] != journal["commit_every"]:
                        raise BfError("io: the program commits at another interval than the protocol says")
                    r["content"] = _content(directory)
            c.commands.append(redact(" ".join(map(str, command))))
            rows.append({"subject": f"{kind}-{how}", "block": block, "cpus": cpus, "result": json.dumps(r)})
            return r

        for block in range(p["blocks"]):
            cpu, scan = quietest_cpu()
            cores = [x["cpu"] for x in scan]
            cpus = f"{cpu},{cores[(cores.index(cpu) + 1) % len(cores)]}"
            for s in rng.sample(subjects, len(subjects)):
                runs[s].append(once(block, cpus, s))
            print(f"block {block + 1} of {p['blocks']}", flush=True)
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")
    cost = lambda s: [r["ns_per_datagram"] for r in runs[s]]
    direct, ring = runs[("journal", "direct")], runs[("journal", "ring")]
    ratios = {b: paired_ratio(cost((b, receive["batch"])), cost((b, 1))) for b in receive["backlogs"]}
    summary = {"journal": {"verdict": judge_journal(direct, ring, journal["limit_ns"]),
                           "direct": {part: _spread(direct, part) for part in ("append", "commit")},
                           "ring": {part: _spread(ring, part) for part in ("append", "commit", "until_durable")},
                           "waits_for_the_disk": {"direct": sum(r["stalls"] for r in direct), "ring": sum(r["stalls"] for r in ring)}},
               "receive": {"verdict": judge_receive(ratios), "batch_over_single": {str(b): r for b, r in ratios.items()},
                           "ns_per_datagram": {str(b): {"single": round(statistics.median(cost((b, 1))), 1), "batch": round(statistics.median(cost((b, receive["batch"]))), 1)} for b in receive["backlogs"]}}}
    public = c.finish({"dataset": meta, "class": "synthetic"}, rows, {}, {"journals_identical_in_every_block": True, "final_state_checked_in_every_receive_run": True, "runs": len(rows)}, summary, _report(c, p, summary))
    evidence("P11", "io", {"campaign": c.id, "report": f"{public.relative_to(ROOT)}/summary.md", **summary}, c.started)
    print((public / "summary.md").read_text())
    return summary


def _report(c: Campaign, p: dict, s: dict) -> str:
    j, r = s["journal"], s["receive"]
    names = [*QUANTILES, "max_median", "max"]
    line = lambda title, v: f"| {title} | " + " | ".join(f"{v[q] / 1000:,.1f}" for q in names) + " |"
    return "\n".join([
        f"# {c.id}", "", f"Synthetic workload `{p['workload']}`, seed {p['seed']}, {p['events']:,} messages per run, one per datagram, {p['blocks']} blocks on a {c.before['cpu_model']}, governor {c.before['governor']}, mains power.", "",
        "## Journal", "", f"**{j['verdict']}**: no append of the background journal may reach {p['journal']['limit_ns'] / 1e6:.0f} ms. {p['journal']['rate_per_s']:,} inputs/s, a commit every {p['journal']['commit_every']:,}. "
        "In µs, medians over blocks; the last column is the longest of all blocks. Both journals were identical on disk in every block.", "",
        "| Time of | p50 | p95 | p99 | p99.9 | p99.99 | max | longest |", "|---|" + "---:|" * 7,
        line("append, direct", j["direct"]["append"]), line("append, background", j["ring"]["append"]), line("commit, direct", j["direct"]["commit"]),
        line("asking for a commit, background", j["ring"]["commit"]), line("until that commit is durable", j["ring"]["until_durable"]), "",
        "## Receiving", "", f"**{r['verdict']}**: up to {p['receive']['batch']} datagrams per system call against one. Receive, apply and publish a backlog on loopback, ns per datagram.", "",
        "| Backlog | One per call | Batch | Batch over single |", "|---:|---:|---:|---:|",
        *(f"| {b} | {r['ns_per_datagram'][b]['single']} | {r['ns_per_datagram'][b]['batch']} | {x['ratio']:.3f} ({x['ci95'][0]:.3f}–{x['ci95'][1]:.3f}) |" for b, x in r["batch_over_single"].items()), ""])
