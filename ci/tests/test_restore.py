"""Restoring the archives of an earlier job on this commit, so that a chain builds only what has not run yet."""

from __future__ import annotations

import zipfile
from datetime import UTC, datetime, timedelta
from pathlib import Path

import pytest

from ci.utils import gitlab

SOON = (datetime.now(UTC) + timedelta(days=3)).isoformat()
PAST = (datetime.now(UTC) - timedelta(days=1)).isoformat()


def make_job(**fields: object) -> dict:
    return {"id": 42, "name": "package-linux-x64", "artifacts_file": {"filename": "artifacts.zip"}, **fields}


def write_zip(path: Path, files: dict[str, bytes]) -> None:
    with zipfile.ZipFile(path, "w") as archive:
        for name, content in files.items():
            archive.writestr(name, content)


@pytest.fixture
def workspace(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    folder = tmp_path / "workspace"
    folder.mkdir()
    monkeypatch.setenv("CI_PROJECT_DIR", str(folder))
    return folder


def serve(monkeypatch: pytest.MonkeyPatch, job: dict | None, files: dict[str, bytes] | None, ok: bool = True) -> list:
    asked: list = []

    def find(name: str | None = None, same_commit: bool = False) -> dict | None:
        asked.append((name, same_commit))
        return job

    def download(path: str, destination: Path) -> bool:
        asked.append(path)
        if ok:
            write_zip(destination, files or {})
        return ok

    monkeypatch.setattr(gitlab, "same_tree_success", find)
    monkeypatch.setattr(gitlab, "_api_download", download)
    return asked


def test_the_artifacts_of_the_job_of_this_very_commit_are_put_back(
    workspace: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    asked = serve(monkeypatch, make_job(artifacts_expire_at=SOON), {"output/build/x/OwlNest-1.tar.gz": b"nest"})
    assert gitlab.restore_artifacts("package-linux-x64")
    assert (workspace / "output/build/x/OwlNest-1.tar.gz").read_bytes() == b"nest"
    # Only the very commit: the archive names carry its hash.
    assert asked == [("package-linux-x64", True), "jobs/42/artifacts"]


@pytest.mark.parametrize(
    "job",
    [None, make_job(artifacts_file=None), make_job(artifacts_expire_at=PAST)],
    ids=["no earlier job", "no artifacts", "artifacts expired"],
)
def test_nothing_is_restored_without_usable_artifacts(
    workspace: Path, monkeypatch: pytest.MonkeyPatch, job: dict | None
) -> None:
    asked = serve(monkeypatch, job, {"a": b"x"})
    assert not gitlab.restore_artifacts("package-linux-x64")
    assert "jobs/42/artifacts" not in asked
    assert list(workspace.iterdir()) == []


def test_a_failed_download_leaves_the_build_to_the_caller(workspace: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    serve(monkeypatch, make_job(), None, ok=False)
    assert not gitlab.restore_artifacts("package-linux-x64")


def test_an_archive_leaving_the_workspace_is_refused(
    workspace: Path, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    serve(monkeypatch, make_job(), {"good.txt": b"x", "../escaped.txt": b"evil"})
    assert not gitlab.restore_artifacts("package-linux-x64")
    assert not (tmp_path / "escaped.txt").exists()
    assert list(workspace.iterdir()) == []


def test_a_chain_job_asks_for_the_restoration_only_when_told_to(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.delenv("OWL_CI_RESTORE", raising=False)
    assert not gitlab.restore_requested()
    monkeypatch.setenv("OWL_CI_RESTORE", "true")
    assert gitlab.restore_requested()
