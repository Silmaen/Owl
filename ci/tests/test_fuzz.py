"""Fuzzer discovery and command line of the `Fuzz` action."""

import threading
from pathlib import Path

import pytest

from ci.actions import fuzz
from ci.actions.fuzz import find_fuzzers, fuzzer_command
from ci.utils.secrets import clear_secrets, register_secret


def _touch(path: Path) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("")
    return path


def test_only_fuzzer_executables_are_found(tmp_path: Path) -> None:
    _touch(tmp_path / "owl_pack_reader_fuzzer")
    _touch(tmp_path / "owl_scene_fuzzer")
    _touch(tmp_path / "owl_scene_tests_unit_test")
    (tmp_path / "owl_dir_fuzzer").mkdir()

    assert [p.name for p in find_fuzzers(tmp_path)] == ["owl_pack_reader_fuzzer", "owl_scene_fuzzer"]


def test_a_fuzzer_can_be_selected_by_name(tmp_path: Path) -> None:
    _touch(tmp_path / "owl_pack_reader_fuzzer")
    _touch(tmp_path / "owl_scene_fuzzer")

    assert [p.name for p in find_fuzzers(tmp_path, "owl_scene_fuzzer")] == ["owl_scene_fuzzer"]
    assert find_fuzzers(tmp_path, "owl_missing_fuzzer") == []


def test_the_seed_corpus_is_added_only_when_it_exists(tmp_path: Path) -> None:
    binary = tmp_path / "bin" / "owl_pack_reader_fuzzer"
    work = tmp_path / "work"
    seed = tmp_path / "seed"

    without = fuzzer_command(binary, work, seed, 60)
    seed.mkdir()
    with_seed = fuzzer_command(binary, work, seed, 60)

    assert without == [
        str(binary),
        "-max_total_time=60",
        f"-artifact_prefix={work / 'artifacts'}/",
        "-print_final_stats=1",
        str(work / "corpus"),
    ]
    assert with_seed == [*without, str(seed)]


def _fuzzer(tmp_path: Path, name: str) -> Path:
    return _touch(tmp_path / "bin" / name)


def test_every_fuzzer_runs_and_the_failures_are_sorted(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    calls: list[str] = []

    def fake_capture(command: list[str]) -> tuple[int, str]:
        name = Path(command[0]).name
        calls.append(name)
        return (1, "crash") if name in {"owl_c_fuzzer", "owl_b_fuzzer"} else (0, "")

    monkeypatch.setattr(fuzz, "run_command_capture_output", fake_capture)
    fuzzers = [_fuzzer(tmp_path, n) for n in ("owl_c_fuzzer", "owl_a_fuzzer", "owl_b_fuzzer")]

    failed = fuzz.run_fuzzers(fuzzers, tmp_path / "output", tmp_path / "seed", 1, jobs=2)

    assert sorted(calls) == ["owl_a_fuzzer", "owl_b_fuzzer", "owl_c_fuzzer"]
    assert failed == ["owl_b_fuzzer", "owl_c_fuzzer"]


def test_fuzzers_run_at_the_same_time_when_jobs_allow_it(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    barrier = threading.Barrier(2, timeout=5)

    def fake_capture(command: list[str]) -> tuple[int, str]:
        barrier.wait()  # Breaks unless both fuzzers are running together.
        return 0, ""

    monkeypatch.setattr(fuzz, "run_command_capture_output", fake_capture)
    fuzzers = [_fuzzer(tmp_path, "owl_a_fuzzer"), _fuzzer(tmp_path, "owl_b_fuzzer")]

    assert fuzz.run_fuzzers(fuzzers, tmp_path / "output", tmp_path / "seed", 1, jobs=2) == []


def test_one_job_runs_the_fuzzers_in_order(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    calls: list[str] = []

    def fake_capture(command: list[str]) -> tuple[int, str]:
        calls.append(Path(command[0]).name)
        return 0, ""

    monkeypatch.setattr(fuzz, "run_command_capture_output", fake_capture)
    fuzzers = [_fuzzer(tmp_path, n) for n in ("owl_a_fuzzer", "owl_b_fuzzer", "owl_c_fuzzer")]

    assert fuzz.run_fuzzers(fuzzers, tmp_path / "output", tmp_path / "seed", 1, jobs=1) == []
    assert calls == ["owl_a_fuzzer", "owl_b_fuzzer", "owl_c_fuzzer"]


def test_the_captured_output_is_redacted_before_it_is_logged(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, caplog: pytest.LogCaptureFixture
) -> None:
    monkeypatch.setattr(fuzz, "run_command_capture_output", lambda command: (0, "leaked hunter2 in output"))
    register_secret("hunter2")
    try:
        fuzz.run_fuzzers([_fuzzer(tmp_path, "owl_a_fuzzer")], tmp_path / "output", tmp_path / "seed", 1, jobs=1)
    finally:
        clear_secrets()

    assert "leaked" in caplog.text
    assert "hunter2" not in caplog.text
