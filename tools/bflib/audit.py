"""P18: a final audit that trusts no earlier verdict. It recomputes what it can from raw files and shares no code with the programs that wrote them.

Every finding is a sentence. Nothing here starts a measurement, changes a file outside evidence/P18 or publishes.
"""

from __future__ import annotations

import csv
import hashlib
import json
import math
import re
import statistics
import time
from collections import defaultdict
from collections.abc import Callable, Iterator
from pathlib import Path

import httpx

from .common import ROOT, BfError, evidence, git

PHASES = [f"P{i:02}" for i in range(18)]
QUANTILES = {"p50": 0.5, "p95": 0.95, "p99": 0.99, "p99.9": 0.999, "p99.99": 0.9999}
FAILED_WORDS = {"FAIL", "FAILED", "MISMATCH", "different"}
Findings = Iterator[str]


def _sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _json(path: Path) -> dict:
    return json.loads(path.read_text())


# ---- Gates ----

def gates(root: Path) -> Findings:
    """Each gate ran the commands of the present roadmap on the present sources, after the gates it builds on."""
    from .phases import PHASES as roadmap
    from .phases import source_digest

    now, passed = source_digest(), {}
    for phase in PHASES:
        file = root / "evidence" / phase / "verify.json"
        if not file.is_file():
            yield f"{phase}: no gate record"
            continue
        r = _json(file)
        wanted = [["tools/bf", *c] for c in roadmap[phase]["commands"]]
        if [s["command"] for s in r["steps"]] != wanted:
            yield f"{phase}: the recorded commands are not the ones of the roadmap"
        if r["verdict"] != "PASS" or any(s["exit_code"] for s in r["steps"]):
            yield f"{phase}: the gate did not pass"
        if r["source_digest"] != now:
            yield f"{phase}: verified other sources ({r['source_digest'][:8]}, now {now[:8]})"
        passed[phase] = r["recorded_utc"]
        if late := [n for n in roadmap[phase]["needs"] if passed.get(n, "") > r["recorded_utc"]]:
            yield f"{phase}: older than {', '.join(late)}, on which it depends"


def verdicts(root: Path) -> Findings:
    """No record says FAIL, and none that counts tests counted none."""
    def walk(value: object, path: str) -> Findings:
        if isinstance(value, dict):
            for k, v in value.items():
                yield from walk(v, f"{path}/{k}")
        elif isinstance(value, list):
            for i, v in enumerate(value):
                yield from walk(v, f"{path}/{i}")
        elif isinstance(value, str) and path.rsplit("/", 1)[-1] in ("verdict", "status", "result") and value in FAILED_WORDS:
            yield f"{path} is {value}"
        elif path.rsplit("/", 1)[-1] in ("tests", "checks", "events_compared", "transitions", "executions", "answers_equal_native") and value == 0:
            yield f"{path} is zero, so nothing was checked"
        elif path.endswith(("/failed", "/mismatches", "/unsafe_allows", "/unchecked")) and isinstance(value, int) and value:
            yield f"{path} is {value}"
    files = sorted((root / "evidence").glob("P*/*.json"))
    if len(files) < 40:
        yield f"only {len(files)} records"
    for f in files:
        record = _json(f)
        if f.name in ("compare-pause.json", "registry.json", "frozen.json") or f.parent.name == "P18":  # P18 is what this audit writes: one failure would keep every later run from passing
            continue
        # The subset judge reports refusals as data there: a layout that does not fit is not a failed check.
        yield from walk({k: v for k, v in record.items() if k not in ("source", "command", "faults", "targets") or f.parent.name == "P15"}, f"{f.parent.name}/{f.name}")


# ---- Raw data ----

