"""The informative ABI report: the `abidiff` verdict, the reference of the default branch, no failure on a change."""

from __future__ import annotations

import lzma
from pathlib import Path

import pytest

from ci.actions import abi_report
from ci.actions.abi_report import AbiReport, expand_dump, find_engine_library, summary, verdict
from ci.utils import gitlab
from ci.utils.preset import PresetConfig

REPORT = """Functions changes summary: 0 Removed, 1 Changed (18 filtered out), 0 Added functions
Variables changes summary: 0 Removed, 0 Changed, 0 Added variable

1 function with some indirect sub-type change:

  [C] 'function std::string_view owl::core::describe(const owl::core::FormatError)' has some indirect sub-type changes:
"""


def test_the_exit_status_bits_give_the_verdict() -> None:
    assert verdict(0) == abi_report.AbiVerdict(failed=False, changed=False, incompatible=False)
    assert verdict(4) == abi_report.AbiVerdict(failed=False, changed=True, incompatible=False)
    assert verdict(12) == abi_report.AbiVerdict(failed=False, changed=True, incompatible=True)
    assert verdict(1).failed and verdict(2).failed


def test_the_summary_keeps_the_count_lines() -> None:
    assert summary(REPORT) == [
        "Functions changes summary: 0 Removed, 1 Changed (18 filtered out), 0 Added functions",
        "Variables changes summary: 0 Removed, 0 Changed, 0 Added variable",
    ]
    assert summary("") == []


def test_the_library_is_found_under_bin_or_lib(tmp_path: Path) -> None:
    assert find_engine_library(tmp_path) is None
    (tmp_path / "lib").mkdir()
    (tmp_path / "lib" / "libOwlEngine.so").write_bytes(b"")
    assert find_engine_library(tmp_path) == tmp_path / "lib" / "libOwlEngine.so"


def test_a_compressed_dump_is_expanded(tmp_path: Path) -> None:
    source = tmp_path / "ref.abi.xz"
    with lzma.open(source, "wb") as out:
        out.write(b"<abi-corpus/>")
    expand_dump(source, tmp_path / "ref.abi")
    assert (tmp_path / "ref.abi").read_bytes() == b"<abi-corpus/>"
    expand_dump(tmp_path / "ref.abi", tmp_path / "copy.abi")
    assert (tmp_path / "copy.abi").read_bytes() == b"<abi-corpus/>"


def test_the_reference_is_the_last_kept_dump_of_the_default_branch(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    jobs = [
        {"id": 9, "name": "abi-report", "ref": "Feature/x", "artifacts_file": {}},
        {"id": 8, "name": "abi-report", "ref": "main", "artifacts_file": None},
        {"id": 7, "name": "abi-report", "ref": "main", "artifacts_file": {"filename": "artifacts.zip"}},
        {"id": 6, "name": "abi-report", "ref": "main", "artifacts_file": {"filename": "artifacts.zip"}},
    ]
    asked: list[str] = []

    def download(path: str, destination: Path) -> bool:
        asked.append(path)
        if path.startswith("jobs/7/"):
            return False
        destination.write_bytes(b"dump")
        return True

    monkeypatch.setenv("CI_DEFAULT_BRANCH", "main")
    monkeypatch.setattr(gitlab, "_api_get", lambda path: jobs)
    monkeypatch.setattr(gitlab, "_api_download", download)
    target = tmp_path / "ref.abi.xz"
    assert gitlab.download_reference_artifact("abi-report", "output/abi/OwlEngine.abi.xz", target) == 6
    assert asked == ["jobs/7/artifacts/output/abi/OwlEngine.abi.xz", "jobs/6/artifacts/output/abi/OwlEngine.abi.xz"]
    monkeypatch.setattr(gitlab, "_api_get", lambda path: None)
    assert gitlab.download_reference_artifact("abi-report", "output/abi/OwlEngine.abi.xz", target) is None


@pytest.fixture
def tools(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> dict:
    build = tmp_path / "build"
    (build / "bin").mkdir(parents=True)
    (build / "bin" / "libOwlEngine.so").write_bytes(b"")
    state: dict = {"dumped": True, "status": 4, "commands": []}

    def fake_run(command: list[str], **_: object) -> int:
        state["commands"].append(command)
        if state["dumped"]:
            Path(command[command.index("--out-file") + 1]).write_text("<abi-corpus/>")
            return 0
        return 1

    def fake_capture(command: list[str]) -> tuple[int, str]:
        state["commands"].append(command)
        return state["status"], REPORT

    monkeypatch.setattr(abi_report, "get_build_dir", lambda _: build)
    monkeypatch.setattr(abi_report, "run_command", fake_run)
    monkeypatch.setattr(abi_report, "run_command_capture_output", fake_capture)
    monkeypatch.delenv("CI_JOB_NAME", raising=False)
    return state


def test_without_a_reference_the_dump_alone_is_written(tools: dict, tmp_path: Path) -> None:
    output = tmp_path / "abi"
    assert AbiReport().run(PresetConfig("linux-clang-debug"), [f"--output={output}"]) == 0
    assert sorted(path.name for path in output.iterdir()) == ["OwlEngine.abi.xz"]
    with lzma.open(output / "OwlEngine.abi.xz") as dump:
        assert dump.read() == b"<abi-corpus/>"
    assert [command[0] for command in tools["commands"]] == ["abidw"]


@pytest.mark.parametrize("status", [0, 4, 12, 1])
def test_no_change_nor_failed_comparison_fails_the_job(tools: dict, tmp_path: Path, status: int) -> None:
    tools["status"] = status
    reference = tmp_path / "ref.abi"
    reference.write_text("<abi-corpus/>")
    output = tmp_path / "abi"
    assert AbiReport().run(PresetConfig("linux-clang-debug"), [f"--output={output}", f"--reference={reference}"]) == 0
    assert (output / "abi_report.txt").read_text() == REPORT
    assert sorted(path.name for path in output.iterdir()) == ["OwlEngine.abi.xz", "abi_report.txt"]
    diff = tools["commands"][-1]
    assert diff[:3] == ["abidiff", "--suppressions", str(abi_report.SUPPRESSIONS)]


def test_a_missing_library_or_a_failed_dump_fails(tools: dict, tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    tools["dumped"] = False
    assert AbiReport().run(PresetConfig("linux-clang-debug"), [f"--output={tmp_path / 'abi'}"]) == 1
    monkeypatch.setattr(abi_report, "get_build_dir", lambda _: tmp_path / "nothing")
    assert AbiReport().run(PresetConfig("linux-clang-debug"), [f"--output={tmp_path / 'abi'}"]) == 1


def test_the_suppressions_file_exists() -> None:
    assert abi_report.SUPPRESSIONS.is_file()
