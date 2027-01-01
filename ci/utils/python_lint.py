"""
Lint, type-check and tests of the CI's own Python code (`ci/`, `ci_action.py`) for the `CodeStyle` gate.

`ruff check`, `ruff format --check`, `mypy` and `pytest` (`ci/tests/`) read their configuration from
`pyproject.toml`. Their findings come
back as `(path, line, column, message)` tuples, so the gate prints them as GNU diagnostics like every other check.
"""

from __future__ import annotations

import re
import subprocess
import sys
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass

from ci import log, root

_RUFF_RE = re.compile(r"^(?P<path>[^:\s][^:]*):(?P<line>\d+):(?P<col>\d+): (?P<msg>.+)$")
_RUFF_FORMAT_RE = re.compile(r"^Would reformat: (?P<path>.+)$")
_RUFF_FORMAT_LOCATION_RE = re.compile(r"^\s*--> (?P<path>[^:\s][^:]*):(?P<line>\d+):(?P<col>\d+)$")
_MYPY_RE = re.compile(r"^(?P<path>[^:\s][^:]*):(?P<line>\d+): error: (?P<msg>.+)$")
_PYTEST_RE = re.compile(r"^FAILED (?P<path>[^:\s]+)::(?P<test>\S+)(?: - (?P<msg>.+))?$")


@dataclass(frozen=True)
class Finding:
    """One finding of a Python tool."""

    tool: str
    path: str
    line: int
    column: int
    message: str


def parse_ruff(output: str) -> list[Finding]:
    """
    Read the findings of `ruff check --output-format=concise`.

    :param output: The tool's standard output.
    :return: One finding per diagnostic line; summary lines are ignored.
    """
    return [
        Finding("ruff", m["path"], int(m["line"]), int(m["col"]), m["msg"])
        for m in map(_RUFF_RE.match, output.splitlines())
        if m
    ]


def parse_ruff_format(output: str) -> list[Finding]:
    """
    Read the files `ruff format --check` would rewrite.

    Both outputs of ruff are read: the `Would reformat: <path>` lines, and the `unformatted:` diagnostics whose
    `--> <path>:<line>:<col>` line locates the first change.

    :param output: The tool's standard output.
    :return: One finding per file.
    """
    message = "file is not formatted (run `poetry run ruff format`)"
    findings = [
        Finding("ruff-format", m["path"], 1, 1, message) for m in map(_RUFF_FORMAT_RE.match, output.splitlines()) if m
    ]
    lines = output.splitlines()
    for previous, line in zip(lines, lines[1:], strict=False):
        if previous.startswith("unformatted:") and (m := _RUFF_FORMAT_LOCATION_RE.match(line)):
            findings.append(Finding("ruff-format", m["path"], int(m["line"]), int(m["col"]), message))
    return findings


def parse_mypy(output: str) -> list[Finding]:
    """
    Read the errors of `mypy` (its notes are context, not findings).

    :param output: The tool's standard output.
    :return: One finding per error line.
    """
    return [
        Finding("mypy", m["path"], int(m["line"]), 1, m["msg"]) for m in map(_MYPY_RE.match, output.splitlines()) if m
    ]


def parse_pytest(output: str) -> list[Finding]:
    """
    Read the failed tests of `pytest -q -rf`.

    :param output: The tool's standard output.
    :return: One finding per failed test, on line 1 of its file.
    """
    return [
        Finding("pytest", m["path"], 1, 1, f"{m['test']} failed" + (f": {m['msg']}" if m["msg"] else ""))
        for m in map(_PYTEST_RE.match, output.splitlines())
        if m
    ]


_COVERAGE_TOTAL_RE = re.compile(r"^TOTAL\s+\d+\s+\d+\s+(?P<percent>\d+(?:\.\d+)?)%", re.MULTILINE)


def parse_coverage_total(output: str) -> float | None:
    """
    Read the total line coverage of the `--cov-report=term` table of pytest-cov.

    :param output: The tool's standard output.
    :return: The percentage, None when the table is missing.
    """
    match = _COVERAGE_TOTAL_RE.search(output)
    return float(match["percent"]) if match else None


def unexplained_exit(tool: str, code: int, findings: list[Finding], output: str) -> list[Finding]:
    """
    Turn a failing tool run that produced no parsable finding into one finding.

    A crash, a missing module, a pytest collection error or an empty test run exits non-zero without a line the
    parsers read: the gate must fail on it anyway.

    :param tool: Name of the tool, as in the findings.
    :param code: Exit code of the tool.
    :param findings: Findings already parsed from its output.
    :param output: Its standard output and error, the last line of which is quoted.
    :return: The parsed findings, or one finding naming the exit code when the run failed without any.
    """
    if code == 0 or findings:
        return findings
    lines = [line for line in output.splitlines() if line.strip()]
    detail = f": {lines[-1].strip()}" if lines else ""
    return [Finding(tool, "pyproject.toml", 1, 1, f"`{tool}` exited with code {code}{detail}")]


def _run(args: list[str]) -> tuple[int, str]:
    result = subprocess.run([sys.executable, "-m", *args], cwd=str(root), capture_output=True, text=True)
    return result.returncode, (result.stdout or "") + (result.stderr or "")


def lint_python() -> list[Finding]:
    """
    Run the four tools over the CI code, at the same time.

    The findings keep the order of the tools (ruff, ruff-format, mypy, pytest), whatever the order they finish in.

    :return: Every finding, empty when the code is clean; a tool failing without a parsable finding is one finding.
    """
    checks: tuple[tuple[str, list[str], Callable[[str], list[Finding]]], ...] = (
        ("ruff", ["ruff", "check", "--output-format=concise", "--no-fix"], parse_ruff),
        ("ruff-format", ["ruff", "format", "--check"], parse_ruff_format),
        ("mypy", ["mypy", "--no-error-summary"], parse_mypy),
        # The coverage of the CI code is measured, not gated.
        (
            "pytest",
            ["pytest", "-q", "-rf", "-p", "no:cacheprovider", "--cov=ci", "--cov-report=term", "--no-cov-on-fail"],
            parse_pytest,
        ),
    )
    with ThreadPoolExecutor(max_workers=len(checks)) as pool:
        futures = [pool.submit(_run, args) for _, args, _ in checks]
        outcomes = [future.result() for future in futures]
    findings: list[Finding] = []
    for (tool, _, parse), (code, output) in zip(checks, outcomes, strict=True):
        findings += unexplained_exit(tool, code, parse(output), output)
        if tool == "pytest" and (percent := parse_coverage_total(output)) is not None:
            log.info(f"code-style: the CI code (ci/) is {percent:g} % covered by its tests.")
    return findings
