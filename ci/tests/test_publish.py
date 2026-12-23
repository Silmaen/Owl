"""
Tests of the in-repository publication client and of the publish actions' secret handling.

Every HTTP call is mocked: nothing leaves the machine.
"""

from __future__ import annotations

import tarfile
from pathlib import Path
from types import SimpleNamespace
from typing import Any

import pytest
import requests

from ci.actions.publish_doc import PublishDoc
from ci.actions.publish_package import PublishPackage, archive_flavor, find_archives
from ci.tests.conftest import FAKE_PASSWORD
from ci.utils import publish, secrets
from ci.utils.publish import Revision, normalize_server_url, push_revision


class _FakePost:
    """Records the calls made to `requests.post` and answers with a canned response."""

    def __init__(self, status: int = 200, body: bytes = b"ok") -> None:
        self.status = status
        self.body = body
        self.calls: list[dict[str, Any]] = []

    def __call__(self, url: str, **kwargs: Any) -> SimpleNamespace:
        encoder = kwargs["data"]
        self.calls.append(
            {"url": url, "auth": kwargs["auth"], "fields": dict(encoder.fields), "params": kwargs.get("params")}
        )
        encoder.to_string()  # drain the multipart stream while the file is still open
        return SimpleNamespace(status_code=self.status, reason="R", content=self.body)


@pytest.fixture(autouse=True)
def no_frozen_release(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> Path:
    """Start every test with no release known as frozen, its marker file in the test folder."""
    marker = tmp_path / "output" / "frozen_release"
    monkeypatch.setattr(publish, "_frozen_branches", set())
    monkeypatch.setattr(publish, "FROZEN_RELEASE_FILE", marker)
    return marker


@pytest.fixture
def fake_post(monkeypatch: pytest.MonkeyPatch) -> _FakePost:
    """Replace `requests.post` by a recorder."""
    fake = _FakePost()
    monkeypatch.setattr(requests, "post", fake)
    return fake


@pytest.mark.parametrize(
    "url, expected",
    [
        ("delivery.example.org", "https://delivery.example.org"),
        ("https://delivery.example.org/", "https://delivery.example.org"),
        ("http://delivery.example.org", None),
        ("ftp://delivery.example.org", None),
    ],
)
def test_normalize_server_url_enforces_https(url: str, expected: str | None) -> None:
    assert normalize_server_url(url) == expected


def test_push_package(tmp_path: Path, fake_post: _FakePost, masked_caplog: pytest.LogCaptureFixture) -> None:
    secrets.register_secret(FAKE_PASSWORD)
    package = tmp_path / "OwlEngine-0.3.0-abcdef0-linux-x64.tar.gz"
    package.write_bytes(b"payload")
    rev = Revision(
        rev_type="e",
        branch="0.3.0",
        file=package,
        hash="abcdef0",
        name="Owl Engine",
        flavor_name="linux x64",
        date="2026-10-05",
    )
    assert push_revision("delivery.example.org", "bob", FAKE_PASSWORD, rev) == 0
    (call,) = fake_post.calls
    assert call["url"] == "https://delivery.example.org/api"
    assert (call["auth"].username, call["auth"].password) == ("bob", FAKE_PASSWORD)
    assert call["fields"]["action"] == "push"
    assert call["fields"]["hash"] == "abcdef0"
    assert "sha256" not in call["fields"]
    assert FAKE_PASSWORD not in masked_caplog.text


def test_push_package_sends_its_sha256(tmp_path: Path, fake_post: _FakePost) -> None:
    package = tmp_path / "OwlNest-0.3.0-abcdef0-linux-x64.tar.gz"
    package.write_bytes(b"payload")
    digest = "c" * 64
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("a", "0.3.0", package, sha256=digest)) == 0
    assert fake_post.calls[0]["fields"]["sha256"] == digest


def test_push_large_file_goes_to_upload(tmp_path: Path, fake_post: _FakePost, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(publish, "LARGE_FILE_THRESHOLD", 4)
    package = tmp_path / "big.zip"
    package.write_bytes(b"0123456789")
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("a", "0.3.0", package)) == 0
    assert fake_post.calls[0]["url"] == "https://h/upload"
    # The upload module drops the text fields of the form: they go in the query string too.
    assert fake_post.calls[0]["params"] == {"action": "push", "branch": "0.3.0", "rev_type": "a"}


