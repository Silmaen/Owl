"""Every build image the CI and `docker_run.sh` use is pinned by digest, the same digest everywhere."""

import re

from ci import root

FILES = [
    root / ".gitlab-ci.yml",
    *sorted((root / "ci" / "gitlab").glob("*.yml")),
    root / "docker_run.sh",
]
IMAGE_RE = re.compile(r"registry\.argawaen\.net/builder/(?P<name>[\w.-]+)(?P<ref>[@:][\w:.-]+)?")


def test_every_image_is_pinned_by_one_digest() -> None:
    digests: dict[str, set[str]] = {}
    unpinned: list[str] = []
    for path in FILES:
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            if line.lstrip().startswith("#"):
                continue
            for match in IMAGE_RE.finditer(line):
                ref = match["ref"] or ""
                if not ref.startswith("@sha256:"):
                    unpinned.append(f"{path.relative_to(root)}:{number} {match['name']}{ref}")
                    continue
                digests.setdefault(match["name"], set()).add(ref)
    assert unpinned == []
    assert {name: refs for name, refs in digests.items() if len(refs) > 1} == {}
    assert "builder-ubuntu2604" in digests
