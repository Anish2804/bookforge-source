"""P15: secrets, dependencies, licences, workflow permissions, dangerous calls and the service's access tests."""

from __future__ import annotations

import json
import re
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from .common import ROOT, BfError, evidence, git, run
from .service import ACCEPTED, _suite, inventory
from .testing import build

WEB = ROOT / "web"
LEAK = 9
# Calls that turn data into code or commands, or write without a bound. The tree needs none of them.
DANGEROUS = {
    ".py": r"shell\s*=\s*True|\beval\(|\bexec\(|\bpickle\b|yaml\.load\(|\bos\.system\(|\bmktemp\(\)",
    ".cpp": r"\b(?:system|popen|strcpy|strcat|sprintf|vsprintf|gets|alloca|tmpnam)\s*\(",
    ".ts": r"innerHTML|dangerouslySetInnerHTML|\beval\(|new Function\(|document\.write",
}
DANGEROUS |= {".hpp": DANGEROUS[".cpp"], ".tsx": DANGEROUS[".ts"], ".mjs": DANGEROUS[".ts"], ".html": DANGEROUS[".ts"]}


def dangerous_calls(name: str, text: str) -> list[str]:
    pattern = DANGEROUS.get(Path(name).suffix)
    return [f"{name}:{i}: {line.strip()[:100]}" for i, line in enumerate(text.splitlines(), 1) if pattern and re.search(pattern, line)]


def workflow_problems(name: str, text: str) -> list[str]:
    """What a pull request or a compromised action could use."""
    found = []
    if not re.search(r"^permissions:\s*(?:\{\}|read-all|\n(?:\s+[\w-]+:\s*(?:read|none)\n?)+)", text, re.M):
        found.append("no read-only permissions at the top level")
    if re.search(r":\s*write(?:-all)?\s*$", text, re.M):
        found.append("grants write access")
    if "pull_request_target" in text or "workflow_run" in text:
        found.append("runs with the base repository's rights on foreign code")
    if re.search(r"\$\{\{\s*(?:secrets\.|github\.event\.|github\.head_ref)", text):
        found.append("uses a secret or text an outsider controls")
    found += [f"action is not pinned to a commit: {x}" for x in re.findall(r"uses:\s*(\S+)", text) if not x.startswith("./") and not re.search(r"@[0-9a-f]{40}$", x)]
    if text.count("runs-on:") != text.count("timeout-minutes:"):
        found.append("a job without a time limit")
    return [f"{name}: {x}" for x in found]


def lock_problems(packages: dict[str, dict]) -> list[str]:
    found = []
    for name, p in packages.items():
        if not name:
            continue
        if not p.get("integrity", "").startswith("sha512-") or not p.get("resolved", "").startswith("https://registry.npmjs.org/"):
            found.append(f"{name}: not pinned by digest to the public registry")
        if not any(x.lower() in p.get("license", "").lower() for x in (*ACCEPTED, "BlueOak")):
            found.append(f"{name}: licence {p.get('license', 'missing')}")
    return found


def leaks(repository: Path) -> bool:
    """Whether any commit holds something that looks like a secret. The value is never printed."""
    done = run(["gitleaks", "detect", "--source", repository, "--redact", "--no-banner", "--exit-code", str(LEAK)], capture=True, check=False)
    if done.returncode not in (0, LEAK):  # its own failures also end with status 1
        raise BfError(f"gitleaks did not run: {done.stderr[-300:]}")
    return done.returncode == LEAK


def _secrets() -> dict:
    return {"commits": int(git("rev-list", "--count", "--all")), "problems": ["gitleaks reports a secret in the history"] if leaks(ROOT) else []}


def _python() -> dict:
    locked = run(["uv", "lock", "--check"], capture=True, check=False).returncode == 0
    done = run(["uv", "audit", "--locked", "--output-format", "json", "--preview-features", "audit-command,json-output"], capture=True, check=False)
    if not done.stdout.startswith("{"):
        raise BfError(f"the Python audit did not run: {done.stderr[-500:]}")
    report = json.loads(done.stdout)
    known = [f"{v.get('dependency', {}).get('name', '?')}: {v.get('id', '?')}" for v in report["vulnerabilities"]]
    return {"packages": report["summary"]["audited_packages"], "licences": len(inventory()), "problems": known + ([] if locked else ["uv.lock does not match pyproject.toml"])}


def _javascript() -> dict:
    packages = json.loads((WEB / "package-lock.json").read_text())["packages"]
    done = run(["npm", "audit", "--json"], capture=True, check=False, cwd=WEB)
    report = json.loads(done.stdout or "{}")
    if "vulnerabilities" not in report:
        raise BfError(f"the npm audit did not run: {report.get('message') or done.stderr[-500:]}")
    return {"packages": len(packages) - 1, "problems": lock_problems(packages) + [f"{n}: {v['severity']}" for n, v in report["vulnerabilities"].items()]}


def _source() -> dict:
    problems, files = [], 0
    for name in git("ls-files").splitlines():
        path = ROOT / name
        try:
            text = path.read_text()
        except (UnicodeDecodeError, FileNotFoundError):
            continue
        files += 1
        if str(Path.home()) in text:
            problems.append(f"{name}: names a path of this machine")
        if name != "tools/bflib/security.py" and not name.startswith("tests/python/"):
            problems += dangerous_calls(name, text)
        if name.startswith(".github/workflows/"):
            problems += workflow_problems(name, text)
    return {"files": files, "problems": problems}


def _access() -> dict:
    build("release")
    rows = [_suite(x) for x in ("api", "streams", "jobs")]
    return {"suites": rows, "problems": [f"service tests failed: {r['suite']}" for r in rows if r["exit_code"]]}


def security() -> dict:
    started = time.time()
    checks = {"secrets in history": _secrets, "python packages": _python, "javascript packages": _javascript, "source and workflows": _source, "service access and faults": _access}
    with ThreadPoolExecutor(len(checks)) as pool:
        results = {name: f.result() for name, f in {name: pool.submit(f) for name, f in checks.items()}.items()}
    evidence("P15", "security", {"checks": results}, started)
    for name, r in results.items():
        print(f"security: {name}: {len(r['problems'])} problems, " + ", ".join(f"{v} {k}" for k, v in r.items() if isinstance(v, int)))
    if problems := [p for r in results.values() for p in r["problems"]]:
        raise BfError("security:\n" + "\n".join(problems[:40]))
    return results
