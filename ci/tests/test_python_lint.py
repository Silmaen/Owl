"""Parsing of the ruff and mypy outputs by the `CodeStyle` python sub-check."""

import threading

import pytest

from ci.utils.python_lint import Finding, parse_mypy, parse_pytest, parse_ruff, parse_ruff_format, unexplained_exit


def test_ruff_diagnostics_are_read_and_the_summary_ignored() -> None:
    output = "ci/a.py:3:5: F401 [*] `os` imported but unused\nci/b.py:10:1: E501 Line too long\nFound 2 errors.\n"

    assert parse_ruff(output) == [
        Finding("ruff", "ci/a.py", 3, 5, "F401 [*] `os` imported but unused"),
        Finding("ruff", "ci/b.py", 10, 1, "E501 Line too long"),
    ]


def test_every_file_to_reformat_is_a_finding() -> None:
    output = "Would reformat: ci/a.py\nWould reformat: ci_action.py\n2 files would be reformatted\n"

    assert [f.path for f in parse_ruff_format(output)] == ["ci/a.py", "ci_action.py"]


def test_ruff_unformatted_diagnostics_are_findings() -> None:
    output = (
        "unformatted: File would be reformatted\n"
        "   --> tools/doc/capture_nest.py:134:16\n"
        "    |\n"
        "1 file would be reformatted, 179 files already formatted\n"
    )

    assert parse_ruff_format(output) == [
        Finding(
            "ruff-format", "tools/doc/capture_nest.py", 134, 16, "file is not formatted (run `poetry run ruff format`)"
        )
    ]


def test_only_mypy_errors_are_findings() -> None:
    output = (
        'ci/a.py:7: error: Name "x" is not defined  [name-defined]\n'
        "ci/a.py:7: note: See https://mypy.readthedocs.io\n"
        "Success: no issues found in 1 source file\n"
    )

    assert parse_mypy(output) == [Finding("mypy", "ci/a.py", 7, 1, 'Name "x" is not defined  [name-defined]')]


def test_failed_pytest_cases_are_findings() -> None:
    output = (
        "..F.\n"
        "FAILED ci/tests/test_a.py::test_one - assert 1 == 2\n"
        "FAILED ci/tests/test_b.py::test_two\n"
        "1 failed, 3 passed in 0.1s\n"
    )

    assert parse_pytest(output) == [
        Finding("pytest", "ci/tests/test_a.py", 1, 1, "test_one failed: assert 1 == 2"),
        Finding("pytest", "ci/tests/test_b.py", 1, 1, "test_two failed"),
    ]


def test_a_failing_run_without_parsable_finding_is_a_finding() -> None:
    output = "ImportError while importing test module 'ci/tests/test_a.py'.\nERROR ci/tests/test_a.py\n"

    assert unexplained_exit("pytest", 2, [], output) == [
        Finding("pytest", "pyproject.toml", 1, 1, "`pytest` exited with code 2: ERROR ci/tests/test_a.py")
    ]


def test_an_empty_test_run_fails_the_gate() -> None:
    assert unexplained_exit("pytest", 5, [], "") == [
        Finding("pytest", "pyproject.toml", 1, 1, "`pytest` exited with code 5")
    ]


def test_parsed_findings_and_clean_runs_are_kept_as_they_are() -> None:
    found = [Finding("ruff", "ci/a.py", 3, 5, "F401")]

    assert unexplained_exit("ruff", 1, found, "") == found
    assert unexplained_exit("mypy", 0, [], "Success") == []


def test_the_coverage_total_is_read_from_the_term_report() -> None:
    from ci.utils.python_lint import parse_coverage_total

    output = "Name    Stmts   Miss  Cover\n----\nci/a.py   10   5   50%\nTOTAL   8512   2043   76%\n"
    assert parse_coverage_total(output) == 76.0
    assert parse_coverage_total("TOTAL   10   1   90.5%") == 90.5
    assert parse_coverage_total("3 passed") is None


def test_the_four_tools_run_at_the_same_time_and_findings_keep_their_order(monkeypatch: pytest.MonkeyPatch) -> None:
    from ci.utils import python_lint

    barrier = threading.Barrier(4, timeout=5)
    outputs = {
        ("ruff", "check"): (1, "ci/a.py:1:1: F401 unused\n"),
        ("ruff", "format"): (1, "Would reformat: ci/b.py\n"),
        ("mypy", "--no-error-summary"): (1, "ci/c.py:2: error: bad type  [misc]\n"),
        ("pytest", "-q"): (1, "FAILED ci/tests/test_d.py::test_x - boom\n"),
    }

    def fake_run(args: list[str]) -> tuple[int, str]:
        barrier.wait()  # Breaks unless the four tools run together.
        return outputs[(args[0], args[1])]

    monkeypatch.setattr(python_lint, "_run", fake_run)

    assert [(f.tool, f.path) for f in python_lint.lint_python()] == [
        ("ruff", "ci/a.py"),
        ("ruff-format", "ci/b.py"),
        ("mypy", "ci/c.py"),
        ("pytest", "ci/tests/test_d.py"),
    ]


def test_a_tool_failing_without_output_does_not_hide_the_others(monkeypatch: pytest.MonkeyPatch) -> None:
    from ci.utils import python_lint

    def fake_run(args: list[str]) -> tuple[int, str]:
        return (2, "") if args[0] == "mypy" else (0, "")

    monkeypatch.setattr(python_lint, "_run", fake_run)

    assert python_lint.lint_python() == [Finding("mypy", "pyproject.toml", 1, 1, "`mypy` exited with code 2")]
