"""The Engine SDK archive checked as a third party uses it: unpacked, a consumer configured with CMake alone."""

from __future__ import annotations

import io
import tarfile
import zipfile
from pathlib import Path

import pytest

from ci.actions import sdk_check
from ci.actions.sdk_check import SdkCheck, consumer_configure, expand_environment, find_archive, unpack
from ci.utils.preset import PresetConfig

CONFIG = "OwlEngine-1.0.0-x64/lib/cmake/OwlEngine/OwlEngineConfig.cmake"
EXAMPLE = "OwlEngine-1.0.0-x64/share/owl/examples/game_executable/CMakeLists.txt"


def write_tar(path: Path, files: dict[str, bytes]) -> None:
    with tarfile.open(path, "w:gz") as archive:
        for name, content in files.items():
            info = tarfile.TarInfo(name)
            info.size = len(content)
            archive.addfile(info, io.BytesIO(content))


def test_environment_references_are_expanded(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("ANDROID_NDK_ROOT", "/opt/ndk")
    monkeypatch.delenv("OWL_UNSET", raising=False)
    assert expand_environment("$env{ANDROID_NDK_ROOT}/build/cmake/android.toolchain.cmake") == (
        "/opt/ndk/build/cmake/android.toolchain.cmake"
    )
    assert expand_environment("$env{OWL_UNSET}x") == "x"


def test_the_one_sdk_archive_of_the_tree_is_found(tmp_path: Path) -> None:
    assert find_archive(tmp_path) is None
    (tmp_path / "OwlNest-1.0.0-x64.tar.gz").write_bytes(b"")
    (tmp_path / "OwlEngine-1.0.0-x64.tar.gz").write_bytes(b"")
    assert find_archive(tmp_path) == tmp_path / "OwlEngine-1.0.0-x64.tar.gz"
    (tmp_path / "OwlEngine-1.0.0-x64.zip").write_bytes(b"")
    assert find_archive(tmp_path) is None


def test_a_tar_archive_gives_its_sdk_root(tmp_path: Path) -> None:
    archive = tmp_path / "sdk.tar.gz"
    write_tar(archive, {CONFIG: b"", "OwlEngine-1.0.0-x64/lib/libOwlEngine.so": b""})
    assert unpack(archive, tmp_path / "out") == tmp_path / "out" / "OwlEngine-1.0.0-x64"
    empty = tmp_path / "empty.tar.gz"
    write_tar(empty, {"README": b""})
    assert unpack(empty, tmp_path / "none") is None


def test_a_zip_gives_its_sdk_root_the_name_of_the_archive(tmp_path: Path) -> None:
    archive = tmp_path / "OwlEngine-1.0.0-x64.zip"
    with zipfile.ZipFile(archive, "w") as content:
        content.writestr("OwlEngine-1.0.0-x64/lib/cmake/OwlEngine/OwlEngineConfig.cmake", b"")
    root = unpack(archive, tmp_path / "out")
    assert root is not None and root.name == archive.stem


def test_a_zip_leaving_the_destination_is_refused(tmp_path: Path) -> None:
    archive = tmp_path / "sdk.zip"
    with zipfile.ZipFile(archive, "w") as content:
        content.writestr("../evil.txt", b"x")
    with pytest.raises(ValueError):
        unpack(archive, tmp_path / "out")
    assert not (tmp_path / "evil.txt").exists()


def test_a_cross_preset_forwards_its_toolchain_and_platform(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("ANDROID_NDK_ROOT", "/opt/ndk")
    preset = PresetConfig("android-arm64")
    sdk = tmp_path / "sdk"
    (sdk / "lib" / "cmake" / "OwlEngine").mkdir(parents=True)
    command = consumer_configure(preset, sdk, tmp_path / "build")
    assert "-DCMAKE_TOOLCHAIN_FILE=/opt/ndk/build/cmake/android.toolchain.cmake" in command
    assert "-DANDROID_ABI=arm64-v8a" in command
    assert f"-DOwlEngine_DIR={sdk / 'lib' / 'cmake' / 'OwlEngine'}" in command
    assert "-DOWL_TEST_GUI=OFF" in command
    assert not any(part.startswith("-DOWL_BUILD_NEST") for part in command)


def test_a_native_preset_checks_the_gui_component_it_ships(tmp_path: Path) -> None:
    sdk = tmp_path / "sdk"
    (sdk / "lib" / "cmake" / "OwlEngine").mkdir(parents=True)
    (sdk / "lib" / "cmake" / "OwlEngine" / "OwlEngineGuiTargets.cmake").write_text("")
    command = consumer_configure(PresetConfig("linux-clang-release"), sdk, tmp_path / "build")
    assert not any(part.startswith("-DCMAKE_TOOLCHAIN_FILE") for part in command)
    assert "-DOWL_TEST_GUI=ON" in command
    assert f"-DCMAKE_PREFIX_PATH={sdk}" in command


@pytest.fixture
def packaged(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> dict:
    build = tmp_path / "build"
    build.mkdir()
    write_tar(build / "OwlEngine-1.0.0-x64.tar.gz", {CONFIG: b"", EXAMPLE: b""})
    state: dict = {"commands": [], "status": 0}

    def fake_run(command: list[str], **_: object) -> int:
        state["commands"].append(command)
        if command[:2] == ["cmake", "--build"]:
            Path(command[2]).mkdir(parents=True, exist_ok=True)
            (Path(command[2]) / "owl_test_package").write_text("")
            (Path(command[2]) / "owl_test_package.js").write_text("")
            (Path(command[2]) / "example_game").write_text("")
        return state["status"] if command[0] not in ("cmake",) else 0

    monkeypatch.setattr(sdk_check, "run_command", fake_run)
    monkeypatch.setattr(PresetConfig, "get_build_dir", lambda self: build)
    return state


def test_the_consumer_is_built_then_run(packaged: dict) -> None:
    assert SdkCheck().run(PresetConfig("linux-clang-release")) == 0
    programs = [command[0] for command in packaged["commands"] if command[0] != "cmake"]
    assert programs[0].endswith("owl_test_package")
    assert programs[-1].endswith("example_game")
    assert "--headless" in packaged["commands"][-1]


def test_an_sdk_without_the_example_fails_the_check(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    build = tmp_path / "build"
    build.mkdir()
    write_tar(build / "OwlEngine-1.0.0-x64.tar.gz", {CONFIG: b""})
    monkeypatch.setattr(sdk_check, "run_command", lambda command, **_: 0)
    monkeypatch.setattr(PresetConfig, "get_build_dir", lambda self: build)
    assert SdkCheck().run(PresetConfig("linux-clang-release")) == 1


def test_a_failing_consumer_program_fails_the_check(packaged: dict) -> None:
    packaged["status"] = 1
    assert SdkCheck().run(PresetConfig("linux-clang-release")) == 1


def test_a_cross_consumer_is_built_not_run(packaged: dict) -> None:
    assert SdkCheck().run(PresetConfig("linux-cross-arm64")) == 0
    assert all(command[0] == "cmake" for command in packaged["commands"])


def test_a_web_consumer_runs_under_node(packaged: dict) -> None:
    assert SdkCheck().run(PresetConfig("web-release")) == 0
    run = packaged["commands"][-1]
    assert run[0] == "node" and run[1].endswith("owl_test_package.js")


def test_without_an_archive_the_check_fails(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(PresetConfig, "get_build_dir", lambda self: tmp_path)
    assert SdkCheck().run(PresetConfig("linux-clang-release")) == 1


def test_the_conan_package_is_created_with_the_lock_and_the_local_recipes(monkeypatch: pytest.MonkeyPatch) -> None:
    from ci.actions import conan_package
    from ci.actions.conan_package import ConanPackage, create_command

    command = create_command("conan/profiles/linux-clang", "physics=False")
    assert command[:2] == ["conan", "create"]
    assert "--lockfile-partial" in command and "--build=missing" in command
    assert command[-2:] == ["-o", "&:physics=False"]
    calls: list[list[str]] = []

    def record(cmd: list[str], **_: object) -> int:
        calls.append(cmd)
        return 0

    monkeypatch.setattr(conan_package, "run_command", record)
    assert ConanPackage().run(PresetConfig("linux-clang-release")) == 0
    assert calls[0][:4] == ["conan", "remote", "add", "owl-local"]
    assert calls[1][:2] == ["conan", "create"]
    monkeypatch.setattr(conan_package, "run_command", lambda cmd, **_: 1)
    assert ConanPackage().run(PresetConfig("linux-clang-release")) == 1
