"""
Action exporting a game for a target with the Owl Nest of a release, then checking what it wrote: the Web game is played
in a headless browser, the Android packages are read by the tools of the Android SDK.
"""

from __future__ import annotations

import os
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

from ci import log
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.publish import get_git_hash, get_project_version, root
from ci.utils.runners import archive_name, download_runner

DEFAULT_PROJECT = Path("engine_assets/project_templates/empty_2d")
"""The game exported: the smallest template, it loads in seconds in a browser."""

# The target of the command line, the runner target it needs and the `--target` of Owl Nest.
SMOKE_TARGETS: dict[str, tuple[str, str]] = {
    "web": ("web", "web"),
    "android": ("android-arm64", "android"),
}

PAGE = "index.html"
BROWSER_RUN = root / "tools" / "web" / "browser_run.py"
BROWSER_TIMEOUT = 240
SMOKE_FRAMES = "30"


def find_nest(source: Path, version: str, git_hash: str) -> Path | None:
    """
    The Owl Nest archive of the Linux x64 package of a release, the one that runs on the CI agents.

    :param source: The folder holding the archives of the package jobs.
    :param version: The version of the release.
    :param git_hash: The short hash of the commit.
    :return: The archive, ``None`` when there is none.
    """
    candidates = sorted(
        path
        for path in source.rglob(f"OwlNest-{version}-{git_hash}-linux-*-x64.tar.gz")
        if path.is_file() and "_CPack_Packages" not in path.parts
    )
    return candidates[0] if candidates else None


def unpack(archive: Path, destination: Path) -> None:
    """
    Unpack a tar.gz, refusing what leaves the destination.

    :param archive: The archive.
    :param destination: The folder receiving it.
    """
    destination.mkdir(parents=True, exist_ok=True)
    with tarfile.open(archive) as content:
        content.extractall(destination, filter="data")


def find_binary(folder: Path, name: str) -> Path | None:
    """
    A program of an unpacked package, wherever the package keeps it (``bin/linux_x64/`` for Owl Nest).

    :param folder: The unpacked package.
    :param name: The file name of the program.
    :return: The program, ``None`` when there is none.
    """
    return next((path for path in sorted(folder.rglob(name)) if path.is_file()), None)


def run_captured(command: list[str], env: dict[str, str] | None = None) -> tuple[int, str]:
    """
    Run a command, log its output and return it.

    :param command: The command.
    :param env: The environment, the one of the job when omitted.
    :return: The exit code and the output.
    """
    try:
        result = subprocess.run(command, capture_output=True, text=True, env=env, check=False)
    except OSError as error:
        log.error(f"SmokeExport: cannot run {command[0]}: {error}.")
        return 127, str(error)
    text = result.stdout + result.stderr
    for line in text.splitlines():
        log.info(line)
    return result.returncode, text


def android_tool(name: str) -> Path | None:
    """
    A tool of the Android SDK: the newest build tools for ``apksigner`` and ``aapt2``, the SDK folder for the jar.

    :param name: ``apksigner``, ``aapt2`` or ``bundletool.jar``.
    :return: The tool, ``None`` when the SDK (``ANDROID_HOME``) lacks it.
    """
    home = os.environ.get("ANDROID_HOME")
    if not home:
        return None
    if name.endswith(".jar"):
        found = Path(home) / name
        return found if found.is_file() else None
    candidates = sorted((Path(home) / "build-tools").glob(f"*/{name}"))
    return candidates[-1] if candidates else None


def check_web(game: Path) -> bool:
    """
    Play an exported Web game in the headless browser: the smoke test plays every scene of the pack.

    :param game: The exported game folder (its page is ``index.html``).
    :return: True when the game ran every scene.
    """
    code, text = run_captured(
        [
            sys.executable,
            str(BROWSER_RUN),
            str(game),
            "--page",
            PAGE,
            "--timeout",
            str(BROWSER_TIMEOUT),
            "--",
            "--headless",
            "--smoke-test",
            SMOKE_FRAMES,
        ]
    )
    if code != 0 or "Smoke test passed" not in text:
        log.error(f"SmokeExport: the Web game did not pass its smoke test (exit code {code}).")
        return False
    return True


def badging_of(apk: Path) -> str | None:
    """
    What Android reads of an APK: its package, features and native code.

    :param apk: The APK.
    :return: The ``aapt2 dump badging`` output, ``None`` when it fails.
    """
    aapt2 = android_tool("aapt2")
    if aapt2 is None:
        return None
    code, text = run_captured([str(aapt2), "dump", "badging", str(apk)])
    return text if code == 0 else None


