"""
Verdicts of clang-tidy kept from one run to the next.

clang-tidy reads nothing but the translation unit as the compiler sees it, the compile command and the
`.clang-tidy` files. A unit whose fingerprint over all of them (and over the clang-tidy version and the
checks) passed before passes again: it is not analysed a second time. The fingerprint hashes the preprocessed
text kept with its comments (`NOLINT`, `IWYU pragma`), its macro definitions and its `#include` lines
(`-E -C -dD -dI`), so an edit anywhere in a header the unit includes changes it. The paths that change from one
runner, Conan slot or package build to the next (the Conan packages, the checkout) are rewritten before hashing:
the content of every header is hashed, not where it lies. Only passing units are kept: a unit with a finding is
analysed again on every run, and a missing or unreadable cache only costs the time.
"""

from __future__ import annotations

import hashlib
import json
import os
import re
import shlex
import subprocess
import threading
import urllib.parse
import urllib.request
from datetime import date
from pathlib import Path

from ci import log, root

# Kept by the CI jobs as a GitLab cache, outside the build tree the jobs clean.
CACHE_DIR: Path = root / "output" / "analysis_cache"
# A verdict nobody looked up for this many days is dropped: the file holds about one entry per unit.
KEEP_DAYS: int = 30
# Bumped when the fingerprint changes meaning, so an older cache never matches.
FORMAT: int = 2
# Preprocess only, keeping what a check can read besides the code: comments, macro definitions, include lines.
PREPROCESS: tuple[str, ...] = ("-E", "-C", "-dD", "-dI", "-o", "-")
# A Conan package folder (`<home>/p/<name><hash>` or `<home>/p/b/<name><hash>` for a package built locally): its
# hash differs per Conan home and per build, the first characters name the package.
_CONAN_PACKAGE: bytes = rb"/p/(?:b/)?([^/\s\"]{1,5})[^/\s\"]*"
# Any Conan home whose folder is named `.conan2…`, with the per-slot subfolder of the CI runners.
_ANY_CONAN_HOME: bytes = rb"[^\s\"'<>]*/\.conan2[^/\s\"]*(?:/slot-\d+)?"


def path_rewrites() -> list[tuple[re.Pattern[bytes], bytes]]:
    """
    The rewrites that make a fingerprint independent of where the checkout and the Conan packages lie.

    :return: Pattern and replacement pairs, applied in order: the Conan home of the environment, any other
        `.conan2` home, then the checkout.
    """
    home = re.sub(r"/slot-\d+/?$", "", os.environ.get("CONAN_HOME", ""))
    homes = [re.escape(os.fsencode(home)) + rb"(?:/slot-\d+)?"] if home else []
    rewrites = [(re.compile(home + _CONAN_PACKAGE), rb"<conan>/\1") for home in [*homes, _ANY_CONAN_HOME]]
    rewrites.append((re.compile(re.escape(os.fsencode(str(root)))), b"<root>"))
    return rewrites


def normalised(data: bytes, rewrites: list[tuple[re.Pattern[bytes], bytes]]) -> bytes:
    """
    Apply the path rewrites to a command or a preprocessed text.

    :param data: The bytes to rewrite.
    :param rewrites: From `path_rewrites`.
    :return: The rewritten bytes.
    """
    for pattern, replacement in rewrites:
        data = pattern.sub(replacement, data)
    return data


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
        self._rewrites = path_rewrites()
        self.merge(path)

    def merge(self, path: Path) -> int:
        """
        Add the verdicts of another cache file of the same tool, such as the one of another runner.

        :param path: The cache file; a missing, unreadable or older-format one adds nothing.
        :return: How many fingerprints it added.
        """
        try:
            stored = json.loads(path.read_text(encoding="utf-8"))
            if stored.get("format") != FORMAT:
                return 0
            loaded = {str(key): int(day) for key, day in stored.get("passed", {}).items()}
        except (OSError, ValueError, AttributeError, TypeError):
            return 0
        with self._lock:
            added = len(loaded.keys() - self._passed.keys())
            for key, day in loaded.items():
                self._passed[key] = max(day, self._passed.get(key, day))
        return added

    def fingerprint(self, entry: dict, unit_args: list[str]) -> str | None:
        """
        Fingerprint one translation unit: the salt, its checks, its compile command and its preprocessed text.

        :param entry: Its compilation database entry.
        :param unit_args: The clang-tidy arguments of this unit.
        :return: The fingerprint, or None when the unit does not preprocess (it is then analysed).
        """
        command = preprocess_command(entry)
        digest = hashlib.sha256(f"{self.salt}\0{chr(0).join(unit_args)}\0".encode())
        digest.update(normalised(chr(0).join(command).encode(), self._rewrites) + b"\0")
        try:
            with subprocess.Popen(
                command, cwd=entry.get("directory"), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL
            ) as process:
                assert process.stdout is not None
                text = process.stdout.read()
        except OSError:
            return None
        if process.returncode != 0:
            return None
        digest.update(normalised(text, self._rewrites))
        return digest.hexdigest()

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
        with self._lock:
            kept = {key: day for key, day in self._passed.items() if self._today - day <= KEEP_DAYS}
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            temporary = self.path.with_suffix(".tmp")
            temporary.write_text(json.dumps({"format": FORMAT, "passed": kept}), encoding="utf-8")
            temporary.replace(self.path)
        except OSError as err:
            log.warning(f"clang-tidy: cannot write the verdict cache {self.path}: {err}")


