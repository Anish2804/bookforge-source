"""P00: read-only environment and lab inventory."""

from __future__ import annotations

import json
import platform
import re
import resource
import shutil
from pathlib import Path

from .common import GIB, HOME_RESERVE, LAB, ROOT, RELEASE, ROOT_RESERVE, mem_available, run, source_identity

TOOLS = {"git": "--version", "gh": "--version", "g++": "--version", "clang++": "--version", "cmake": "--version",
         "ninja": "--version", "uv": "--version", "node": "--version", "npm": "--version", "docker": "--version",
         "valgrind": "--version", "perf": "--version", "sqlite3": "--version", "gitleaks": "version", "emcc": "--version"}


def _read(path: str) -> str | None:
    try:
        return Path(path).read_text().strip()
    except OSError:
        return None


def inspect() -> dict:
    tools = {}
    for name, flag in TOOLS.items():
        if shutil.which(name) is None:
            tools[name] = None
            continue
        done = run([name, flag], capture=True, check=False, timeout=20)
        lines = (done.stdout or done.stderr).strip().splitlines()
        tools[name] = lines[0][:100] if lines else "present"
    cpuinfo = _read("/proc/cpuinfo") or ""
    model = re.search(r"model name\s*:\s*(.+)", cpuinfo)
    flags = set((re.search(r"^flags\s*:\s*(.+)$", cpuinfo, re.M) or [None, ""])[1].split())
    perf = run(["perf", "stat", "-x,", "-e", "cycles:u", "true"], capture=True, check=False, timeout=20) if tools["perf"] else None
    counters = bool(perf and perf.returncode == 0 and re.search(r"^\d+,", perf.stderr, re.M))
    origin = run(["git", "remote", "get-url", "origin"], capture=True, check=False).stdout.strip()
    origin = re.sub(r"//[^/@]*@", "//", origin)
    scenarios = LAB / "phase29/datasets/bookforge/scenarios"
    disk = {p: shutil.disk_usage(p).free for p in ("/", str(ROOT))}
    return {
        "platform": {"system": platform.system(), "release": platform.release(), "machine": platform.machine(),
                     "os": (re.search(r'PRETTY_NAME="(.+)"', _read("/etc/os-release") or "") or [None, None])[1]},
        "cpu": {"model": model and model[1], "features": sorted(flags & {"avx2", "bmi1", "bmi2", "popcnt", "avx512f", "constant_tsc", "nonstop_tsc", "rdtscp"}),
                "smt_siblings": sorted({_read(str(p)) or "" for p in Path("/sys/devices/system/cpu").glob("cpu[0-9]*/topology/thread_siblings_list")}),
                "governor": _read("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor")},
        "memory": {"available_gib": round(mem_available() / GIB, 2), "thp": _read("/sys/kernel/mm/transparent_hugepage/enabled")},
        "disk": {"root_free_gib": round(disk["/"] / GIB, 1), "repo_free_gib": round(disk[str(ROOT)] / GIB, 1),
                 "reserves_ok": disk["/"] >= ROOT_RESERVE and disk[str(ROOT)] >= HOME_RESERVE},
        "limits": {"nofile": resource.getrlimit(resource.RLIMIT_NOFILE)},
        "perf": {"event_paranoid": _read("/proc/sys/kernel/perf_event_paranoid"), "kptr_restrict": _read("/proc/sys/kernel/kptr_restrict"),
                 "hardware_counters": "AVAILABLE" if counters else "BLOCKED"},
        "tools": tools,
        "repository": {"origin": origin, "origin_expected": origin.lower().removesuffix(".git").endswith("anish2804/bookforge"),
                       "branch": source_identity()["branch"]},
        "lab": {"scenarios": sorted(p.name for p in scenarios.glob("*.parquet")) if scenarios.is_dir() else None,
                "itch_fixture": (LAB / "phase29/datasets/bookforge/synthetic_itch.bin").is_file()},
    }


def doctor(as_json: bool) -> int:
    report = inspect()
    print(json.dumps(report, indent=2) if as_json else _render(report))
    required = [t for t in ("git", "g++", "cmake", "ninja", "uv") if report["tools"][t] is None]
    ok = report["repository"]["origin_expected"] and report["disk"]["reserves_ok"] and not required
    if not ok:
        print("doctor: NOT READY (origin, disk reserve or required tool)")
    return 0 if ok else 1


def _render(r: dict) -> str:
    missing = [t for t, v in r["tools"].items() if v is None]
    return "\n".join([
        f"cpu        {r['cpu']['model']}  siblings {r['cpu']['smt_siblings']}  governor {r['cpu']['governor']}",
        f"memory     {r['memory']['available_gib']} GiB available",
        f"disk       root {r['disk']['root_free_gib']} GiB, repo {r['disk']['repo_free_gib']} GiB free, reserves {'ok' if r['disk']['reserves_ok'] else 'VIOLATED'}",
        f"counters   {r['perf']['hardware_counters']} (perf_event_paranoid={r['perf']['event_paranoid']})",
        f"missing    {', '.join(missing) or 'none'}",
        f"release    {RELEASE['name']}, commit {RELEASE['source']['commit'][:12]}" if RELEASE else f"origin     {'verified' if r['repository']['origin_expected'] else 'UNEXPECTED'}  branch {r['repository']['branch']}",
        f"lab        {len(r['lab']['scenarios'] or [])} scenarios, itch fixture {'present' if r['lab']['itch_fixture'] else 'absent'}"])
