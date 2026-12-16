"""
GitLab CI integration: the pipeline context of a job and the few API reads the actions need.

Nothing here is required outside GitLab: every function answers "unknown" (None, False) when the job variables are
absent, and the caller decides what that means.
"""

from __future__ import annotations

import json
import os
import sys
import tempfile
import time
import zipfile
from collections.abc import Iterator
from contextlib import contextmanager
from datetime import UTC, datetime
from pathlib import Path
from urllib.error import URLError
from urllib.parse import quote
from urllib.request import Request, urlopen

from ci import log
from ci.utils.secrets import get_secret

TOKEN_VARIABLE = "OWL_GITLAB_API_TOKEN"
"""CI/CD variable holding a project access token with `read_api`: `CI_JOB_TOKEN` cannot list the project's jobs."""

_PAGES = 5
"""Pages of 100 successful jobs searched for a reference: older than that, the reference is stale anyway."""


def in_gitlab_ci() -> bool:
    """
    :return: True inside a GitLab CI job.
    """
    return "GITLAB_CI" in os.environ


def on_default_branch() -> bool:
    """
    :return: True when the job builds a commit of the default branch (a push, a schedule or a run by hand on it).
    """
    branch = os.environ.get("CI_COMMIT_BRANCH", "")
    return branch != "" and branch == os.environ.get("CI_DEFAULT_BRANCH", "main")


def package_requested() -> bool:
    """
    :return: True when the job asks for its archives whatever the branch (`OWL_CI_PACKAGE=true`): the package jobs set
        it, so a merge request that plays one gets the archives the smoke tests read.
    """
    return os.environ.get("OWL_CI_PACKAGE", "").lower() == "true"


def writes_archives() -> bool:
    """
    :return: True when the job writes the archives of its preset: on the default branch, or when it asks for them.
    """
    return on_default_branch() or package_requested()


@contextmanager
def section(name: str, header: str, collapsed: bool = False) -> Iterator[None]:
    """
    A collapsible section of the job log, timed by GitLab; nothing outside GitLab CI.

    The markers go to stderr, where the logger writes, so that they stay in order with the lines around them.

    :param name: Section id: letters, digits, `_`, `.` and `-` only.
    :param header: Title shown on the folded line.
    :param collapsed: Fold the section from the start.
    """
    if not in_gitlab_ci():
        yield
        return
    option = "[collapsed=true]" if collapsed else ""
    sys.stderr.flush()
    sys.stderr.write(f"\x1b[0Ksection_start:{int(time.time())}:{name}{option}\r\x1b[0K{header}\n")
    sys.stderr.flush()
    try:
        yield
    finally:
        sys.stdout.flush()
        sys.stderr.write(f"\x1b[0Ksection_end:{int(time.time())}:{name}\r\x1b[0K\n")
        sys.stderr.flush()


def _api_get(path: str) -> object | None:
    """
    Read one GitLab API endpoint of this project.

    :param path: The path after `/projects/:id/`, query string included.
    :return: The decoded JSON, or None when the context, the token or the server is missing.
    """
    api = os.environ.get("CI_API_V4_URL", "")
    project = os.environ.get("CI_PROJECT_ID", "")
    token = get_secret(TOKEN_VARIABLE)
    if not api or not project or not token:
        return None
    request = Request(f"{api}/projects/{quote(project, safe='')}/{path}", headers={"PRIVATE-TOKEN": token})
    try:
        with urlopen(request, timeout=30) as response:
            return json.loads(response.read().decode("utf-8"))
    except (URLError, TimeoutError, ValueError) as error:
        log.warning(f"GitLab API: GET {path.split('?')[0]} failed ({error}).")
        return None


def _api_download(path: str, destination: Path) -> bool:
    """
    Download one binary GitLab API endpoint of this project.

    :param path: The path after `/projects/:id/`.
    :param destination: The file written.
    :return: True when the file is written; False when the context, the token or the server is missing.
    """
    api = os.environ.get("CI_API_V4_URL", "")
    project = os.environ.get("CI_PROJECT_ID", "")
    token = get_secret(TOKEN_VARIABLE)
    if not api or not project or not token:
        return False
    request = Request(f"{api}/projects/{quote(project, safe='')}/{path}", headers={"PRIVATE-TOKEN": token})
    try:
        with urlopen(request, timeout=300) as response, destination.open("wb") as out:
            while chunk := response.read(1 << 20):
                out.write(chunk)
    except (URLError, TimeoutError, OSError) as error:
        log.warning(f"GitLab API: GET {path.split('?')[0]} failed ({error}).")
        return False
    return True