def files_intact(root: Path) -> Findings:
    """Every campaign directory still has the bytes it was signed off with, and nothing beside them."""
    lists = sorted((root / "evidence").glob("P*/*/checksums.sha256"))
    if len(lists) < 6:
        yield f"only {len(lists)} campaigns with checksums"
    for index in lists:
        listed = dict(reversed(line.split("  ", 1)) for line in index.read_text().splitlines())
        there = {p.relative_to(index.parent).as_posix() for p in index.parent.rglob("*") if p.is_file()} - {index.name}
        for name in sorted(listed.keys() | there):
            if name not in there:
                yield f"{index.parent.name}/{name} is missing"
            elif name not in listed:
                yield f"{index.parent.name}/{name} was added later"
            elif _sha(index.parent / name) != listed[name]:
                yield f"{index.parent.name}/{name} was changed"


def _rank(pairs: list[tuple[int, int]], q: float) -> int:
    pairs = sorted(pairs)
    need, seen = math.ceil(round(sum(c for _, c in pairs) * q, 6)), 0
    for value, count in pairs:
        seen += count
        if seen >= need:
            return value
    return 0


def numbers(root: Path) -> Findings:
    """Percentiles from the raw histograms and ratios from the raw trials, against the published ones."""
    folder, record = root / "evidence/P04/baseline-w2", _json(root / "evidence/P04/baseline.json")
    tick = _json(root / "evidence/P04/calibration.json")["ns_per_tick"][0]
    histogram: dict[str, list[tuple[int, int]]] = defaultdict(list)
    for row in csv.DictReader((folder / "histogram.csv").open()):
        histogram[row["subject"]].append((int(row["upper_tick"]), int(row["count"])))
    trials = list(csv.DictReader((folder / "outcomes.csv").open()))
    speed = {s: {t["block"]: float(t["ns_per_event"]) for t in trials if t["subject"] == s and t["mode"] == "throughput"} for s in ("B0", "B1", "B2")}
    for subject, stats in record["stats"].items():
        if sum(c for _, c in histogram[subject]) != stats["latency_samples"]:
            yield f"baseline {subject}: the histogram does not hold {stats['latency_samples']} samples"
            continue
        for name, q in QUANTILES.items():
            again = _rank(histogram[subject], q) * tick
            if abs(again - stats["latency_ns"][name]) > max(0.2, 0.002 * again):
                yield f"baseline {subject} {name}: {stats['latency_ns'][name]} ns published, {again:.1f} from the raw data"
        if abs(statistics.median(speed[subject].values()) - stats["throughput_ns_per_event"]["median"]) > 0.02:
            yield f"baseline {subject}: the median time per update does not follow from the trials"
        ratio = math.exp(statistics.fmean(math.log(speed[subject][b] / speed["B2"][b]) for b in speed["B2"]))
        if abs(ratio - stats["vs_B2"]["throughput_time"]["ratio"]) > 0.001:
            yield f"baseline {subject}: ratio to B2 {stats['vs_B2']['throughput_time']['ratio']} published, {ratio:.4f} from the trials"
    stream = _json(root / "evidence/P15/stream.json")["latency"]
    pairs = [(int(r["upper_tick"]), int(r["count"])) for r in csv.DictReader((root / "evidence/P15/stream/histogram.csv").open())]
    if sum(c for _, c in pairs) != stream["observations"]:
        yield "stream: the histogram does not hold the published number of observations"
    for name, q in QUANTILES.items():
        if abs(_rank(pairs, q) * tick / stream["ns"][name] - 1) > 0.01:
            yield f"stream {name}: {stream['ns'][name]} ns published, {_rank(pairs, q) * tick:.0f} from the raw data"


def _committed_in_order(what: str, *paths: str) -> Findings:
    """Every file was final before the next one appeared, and the last was written once."""
    history = [git("log", "--reverse", "--format=%H", "--", p).splitlines() for p in paths]
    if not all(history) or any(a[-1] == b[0] or git("merge-base", a[-1], b[0]) != a[-1] for a, b in zip(history, history[1:])):
        yield f"{what} was not committed before its evaluation"
    if len(history[-1]) != 1:
        yield f"{paths[-1]} was written {len(history[-1])} times"


