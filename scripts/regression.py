#!/usr/bin/env python3
"""Run RTLzz smoke tests after each change or full tests before a version commit."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]

TESTS = Path("testv2")
FIXTURES = TESTS / "fixtures"
PIPELINE = FIXTURES / "pipeline_misc"
COVERAGE = FIXTURES / "coverage"
EXHAUSTIVE = {
    COVERAGE / "int_operators.logic.cpp": 16 * 16 * 8,
    COVERAGE / "control_paths.logic.cpp": 256 * 2,
    COVERAGE / "template_paths.logic.cpp": 256 * 4 * 2,
    COVERAGE / "loop_edges.logic.cpp": 256 * 2,
    COVERAGE / "expression_edges.logic.cpp": 256,
    COVERAGE / "capture_edges.logic.cpp": 256,
    COVERAGE / "aggregate_edges.logic.cpp": 256,
    COVERAGE / "indexed_terminators.logic.cpp": 256,
}
# All other lite configurations go through metadata validation and lint.
SMOKE = {
    FIXTURES / "collection_ports.logic.cpp": {""},
    FIXTURES / "int_misc.logic.cpp": {""},
    COVERAGE / "expression_edges.logic.cpp": {"", "-no-opt"},
    COVERAGE / "capture_edges.logic.cpp": {""},
    COVERAGE / "indexed_terminators.logic.cpp": {""},
    PIPELINE / "arithmetic_mux_lookup.logic.cpp": {"-n2"},
}
BENCHES = {"pipeline-test": "body_testbench", "pipeline-reset-test": "reset_tb",
           "pipeline-valid-test": "valid_tb"}


def configurations(source, full):
    exhaustive_lite = source in (COVERAGE / "capture_edges.logic.cpp",
                                 COVERAGE / "indexed_terminators.logic.cpp")
    count = EXHAUSTIVE.get(source, 512) if full or exhaustive_lite else 32
    if PIPELINE in source.parents:
        for depth in (range(9) if full else [0, 2, 3, 8]):
            options = ["--latency", str(depth)]
            if depth == 3:
                options.extend(["--clock-name", "sample_clk"])
            yield f"-n{depth}", 30000 if full and depth == 8 else count, options
    else:
        yield "", count, []
        yield "-no-opt", count, ["--beopt", "none"]


def cases(full, circt):
    """Yield a unique log name and the commands for each independent test."""
    backends = ["native", "circt"] if circt else ["native"]
    python = sys.executable
    yield "language-paths", [[python, "scripts/check_language_paths.py"]]
    yield "harness", [[python, "-m", "unittest", "discover", "-s", "scripts", "-p", "*_test.py"]]
    if full:
        # Match the standalone CMake targets. Never pick up stale binaries.
        for directory in (TESTS, TESTS / "clang18"):
            sources = sorted(directory.glob("*.cpp"))
            if not sources:
                raise RuntimeError(f"No stage tests in {directory}")
            for source in sources:
                name = source.stem.replace("_", "-")
                if name in BENCHES:
                    continue
                flags = ["--no-circt"] if not circt and name == "beir-case-test" else []
                yield name, [[f"build/testv2/{name}", *flags]]
    for name, top in BENCHES.items():
        for backend in backends:
            flags = ["--circt"] if backend == "circt" else []
            if not circt and name == "pipeline-test":
                flags.append("--no-circt")
            bench = "{work}/bench.sv"
            commands = [
                [f"build/testv2/{name}", *flags, bench],
                ["verilator", "--binary" if full else "--lint-only", "--timing",
                 "--top-module", top, "--Mdir", "{work}/obj_dir", bench],
            ]
            if full:
                commands.append(["{work}/obj_dir/V" + top])
            yield f"{name}-{backend}", commands
    yield "unrolled-pick", [[python, "scripts/check_unrolled_pick.py", "--structure-only"]]

    # Compile the remaining syntax groups without paying for more Verilator builds in lite.
    for name in ("controlflow_misc", "flatten_misc", "inline_misc"):
        source = FIXTURES / (name + ".logic.cpp")
        yield f"beir-{name}", [["build/predicate-expand", str(source), "--top", "hls_*",
                               "--vullib", "third_party/vulsim/vullib", "--format", "beir",
                               "--beopt", "none", "-o", "{work}/program.beir"]]

    # Schedule the slow simulator builds first so that lint runs can overlap.
    sources = sorted(FIXTURES.rglob("*.logic.cpp"))
    if not full:
        sources.sort(key=lambda src: src not in SMOKE)
    for source in sources:
        label = str(source.relative_to(FIXTURES)).removesuffix(".logic.cpp").replace("/", "-")
        for suffix, count, options in configurations(source, full):
            simulate = full or suffix in SMOKE.get(source, ())
            stimulus = "--exhaustive" if count == EXHAUSTIVE.get(source) else "--edge-cases"
            mode = ["--cases", str(count), stimulus] if simulate else ["--lint-only"]
            prefix = "" if simulate else "lint-"
            for backend in backends:
                flags = ["--circt"] if backend == "circt" else []
                yield f"{prefix}{label}{suffix}-{backend}", [
                    [python, "scripts/differential_rtl.py", str(source), "--top", "hls_main",
                     *mode, *options, *flags]
                ]


def run_case(logs, name, commands):
    log = logs / f"{name}.log"
    with log.open("w") as output, tempfile.TemporaryDirectory(dir=logs) as temp:
        for cmd in commands:
            # Stage tests resolve source paths from the project root. Keep each
            # generated bench, debug sidecar and Verilator build private.
            cmd = [arg.replace("{work}", temp) for arg in cmd]
            print("$", shlex.join(cmd), file=output, flush=True)
            try:
                subprocess.run(cmd, check=True, stdout=output, stderr=subprocess.STDOUT)
            except (OSError, subprocess.CalledProcessError) as exc:
                print(exc, file=output)
                return False
    return True


def main():
    os.chdir(ROOT)
    parser = argparse.ArgumentParser(prog="bash regression.sh", description=__doc__, allow_abbrev=False)
    parser.add_argument("level", choices=["lite", "full"], nargs="?", default="lite",
                        help="lite (default, --lite) or full (--full)")
    parser.add_argument("--no-circt", action="store_true", help="run only the native backend")
    args = parser.parse_args([arg[2:] if arg in ("--lite", "--full") else arg for arg in sys.argv[1:]])
    full = args.level == "full"
    circt = not args.no_circt
    jobs = os.environ.get("RTLZZ_JOBS", str(min(6 if full else 8, os.cpu_count() or 1)))
    if not jobs.isdecimal() or int(jobs) < 1:
        parser.error("RTLZZ_JOBS must be positive")
    jobs = int(jobs)
    for tool in ["cmake", "verilator"] + (["circt-opt"] if circt else []):
        if not shutil.which(tool):
            hint = " (use --no-circt for a native-only run)" if tool == "circt-opt" else ""
            sys.exit(f"{tool} not found in PATH{hint}")
    required = [*SMOKE, *EXHAUSTIVE, COVERAGE / "builtin_operators.logic.cpp",
                COVERAGE / "word_boundaries.logic.cpp"]
    for source in required:
        if not source.is_file():
            sys.exit(f"Missing regression fixture: {source}")
    plan = list(cases(full, circt))
    if len(set(name for name, _ in plan)) != len(plan):
        sys.exit("Duplicate regression case names")
    logs = Path("build/regression") / args.level
    logs.mkdir(parents=True, exist_ok=True)
    start = time.monotonic()
    print(f"[{args.level}] {len(plan)} tests, native{' + CIRCT' if circt else ''}, "
          f"{jobs} jobs, logs in {logs}", flush=True)
    build = ["cmake", "--build", "build", "--parallel", str(jobs)]
    if not full:
        build += ["--target", "predicate-expand", *BENCHES]
    if subprocess.call(["cmake", "-S", ".", "-B", "build"]) or subprocess.call(build):
        return 1
    failures = []
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        pending = {pool.submit(run_case, logs, name, cmds): name for name, cmds in plan}
        for task in as_completed(pending):
            name = pending[task]
            if task.result():
                print(f"[PASS] {name}", flush=True)
            else:
                failures.append(name)
                print(f"[FAIL] {name}  {logs}/{name}.log", flush=True)
    print(f"[{args.level}] Passed: {len(plan) - len(failures)}  Failed: {len(failures)}  "
          f"Total: {len(plan)}  Time: {time.monotonic() - start:.1f}s")
    for name in sorted(failures):
        print(f"  {logs}/{name}.log")
    return int(bool(failures))


if __name__ == "__main__":
    raise SystemExit(main())