def reference_coverage(job_name: str | None = None) -> float | None:
    """
    The line coverage of the last successful job of the same name on the default branch, the reference a coverage
    drop is measured against.

    :param job_name: The job to look for; default the running job (`CI_JOB_NAME`).
    :return: Its coverage in percent, or None when there is none or the API cannot be read.
    """
    name = job_name or os.environ.get("CI_JOB_NAME", "")
    branch = os.environ.get("CI_DEFAULT_BRANCH", "main")
    if not name:
        return None
    for page in range(1, _PAGES + 1):
        jobs = _api_get(f"jobs?scope[]=success&per_page=100&page={page}")
        if not isinstance(jobs, list):
            return None
        for job in jobs:
            if job.get("name") == name and job.get("ref") == branch and job.get("coverage") is not None:
                return float(job["coverage"])
        if len(jobs) < 100:
            break
    return None


_DIFF_PAGES = 30
"""Pages of 100 changed files read from a merge request: past that, the caller takes it as unknown."""


def merge_request_changes() -> list[str] | None:
    """
    The files the merge request of this pipeline changes, from its diff in GitLab: independent of the clone depth.

    :return: Their paths, old and new names of a rename both, or None outside a merge request pipeline or when the
        API cannot be read in full.
    """
    iid = os.environ.get("CI_MERGE_REQUEST_IID", "")
    if not iid:
        return None
    paths: list[str] = []
    for page in range(1, _DIFF_PAGES + 1):
        diffs = _api_get(f"merge_requests/{quote(iid, safe='')}/diffs?per_page=100&page={page}")
        if not isinstance(diffs, list):
            return None
        for diff in diffs:
            paths += {str(diff.get("old_path", "")), str(diff.get("new_path", ""))} - {""}
        if len(diffs) < 100:
            return sorted(paths)
    return None


def last_scheduled_sha() -> str | None:
    """
    The commit the last successful scheduled pipeline of the default branch built.

    :return: Its SHA, or None when there is none or the API cannot be read.
    """
    branch = quote(os.environ.get("CI_DEFAULT_BRANCH", "main"), safe="")
    pipelines = _api_get(f"pipelines?ref={branch}&source=schedule&status=success&per_page=1")
    if not isinstance(pipelines, list) or not pipelines:
        return None
    return str(pipelines[0].get("sha", "")) or None


_REUSE_SOURCES = {"merge_request_event", "push"}
"""Pipelines whose build jobs may stand on an earlier success: the ones a push starts, never a run asked for."""

_REUSE_CANDIDATES = 5
"""Earlier commits compared with this one, the most recent first: each comparison is one API call."""


def reuse_allowed() -> bool:
    """
    Whether this job may stand on an earlier success instead of building: in a pipeline a push started, unless the job
    was started by hand or `OWL_CI_REUSE` is `false`.

    :return: True when an earlier success may be reused.
    """
    return (
        in_gitlab_ci()
        and os.environ.get("CI_PIPELINE_SOURCE", "") in _REUSE_SOURCES
        and os.environ.get("CI_JOB_MANUAL", "") != "true"
        and os.environ.get("OWL_CI_REUSE", "true") != "false"
    )


def same_tree_success(job_name: str | None = None, same_commit: bool = False) -> dict | None:
    """
    An earlier successful job of the same name whose commit has exactly the tree of this one: its verdict is this
    job's verdict.

    :param job_name: The job to look for; default the running job (`CI_JOB_NAME`).
    :param same_commit: Only the very commit of this job, for a verdict that also depends on the history (the
        clang-tidy of a merge request reads the diff from its merge base).
    :return: The job (`id`, `coverage`, `commit.id`), or None when there is none or the API cannot be read.
    """
    name = job_name or os.environ.get("CI_JOB_NAME", "")
    sha = os.environ.get("CI_COMMIT_SHA", "")
    if not name or not sha:
        return None
    candidates: dict[str, dict] = {}
    for page in range(1, _PAGES + 1):
        jobs = _api_get(f"jobs?scope[]=success&per_page=100&page={page}")
        if not isinstance(jobs, list):
            return None
        for job in jobs:
            commit = (job.get("commit") or {}).get("id", "")
            if job.get("name") == name and commit and commit not in candidates:
                candidates[commit] = job
        if len(candidates) >= _REUSE_CANDIDATES or len(jobs) < 100:
            break
    if same_commit:
        return candidates.get(sha)
    for commit, job in list(candidates.items())[:_REUSE_CANDIDATES]:
        # Straight: the two trees against each other, whatever their history. No diff, same tree; a compare that
        # timed out lists no diff either, and proves nothing.
        compare = _api_get(f"repository/compare?from={commit}&to={sha}&straight=true")
        if (
            isinstance(compare, dict)
            and compare.get("diffs") == []
            and not compare.get("compare_timeout", False)
            and not compare.get("overflow", False)
        ):
            return job
    return None


