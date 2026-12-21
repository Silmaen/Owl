"""
Action exporting a game for one or several targets with the Owl Nest of a release, then checking what it wrote.

The Owl Nest of any host exports (`--host`: the Linux x64 one by default, the Windows one, or the arm64 one run by
qemu-user). With `--check=play`, where the tools are (the Linux x64 host in the Web and Android images), the Web game
is played in a headless browser and the Android packages are read by the tools of the Android SDK. With
`--check=files`, the default of the other hosts, every target is checked by what it wrote: the game folder, its pack
and its platform, the archives beside it, the page of the Web game, the signed APK and the App Bundle of Android. A
desktop target is always checked by its files: its build job plays its games (`export_tests`).
"""

from __future__ import annotations

import os
import platform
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
    "linux-x64": ("linux-x64", "linux-x64"),
    "linux-arm64": ("linux-arm64", "linux-arm64"),
    "windows-x64": ("windows-x64", "windows-x64"),
    "web": ("web", "web"),
    "android": ("android-arm64", "android"),
}

# The host of the command line: the end of the name of its Owl Nest archive and its program.
HOSTS: dict[str, tuple[str, str]] = {
    "linux-x64": ("linux-*-x64.tar.gz", "OwlNest"),
    "linux-arm64": ("linux-*-arm64.tar.gz", "OwlNest"),
    "windows-x64": ("windows-x64.zip", "OwlNest.exe"),
}

# The platform an export writes in its `game_info.yml`, by target of the command line.
PLATFORMS: dict[str, str] = {
    "linux-x64": "linux-x64",
    "linux-arm64": "linux-arm64",
    "windows-x64": "windows-x64",
    "web": "web-wasm32",
    "android": "android-arm64",
}

APPIMAGE_ARCH = {"linux-x64": "x86_64", "linux-arm64": "aarch64"}
"""The architecture in the name of the AppImage of a Linux export."""

ARM64_SYSROOT = "/opt/sysroot/aarch64-linux-gnu"
"""Where qemu-user finds the arm64 loader and libraries in the cross image (`OWL_SYSROOT` overrides it)."""

APK_SIGNING_BLOCK = b"APK Sig Block 42"
"""The magic of the APK signing block (schemes v2 and v3)."""

PAGE = "index.html"
BROWSER_RUN = root / "tools" / "web" / "browser_run.py"
BROWSER_TIMEOUT = 240
SMOKE_FRAMES = "30"


def find_nest(source: Path, version: str, git_hash: str, host: str = "linux-x64") -> Path | None:
    """
    The Owl Nest archive of the package of a release for a host.

    :param source: The folder holding the archives of the package jobs.
    :param version: The version of the release.
    :param git_hash: The short hash of the commit.
    :param host: One of :data:`HOSTS`.
    :return: The archive, ``None`` when there is none.
    """
    candidates = sorted(
        path
        for path in source.rglob(f"OwlNest-{version}-{git_hash}-{HOSTS[host][0]}")
        if path.is_file() and "_CPack_Packages" not in path.parts
    )
    return candidates[0] if candidates else None


