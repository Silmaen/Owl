"""
Tests of the action exporting a game with the Owl Nest of a release and checking the result.
"""

from __future__ import annotations

import io
import stat
import tarfile
from pathlib import Path
from typing import Any

import pytest

from ci.actions import smoke_export
from ci.actions.smoke_export import SmokeExport, android_tool, find_nest, unpack
from ci.utils.runners import archive_name

VERSION = "0.8.0"
HASH = "abcdef1"
NEST_NAME = f"OwlNest-{VERSION}-{HASH}-linux-glibc_2.43-x64.tar.gz"

# An Owl Nest that exports nothing but a folder named after the target, and records what it was asked.
FAKE_NEST = """#!/bin/sh
echo "$@" > "$0.args"
mkdir -p "$3/Game"
echo "env: $OWL_USER_DIR" >> "$0.args"
"""


def add_file(archive: tarfile.TarFile, name: str, content: bytes, mode: int = 0o644) -> None:
    info = tarfile.TarInfo(name)
    info.size = len(content)
    info.mode = mode
    archive.addfile(info, io.BytesIO(content))


def make_nest(folder: Path, script: str = FAKE_NEST) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    archive = folder / NEST_NAME
    with tarfile.open(archive, "w:gz") as content:
        add_file(content, "bin/linux_x64/OwlNest", script.encode(), 0o755)
    return archive


def make_runner(folder: Path, target: str) -> Path:
    archive = folder / "jobs" / archive_name(VERSION, HASH, target)
    archive.parent.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive, "w:gz") as content:
        add_file(content, "OwlGameRunner.wasm", b"wasm")
    return archive


def preset() -> Any:
    return object()


@pytest.fixture(autouse=True)
def release(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(smoke_export, "get_project_version", lambda: VERSION)
    monkeypatch.setattr(smoke_export, "get_git_hash", lambda: HASH)


def test_the_linux_x64_nest_of_the_release_is_found(tmp_path: Path) -> None:
    other = tmp_path / f"OwlNest-{VERSION}-{HASH}-windows-x64.zip"
    other.write_bytes(b"x")
    assert find_nest(tmp_path, VERSION, HASH) is None
    nest = make_nest(tmp_path / "a")
    (tmp_path / "_CPack_Packages" / "x").mkdir(parents=True)
    (tmp_path / "_CPack_Packages" / "x" / NEST_NAME).write_bytes(b"staging")
    assert find_nest(tmp_path, VERSION, HASH) == nest
    assert find_nest(tmp_path, VERSION, "0000000") is None


def test_unpack_refuses_what_leaves_the_destination(tmp_path: Path) -> None:
    archive = tmp_path / "bad.tar.gz"
    with tarfile.open(archive, "w:gz") as content:
        add_file(content, "../escaped.txt", b"x")
    with pytest.raises(tarfile.FilterError):
        unpack(archive, tmp_path / "out")
    assert not (tmp_path / "escaped.txt").exists()


def test_unpack_keeps_the_executable_bit(tmp_path: Path) -> None:
    unpack(make_nest(tmp_path), tmp_path / "out")
    binary = smoke_export.find_binary(tmp_path / "out", "OwlNest")
    assert binary is not None and binary.stat().st_mode & stat.S_IXUSR
    assert smoke_export.find_binary(tmp_path / "out", "missing") is None


def test_the_android_tools_come_from_the_sdk(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.delenv("ANDROID_HOME", raising=False)
    assert android_tool("aapt2") is None
    for version in ("34.0.0", "36.0.0"):
        (tmp_path / "build-tools" / version).mkdir(parents=True)
        (tmp_path / "build-tools" / version / "aapt2").write_bytes(b"x")
    monkeypatch.setenv("ANDROID_HOME", str(tmp_path))
    assert android_tool("aapt2") == tmp_path / "build-tools" / "36.0.0" / "aapt2"
    assert android_tool("apksigner") is None
    assert android_tool("bundletool.jar") is None
    (tmp_path / "bundletool.jar").write_bytes(b"x")
    assert android_tool("bundletool.jar") == tmp_path / "bundletool.jar"


def test_the_web_game_must_report_its_smoke_test(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    outputs = iter([(0, "Runner: Smoke test passed on 2 scene(s)."), (0, "nothing"), (1, "Smoke test passed")])
    commands: list[list[str]] = []

    def fake(command: list[str], env: dict[str, str] | None = None) -> tuple[int, str]:
        commands.append(command)
        return next(outputs)

    monkeypatch.setattr(smoke_export, "run_captured", fake)
    assert smoke_export.check_web(tmp_path)
    assert not smoke_export.check_web(tmp_path)
    assert not smoke_export.check_web(tmp_path)
    assert "--smoke-test" in commands[0] and "index.html" in commands[0]


def test_it_needs_a_known_target_and_an_input(tmp_path: Path) -> None:
    assert SmokeExport().run(preset(), ["--target=web"]) == 1
    assert SmokeExport().run(preset(), [f"--input={tmp_path}", "--target=playstation"]) == 1
    assert SmokeExport().run(preset(), [f"--input={tmp_path}", "--target=web"]) == 1


def test_a_missing_command_is_an_error_not_a_crash() -> None:
    code, text = smoke_export.run_captured(["/nonexistent/program"])
    assert code == 127
    assert "nonexistent" in text


def test_it_needs_the_runner_of_the_target(tmp_path: Path) -> None:
    make_nest(tmp_path)
    assert SmokeExport().run(preset(), [f"--input={tmp_path}", "--target=web"]) == 1


@pytest.mark.parametrize(
    ("target", "runner", "nest_target"), [("web", "web", "web"), ("android", "android-arm64", "android")]
)
def test_it_exports_with_the_nest_and_the_runner_then_checks(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, target: str, runner: str, nest_target: str
) -> None:
    make_nest(tmp_path)
    make_runner(tmp_path, runner)
    checked: list[Path] = []

    def record(game: Path) -> bool:
        checked.append(game)
        return True

    monkeypatch.setattr(smoke_export, "check_web", record)
    monkeypatch.setattr(smoke_export, "check_android", record)
    asked: list[list[str]] = []
    original = smoke_export.run_captured

    def spy(command: list[str], env: dict[str, str] | None = None) -> tuple[int, str]:
        asked.append(command)
        return original(command, env)

    monkeypatch.setattr(smoke_export, "run_captured", spy)
    assert SmokeExport().run(preset(), [f"--input={tmp_path}", f"--target={target}"]) == 0
    assert len(checked) == 1 and checked[0].name == "Game"
    command = asked[0]
    assert command[1] == "--export"
    assert command[command.index("--target") + 1] == nest_target
    assert ("--aab" in command) == (target == "android")
    assert Path(command[command.index("--runner") + 1]).name == "runner"


def test_a_failing_check_fails_the_action(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    make_nest(tmp_path)
    make_runner(tmp_path, "web")
    monkeypatch.setattr(smoke_export, "check_web", lambda game: False)
    assert SmokeExport().run(preset(), [f"--input={tmp_path}", "--target=web"]) == 1


def test_an_export_that_writes_no_game_fails(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    make_nest(tmp_path, "#!/bin/sh\nexit 0\n")
    make_runner(tmp_path, "web")
    monkeypatch.setattr(smoke_export, "check_web", lambda game: True)
    assert SmokeExport().run(preset(), [f"--input={tmp_path}", "--target=web"]) == 1
