"""
Verdicts of clang-tidy kept from one run to the next.

clang-tidy reads nothing but the translation unit as the compiler sees it, the compile command and the
`.clang-tidy` files. A unit whose fingerprint over all of them (and over the clang-tidy version and the
checks) passed before passes again: it is not analysed a second time. The fingerprint hashes the preprocessed
text kept with its comments (`NOLINT`, `IWYU pragma`), its macro definitions and its `#include` lines
(`-E -C -dD -dI`), so an edit anywhere in a header the unit includes changes it. Only passing units are kept:
a unit with a finding is analysed again on every run, and a missing or unreadable cache only costs the time.
"""

from __future__ import annotations

import hashlib
import json
import shlex
import subprocess
import threading
from datetime import date
from pathlib import Path

from ci import log, root

# Kept by the CI jobs as a GitLab cache, outside the build tree the jobs clean.
CACHE_DIR: Path = root / "output" / "analysis_cache"
# A verdict nobody looked up for this many days is dropped: the file holds about one entry per unit.
KEEP_DAYS: int = 30
# Bumped when the fingerprint changes meaning, so an older cache never matches.
FORMAT: int = 1
# Preprocess only, keeping what a check can read besides the code: comments, macro definitions, include lines.
PREPROCESS: tuple[str, ...] = ("-E", "-C", "-dD", "-dI", "-o", "-")
_CHUNK = 1 << 20


def preprocess_command(entry: dict) -> list[str]:
    """
    Turn a compilation database entry into the command that prints its preprocessed text.

    :param entry: One entry of `compile_commands.json` (`command` or `arguments`).
    :return: The compiler command, its `-o <object>` and `-c` replaced by `PREPROCESS`.
    """
    arguments = list(entry["arguments"]) if "arguments" in entry else shlex.split(entry.get("command", ""))
    kept: list[str] = []
    skip = False
    for argument in arguments:
        if skip:
            skip = False
        elif argument == "-o":
            skip = True
        elif argument != "-c":
            kept.append(argument)
    return [*kept, *PREPROCESS]


def tool_salt(executable: str, tool_args: list[str]) -> str | None:
    """
    Fingerprint of what every unit of a run shares: the clang-tidy version and every `.clang-tidy` file.

    :param executable: The clang-tidy executable.
    :param tool_args: The arguments selecting the tool's checks (the per-unit ones are hashed with the unit).
    :return: The fingerprint, or None when the version or the configuration files cannot be read.
    """
    try:
        version = subprocess.run([executable, "--version"], capture_output=True, text=True, check=True).stdout
        listed = subprocess.run(
            ["git", "-C", str(root), "ls-files", "--", ":(glob)**/.clang-tidy"],
            capture_output=True,
            text=True,
            check=True,
        ).stdout
    except (OSError, subprocess.CalledProcessError) as err:
        log.warning(f"clang-tidy: no verdict cache ({err}).")
        return None
    digest = hashlib.sha256(f"{FORMAT}\0{version}\0{chr(0).join(tool_args)}\0".encode())
    for name in sorted(line.strip() for line in listed.splitlines() if line.strip()):
        digest.update(name.encode() + b"\0" + (root / name).read_bytes() + b"\0")
    return digest.hexdigest()


class VerdictCache:
    """Fingerprints of the units that passed, with the day each was last looked up."""

    def __init__(self, path: Path, salt: str) -> None:
        """
        Load the cache of one tool.

        :param path: The cache file; a missing or unreadable one starts empty.
        :param salt: `tool_salt` of this run.
        """
        self.path = path
        self.salt = salt
        self.hits = 0
        self._lock = threading.Lock()
        self._today = date.today().toordinal()
        self._passed: dict[str, int] = {}
        try:
            stored = json.loads(path.read_text(encoding="utf-8"))
            if stored.get("format") == FORMAT:
                self._passed = {str(key): int(day) for key, day in stored.get("passed", {}).items()}
        except (OSError, ValueError, AttributeError):
            pass

    def fingerprint(self, entry: dict, unit_args: list[str]) -> str | None:
        """
        Fingerprint one translation unit: the salt, its checks, its compile command and its preprocessed text.

        :param entry: Its compilation database entry.
        :param unit_args: The clang-tidy arguments of this unit.
        :return: The fingerprint, or None when the unit does not preprocess (it is then analysed).
        """
        command = preprocess_command(entry)
        digest = hashlib.sha256(f"{self.salt}\0{chr(0).join(unit_args)}\0{chr(0).join(command)}\0".encode())
        try:
            with subprocess.Popen(
                command, cwd=entry.get("directory"), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL
            ) as process:
                assert process.stdout is not None
                while chunk := process.stdout.read(_CHUNK):
                    digest.update(chunk)
        except OSError:
            return None
        return digest.hexdigest() if process.returncode == 0 else None

    def passed(self, fingerprint: str | None) -> bool:
        """
        Tell whether a unit with this fingerprint passed before, and keep it a while longer if so.

        :param fingerprint: The unit's fingerprint, None when it has none.
        :return: True when the unit need not be analysed.
        """
        if fingerprint is None:
            return False
        with self._lock:
            if fingerprint not in self._passed:
                return False
            self._passed[fingerprint] = self._today
            self.hits += 1
            return True

    def record(self, fingerprint: str | None) -> None:
        """
        Keep the verdict of a unit that passed.

        :param fingerprint: The unit's fingerprint; None is ignored.
        """
        if fingerprint is not None:
            with self._lock:
                self._passed[fingerprint] = self._today

    def save(self) -> None:
        """Write the cache, without the verdicts nobody looked up in `KEEP_DAYS` days."""
        kept = {key: day for key, day in self._passed.items() if self._today - day <= KEEP_DAYS}
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            temporary = self.path.with_suffix(".tmp")
            temporary.write_text(json.dumps({"format": FORMAT, "passed": kept}), encoding="utf-8")
            temporary.replace(self.path)
        except OSError as err:
            log.warning(f"clang-tidy: cannot write the verdict cache {self.path}: {err}")
