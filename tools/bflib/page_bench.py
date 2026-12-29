"""What an open page costs the engine beside it, under a frozen protocol."""

from __future__ import annotations

import contextlib
import json
import random
import signal
import statistics
import subprocess
import sys
import tempfile
import threading
from collections.abc import Iterator
from pathlib import Path

from service.__main__ import live_path

from .bench import QUANTILES, Campaign, machine, on_mains, paired_ratio
from .common import ROOT, BfError, evidence, redact, run
from .matrix import TOOL, _ns, physical_cpus, verdict
from .service import Server
from .testing import build
from .web import WEB, Site, install


class Watcher:
    """A browser in a helper process, optionally confined to some processors."""

    def __init__(self, url: str, settle_ms: int, cpus: str | None = None, session_file: Path | None = None):
        prefix = ["taskset", "-c", cpus] if cpus else []
        self.process = subprocess.Popen([*prefix, "node", str(WEB / "tests/watch.mjs"), json.dumps({"url": url, "settle_ms": settle_ms, "session_file": session_file and str(session_file)})], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, cwd=WEB)

    def tell(self, line: str) -> dict:
        assert self.process.stdin and self.process.stdout
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()
        answer = self.process.stdout.readline()
        if not answer:
            raise BfError(f"the browser helper ended while asked for {line!r}")
        return json.loads(answer)

    def close(self) -> None:
        assert self.process.stdin
        self.process.stdin.close()
        self.process.wait(20)


def _other_cpus(engine: int) -> str:
    base = Path("/sys/devices/system/cpu")
    own = set()
    for part in (base / f"cpu{engine}/topology/thread_siblings_list").read_text().strip().split(","):
        low, _, high = part.partition("-")
        own |= set(range(int(low), int(high or low) + 1))
    return ",".join(str(n) for n in sorted(int(p.name[3:]) for p in base.glob("cpu[0-9]*")) if n not in own)


def bench_page() -> dict:
    from .data import generate

    p = json.loads((ROOT / "configs/protocols/page-observer-v1.json").read_text())
    build("release")
    install()
    trace, meta = generate(p["workload"], p["seed"], p["events"])
    rates = {"half load": p["rate_per_s"], "closed loop": 0}
    rng, rows = random.Random(p["order_seed"]), []
    with machine(exclusive=True), Site() as site:
        threading.Thread(target=site.serve_forever, daemon=True).start()
        c = Campaign("P11", "page-observer", p)
        c.cli = ("bench", "page")
        cpu = c.before["pinned_cpu"]
        apart = _other_cpus(cpu)
        free, confined = Watcher(site.url, p["settle_ms"]), Watcher(site.url, p["settle_ms"], apart)
        try:
            for block in range(p["blocks"]):
                for subject in rng.sample(list(p["subjects"]), len(p["subjects"])):
                    w = confined if subject == "playing apart" else free
                    w.tell(subject.split()[0])
                    for condition in rng.sample(list(rates), len(rates)):
                        command = [TOOL, trace, "load", "--rate", rates[condition], "--cpus", cpu]
                        r = json.loads(run(command, capture=True, timeout=120).stdout)
                        c.commands.append(redact(" ".join(map(str, command))))
                        rows.append(r | {"condition": condition, "subject": subject, "block": block})
                    seen = w.tell("leave")
                    if subject.startswith("playing") and not seen["playing"]:
                        raise BfError(f"block {block}: the page stopped playing at input {seen['position']} before the engine finished")
                    for r in rows[-len(rates):]:
                        r["page"] = seen
                print(f"block {block + 1} of {p['blocks']}", flush=True)
        finally:
            free.close()
            confined.close()
            site.shutdown()
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")

    return _finish(c, p, rows, meta, {"browser_cpus_when_apart": apart, "engine_cpu": cpu}, "page-observer")


def bench_page_live() -> dict:
    """The engine under measurement is the one the page shows, through the real service."""
    from .data import generate

    p = json.loads((ROOT / "configs/protocols/page-live-v1.json").read_text())
    build("release")
    install()
    trace, meta = generate(p["workload"], p["seed"], p["events"])
    rates = {"half load": p["rate_per_s"], "closed loop": 0}
    rng, rows = random.Random(p["order_seed"]), []
    with machine(exclusive=True), tempfile.TemporaryDirectory(prefix="bf-live-") as tmp:
        c = Campaign("P11", "page-live", p)
        c.cli = ("bench", "page-live")
        cpu = c.before["pinned_cpu"]
        apart = _other_cpus(cpu)
        others = [x for x in physical_cpus() if x != cpu]
        cpus = f"{cpu},{others[0]},{others[1]}"  # engine, unused producer, observer
        with _service(Path(tmp) / "free", None) as free, _service(Path(tmp) / "apart", apart) as confined:
            watchers = {s: Watcher(s.url, p["settle_ms"], a, s.session_file) for s, a in ((free, None), (confined, apart))}
            try:
                for block in range(p["blocks"]):
                    for subject in rng.sample(list(p["subjects"]), len(p["subjects"])):
                        service = confined if subject == "page apart" else free
                        w, watched, linked = watchers[service], subject.startswith("page"), subject in ("service", "page", "page apart")
                        if linked:
                            service.process.send_signal(signal.SIGCONT)
                        w.tell("watching" if watched else "off")
                        for condition in rng.sample(list(rates), len(rates)):
                            command = [TOOL, trace, "load", "--rate", rates[condition], "--reps", p["repetitions_per_run"], "--cpus", cpus]
                            if subject != "off":
                                command += ["--observer", "sampled"]
                            if linked:
                                command += ["--live", live_path(service.session_file)]
                            r = json.loads(run(command, capture=True, timeout=120).stdout)
                            c.commands.append(redact(" ".join(map(str, command))).replace(tmp, "$TMP"))
                            if watched:
                                r["page"] = w.tell(f"shown {r['live']['next']}")
                                if r["page"] != {"next": r["live"]["next"], "ended": True}:
                                    raise BfError(f"block {block}: the page shows {r['page']}, the engine ended at {r['live']['next']}")
                            rows.append(r | {"condition": condition, "subject": subject, "block": block})
                        w.tell("leave")
                        if linked:
                            service.process.send_signal(signal.SIGSTOP)
                    print(f"block {block + 1} of {p['blocks']}", flush=True)
            finally:
                for w in watchers.values():
                    w.close()
        if not on_mains():
            raise BfError("mains power was lost during the campaign, so it is discarded")
    seen = [r["live"] for r in rows if "live" in r]
    return _finish(c, p, rows, meta, {"browser_cpus_when_apart": apart, "engine_cpu": cpu, "observer_cpu": others[1],
                                      "views": {"sent": sum(x["sent"] for x in seen), "refused": sum(x["refused"] for x in seen)}}, "page-live")