def check_android(game: Path) -> bool:
    """
    Check the APK and the App Bundle an Android export wrote, without a device: the APK is verified and read like
    Android reads it, the bundle is validated by bundletool, which also builds the universal APK from it.

    :param game: The exported game folder; the packages are beside it.
    :return: True when every check passes.
    """
    apk = game.parent / f"{game.name}.apk"
    bundle = game.parent / f"{game.name}.aab"
    apksigner, bundletool = android_tool("apksigner"), android_tool("bundletool.jar")
    if not apk.is_file() or not bundle.is_file() or apksigner is None or bundletool is None:
        log.error(f"SmokeExport: missing {apk.name}, {bundle.name} or the Android SDK tools.")
        return False
    if run_captured([str(apksigner), "verify", "--print-certs", str(apk)])[0] != 0:
        log.error("SmokeExport: apksigner rejects the APK.")
        return False
    badging = badging_of(apk)
    if badging is None or "native-code: 'arm64-v8a'" not in badging or "android.hardware.vulkan.version" not in badging:
        log.error("SmokeExport: the APK lacks its native code or its Vulkan requirement.")
        return False
    if run_captured(["java", "-jar", str(bundletool), "validate", f"--bundle={bundle}"])[0] != 0:
        log.error("SmokeExport: bundletool rejects the App Bundle.")
        return False
    apks = game.parent / f"{game.name}.apks"
    build = [
        "java",
        "-jar",
        str(bundletool),
        "build-apks",
        f"--bundle={bundle}",
        f"--output={apks}",
        "--mode=universal",
    ]
    if run_captured(build)[0] != 0:
        log.error("SmokeExport: bundletool cannot build the APK of the App Bundle.")
        return False
    with tempfile.TemporaryDirectory() as folder:
        unpack_zip(apks, Path(folder))
        universal = badging_of(Path(folder) / "universal.apk")
    package = next((line for line in badging.splitlines() if line.startswith("package:")), "")
    if universal is None or package.split(" versionCode")[0] not in universal:
        log.error("SmokeExport: the APK built from the App Bundle is not the one of the APK.")
        return False
    return True


def unpack_zip(archive: Path, destination: Path) -> None:
    """
    Unpack a zip made by bundletool.

    :param archive: The ``.apks`` file.
    :param destination: The folder receiving it.
    """
    with zipfile.ZipFile(archive) as content:
        content.extractall(destination)


class SmokeExport(BaseAction):
    """
    Action exporting a game for a target with the Owl Nest of a release, then checking what it wrote.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Unpack the Linux Owl Nest and the runner of the target, export a game, check the result.

        :param preset: Unused (the archives come from the package jobs).
        :param extra_args: Required: --target (web or android), --input (the archives of the package jobs, the
            runner archive of the target included). Optional: --hash, --url (the delivery server the runner is
            downloaded from instead of --input), --project.
        :return: Exit code indicating success or failure.
        """
        params = self.parse_extra_args(extra_args)
        target = params.get("target", "")
        if target not in SMOKE_TARGETS or not params.get("input"):
            log.error(f"SmokeExport: --input and --target ({', '.join(SMOKE_TARGETS)}) are required.")
            return 1
        runner_target, nest_target = SMOKE_TARGETS[target]
        source = Path(params["input"])
        git_hash = (params.get("hash") or get_git_hash())[:7]
        version = get_project_version()
        project = Path(params.get("project") or DEFAULT_PROJECT).absolute()

        nest = find_nest(source, version, git_hash)
        if nest is None:
            log.error(f"SmokeExport: no Linux Owl Nest {version}-{git_hash} archive in {source}.")
            return 1
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            runner = self.find_runner(params.get("url"), source, version, git_hash, runner_target, work)
            if runner is None:
                return 1
            unpack(nest, work / "nest")
            unpack(runner, work / "runner")
            out = work / "out"
            program = find_binary(work / "nest", "OwlNest")
            if program is None:
                log.error(f"SmokeExport: no OwlNest program in {nest.name}.")
                return 1
            command = [
                str(program),
                "--export",
                str(project),
                str(out),
                "--target",
                nest_target,
                "--runner",
                str(work / "runner"),
            ]
            if target == "android":
                command.append("--aab")
            code, _ = run_captured(command, env={**os.environ, "OWL_USER_DIR": str(work / "user")})
            games = [path for path in out.iterdir() if path.is_dir()] if out.is_dir() else []
            if code != 0 or len(games) != 1:
                log.error(f"SmokeExport: the {target} export failed (exit code {code}).")
                return 1
            passed = check_web(games[0]) if target == "web" else check_android(games[0])
        if passed:
            log.info(f"SmokeExport: the {target} export of {project.name} passed.")
        return 0 if passed else 1

    @staticmethod
    def find_runner(url: str | None, source: Path, version: str, git_hash: str, target: str, work: Path) -> Path | None:
        """
        The runner archive of the target: downloaded from the delivery server, else read in the input folder.

        :param url: The delivery server, ``None`` to read the input folder.
        :param source: The folder holding the archives of the jobs.
        :param version: The version of the release.
        :param git_hash: The short hash of the commit.
        :param target: The runner target (``web`` or ``android-arm64``).
        :param work: A scratch folder for the download.
        :return: The archive, ``None`` (logged) when there is none.
        """
        if url:
            found = download_runner(url, version, git_hash, target, work)
            if found is None:
                log.error(f"SmokeExport: cannot download the {target} runner {version}-{git_hash}.")
            return found
        matches = sorted(source.rglob(archive_name(version, git_hash, target)))
        if not matches:
            log.error(f"SmokeExport: no {target} runner {version}-{git_hash} in {source}.")
            return None
        return matches[0]
