"""The public copy of the build image keeps the digest the repository pins."""

from __future__ import annotations

from pathlib import Path

import pytest

from ci.actions import publish_image
from ci.actions.publish_image import PublishImage, development_image

DIGEST = "sha256:" + "ab" * 32


def test_the_development_image_is_read_from_docker_run(tmp_path: Path) -> None:
    script = tmp_path / "docker_run.sh"
    script.write_text(f'x=1\ndefault_image="registry.example/builder/devel-ubuntu@{DIGEST}"\n', encoding="utf-8")
    assert development_image(script) == ("registry.example/builder/devel-ubuntu", DIGEST)
    script.write_text('default_image="registry.example/builder/devel-ubuntu:latest"\n', encoding="utf-8")
    assert development_image(script) is None


def test_the_repository_pins_a_development_image() -> None:
    pinned = development_image()
    assert pinned is not None
    assert pinned[1].startswith("sha256:")


@pytest.mark.parametrize("target", [None, "ghcr.io/o/img:tag", f"ghcr.io/o/img@{DIGEST}"])
def test_a_malformed_target_is_refused(target: str | None) -> None:
    args = [f"--target={target}"] if target else []
    assert PublishImage().run(None, args) == 1  # type: ignore[arg-type]


def recorder(calls: list[list[str]]):
    def record(command: list[str], *_: object) -> int:
        calls.append(command)
        return 0

    return record


def test_a_dry_run_publishes_nothing(monkeypatch: pytest.MonkeyPatch) -> None:
    calls: list[list[str]] = []
    monkeypatch.setattr(publish_image, "run_command", recorder(calls))
    assert PublishImage().run(None, ["--target=ghcr.io/o/img", "--dry-run=true"]) == 0  # type: ignore[arg-type]
    assert calls == []


def test_the_publication_checks_the_digest(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv(publish_image.REGISTRY_LOGIN_ENV, "user")
    monkeypatch.setenv(publish_image.REGISTRY_PASSWORD_ENV, "secret-value")
    calls: list[list[str]] = []

    class Done:
        returncode = 0

    monkeypatch.setattr(publish_image.subprocess, "run", lambda *a, **k: Done())
    monkeypatch.setattr(publish_image, "run_command", recorder(calls))
    args = ["--target=ghcr.io/o/img", f"--source=registry.example/b/devel@{DIGEST}", "--tag=1.0.0"]
    monkeypatch.setattr(publish_image, "digest_of", lambda reference: DIGEST)
    assert PublishImage().run(None, args) == 0  # type: ignore[arg-type]
    assert calls[0][-3:] == ["--tag", "ghcr.io/o/img:1.0.0", f"registry.example/b/devel@{DIGEST}"]
    monkeypatch.setattr(publish_image, "digest_of", lambda reference: "sha256:" + "cd" * 32)
    assert PublishImage().run(None, args) == 1  # type: ignore[arg-type]


def test_a_password_on_the_command_line_is_refused() -> None:
    assert PublishImage().run(None, ["--target=ghcr.io/o/img", "--password=x"]) == 1  # type: ignore[arg-type]
