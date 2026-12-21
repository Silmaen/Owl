"""
Action publishing the Linux build image as a public, digest-pinned image.
"""

from __future__ import annotations

import re
import subprocess
from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.publish import get_project_version
from ci.utils.run import run_command, run_command_capture_output
from ci.utils.secrets import get_secret, reject_secret_args

REGISTRY_PASSWORD_ENV = "OWL_IMAGE_REGISTRY_PASSWORD"
"""Environment variable holding the password or token of the public registry."""

REGISTRY_LOGIN_ENV = "OWL_IMAGE_REGISTRY_LOGIN"
"""Environment variable holding the login of the public registry."""

_DEVELOPMENT_IMAGE = re.compile(
    r'^default_image="(?P<name>[\w./-]+/devel-[\w.-]+)@(?P<digest>sha256:[0-9a-f]{64})"', re.M
)
_DIGEST = re.compile(r"sha256:[0-9a-f]{64}")


def development_image(script: Path | None = None) -> tuple[str, str] | None:
    """
    The development image `docker_run.sh` runs the builds in.

    :param script: The `docker_run.sh` to read, the repository's by default.
    :return: Its repository name and its digest, None when the script pins none.
    """
    text = (script or root / "docker_run.sh").read_text(encoding="utf-8")
    found = _DEVELOPMENT_IMAGE.search(text)
    return (found["name"], found["digest"]) if found else None


def digest_of(reference: str) -> str | None:
    """
    The manifest digest of an image in a registry.

    :param reference: A tag or a digest reference.
    :return: The digest, None when the image cannot be inspected.
    """
    code, output = run_command_capture_output(
        ["docker", "buildx", "imagetools", "inspect", reference, "--format", "{{.Manifest.Digest}}"]
    )
    found = _DIGEST.search(output) if code == 0 else None
    return found[0] if found else None


class PublishImage(BaseAction):
    """
    Copy the development image, as it is, to a public registry: the manifest is not rebuilt, so the public image has the
    digest the repository pins, and anyone can pull exactly what the CI builds with.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Publish the build image.
        :param preset: Unused, kept for the common action signature.
        :param extra_args: Required: --target (public repository, without tag). Optional: --source (image with its
            digest, the one of docker_run.sh by default), --tag (the engine version by default), --dry-run. The login
            and the password come from OWL_IMAGE_REGISTRY_LOGIN and OWL_IMAGE_REGISTRY_PASSWORD, never from the
            command line; the registry host is the one of --target.
        :return: 0 when the public image has the digest of the source; 1 otherwise.
        """
        params = self.parse_extra_args(extra_args)
        if refused := reject_secret_args(params, {"password": REGISTRY_PASSWORD_ENV}):
            log.error(refused)
            return 1
        dry_run = params.get("dry-run") == "true"
        target = params.get("target")
        if not target or "@" in target or ":" in target.rsplit("/", 1)[-1]:
            log.error("Missing or malformed --target: a repository without tag, such as ghcr.io/<owner>/owl-build.")
            return 1
        source = params.get("source")
        if not source:
            pinned = development_image()
            if pinned is None:
                log.error("PublishImage: docker_run.sh pins no development image, give --source.")
                return 1
            source = f"{pinned[0]}@{pinned[1]}"
        if _DIGEST.search(source) is None:
            log.error("PublishImage: the source image must be pinned by its digest.")
            return 1
        tag = params.get("tag") or get_project_version()
        wanted = _DIGEST.search(source)[0]  # type: ignore[index]
        log.info(f"PublishImage: {source} -> {target}:{tag}{' (dry run)' if dry_run else ''}.")
        if dry_run:
            return 0
        login, password = get_secret(REGISTRY_LOGIN_ENV), get_secret(REGISTRY_PASSWORD_ENV)
        if not login or not password:
            log.error(f"PublishImage: set {REGISTRY_LOGIN_ENV} and {REGISTRY_PASSWORD_ENV}.")
            return 1
        host = target.split("/", 1)[0]
        done = subprocess.run(
            ["docker", "login", host, "--username", login, "--password-stdin"],
            input=password,
            text=True,
            capture_output=True,
            check=False,
        )
        if done.returncode != 0:
            log.error(f"PublishImage: login to {host} refused.")
            return 1
        if run_command(["docker", "buildx", "imagetools", "create", "--tag", f"{target}:{tag}", source]) != 0:
            log.error("PublishImage: the copy failed.")
            return 1
        published = digest_of(f"{target}:{tag}")
        if published != wanted:
            log.error(f"PublishImage: the public image has the digest {published}, not {wanted}.")
            return 1
        log.info(f"PublishImage: {target}@{wanted} published.")
        return 0
