"""
Per test coverage of the export and scenario tests, and the content tests it gives (`test/unit/content_tests.txt`).

The base (every test but the export and scenario ones) runs once under CTest; then each export or scenario test runs
alone with its `.gcda` files under a folder of its own (`GCOV_PREFIX`), and gcov reads the lines it covers. A greedy
weighted cover picks the cheapest set of those tests that keeps every engine line the base misses: the others cover
nothing of their own, they check a game, and become content tests.

Run in the build image on a built `linux-gcc-debug` tree (about 15 minutes on 16 cores):

    ./docker_run.sh poetry run python tools/coverage/per_test_coverage.py [--jobs 16] [--write]

`--write` rewrites `test/unit/content_tests.txt`; without it the choice is only printed. `--keep <test>` keeps a test
out of the list whatever it covers (the one export that writes the distributable files, for instance).
"""

from __future__ import annotations

import argparse
import concurrent.futures as cf
import json
import os
import shutil
import subprocess
import tempfile
import time
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[2]
"""The repository root."""
BUILD = REPOSITORY / "output" / "build" / "linux-gcc-debug"
"""The coverage tree."""
WORK = REPOSITORY / "output" / "per_test_coverage"
"""Where the `.gcda` of each test and the reports go."""
CONTENT_TESTS = REPOSITORY / "test" / "unit" / "content_tests.txt"
"""The list this tool writes."""
CANDIDATES = "export|scenario"
"""The CTest labels of the tests measured one by one."""
ALWAYS_KEPT = ("owl_export_tests_UTests", "owl_export_tests_template_empty_2d")
"""Never content tests: the export unit cases, and the one export that writes and plays the distributable files."""
ENGINE = "source/owl/"
"""The files the coverage gate measures (`gcovr.cfg`)."""

Line = tuple[str, int]


def ctest_tests(labels: str) -> list[dict]:
    """The tests of some labels, with their command and properties (`slow` ones left out)."""
    out = subprocess.run(
        ["ctest", "--test-dir", str(BUILD), "--show-only=json-v1", "-L", labels, "-LE", "slow"],
        capture_output=True,
        text=True,
        check=True,
    )
    return json.loads(out.stdout)["tests"]


def covered_lines(gcda_root: Path) -> set[Line]:
    """The engine lines covered by the `.gcda` files under a folder (the tree of the build, prefixed)."""
    lines: set[Line] = set()
    with tempfile.TemporaryDirectory(dir=WORK) as scratch:
        names = []
        for index, gcda in enumerate(gcda_root.rglob("*.gcda")):
            gcno = Path("/") / gcda.relative_to(gcda_root).with_suffix(".gcno")
            if not gcno.is_file() or "/OwlEngine.dir/" not in str(gcno):
                continue
            stem = Path(scratch) / f"{index}_{gcno.stem}"
            shutil.copy(gcno, stem.with_suffix(".gcno"))
            shutil.copy(gcda, stem.with_suffix(".gcda"))
            names.append(str(stem.with_suffix(".gcda")))
        if not names:
            return lines
        out = subprocess.run(["gcov", "-j", "-t", *names], capture_output=True, text=True, cwd=BUILD)
    for document in out.stdout.splitlines():
        if not document.startswith("{"):
            continue
        for file in json.loads(document)["files"]:
            name = file["file"].removeprefix(str(REPOSITORY) + "/")
            if name.startswith(ENGINE) and "test" not in name:
                lines |= {(name, line["line_number"]) for line in file["lines"] if line["count"] > 0}
    return lines


