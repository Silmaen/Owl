"""
Utility functions for publishing packages and documentation to a remote server.

The upload client lives here, in the repository: reviewed code, run in process, never
downloaded from the target server, and the password comes from the environment
(``OWL_DEPLOY_PASSWORD``), never from a command line.
"""

import os
import tarfile
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from ci import log, root
from ci.utils.secrets import redact

DEPLOY_PASSWORD_ENV = "OWL_DEPLOY_PASSWORD"
"""Environment variable holding the publication server password."""

LARGE_FILE_THRESHOLD = 100 * 1024 * 1024
"""Size above which a file goes to ``/upload`` (nginx upload module) instead of ``/api``."""

UPLOAD_TIMEOUT = (30, 3600)
"""Connect and read timeouts (seconds) of an upload request."""

FROZEN_RELEASE_MARK = "is a release (stable)"
"""Part of the server's refusal of a push to a stable branch, which accepts only the commits it already holds."""

_frozen_branches: set[str] = set()
"""Branches the server refused as releases in this process: their next pushes are skipped without an upload."""

FROZEN_RELEASE_FILE = root / "output" / "frozen_release"
"""The versions the server refused as releases, one per line, kept as an artifact of the package jobs: the jobs after
them read the runners from those artifacts instead of the server, and skip their pushes without an upload."""


def is_frozen_release(branch: str) -> bool:
    """
    Tell whether the server already refused a version as a release, in this job or in a job it has the artifacts of.

    :param branch: The version.
    :return: True when its pushes are to be skipped.
    """
    if branch in _frozen_branches:
        return True
    try:
        return branch in FROZEN_RELEASE_FILE.read_text(encoding="utf-8").split()
    except OSError:
        return False


def mark_frozen_release(branch: str) -> None:
    """
    Remember a version the server refused as a release, for this job and the jobs after it.

    :param branch: The version.
    """
    if is_frozen_release(branch):
        return
    _frozen_branches.add(branch)
    FROZEN_RELEASE_FILE.parent.mkdir(parents=True, exist_ok=True)
    with FROZEN_RELEASE_FILE.open("a", encoding="utf-8") as marker:
        marker.write(f"{branch}\n")


def is_frozen_release_refusal(status_code: int, body: str) -> bool:
    """
    Tell the refusal of a push to a released version from any other refusal.

    :param status_code: The HTTP status of the answer.
    :param body: The text of the answer.
    :return: True for the ``406`` a stable branch answers to a commit it does not hold.
    """
    return status_code == 406 and FROZEN_RELEASE_MARK in body


@dataclass
class Revision:
    """One package or documentation revision to push to the delivery server."""

    rev_type: str
    """``e`` engine package, ``a`` application package, ``d`` documentation."""
    branch: str
    """Version the revision belongs to."""
    file: Path
    """Archive to upload (a documentation directory is compacted first)."""
    hash: str = ""
    """Short git hash (packages only)."""
    name: str = ""
    """Human-readable package name (packages only)."""
    flavor_name: str = ""
    """Platform flavour, e.g. ``linux glibc_2.39 x64`` (packages only)."""
    date: str = ""
    """ISO build date (packages only)."""
    sha256: str = ""
    """SHA-256 of the archive (packages only), for the server to publish beside it."""


def normalize_server_url(url: str) -> str | None:
    """
    Normalise the delivery server URL and enforce HTTPS.

    :param url: The URL as given (``host``, ``host/path`` or ``https://host``).
    :return: The ``https://`` URL without trailing slash, or ``None`` for any other scheme.
    """
    url = url.strip().rstrip("/")
    if "://" not in url:
        return f"https://{url}"
    if url.startswith("https://"):
        return url
    return None


def compact_directory(directory: Path, branch: str) -> Path:
    """
    Pack a documentation directory into ``Archive_<branch>.tgz`` next to it.

    :param directory: The directory to pack (its content goes at the archive root).
    :param branch: The version, used in the archive name.
    :return: Path of the archive.
    """
    output = directory.parent / f"Archive_{branch}.tgz"
    with tarfile.open(output, "w:gz") as tar:
        for item in sorted(directory.iterdir()):
            tar.add(item, arcname=item.relative_to(directory))
    return output