def test_push_documentation_is_compacted(tmp_path: Path, fake_post: _FakePost) -> None:
    html = tmp_path / "html"
    html.mkdir()
    (html / "index.html").write_text("<html/>")
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("d", "0.3.0", html)) == 0
    assert fake_post.calls[0]["fields"]["action"] == "push_doc"
    # The server refuses an empty hash: a documentation sends no empty field.
    assert "hash" not in fake_post.calls[0]["fields"]
    assert all(value for value in fake_post.calls[0]["fields"].values())
    with tarfile.open(tmp_path / "Archive_0.3.0.tgz") as tar:
        assert tar.getnames() == ["index.html"]


def test_push_refuses_plain_http(tmp_path: Path, fake_post: _FakePost) -> None:
    package = tmp_path / "p.zip"
    package.write_bytes(b"x")
    assert push_revision("http://h", "bob", FAKE_PASSWORD, Revision("a", "0.3.0", package)) == 1
    assert fake_post.calls == []


def test_push_error_body_is_masked(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, masked_caplog: pytest.LogCaptureFixture
) -> None:
    secrets.register_secret(FAKE_PASSWORD)
    monkeypatch.setattr(requests, "post", _FakePost(500, f"bad credentials {FAKE_PASSWORD}".encode()))
    package = tmp_path / "p.zip"
    package.write_bytes(b"x")
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("a", "0.3.0", package)) == 1
    assert "500" in masked_caplog.text
    assert FAKE_PASSWORD not in masked_caplog.text


_FROZEN = b"branch 1.0.0 is a release (stable): unset stable in the admin to publish to it"


def test_a_released_version_skips_the_push(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, masked_caplog: pytest.LogCaptureFixture
) -> None:
    refusal = _FakePost(406, _FROZEN)
    monkeypatch.setattr(requests, "post", refusal)
    package = tmp_path / "p.zip"
    package.write_bytes(b"x")
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("a", "1.0.0", package)) == 0
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("e", "1.0.0", package)) == 0
    assert len(refusal.calls) == 1  # the second file of the release is not uploaded
    assert "skipped" in masked_caplog.text


def test_a_released_version_is_known_to_the_next_jobs(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, no_frozen_release: Path
) -> None:
    refusal = _FakePost(406, _FROZEN)
    monkeypatch.setattr(requests, "post", refusal)
    package = tmp_path / "p.zip"
    package.write_bytes(b"x")
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("r", "1.0.0", package)) == 0
    assert no_frozen_release.read_text(encoding="utf-8").split() == ["1.0.0"]
    # A later job has the marker as an artifact, not the memory of this process: it uploads nothing either.
    monkeypatch.setattr(publish, "_frozen_branches", set())
    assert publish.is_frozen_release("1.0.0")
    assert not publish.is_frozen_release("1.1.0")
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("a", "1.0.0", package)) == 0
    assert len(refusal.calls) == 1


