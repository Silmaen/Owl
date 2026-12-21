"""
Action checking the Engine SDK archive the way a third party uses it.

The `OwlEngine-…` archive `Package` wrote in the build tree is unpacked in an empty folder, then the consumer project
`test/package` is configured against it with CMake alone (`CMAKE_PREFIX_PATH` on the unpacked SDK, no Conan, no Owl
build setting), built, and its programs run: `Owl::OwlEngine` alone, and `Owl::Gui` when the SDK has the Gui
component. A cross preset (a toolchain file: arm64, Android) builds the consumer with the same toolchain without
running it, but the Web one, whose programs run under Node.

The example game executable of the SDK (`share/owl/examples/game_executable`) is then built against it the same way
and played headless: its Lua scene script calls a host function of its C++ and quits.

Options (after `--`): `--archive=<file>` (default: the one archive `OwlEngine-*` of the build tree).
"""

from __future__ import annotations

import os
import re
import shutil
import tarfile
import zipfile
from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.run import run_command

CONSUMER = root / "test" / "package"
_ENV = re.compile(r"\$env\{(\w+)}")
# Cache variables of a preset a consumer needs to target the same platform.
_FORWARDED = re.compile(r"^(ANDROID_\w+|CMAKE_C_COMPILER|CMAKE_CXX_COMPILER|CMAKE_LINKER_TYPE)$")


def expand_environment(value: str) -> str:
    """
    Expand the `$env{NAME}` references of a preset value.

    :param value: The value as the preset writes it.
    :return: The value with each reference replaced by the variable, empty when unset.
    """
    return _ENV.sub(lambda match: os.environ.get(match.group(1), ""), value)


def find_archive(build_dir: Path) -> Path | None:
    """
    The Engine SDK archive of a build tree.

    :param build_dir: The build tree `Package` wrote in.
    :return: The one `OwlEngine-*.tar.gz` or `.zip`, None when there is none or several.
    """
    archives = sorted(
        path for path in build_dir.glob("OwlEngine-*") if path.is_file() and path.name.endswith((".tar.gz", ".zip"))
    )
    if len(archives) != 1:
        return None
    return archives[0]


def unpack(archive: Path, destination: Path) -> Path | None:
    """
    Unpack an SDK archive, refusing any path that leaves the destination.

    :param archive: The `.tar.gz` or `.zip`.
    :param destination: An empty folder.
    :return: The SDK root (the folder holding `lib/cmake/OwlEngine`), None when the archive has none.
    """
    destination.mkdir(parents=True, exist_ok=True)
    if archive.name.endswith(".zip"):
        base = destination.resolve()
        with zipfile.ZipFile(archive) as content:
            for member in content.namelist():
                target = (base / member).resolve()
                if base != target and base not in target.parents:
                    raise ValueError(f"archive path '{member}' leaves the destination")
            content.extractall(destination)
    else:
        with tarfile.open(archive) as content:
            content.extractall(destination, filter="data")
    for config in destination.rglob("OwlEngineConfig.cmake"):
        if config.parent.name == "OwlEngine" and config.parent.parent.name == "cmake":
            return config.parent.parent.parent.parent
    return None