# How many pipelines of the branch `fetch_shared` looks through for the last job of the same name.
SHARED_PIPELINES: int = 30


def _get(url: str, timeout: float = 30.0) -> bytes:
    """
    Read a GitLab API URL with the job token when there is one.

    :param url: The URL.
    :param timeout: Seconds before giving up.
    :return: The body.
    """
    request = urllib.request.Request(url)
    if token := os.environ.get("CI_JOB_TOKEN"):
        request.add_header("JOB-TOKEN", token)
    with urllib.request.urlopen(request, timeout=timeout) as response:
        return response.read()


def fetch_shared(job_name: str, ref: str, artifact: str, destination: Path) -> bool:
    """
    Download a cache file from the artifacts of the last job of that name on a branch, whichever runner ran it.

    The GitLab cache of a job stays on its runner: a nightly job landing on another runner would start empty. The
    pipelines of the branch, child pipelines included, are looked through from the newest; a job that failed still
    counts, its cache holding the units that passed.

    :param job_name: The job name, such as `static-analyzer`.
    :param ref: The branch, such as `main`.
    :param artifact: The file's path inside the artifacts.
    :param destination: Where to write it.
    :return: True when a file was written; False outside GitLab CI or when no job of that name kept one.
    """
    api, project = os.environ.get("CI_API_V4_URL"), os.environ.get("CI_PROJECT_ID")
    if not api or not project:
        return False
    base = f"{api}/projects/{project}"
    own = os.environ.get("CI_PIPELINE_ID", "")
    try:
        pipelines: list[dict] = []
        for source in ("", "&source=parent_pipeline"):
            query = f"ref={urllib.parse.quote(ref)}&per_page={SHARED_PIPELINES}{source}"
            pipelines += json.loads(_get(f"{base}/pipelines?{query}"))
        for pipeline in sorted(pipelines, key=lambda p: int(p["id"]), reverse=True)[:SHARED_PIPELINES]:
            if str(pipeline["id"]) == own:
                continue
            jobs = json.loads(_get(f"{base}/pipelines/{pipeline['id']}/jobs?per_page=100"))
            for job in jobs:
                if job.get("name") != job_name or job.get("status") not in ("success", "failed"):
                    continue
                if not any(item.get("file_type") == "archive" for item in job.get("artifacts", [])):
                    continue
                try:
                    body = _get(f"{base}/jobs/{job['id']}/artifacts/{urllib.parse.quote(artifact)}")
                except OSError:
                    continue
                destination.parent.mkdir(parents=True, exist_ok=True)
                destination.write_bytes(body)
                log.info(f"clang-tidy: verdict cache taken from job {job['id']} (pipeline {pipeline['id']}).")
                return True
    except (OSError, ValueError, KeyError, TypeError) as err:
        log.warning(f"clang-tidy: no shared verdict cache ({err}).")
        return False
    log.info(f"clang-tidy: no {job_name} job of {ref} kept a verdict cache.")
    return False
