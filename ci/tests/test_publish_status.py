"""The GitLab pipeline state published on the GitHub mirror (`PublishStatus`)."""

import pytest

from ci.actions import publish_status
from ci.actions.publish_status import PublishStatus, status_request
from ci.utils.preset import PresetConfig


def test_the_request_names_the_commit_and_the_pipeline(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    monkeypatch.setenv("CI_PIPELINE_URL", "https://gitlab/p/1")
    monkeypatch.delenv("GITHUB_STATUS_REPOSITORY", raising=False)
    request = status_request("success")
    assert request is not None
    url, body = request
    assert url == "https://api.github.com/repos/Silmaen/Owl/statuses/abc123"
    assert body["state"] == "success"
    assert body["target_url"] == "https://gitlab/p/1"
    assert body["context"] == publish_status.CONTEXT


def test_no_token_publishes_nothing_and_passes(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.delenv("GITHUB_STATUS_TOKEN", raising=False)
    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    assert PublishStatus().run(PresetConfig("linux-clang-release"), ["--state=pending"]) == 0


def test_an_unknown_state_fails() -> None:
    assert PublishStatus().run(PresetConfig("linux-clang-release"), ["--state=green"]) == 1


def test_a_refused_call_is_only_a_warning(monkeypatch: pytest.MonkeyPatch) -> None:
    import requests

    calls: list[dict] = []

    class Response:
        status_code = 403

    def fake_post(url: str, **kwargs: object) -> Response:
        calls.append({"url": url, **kwargs})
        return Response()

    monkeypatch.setenv("GITHUB_STATUS_TOKEN", "secret")
    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    monkeypatch.setattr(requests, "post", fake_post)
    assert PublishStatus().run(PresetConfig("linux-clang-release"), ["--state=failure"]) == 0
    assert calls[0]["json"]["state"] == "failure"