def push_revision(server_url: str, login: str, password: str, revision: Revision) -> int:
    """
    Upload a revision to the delivery server (multipart POST, HTTP basic auth).

    :param server_url: The server base URL; must be HTTPS (see :func:`normalize_server_url`).
    :param login: The account login.
    :param password: The account password (never logged).
    :param revision: What to upload; a documentation directory is compacted first.
    :return: 0 on success, or when the branch is a release that does not take this commit (skipped); 1 on failure.
    """
    import requests
    from requests.auth import HTTPBasicAuth
    from requests_toolbelt import MultipartEncoder

    destination = normalize_server_url(server_url)
    if destination is None:
        log.error("Publish: the server URL must use https.")
        return 1
    upload = revision.file
    if revision.rev_type == "d":
        if not upload.is_dir() or not (upload / "index.html").exists():
            log.error(f"Publish: documentation must be a directory holding index.html: {upload}.")
            return 1
        upload = compact_directory(upload, revision.branch)
    if not upload.is_file():
        log.error(f"Publish: nothing to upload at {upload}.")
        return 1
    if is_frozen_release(revision.branch):
        log.warning(f"Publish: {upload.name} skipped, {revision.branch} is a release.")
        return 0
    endpoint = "api" if upload.stat().st_size < LARGE_FILE_THRESHOLD else "upload"
    try:
        with open(upload, "rb") as stream:
            text_fields = {
                "action": "push_doc" if revision.rev_type == "d" else "push",
                "hash": revision.hash,
                "branch": revision.branch,
                "name": revision.name,
                "flavor_name": revision.flavor_name,
                "date": revision.date,
                "rev_type": revision.rev_type,
                "sha256": revision.sha256,
            }
            # The server refuses an empty path field (a documentation has no hash): send only the filled ones.
            fields: dict[str, Any] = {key: value for key, value in text_fields.items() if value}
            fields["package"] = (upload.name, stream, "application/octet-stream")
            encoder = MultipartEncoder(fields=fields)
            # The nginx upload module behind `/upload` drops the text fields of the form: they also go in the query
            # string, which it forwards to the server.
            response = requests.post(
                f"{destination}/{endpoint}",
                auth=HTTPBasicAuth(login, password),
                data=encoder,
                headers={"Content-Type": encoder.content_type},
                params={key: value for key, value in fields.items() if key != "package"}
                if endpoint == "upload"
                else None,
                timeout=UPLOAD_TIMEOUT,
            )
    except Exception as err:
        log.error(redact(f"Publish: upload to {destination} failed: {type(err).__name__}: {err}"))
        return 1
    body = redact(response.content.decode("utf-8", errors="replace")[:2000])
    if response.status_code == 201:
        log.warning(f"Publish: server answered {response.status_code} {response.reason}: {body}")
        return 0
    if is_frozen_release_refusal(response.status_code, body):
        # Between a release and the version bump the nightly of `main` builds the released version again.
        mark_frozen_release(revision.branch)
        log.warning(f"Publish: {upload.name} skipped, the server keeps {revision.branch} as released: {body}")
        return 0
    if response.status_code != 200:
        log.error(f"Publish: server answered {response.status_code} {response.reason}: {body}")
        return 1
    log.info(f"Publish: {upload.name} uploaded to {destination}/{endpoint}.")
    return 0


def get_project_version() -> str:
    """
    Read the project version from CMakeLists.txt.
    :return: The version string, or "Bad Version" if not found.
    """
    cmake_file = root / "CMakeLists.txt"
    if not cmake_file.exists():
        return "Bad Version"
    with open(cmake_file) as f:
        for line in f:
            if not line.strip().startswith("project"):
                continue
            return line.split("VERSION")[-1].strip().split()[0].strip()
    return "Bad Version"


def _hash_from_ci_env() -> str | None:
    """Return the SHA exposed by GitLab CI as CI_COMMIT_SHA, if present and plausible."""
    sha = os.environ.get("CI_COMMIT_SHA", "").strip()
    if len(sha) >= 7 and all(c in "0123456789abcdef" for c in sha.lower()):
        return sha
    return None


def _hash_from_git_refs(repo: Path) -> str | None:
    """
    Resolve HEAD by reading ``.git/HEAD`` and the matching ref file or ``packed-refs``.

    Pure text-file walk, no access to the object store — survives a stale
    ``.git/objects/info/alternates`` (typical when a workspace is reused
    across Windows and Linux runners).
    """
    git_dir = repo / ".git"
    if not git_dir.exists():
        return None
    head = git_dir / "HEAD"
    if not head.exists():
        return None
    try:
        content = head.read_text(encoding="utf-8").strip()
    except OSError:
        return None
    # Detached HEAD: file holds the SHA directly.
    if not content.startswith("ref:"):
        return content if len(content) >= 7 else None
    ref = content.split(":", 1)[1].strip()
    # Loose ref.
    loose = git_dir / ref
    if loose.exists():
        try:
            sha = loose.read_text(encoding="utf-8").strip()
            if len(sha) >= 7:
                return sha
        except OSError:
            pass
    # Packed ref.
    packed = git_dir / "packed-refs"
    if packed.exists():
        try:
            for line in packed.read_text(encoding="utf-8").splitlines():
                if line.startswith("#") or line.startswith("^"):
                    continue
                parts = line.strip().split(" ", 1)
                if len(parts) == 2 and parts[1] == ref and len(parts[0]) >= 7:
                    return parts[0]
        except OSError:
            pass
    return None


def get_git_hash() -> str:
    """
    Retrieve the short git hash (7 chars) for the current HEAD.

    Tries, in order:
    1. ``git log -1 --format=%h`` (the normal path);
    2. GitLab's ``CI_COMMIT_SHA`` env var (set in every job);
    3. Direct read of ``.git/HEAD`` and the matching ref file
       (resilient to a broken ``.git/objects/info/alternates``,
       e.g. a Windows path on a Linux runner).

    :return: The short git hash, or "0000000" on failure.
    """
    from subprocess import run

    try:
        ret = run(["git", "log", "-1", "--format=%h"], capture_output=True, text=True)
        if ret.returncode == 0:
            sha = ret.stdout.strip()[:7]
            if sha:
                return sha
        log.warning(f"git log returned {ret.returncode}, falling back to CI_COMMIT_SHA / .git/HEAD")
    except Exception as err:
        log.warning(f"git log raised {err}, falling back to CI_COMMIT_SHA / .git/HEAD")

    env_sha = _hash_from_ci_env()
    if env_sha:
        return env_sha[:7]

    ref_sha = _hash_from_git_refs(root)
    if ref_sha:
        return ref_sha[:7]

    log.error("Could not retrieve git hash via git, CI_COMMIT_SHA, or .git/HEAD.")
    return "0000000"