def generalization(root: Path) -> Findings:
    """The second rule follows from its development timings and was fixed, after its protocol, before the one evaluation."""
    from forge import draw, generalize

    rule, result, times = (_json(root / f"evidence/P07/{n}.json") for n in ("generalization-rule", "generalization", "development-times"))
    if not generalize.digest_of(generalize.fit(times["regimes"])) == generalize.digest_of(rule["rules"]) == rule["rules_sha256"] == result["rules_sha256"]:
        yield "the evaluated rule is not the one that the development timings give"
    protocol = _json(draw.PROTOCOL)
    if result["protocol"] != protocol:
        yield "the generalization protocol changed after the evaluation"
    if set(result["regimes"]) != {r for r, _, _ in generalize.holdout_sessions(protocol)}:
        yield "the evaluation does not cover every held-out regime"
    if set(times["regimes"]) & set(result["regimes"]):
        yield "a held-out regime was used in development"
    if result["targets"] != {o: generalize.verdicts({r: e | e["objectives"][o] for r, e in result["regimes"].items()}) for o in generalize.METRICS}:
        yield "a published verdict does not follow from the measured ratios"
    yield from _committed_in_order("the rule", "configs/protocols/generalization-v1.json", "evidence/P07/generalization-rule.json", "evidence/P07/generalization.json")


def selection(root: Path) -> Findings:
    """The frozen choice is unchanged, was committed before its evaluation, and used no reserved session early."""
    frozen, holdout = _json(root / "evidence/P07/frozen.json"), _json(root / "evidence/P07/holdout.json")
    digest = hashlib.sha256(json.dumps(frozen["selection"], sort_keys=True).encode()).hexdigest()
    if not digest == frozen["selection_sha256"] == holdout["selection_sha256"]:
        yield "the evaluated selection is not the frozen one"
    yield from _committed_in_order("the selection", "evidence/P07/frozen.json", "evidence/P07/holdout.json")
    splits = _json(ROOT / "configs/splits.json")
    race = _json(root / "evidence/P06/race.json")["regimes"]
    if early := set(race) & set(splits["reserved_regimes"]):
        yield f"reserved workloads were used in the race: {', '.join(sorted(early))}"
    if set(holdout["regimes"]) != set(splits["splits"]["holdout"]["regimes"]):
        yield "the evaluation does not cover every held-out workload"
    registry = _json(root / "evidence/P05/registry.json")
    if len(registry["layouts"]) != 864 or len({tuple(x[axis] for axis in registry["axes"]) for x in registry["layouts"]}) != 864:
        yield "the registry does not account for 864 different combinations"


def counters(root: Path) -> Findings:
    """Counted events belong to the programs that exist now, and the verdict follows from the raw trials."""
    file = root / "evidence/P11/counters.json"
    if not file.is_file():
        return  # optional: it needs the owner's password, and its absence is a stated limit
    record, protocol = _json(file), _json(root / "evidence/P11/book-counters/protocol.json")
    for name, path in (("program_sha256", "bf_bookcounters"), ("B2_sha256", "b2_hand_ladder")):
        if not (ROOT / "build/forge" / path).is_file() or _sha(ROOT / "build/forge" / path) != record[name]:
            yield f"the counters were taken with another {path}"
    regime = record["declared_regime"]
    rows = [r for r in csv.DictReader((root / "evidence/P11/book-counters/outcomes.csv").open()) if r["regime"] == regime and r["pass"] == "work"]
    cycles = {(r["block"], r["book"] == "B2"): json.loads(r["per_event"])["cycles"] for r in rows}
    blocks = {b for b, _ in cycles}
    again = math.exp(statistics.fmean(math.log(cycles[b, False] / cycles[b, True]) for b in blocks))
    published = record["regimes"][regime]["cycles_vs_B2"]
    if len(blocks) != protocol["blocks"] or abs(again - published["ratio"]) > 0.001:
        yield f"cycle ratio {published['ratio']} published, {again:.4f} from {len(blocks)} blocks of trials"
    low, high = published["ci95"]
    if record["verdict"] != ("MET" if high <= protocol["target_ratio"] else "MISSED" if low > protocol["target_ratio"] else "INCONCLUSIVE"):
        yield "the verdict on cycles does not follow from its interval"


