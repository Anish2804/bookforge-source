from __future__ import annotations

import argparse
import sys
from pathlib import Path

from .common import VERSION, BfError

def parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="tools/bf", description="BookForge repository CLI")
    p.add_argument("--version", action="version", version=f"bookforge {VERSION}")
    sub = p.add_subparsers(dest="command", required=True)
    d = sub.add_parser("doctor", help="read-only environment and lab inventory")
    d.add_argument("--read-only", action="store_true", help="accepted for clarity; doctor never writes")
    d.add_argument("--json", action="store_true")
    b = sub.add_parser("build", help="configure and build a CMake preset")
    b.add_argument("--preset", default="debug")
    t = sub.add_parser("test", help="run one correctness gate")
    t.add_argument("suite", choices=("unit", "golden", "differential", "wire", "recovery", "journal-faults", "concurrency", "api", "storage-restore", "wasm-parity", "browser", "sanitizers", "coverage", "fuzz", "soak", "security", "mutants", "deploy-local", "rollback", "clean-ci", "public"))
    t.add_argument("--seeds", type=int, default=100)
    t.add_argument("--profile", choices=("smoke", "release"), default="smoke", help="fuzz: 60 s or 30 min per target")
    t.add_argument("--resume", action="store_true", help="fuzz: count shards already run on the same source")
    t.add_argument("--target", help="fuzz: one target, without evidence")
    t.add_argument("--duration", default="30m", help="soak: for example 90s, 30m or 2h")
    t.add_argument("--url", help="public: the address to check, by default the one in configs/public.json")
    sub.add_parser("service", help="run, back up, restore or rebuild the local service", add_help=False)
    sub.add_parser("lint", help="run clang-tidy over the C++ sources")
    a = sub.add_parser("data", help="audit lab scenarios or verify the seeded generator")
    a.add_argument("action", choices=("audit", "verify"))
    a.add_argument("--profile", default="lab", choices=("lab",))
    a.add_argument("--seed", type=int, default=73)
    r = sub.add_parser("replay", help="time travel through a recorded session; defaults to the burst demonstration")
    r.add_argument("action", choices=("verify-seeks", "shell", "info", "compare"))
    r.add_argument("journal", nargs="*", help="journal directories")
    r.add_argument("--count", type=int, default=1000)
    x = sub.add_parser("export", help="write an archive the browser build can open; defaults to the burst demonstration")
    x.add_argument("output", type=Path)
    x.add_argument("--journal", type=Path, help="directory of a recorded session")
    x.add_argument("--trace", type=Path, action="append", default=[], help="a .bfev or .jsonl file; repeatable")
    u = sub.add_parser("web", help="build, serve or audit the page")
    u.add_argument("action", choices=("build", "serve", "audit"))
    u.add_argument("--port", type=int, default=8734, help="serve: 0 picks a free port")
    w = sub.add_parser("lab", help="local network laboratory over real loopback sockets")
    w.add_argument("action", choices=("network", "compare-pause"))
    w.add_argument("--scenario", choices=("dual-line",), default="dual-line")
    n = sub.add_parser("bench", help="native measurement under a frozen protocol")
    n.add_argument("action", choices=("calibrate", "baseline", "matrix", "tail", "io", "page", "page-live", "counters", "engine-counters", "service", "overload", "stream", "builds"))
    n.add_argument("--workload", default="W2")
    n.add_argument("--profile", choices=("native",), default="native")
    n.add_argument("--resume", action="store_true", help="matrix: reuse groups an interrupted run completed on the same source")
    f = sub.add_parser("forge", help="layout registry, builds and search")
    f.add_argument("action", choices=("enumerate", "verify", "draw", "develop", "train", "race", "freeze", "evaluate"))
    f.add_argument("--split", choices=("train", "validation", "holdout", "development", "generalization"))
    f.add_argument("--resume", action="store_true", help="reuse completed work from an interrupted race")
    f.add_argument("--all", action="store_true", help="enumerate always covers all 864 entries")
    f.add_argument("--set", dest="which", choices=("initial-eight", "all"), default="initial-eight")
    sub.add_parser("trace", help="validate requirements.json and render docs/TRACEABILITY.md")
    k = sub.add_parser("package", help="build the release twice from clean clones, compare, and make the container image")
    k.add_argument("--offline", action="store_true", required=True, help="the only mode: the build may not download anything")
    y = sub.add_parser("release", help="install a package beside earlier ones, or return to the one before")
    y.add_argument("action", choices=("install", "rollback", "status"))
    y.add_argument("archive", type=Path, nargs="?")
    y.add_argument("--root", type=Path, required=True, help="directory that holds releases, state and backups")
    y.add_argument("--sha256", help="refuse any other archive")
    sub.add_parser("ci", help="the checks of a pull request, the same here and on a hosted runner")
    v = sub.add_parser("verify", help="run the exact gate of a phase")
    v.add_argument("phase", help="P00 to P18, or all for every phase before the final audit")
    v.add_argument("--profile", choices=("local", "ci", "release"), default="local")
    q = sub.add_parser("evidence", help="recompute and cross-check all recorded results")
    q.add_argument("action", choices=("audit",))
    o = sub.add_parser("docs", help="write figures from evidence and generated references into the documentation, or check all of it")
    o.add_argument("action", choices=("render", "verify"))
    z = sub.add_parser("publish", help="rehearse or publish the static page")
    z.add_argument("--dry-run", action="store_true", help="contents, privacy, staged release and rollback; changes nothing remotely")
    z.add_argument("--authorize", metavar="REPOSITORY", help="publish for real; repeat the name of the target repository")
    return p


