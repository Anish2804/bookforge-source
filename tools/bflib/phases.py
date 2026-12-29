"""Phase gates. Each entry is the exact command row from the roadmap; a phase without one fails."""

from __future__ import annotations

import hashlib
import json
import time

from .common import EXIT_NOT_IMPLEMENTED, RELEASE, ROOT, BfError, evidence, git

PHASES: dict[str, dict] = {
    "P00": {"needs": [], "commands": [["doctor", "--read-only"]]},
    "P01": {"needs": ["P00"], "commands": [["build", "--preset", "debug"], ["test", "unit"]]},
    "P02": {"needs": ["P01"], "commands": [["data", "audit", "--profile", "lab"], ["data", "verify", "--seed", "73"]]},
    "P03": {"needs": ["P02"], "commands": [["test", "golden"], ["test", "differential", "--seeds", "100"]]},
    "P04": {"needs": ["P03"], "commands": [["bench", "calibrate"], ["bench", "baseline", "--workload", "W2"]]},
    "P05": {"needs": ["P03", "P04"], "commands": [["forge", "enumerate", "--all"], ["forge", "verify", "--set", "initial-eight"]]},
    "P06": {"needs": ["P05"], "commands": [["forge", "train", "--split", "train"], ["forge", "race", "--split", "validation", "--resume"]]},
    "P07": {"needs": ["P06"], "commands": [["forge", "freeze"], ["forge", "evaluate", "--split", "holdout"], ["forge", "freeze", "--split", "development"], ["forge", "evaluate", "--split", "generalization"]]},
    "P08": {"needs": ["P03"], "commands": [["test", "wire"], ["lab", "network", "--scenario", "dual-line"]]},
    "P09": {"needs": ["P08"], "commands": [["test", "recovery"], ["lab", "compare-pause"]]},
    "P10": {"needs": ["P09"], "commands": [["test", "journal-faults"], ["replay", "verify-seeks", "--count", "1000"]]},
    "P11": {"needs": ["P07", "P10"], "commands": [["test", "concurrency"], ["bench", "matrix", "--profile", "native", "--resume"], ["bench", "tail"], ["bench", "io"], ["web", "build"], ["bench", "page"], ["bench", "page-live"]]},
    "P12": {"needs": ["P10"], "commands": [["test", "api"], ["test", "storage-restore"], ["bench", "service"]]},
    "P13": {"needs": ["P07", "P10"], "commands": [["build", "--preset", "wasm"], ["test", "wasm-parity"]]},
    "P14": {"needs": ["P12", "P13"], "commands": [["web", "build"], ["test", "browser"], ["web", "audit"]]},
    "P15": {"needs": ["P11", "P14"], "commands": [["test", "coverage"], ["test", "mutants"], ["bench", "overload"], ["bench", "stream"], ["test", "sanitizers"],
                                                  ["test", "fuzz", "--profile", "release", "--resume"], ["test", "soak", "--duration", "2h"], ["test", "security"]]},
    "P16": {"needs": ["P15"], "commands": [["bench", "builds"], ["package", "--offline"], ["test", "deploy-local"], ["test", "rollback"], ["test", "clean-ci"]]},
    # The authorized publication happens between the rehearsal and the public check, by hand. Rendering first puts the figures of this run into the text.
    "P17": {"needs": ["P16"], "commands": [["docs", "render"], ["docs", "verify"], ["publish", "--dry-run"], ["test", "public"]]},
    "P18": {"needs": ["P17"], "commands": [["verify", "all", "--profile", "release"], ["evidence", "audit"]]},
}


def source_digest() -> str:
    """Identity of everything that can change a result: tracked and new files, minus prose and evidence."""
    if RELEASE:
        return RELEASE["source_digest"]
    h = hashlib.sha256()
    for name in sorted(git("ls-files", "-co", "--exclude-standard").splitlines()):
        path = ROOT / name
        if name.startswith(("docs/", "evidence/")) or name.endswith(".md") or name == "requirements.json" or not path.is_file():
            continue
        h.update(name.encode() + b"\0" + hashlib.sha256(path.read_bytes()).digest())
    return h.hexdigest()


def verify_if_stale(phase: str, profile: str) -> None:
    """Evidence of the same sources counts. A finished campaign is not repeated silently, and this says which case it was."""
    record = ROOT / "evidence" / phase / "verify.json"
    fresh = record.is_file() and (r := json.loads(record.read_text()))["verdict"] == "PASS" and r["source_digest"] == source_digest()
    print(f"{phase}: {'evidence is current' if fresh else 'stale, verifying again'}")
    if not fresh:
        verify(phase, profile)


def verify(phase: str, profile: str) -> None:
    from .cli import main

    if phase == "all":  # never the audit itself, which would start this again
        for name in PHASES:
            if name != "P18":
                verify_if_stale(name, profile)
        print("all: P00 to P17 hold for these sources")
        return
    phase = phase.upper()
    if phase not in PHASES:
        raise BfError(f"{phase}: NOT_IMPLEMENTED, no gate exists", EXIT_NOT_IMPLEMENTED)
    digest = source_digest()
    for need in PHASES[phase]["needs"]:
        verify_if_stale(need, profile)
    started, steps = time.time(), []
    for command in PHASES[phase]["commands"]:
        t = time.time()
        code = main(command)
        steps.append({"command": ["tools/bf", *command], "exit_code": code, "elapsed_s": round(time.time() - t, 2)})
        if code != 0:
            break
    if phase == "P00":
        from .doctor import inspect
        evidence("P00", "inventory", inspect(), started)
    passed = len(steps) == len(PHASES[phase]["commands"]) and all(s["exit_code"] == 0 for s in steps)
    evidence(phase, "verify", {"profile": profile, "source_digest": digest, "steps": steps, "verdict": "PASS" if passed else "FAIL"}, started)
    if not passed:
        raise BfError(f"{phase}: FAIL")
    print(f"{phase}: PASS ({profile})")