def consumer_configure(preset: PresetConfig, sdk: Path, build: Path) -> list[str]:
    """
    The CMake command configuring the consumer project against an SDK.

    :param preset: The preset the SDK was built with: its compiler, toolchain and platform variables.
    :param sdk: The unpacked SDK root.
    :param build: The consumer's build folder.
    :return: The command.
    """
    command = ["cmake", "-S", str(CONSUMER), "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
    command.append(f"-DCMAKE_PREFIX_PATH={sdk}")
    if preset.toolchain_file:
        command.append(f"-DCMAKE_TOOLCHAIN_FILE={expand_environment(preset.toolchain_file)}")
        # A toolchain restricts find_package to its sysroot: the SDK is searched where it is.
        command.append(f"-DOwlEngine_DIR={sdk / 'lib' / 'cmake' / 'OwlEngine'}")
    for name, value in sorted(preset.cache_variables.items()):
        if _FORWARDED.match(name):
            command.append(f"-D{name}={expand_environment(str(value))}")
    gui = (sdk / "lib" / "cmake" / "OwlEngine" / "OwlEngineGuiTargets.cmake").is_file()
    command.append(f"-DOWL_TEST_GUI={'ON' if gui else 'OFF'}")
    return command


class SdkCheck(BaseAction):
    """
    Unpack the Engine SDK archive, build the consumer project against it with CMake alone and run it.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Check the SDK archive of a packaged tree.
        :param preset: The preset whose archive `Package` wrote.
        :param extra_args: Optional extra arguments, see the module docstring.
        :return: 0 when the consumer builds and runs; 1 otherwise.
        """
        args = self.parse_extra_args(extra_args)
        build_dir = preset.get_build_dir()
        archive = Path(args["archive"]) if "archive" in args else find_archive(build_dir)
        if archive is None or not archive.is_file():
            log.error(f"SdkCheck: no single OwlEngine-* archive in {build_dir}, run Package first.")
            return 1
        work = (build_dir / "sdk_check").resolve()
        shutil.rmtree(work, ignore_errors=True)
        try:
            sdk = unpack(archive, work / "sdk")
        except (OSError, ValueError, tarfile.TarError, zipfile.BadZipFile) as error:
            log.error(f"SdkCheck: {archive.name} cannot be unpacked ({error}).")
            return 1
        if sdk is None:
            log.error(f"SdkCheck: {archive.name} holds no lib/cmake/OwlEngine.")
            return 1
        log.info(f"SdkCheck: {archive.name} unpacked, consumer built against {sdk}.")
        consumer = work / "consumer"
        if run_command(consumer_configure(preset, sdk, consumer)) != 0:
            log.error("SdkCheck: the consumer project does not configure against the SDK.")
            return 1
        if run_command(["cmake", "--build", str(consumer)]) != 0:
            log.error("SdkCheck: the consumer project does not build against the SDK.")
            return 1
        if preset.runner_target == "web":
            return self._run_programs(sdk, consumer, launcher="node", suffix=".js")
        if preset.toolchain_file:
            log.info("SdkCheck: cross toolchain, the consumer is built, not run.")
            return 0
        if self._run_programs(sdk, consumer) != 0:
            return 1
        return self._check_game_example(preset, sdk, work)

    @staticmethod
    def _check_game_example(preset: PresetConfig, sdk: Path, work: Path) -> int:
        """Build the example game executable shipped in the SDK and play its scene headless."""
        example = sdk / "share" / "owl" / "examples" / "game_executable"
        if not example.is_dir():
            log.error("SdkCheck: the SDK holds no share/owl/examples/game_executable.")
            return 1
        build = work / "game_example"
        command = ["cmake", "-S", str(example), "-B", str(build), "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release"]
        command.append(f"-DCMAKE_PREFIX_PATH={sdk}")
        for name, value in sorted(preset.cache_variables.items()):
            if _FORWARDED.match(name):
                command.append(f"-D{name}={expand_environment(str(value))}")
        if run_command(command) != 0 or run_command(["cmake", "--build", str(build)]) != 0:
            log.error("SdkCheck: the example game executable does not build against the SDK.")
            return 1
        suffix = ".exe" if os.name == "nt" else ""
        program = build / f"example_game{suffix}"
        if os.name == "nt":
            os.environ["PATH"] = f"{sdk / 'bin'}{os.pathsep}{os.environ.get('PATH', '')}"
        if run_command([str(program), "--headless", "--expect-quit", "30", "--assets", str(example / "project")]) != 0:
            log.error("SdkCheck: the example game executable failed: its script did not reach the host function.")
            return 1
        log.info("SdkCheck: the example game executable built and ran against the SDK.")
        return 0

    @staticmethod
    def _run_programs(sdk: Path, consumer: Path, launcher: str | None = None, suffix: str | None = None) -> int:
        """Run each consumer program, the SDK's DLLs on the path on Windows, through a launcher (Node) if given."""
        if os.name == "nt":
            os.environ["PATH"] = f"{sdk / 'bin'}{os.pathsep}{os.environ.get('PATH', '')}"
        if suffix is None:
            suffix = ".exe" if os.name == "nt" else ""
        programs = [consumer / f"owl_test_package{suffix}", consumer / f"owl_test_package_gui{suffix}"]
        ran = 0
        for program in programs:
            if not program.is_file():
                continue
            if run_command([launcher, str(program)] if launcher else [str(program)]) != 0:
                log.error(f"SdkCheck: {program.name} failed against the SDK.")
                return 1
            ran += 1
        if ran == 0:
            log.error("SdkCheck: the consumer project built no program.")
            return 1
        log.info(f"SdkCheck: {ran} consumer program(s) ran against the SDK.")
        return 0