def run_alone(test: dict) -> tuple[str, float, int]:
    """Run one test with its environment, its `.gcda` files under a folder of its own."""
    name = test["name"]
    env = dict(os.environ)
    cwd = str(BUILD)
    for prop in test.get("properties", []):
        if prop["name"] == "ENVIRONMENT":
            env |= dict(item.split("=", 1) for item in prop["value"])
        if prop["name"] == "WORKING_DIRECTORY":
            cwd = prop["value"]
    env["GCOV_PREFIX"] = str(WORK / "tests" / name)
    env["GCOV_PREFIX_STRIP"] = "0"
    start = time.monotonic()
    with (WORK / "tests" / f"{name}.log").open("w") as log:
        code = subprocess.run(test["command"], cwd=cwd, env=env, stdout=log, stderr=subprocess.STDOUT).returncode
    return name, time.monotonic() - start, code


def choose(per_test: dict[str, set[Line]], durations: dict[str, float], kept: set[str]) -> list[str]:
    """The cheapest tests that keep every line any of them covers: greedy on new lines per second."""
    left = set().union(*per_test.values()) if per_test else set()
    for name in kept:
        left -= per_test.get(name, set())
    chosen = sorted(kept & per_test.keys())
    while left:
        best = max(per_test, key=lambda name: len(per_test[name] & left) / max(durations[name], 1.0))
        gain = per_test[best] & left
        if not gain:
            break
        chosen.append(best)
        left -= gain
        print(f"  keeps {best:55} {len(gain):5} line(s) {durations[best]:7.1f} s")
    return chosen


def write_list(content: list[str]) -> None:
    """Rewrite the content test list, its header kept."""
    header = [line for line in CONTENT_TESTS.read_text(encoding="utf-8").splitlines() if line.startswith("#")]
    CONTENT_TESTS.write_text("\n".join(header + sorted(content)) + "\n", encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--jobs", type=int, default=16)
    parser.add_argument("--write", action="store_true", help="rewrite test/unit/content_tests.txt")
    parser.add_argument("--keep", action="append", default=[], help="a test never listed as content")
    args = parser.parse_args()

    shutil.rmtree(WORK, ignore_errors=True)
    (WORK / "tests").mkdir(parents=True)
    for gcda in BUILD.rglob("*.gcda"):
        gcda.unlink()
    print("Base: every test but the export and scenario ones.")
    subprocess.run(
        ["ctest", "--test-dir", str(BUILD), "-j", str(args.jobs), "-LE", f"slow|{CANDIDATES}"],
        stdout=subprocess.DEVNULL,
        check=False,
    )
    base = covered_lines_in_tree()
    print(f"Base: {len(base)} engine line(s).")

    tests = sorted(ctest_tests(CANDIDATES), key=lambda test: "export" not in test["name"])
    durations: dict[str, float] = {}
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        for name, duration, code in pool.map(run_alone, tests):
            durations[name] = duration
            print(f"{duration:8.1f} s {'ok' if code == 0 else f'FAILED ({code})'} {name}", flush=True)
            if code != 0:
                raise SystemExit(f"{name} failed: its coverage would be partial, see {WORK / 'tests' / name}.log")
    with cf.ThreadPoolExecutor(args.jobs) as pool:
        lines = dict(pool.map(lambda name: (name, covered_lines(WORK / "tests" / name) - base), durations))

    kept = set(ALWAYS_KEPT) | set(args.keep)
    chosen = choose(lines, durations, kept)
    content = sorted(set(durations) - set(chosen))
    print(
        f"{len(chosen)} test(s) kept ({sum(durations[name] for name in chosen):.0f} s), {len(content)} content "
        f"test(s) ({sum(durations[name] for name in content):.0f} s), of {sum(durations.values()):.0f} s."
    )
    if args.write:
        write_list(content)
        print(f"Written: {CONTENT_TESTS.relative_to(REPOSITORY)}.")


def covered_lines_in_tree() -> set[Line]:
    """The engine lines covered by the `.gcda` files of the build tree itself (the base run)."""
    with tempfile.TemporaryDirectory(dir=WORK) as prefix:
        for gcda in BUILD.rglob("*.gcda"):
            target = Path(prefix) / str(gcda).lstrip("/")
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.move(gcda, target)
        return covered_lines(Path(prefix))


if __name__ == "__main__":
    main()