@contextlib.contextmanager
def _service(data: Path, cpus: str | None) -> Iterator[Server]:
    """A real service that is stopped by signal whenever nobody measures it."""
    s = Server(data, (*(("taskset", "-c", cpus) if cpus else ()), sys.executable, "-m", "service"))
    try:
        s.process.send_signal(signal.SIGSTOP)
        yield s
    finally:
        s.process.send_signal(signal.SIGCONT)
        s.stop()


def _finish(c: Campaign, p: dict, rows: list[dict], meta: dict, about: dict, name: str) -> dict:
    conditions = list(p["conditions"])

    def pick(condition: str, subject: str) -> list[dict]:
        return [r for r in rows if r["condition"] == condition and r["subject"] == subject]  # appended in block order

    def against(condition: str, subject: str, base: str) -> dict:
        ratio = {q: paired_ratio([_ns(r, q) for r in pick(condition, subject)], [_ns(r, q) for r in pick(condition, base)]) for q in ("p50", *p["limits_percent"])}
        return {q: r | ({"verdict": verdict(r, p["limits_percent"][q])} if q in p["limits_percent"] else {}) for q, r in ratio.items()}

    summary = {
        "median_of_blocks_ns": {w: {s: {q: round(statistics.median(_ns(r, q) for r in pick(w, s))) for q in (*QUANTILES, "max")} for s in p["subjects"]} for w in conditions},
        "against_off": {w: {s: against(w, s, "off") for s in p["subjects"] if s != "off"} for w in conditions},
        "attribution": {w: {f"{s} vs {base}": against(w, s, base) for base, names in p["attribution"].items() for s in names} for w in conditions},
        **about,
    }
    keys = ("condition", "subject", "block")
    outcomes = [{k: r[k] for k in keys} | {"result": json.dumps({k: v for k, v in r.items() if k not in keys})} for r in rows]
    public = c.finish({"dataset": meta, "class": "synthetic"}, outcomes, {}, {"final_state_checked_in_every_run": True, "runs": len(rows)}, summary, _report(c, p, summary))
    evidence("P11", name, {"campaign": c.id, "report": f"{public.relative_to(ROOT)}/summary.md", **summary}, c.started)
    print((public / "summary.md").read_text())
    return summary


def _report(c: Campaign, p: dict, s: dict) -> str:
    ci = lambda r: f"{r['ratio']:.2f} ({r['ci95'][0]:.2f}–{r['ci95'][1]:.2f})"
    lines = [f"# {c.id}", "", f"Engine on CPU {s['engine_cpu']} of a {c.before['cpu_model']}, governor {c.before['governor']}, mains power, {p['blocks']} paired blocks. Browser: {p['browser']}. Kept apart means CPUs {s['browser_cpus_when_apart']}.", ""]
    for condition, medians in s["median_of_blocks_ns"].items():
        lines += [f"## {condition.capitalize()}", "", "| Beside the engine | p50 | p95 | p99 | p99.9 | p99.99 | max | p99 against off | | p99.9 against off | |", "|---|" + "---:|" * 6 + "---|---|---|---|"]
        for name, q in medians.items():
            r = s["against_off"][condition].get(name)
            lines.append(f"| {name} | " + " | ".join(f"{q[k]:,}" for k in (*QUANTILES, "max")) + (f" | {ci(r['p99'])} | {r['p99']['verdict']} | {ci(r['p99.9'])} | {r['p99.9']['verdict']} |" if r else " | | | | |"))
        lines += ["", *(f"- {k}: p99 {ci(r['p99'])}, p99.9 {ci(r['p99.9'])}" for k, r in s["attribution"][condition].items()), ""]
    return "\n".join([*lines, "Latencies in ns, medians over blocks. Ratios carry paired 95% intervals. Not covered: " + p["not_covered"] + ".", ""])