def restore_requested() -> bool:
    """
    :return: True when the job should restore the archives of an earlier job instead of building them
        (`OWL_CI_RESTORE=true`): the jobs of a chain a merge request starts, which only build what has not run yet.
    """
    return os.environ.get("OWL_CI_RESTORE", "").lower() == "true"


def _unpack_artifacts(archive: Path, destination: Path) -> int:
    """
    Unpack an artifacts archive under a folder, refusing any path that leaves it.

    :param archive: The `artifacts.zip` GitLab gave.
    :param destination: The workspace.
    :return: The number of files written.
    """
    root = destination.resolve()
    count = 0
    with zipfile.ZipFile(archive) as content:
        for member in content.infolist():
            target = (root / member.filename).resolve()
            if root != target and root not in target.parents:
                raise ValueError(f"artifact path '{member.filename}' leaves the workspace")
            count += 0 if member.is_dir() else 1
        content.extractall(root)
    return count


def restore_artifacts(job_name: str | None = None) -> bool:
    """
    Put the artifacts of an earlier successful job of the same name, on this very commit, in the workspace: the work of
    a job that already ran, played by hand in the merge request or by an earlier chain, is not done twice.

    :param job_name: The job to look for; default the running job (`CI_JOB_NAME`).
    :return: True when the artifacts were restored; False when there is no such job, its artifacts are gone or the
        API cannot be read (the caller then builds).
    """
    job = same_tree_success(job_name, same_commit=True)
    if job is None or not job.get("artifacts_file"):
        return False
    expires = job.get("artifacts_expire_at")
    if expires and datetime.fromisoformat(str(expires).replace("Z", "+00:00")) <= datetime.now(UTC):
        return False
    workspace = Path(os.environ.get("CI_PROJECT_DIR") or Path.cwd())
    with tempfile.TemporaryDirectory() as folder:
        archive = Path(folder) / "artifacts.zip"
        if not _api_download(f"jobs/{job['id']}/artifacts", archive):
            return False
        try:
            count = _unpack_artifacts(archive, workspace)
        except (zipfile.BadZipFile, ValueError, OSError) as error:
            log.warning(f"Restore: the artifacts of job #{job['id']} cannot be unpacked ({error}).")
            return False
    log.info(f"Restore: {count} file(s) of job #{job['id']} ({job.get('name')}) on this commit, nothing rebuilt.")
    return True


_REFERENCE_CANDIDATES = 3
"""Successful jobs of the default branch tried for a reference file, the most recent first."""


def download_reference_artifact(job_name: str, artifact_path: str, destination: Path) -> int | None:
    """
    Download one artifact file of the last successful job of a name on the default branch, the reference a report of
    this job compares with.

    :param job_name: The job whose artifacts hold the file.
    :param artifact_path: The path of the file inside the artifacts.
    :param destination: The file written.
    :return: The id of the job the file comes from, or None when no recent job of the default branch keeps it (expired
        artifacts, a job that built nothing) or the API cannot be read.
    """
    branch = os.environ.get("CI_DEFAULT_BRANCH", "main")
    tried = 0
    for page in range(1, _PAGES + 1):
        jobs = _api_get(f"jobs?scope[]=success&per_page=100&page={page}")
        if not isinstance(jobs, list):
            return None
        for job in jobs:
            if job.get("name") != job_name or job.get("ref") != branch or not job.get("artifacts_file"):
                continue
            if _api_download(f"jobs/{job['id']}/artifacts/{quote(artifact_path)}", destination):
                return int(job["id"])
            tried += 1
            if tried >= _REFERENCE_CANDIDATES:
                return None
        if len(jobs) < 100:
            break
    return None