def test_any_other_refusal_still_fails(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setattr(requests, "post", _FakePost(406, b"catalog: missing file OwlSample-x"))
    package = tmp_path / "p.zip"
    package.write_bytes(b"x")
    assert push_revision("https://h", "bob", FAKE_PASSWORD, Revision("s", "1.0.0", package)) == 1


def test_publication_never_downloads_code() -> None:
    source = Path(publish.__file__).read_text(encoding="utf-8")
    assert "static/scripts" not in source
    assert "requests.get" not in source and "from requests import get" not in source


@pytest.mark.parametrize("action", [PublishPackage, PublishDoc])
def test_publish_actions_refuse_password_argument(action: type, masked_caplog: pytest.LogCaptureFixture) -> None:
    preset = SimpleNamespace(cmake_preset="package-linux")
    code = action().run(preset, ["--url=https://h", "--login=bob", f"--password={FAKE_PASSWORD}"])
    assert code == 1
    assert "OWL_DEPLOY_PASSWORD" in masked_caplog.text
    assert FAKE_PASSWORD not in masked_caplog.text


@pytest.mark.parametrize("action", [PublishPackage, PublishDoc])
def test_publish_actions_require_password_env(
    action: type, monkeypatch: pytest.MonkeyPatch, masked_caplog: pytest.LogCaptureFixture
) -> None:
    monkeypatch.delenv(publish.DEPLOY_PASSWORD_ENV, raising=False)
    preset = SimpleNamespace(cmake_preset="package-linux")
    assert action().run(preset, ["--url=https://h", "--login=bob"]) == 1
    assert publish.DEPLOY_PASSWORD_ENV in masked_caplog.text


def test_find_archives_keeps_the_archives_of_one_commit(tmp_path: Path) -> None:
    for name in [
        "OwlEngine-0.3.0-abcdef1-linux-glibc_2.43-x64.tar.gz",
        "OwlNest-0.3.0-abcdef1-linux-glibc_2.43-x64.tar.gz",
        "OwlNest-0.3.0-1234567-linux-glibc_2.43-x64.tar.gz",
        "OwlEngine-0.3.0-abcdef1-linux-glibc_2.43-x64.zip",
    ]:
        (tmp_path / name).write_bytes(b"x")
    found = find_archives(tmp_path, "0.3.0", "abcdef1")
    assert [(base, path.name) for base, path in found] == [
        ("OwlEngine", "OwlEngine-0.3.0-abcdef1-linux-glibc_2.43-x64.tar.gz"),
        ("OwlEngine", "OwlEngine-0.3.0-abcdef1-linux-glibc_2.43-x64.zip"),
        ("OwlNest", "OwlNest-0.3.0-abcdef1-linux-glibc_2.43-x64.tar.gz"),
    ]
    assert find_archives(tmp_path, "0.3.0", "fedcba9") == []


def test_the_flavor_comes_from_the_archive_name_not_the_publishing_machine() -> None:
    arm = Path("OwlNest-0.3.0-abcdef1-linux-glibc_2.43-arm64.tar.gz")
    windows = Path("OwlEngine-0.3.0-abcdef1-windows-x64.zip")

    assert archive_flavor(arm, "OwlNest", "0.3.0", "abcdef1") == "linux glibc_2.43 arm64"
    assert archive_flavor(windows, "OwlEngine", "0.3.0", "abcdef1") == "windows x64"


def _publish_runner(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, fake_post: _FakePost, head: Any
) -> tuple[int, list[str]]:
    """Publish one runner and one Engine SDK archive, `requests.head` answering through `head`."""
    from ci.utils.runners import archive_name

    version = publish.get_project_version()
    (tmp_path / archive_name(version, "abcdef1", "web")).write_bytes(b"runner")
    (tmp_path / f"OwlEngine-{version}-abcdef1-web.tar.gz").write_bytes(b"sdk")
    checked: list[str] = []

    def fake_head(url: str, **_kwargs: Any) -> SimpleNamespace:
        checked.append(url)
        return head(url)

    monkeypatch.setattr(requests, "head", fake_head)
    monkeypatch.setenv(publish.DEPLOY_PASSWORD_ENV, FAKE_PASSWORD)
    preset: Any = SimpleNamespace(cmake_preset="web-release")
    args = ["--url=https://h", "--login=bob", f"--folder={tmp_path}", "--hash=abcdef1"]
    return PublishPackage().run(preset, args), checked


def test_a_runner_the_server_already_serves_is_not_pushed_again(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, fake_post: _FakePost, masked_caplog: pytest.LogCaptureFixture
) -> None:
    code, checked = _publish_runner(
        tmp_path, monkeypatch, fake_post, lambda _url: SimpleNamespace(status_code=200, reason="OK")
    )
    assert code == 0
    assert len(checked) == 1 and checked[0].startswith("https://h/runners/")
    # The Owl Nest packages already published check the first runner's SHA-256: only the SDK goes up.
    assert [call["fields"]["rev_type"] for call in fake_post.calls] == ["e"]
    assert "already serves the web runner" in masked_caplog.text


@pytest.mark.parametrize("status", [404, 500])
def test_a_runner_the_server_lacks_or_cannot_tell_is_pushed(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, fake_post: _FakePost, status: int
) -> None:
    code, _ = _publish_runner(
        tmp_path, monkeypatch, fake_post, lambda _url: SimpleNamespace(status_code=status, reason="R")
    )
    assert code == 0
    assert [call["fields"]["rev_type"] for call in fake_post.calls] == ["r", "e"]


def test_a_runner_is_pushed_when_the_check_cannot_reach_the_server(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, fake_post: _FakePost
) -> None:
    def down(_url: str) -> SimpleNamespace:
        raise ConnectionError("down")

    code, _ = _publish_runner(tmp_path, monkeypatch, fake_post, down)
    assert code == 0
    assert [call["fields"]["rev_type"] for call in fake_post.calls] == ["r", "e"]


def test_publish_package_needs_a_packaged_tree(masked_caplog: pytest.LogCaptureFixture) -> None:
    preset: Any = SimpleNamespace(cmake_preset="linux-clang-debug", run_package=False, runner_target=None)
    assert PublishPackage().run(preset, ["--url=https://h", "--login=bob", "--dry-run=true"]) == 1
    assert "not a packaged tree" in masked_caplog.text