def main(argv: list[str]) -> int:
    if argv and argv[0] == "service":
        from service.__main__ import main as service  # it owns its arguments
        return service(argv[1:])
    args = parser().parse_args(argv)
    try:
        return dispatch(args)
    except BfError as e:
        print(f"bf: {e}", file=sys.stderr)
        return e.code
    except KeyboardInterrupt:
        print("bf: cancelled", file=sys.stderr)
        return 130


def dispatch(args: argparse.Namespace) -> int:
    if args.command == "doctor":
        from .doctor import doctor
        return doctor(args.json)
    if args.command == "trace":
        from .trace import render
        render()
        return 0
    if args.command == "bench":
        from . import bench
        if args.action == "matrix":
            from . import matrix
            matrix.bench_matrix(args.profile, args.resume)
        elif args.action == "tail":
            from .tail import bench_tail
            bench_tail()
        elif args.action == "io":
            from .io_bench import bench_io
            bench_io()
        elif args.action == "page":
            from .page_bench import bench_page
            bench_page()
        elif args.action == "page-live":
            from .page_bench import bench_page_live
            bench_page_live()
        elif args.action == "counters":
            from .counters import bench_counters
            bench_counters()
        elif args.action == "engine-counters":
            from .counters import bench_engine_counters
            bench_engine_counters()
        elif args.action in ("overload", "stream"):
            from . import overload
            overload.bench_overload() if args.action == "overload" else overload.bench_stream()
        elif args.action == "builds":
            from .variants import bench_builds
            bench_builds()
        elif args.action == "service":
            from .service import bench_service
            bench_service()
        else:
            bench.calibrate() if args.action == "calibrate" else bench.baseline(args.workload)
        return 0
    if args.command == "forge":
        if args.action in ("enumerate", "verify"):
            from forge import verify as gates
            gates.enumerate_registry() if args.action == "enumerate" else gates.verify(args.which)
            return 0
        if args.action == "draw":
            from forge import draw
            draw.write()
            return 0
        if args.action == "develop" or args.split in ("development", "generalization"):
            from forge import generalize
            steps = {("develop", None): generalize.develop, ("freeze", "development"): generalize.freeze, ("evaluate", "generalization"): generalize.evaluate}
            if (args.action, args.split) not in steps:
                raise BfError("use forge develop, freeze --split development, then evaluate --split generalization", 2)
            steps[args.action, args.split]()
            return 0
        if args.action in ("freeze", "evaluate"):
            from forge import select
            select.freeze() if args.action == "freeze" else select.evaluate(args.split)
            return 0
        from forge import search
        search.train(args.split) if args.action == "train" else search.race(args.split, args.resume)
        return 0
    from . import testing
    if args.command == "replay":
        from . import replay
        if args.action == "verify-seeks":
            replay.verify_seeks(args.count)
        else:
            return replay.travel(args.action, args.journal)
    elif args.command == "export":
        from . import portable
        portable.export(args.output, args.journal, args.trace)
    elif args.command == "web":
        from . import web
        web.web_serve(args.port) if args.action == "serve" else web.web_build() if args.action == "build" else web.web_audit()
    elif args.command == "lab":
        from . import feed, recovery
        feed.network(args.scenario) if args.action == "network" else recovery.compare_pause()
    elif args.command == "lint":
        testing.lint()
    elif args.command == "build":
        testing.build(args.preset)
    elif args.command == "test":
        if args.suite == "differential":
            testing.differential(args.seeds)
        elif args.suite == "wire":
            from . import feed
            feed.wire()
        elif args.suite == "recovery":
            from . import recovery
            recovery.recovery()
        elif args.suite == "journal-faults":
            from . import replay
            replay.journal_faults()
        elif args.suite == "concurrency":
            from . import matrix
            matrix.concurrency()
        elif args.suite in ("api", "storage-restore"):
            from . import service
            service.api() if args.suite == "api" else service.storage_restore()
        elif args.suite == "wasm-parity":
            from . import portable
            portable.wasm_parity()
        elif args.suite == "browser":
            from . import web
            web.test_browser()
        elif args.suite == "fuzz":
            from . import fuzz
            fuzz.fuzz(args.profile, args.resume, args.target)
        elif args.suite == "soak":
            from . import soak
            soak.soak(args.duration)
        elif args.suite == "security":
            from . import security
            security.security()
        elif args.suite == "mutants":
            from . import mutants
            mutants.mutants()
        elif args.suite == "public":
            from . import public
            public.check(args.url or public.TARGET["url"])
        elif args.suite in ("deploy-local", "rollback", "clean-ci"):
            from . import delivery
            {"deploy-local": delivery.deploy_local, "rollback": delivery.rollback, "clean-ci": delivery.clean_ci}[args.suite]()
        else:
            getattr(testing, args.suite)()
    elif args.command == "data":
        from . import data
        data.audit() if args.action == "audit" else data.verify(args.seed)
    elif args.command == "package":
        from . import package
        package.package()
    elif args.command == "release":
        from . import release
        if args.action == "install" and args.archive:
            print(f"release: {release.install(args.archive.resolve(), args.root.resolve(), args.sha256).name} is current")
        elif args.action == "install":
            raise BfError("name the archive to install", 2)
        elif args.action == "rollback":
            print(f"release: back to {release.rollback(args.root.resolve()).name}")
        else:
            now = release.current(args.root.resolve())
            print(f"release: {now.name if now else 'none installed'}")
    elif args.command == "evidence":
        from .audit import audit
        audit()
    elif args.command == "docs":
        from . import docs
        docs.render() if args.action == "render" else docs.verify()
    elif args.command == "publish":
        from . import public
        if args.dry_run == bool(args.authorize):
            raise BfError("choose --dry-run or --authorize REPOSITORY", 2)
        if args.dry_run:
            public.rehearse()
        elif args.authorize != public.TARGET["repository"]:
            raise BfError(f"the target is {public.TARGET['repository']}, not {args.authorize}; nothing was published", 2)
        else:
            public.release_site()
    elif args.command == "ci":
        testing.ci()
    elif args.command == "verify":
        from .phases import verify
        verify(args.phase, args.profile)
    return 0