def unpack(archive: Path, destination: Path) -> None:
    """
    Unpack a tar.gz or a zip, refusing what leaves the destination.

    :param archive: The archive.
    :param destination: The folder receiving it.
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
        return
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


def platform_of(game: Path) -> str | None:
    """
    The platform an exported game declares.

    :param game: The exported game folder.
    :return: The `Platform` of its `game_info.yml`, ``None`` when it has none.
    """
    info = game / "game_info.yml"
    if not info.is_file():
        return None
    for line in info.read_text(encoding="utf-8", errors="replace").splitlines():
        key, _, value = line.strip().partition(":")
        if key == "Platform":
            return value.strip().strip("\"'")
    return None


def missing_desktop_files(target: str, game: Path) -> list[str]:
    """
    What a desktop export lacks: its executable, and the archives a player downloads beside the folder.

    :param target: A desktop target of :data:`SMOKE_TARGETS`.
    :param game: The exported game folder.
    :return: The names of the missing files.
    """
    if target == "windows-x64":
        expected = [game / f"{game.name}.exe", game.parent / f"{game.name}.zip"]
    else:
        expected = [
            game / game.name,
            game / "launch.sh",
            game.parent / f"{game.name}.tar.gz",
            game.parent / f"{game.name}-{APPIMAGE_ARCH[target]}.AppImage",
        ]
    return [path.name for path in expected if not path.is_file()]


def missing_web_files(game: Path) -> list[str]:
    """
    What a Web export lacks: its page, the list of files the page fetches and the WebAssembly module.

    :param game: The exported game folder.
    :return: The names of the missing files.
    """
    missing = [name for name in ("index.html", "files.json") if not (game / name).is_file()]
    if not any(game.glob("*.wasm")):
        missing.append("*.wasm")
    return missing


def missing_android_files(game: Path) -> list[str]:
    """
    What an Android export lacks: the signed APK with its manifest and native code, and the App Bundle (a
    `resources.arsc` comes only with a launcher icon).

    :param game: The exported game folder; the packages are beside it.
    :return: What is missing or broken.
    """
    apk = game.parent / f"{game.name}.apk"
    bundle = game.parent / f"{game.name}.aab"
    missing: list[str] = []
    for package, entries in ((apk, ("AndroidManifest.xml",)), (bundle, ("BundleConfig.pb",))):
        if not package.is_file():
            missing.append(package.name)
            continue
        try:
            with zipfile.ZipFile(package) as content:
                names = content.namelist()
        except zipfile.BadZipFile:
            missing.append(f"{package.name} (not a zip)")
            continue
        missing += [f"{package.name}:{entry}" for entry in entries if not any(name.endswith(entry) for name in names)]
        if not any("lib/arm64-v8a/" in name and name.endswith(".so") for name in names):
            missing.append(f"{package.name}:lib/arm64-v8a/*.so")
    if apk.is_file() and APK_SIGNING_BLOCK not in apk.read_bytes():
        missing.append(f"{apk.name}: APK signing block")
    return missing


def check_files(target: str, game: Path) -> bool:
    """
    Check an export by the files it wrote, without running it.

    :param target: One of :data:`SMOKE_TARGETS`.
    :param game: The exported game folder.
    :return: True when the game declares its platform, has its pack and every file of its target.
    """
    missing: list[str] = []
    found = platform_of(game)
    if found != PLATFORMS[target]:
        missing.append(f"game_info.yml Platform {PLATFORMS[target]} (found {found})")
    if not any(game.glob("*.owlpack")):
        missing.append("*.owlpack")
    if target == "web":
        missing += missing_web_files(game)
    elif target == "android":
        missing += missing_android_files(game)
    else:
        missing += missing_desktop_files(target, game)
    if missing:
        log.error(f"SmokeExport: the {target} export lacks {', '.join(missing)}.")
        return False
    return True


class SmokeExport(BaseAction):
    """
    Action exporting a game for a target with the Owl Nest of a release, then checking what it wrote.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Unpack the Owl Nest of a host and the runners of the targets, export a game for each target, check the results.

        :param preset: Unused (the archives come from the package jobs).
        :param extra_args: Required: --target (one of :data:`SMOKE_TARGETS`, several separated by commas, or ``all``),
            --input (the archives of the package jobs, the runner archives of the targets included). Optional: --host
            (one of :data:`HOSTS`, ``linux-x64`` by default), --check (``play`` or ``files``; ``play`` on the Linux x64
            host by default), --hash, --url (the delivery server the runners are downloaded from instead of --input),
            --project, --bundled (true: the Web game is exported with the Web runner the Owl Nest package carries in
            its platform folder, no ``--runner``: the check of an assembled package).
        :return: Exit code indicating success or failure.
        """
        params = self.parse_extra_args(extra_args)
        wanted = params.get("target", "")
        targets = list(SMOKE_TARGETS) if wanted == "all" else [name for name in wanted.split(",") if name]
        host = params.get("host", "linux-x64")
        check = params.get("check", "play" if host == "linux-x64" else "files")
        if not targets or any(name not in SMOKE_TARGETS for name in targets) or not params.get("input"):
            log.error(f"SmokeExport: --input and --target ({', '.join(SMOKE_TARGETS)} or all) are required.")
            return 1
        if host not in HOSTS or check not in ("play", "files"):
            log.error(f"SmokeExport: --host is one of {', '.join(HOSTS)}, --check is play or files.")
            return 1
        source = Path(params["input"])
        git_hash = (params.get("hash") or get_git_hash())[:7]
        version = get_project_version()
        project = Path(params.get("project") or DEFAULT_PROJECT).absolute()

        nest = find_nest(source, version, git_hash, host)
        if nest is None:
            log.error(f"SmokeExport: no {host} Owl Nest {version}-{git_hash} archive in {source}.")
            return 1
        failed: list[str] = []
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            unpack(nest, work / "nest")
            program = find_binary(work / "nest", HOSTS[host][1])
            if program is None:
                log.error(f"SmokeExport: no {HOSTS[host][1]} program in {nest.name}.")
                return 1
            for target in targets:
                if not self.export_and_check(program, host, target, check, project, work, params, version, git_hash):
                    failed.append(target)
        if failed:
            log.error(f"SmokeExport: the {host} Owl Nest failed to export {', '.join(failed)}.")
            return 1
        log.info(f"SmokeExport: the {host} Owl Nest exported {project.name} for {', '.join(targets)}.")
        return 0

    def export_and_check(
        self,
        program: Path,
        host: str,
        target: str,
        check: str,
        project: Path,
        work: Path,
        params: dict[str, str],
        version: str,
        git_hash: str,
    ) -> bool:
        """
        Export the game for one target and check it.

        :param program: The Owl Nest program.
        :param host: The host of the Owl Nest.
        :param target: The target.
        :param check: ``play`` or ``files``.
        :param project: The project exported.
        :param work: The scratch folder.
        :param params: The options of the command line.
        :param version: The version of the release.
        :param git_hash: The short hash of the commit.
        :return: True when the export and its check pass.
        """
        runner_target, nest_target = SMOKE_TARGETS[target]
        out = work / "out" / target
        command = [str(program), "--export", str(project), str(out), "--target", nest_target]
        # Owl Nest exports for its own platform with the runner it ships, for the Web with the one of its package.
        bundled = target == "web" and params.get("bundled") == "true"
        if runner_target != host and not bundled:
            runner = self.find_runner(params.get("url"), Path(params["input"]), version, git_hash, runner_target, work)
            if runner is None:
                return False
            unpack(runner, work / "runners" / runner_target)
            command += ["--runner", str(work / "runners" / runner_target)]
        if target == "android":
            command.append("--aab")
        env = {**os.environ, "OWL_USER_DIR": str(work / "user")}
        if host == "linux-arm64" and platform.machine() not in ("aarch64", "arm64"):
            env["QEMU_LD_PREFIX"] = os.environ.get("OWL_SYSROOT", ARM64_SYSROOT)
        code, _ = run_captured(command, env=env)
        games = [path for path in out.iterdir() if path.is_dir()] if out.is_dir() else []
        if code != 0 or len(games) != 1:
            log.error(f"SmokeExport: the {target} export failed (exit code {code}).")
            return False
        if check == "play" and target == "web":
            return check_web(games[0])
        if check == "play" and target == "android":
            return check_android(games[0])
        return check_files(target, games[0])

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