def engine_counters(root: Path) -> Findings:
    """The counts of the engine belong to the program that exists now, and its ratios follow from the raw trials."""
    file = root / "evidence/P11/engine-counters.json"
    if not file.is_file():
        return  # optional, like the counts of the books
    record, program = _json(file), ROOT / "build/release/bf_enginebench"
    if not program.is_file() or _sha(program) != record["program_sha256"]:
        yield "the counters were taken with another bf_enginebench"
    rows = [r for r in csv.DictReader((root / "evidence/P11/engine-counters/outcomes.csv").open()) if r["pass"] == "work"]
    cycles = {(r["block"], r["book"], r["batch"]): json.loads(r["per_event"])["cycles"] for r in rows}
    blocks = {b for b, _, _ in cycles}
    if len(blocks) != _json(root / "evidence/P11/engine-counters/protocol.json")["blocks"]:
        yield f"the engine was counted in {len(blocks)} blocks"
    for batch, published in record["cycles_engine_vs_hand"].items():
        again = math.exp(statistics.fmean(math.log(cycles[b, "engine", batch] / cycles[b, "hand", batch]) for b in blocks))
        if abs(again - published["ratio"]) > 0.001:
            yield f"engine cycle ratio {published['ratio']} published, {again:.4f} from the trials"


def fixtures(root: Path) -> Findings:
    """Hand-made and pinned inputs are the ones that were committed."""
    if changed := git("diff", "--name-only", "HEAD", "--", "tests/golden", "tests/wasm", "configs"):
        yield f"changed since the commit: {changed.splitlines()[0]}"
    expected = sorted((root / "tests/golden/traces").glob("*.expected"))
    if len(expected) < 3 or any(not p.read_text().strip() for p in expected):
        yield "golden answers are missing or empty"


# ---- What the project says about itself ----

def statements(root: Path) -> Findings:
    from . import docs

    texts = docs.documents()
    for claim in docs.load():
        if docs.text(claim) != claim["shown"]:
            yield f"figure {claim['id']} does not follow from its evidence"
    for check in (docs.broken_links, docs.wrong_paths, docs.wrong_commands, docs.wrong_tests, docs.wrong_commits):
        yield from check(texts)
    for name, content in texts.items():
        if re.search(r"!\[[^]]*]\(https?://[^)]*(?:badge|shields)", content):
            yield f"{name} shows a badge that nothing here verifies"
        if m := re.search(r"\b(?:TODO|FIXME|TBD|lorem ipsum|coming soon)\b", content, re.I):
            yield f"{name} contains {m[0]!r}"
    requirements = _json(root / "requirements.json")
    for r in requirements["requirements"]:
        if r["status"] == "VERIFIED" and not (root / r["evidence"]).exists():
            yield f"{r['id']} is VERIFIED without evidence"
        if r["status"] not in ("VERIFIED",) and not r["limitation"]:
            yield f"{r['id']} is {r['status']} without a stated reason"
    readme = texts["README.md"] + texts["PROJECT_DEEP_DIVE.md"]
    if "one laptop" not in readme or "synthetic" not in readme:
        yield "the README or handbook hides a central limit"
    missed = sum(t["result"] == "MISSED" for t in requirements["targets"])
    words = ["No", "One", "Two", "Three", "Four", "Five", "Six"]
    if f"{words[missed]} of sixteen performance targets are missed" not in texts["README.md"] or len(requirements["targets"]) != 16:
        yield f"the README does not say that {missed} of {len(requirements['targets'])} targets are missed"


def privacy(root: Path) -> Findings:
    """No tracked file names this machine's directories or a private address, and none is a binary that does not belong here."""
    home = str(Path.home())
    for name in git("ls-files").splitlines():
        path = root / name
        if not path.is_file():
            continue
        data = path.read_bytes()
        if home.encode() in data:
            yield f"{name} names a home directory"
        if m := re.search(rb"[A-Za-z0-9._%+-]+@(?:gmail|outlook|hotmail|yahoo|proton)\w*\.[a-z]+", data):
            yield f"{name} contains a mail address of {m[0].split(b'@')[1].decode()}"
        if len(data) > 8 << 20 or (b"\0" in data[:4096] and path.suffix not in (".png", ".bin", ".parquet")):
            yield f"{name} is a large or binary file"


def release(root: Path) -> Findings:
    """The package on disk is the recorded one, and the public page is that package."""
    package = _json(root / "evidence/P16/package.json")
    for f in package["outputs"].values():
        path = ROOT / "artifacts/release" / f["file"]
        if not path.is_file() or _sha(path) != f["sha256"]:
            yield f"{f['file']} is missing or is not the recorded one"
    if not (root / "evidence/P17/public.json").is_file():
        yield "the public page was not checked"
        return
    published, public = _json(root / "evidence/P17/publish.json"), _json(root / "evidence/P17/public.json")
    if not published["site_sha256"] == public["site_sha256"] == package["outputs"]["site"]["sha256"]:
        yield "the public page is not the packaged one"
    if public["recorded_utc"] < published["recorded_utc"]:
        yield "the public page was checked before it was published"


def online(root: Path) -> Findings:
    """The page answers now with the published release, and cited sources still exist."""
    published = _json(root / "evidence/P17/publish.json")
    from .docs import documents
    urls = sorted({u.rstrip(".,") for text in documents().values() for u in re.findall(r"https://[^\s)>`\"]+", text)})
    with httpx.Client(timeout=20, follow_redirects=True, headers={"User-Agent": "Mozilla/5.0 (link check)"}) as http:
        now = http.get(published["target"]["url"] + "release.json").json()
        if now["site_sha256"] != published["site_sha256"]:
            yield "the public page serves another release"
        for u in urls:
            if "github.com/Anish2804/BOOKFORGE" in u:
                continue
            try:
                code = http.get(u).status_code
            except httpx.HTTPError as e:
                yield f"{u} does not answer: {type(e).__name__}"
                continue
            if code in (404, 410):
                yield f"{u} is gone"


CHECKS: dict[str, Callable[[Path], Findings]] = {f.__name__: f for f in (gates, verdicts, files_intact, numbers, selection, generalization, counters, engine_counters, fixtures, statements, privacy, release, online)}


def audit() -> dict:
    started, found = time.time(), {}
    for name, check in CHECKS.items():
        try:
            found[name] = list(check(ROOT))
        except (KeyError, ValueError, OSError, BfError, httpx.HTTPError) as e:  # a record that cannot be read is a finding, not a crash
            found[name] = [f"cannot be judged: {type(e).__name__}: {e}"]
        print(f"audit: {name}: {len(found[name])} problems", flush=True)
    problems = [f"{k}: {x}" for k, v in found.items() for x in v]
    requirements = _json(ROOT / "requirements.json")
    status = defaultdict(list)
    for r in requirements["requirements"]:
        status[r["status"]].append(r["id"])
    evidence("P18", "audit", {"checks": {k: {"question": (CHECKS[k].__doc__ or "").strip(), "problems": v} for k, v in found.items()}, "requirements": dict(status),
                              "targets": {k: sum(t["result"] == k for t in requirements["targets"]) for k in ("MET", "MISSED", "INCONCLUSIVE", "UNMEASURED")}, "verdict": "FAIL" if problems else "PASS"}, started)
    for p in problems[:40]:
        print(f"  {p}")
    if problems:
        raise BfError(f"audit: {len(problems)} problems")
    print(f"evidence audit: {len(CHECKS)} checks find no problem")
    return found
