"""
Tests of the SHA-256 list of the published archives (`sha256sums.txt`).
"""

from __future__ import annotations

import hashlib
from pathlib import Path
from types import SimpleNamespace
from typing import Any

from ci.actions.publish_package import PublishPackage
from ci.utils.checksums import SUMS_NAME, format_sums, parse_sums, sha256_of, write_sums
from ci.utils.publish import get_project_version

DIGEST_A = "a" * 64
DIGEST_B = "b" * 64


def test_sha256_of_matches_hashlib(tmp_path: Path) -> None:
    archive = tmp_path / "OwlNest.tar.gz"
    archive.write_bytes(b"payload")
    assert sha256_of(archive) == hashlib.sha256(b"payload").hexdigest()


def test_the_list_has_the_sha256sum_format() -> None:
    text = format_sums({"b.zip": DIGEST_B, "a.tar.gz": DIGEST_A})
    assert text == f"{DIGEST_A}  a.tar.gz\n{DIGEST_B}  b.zip\n"
    assert parse_sums(text) == {"a.tar.gz": DIGEST_A, "b.zip": DIGEST_B}


def test_parse_skips_the_lines_of_another_shape() -> None:
    text = f"\n# comment\n{DIGEST_A} *binary.zip\nshort  x.zip\n{DIGEST_B.upper()}  upper.zip\n"
    assert parse_sums(text) == {"binary.zip": DIGEST_A}


def test_write_keeps_the_lines_of_the_other_archives(tmp_path: Path) -> None:
    (tmp_path / SUMS_NAME).write_text(f"{DIGEST_A}  other.zip\n{DIGEST_A}  same.zip\n", encoding="utf-8")
    output = write_sums(tmp_path, {"same.zip": DIGEST_B, "new.tar.gz": DIGEST_B})
    assert parse_sums(output.read_text(encoding="utf-8")) == {
        "other.zip": DIGEST_A,
        "same.zip": DIGEST_B,
        "new.tar.gz": DIGEST_B,
    }


def test_publish_package_lists_every_archive_it_publishes(tmp_path: Path) -> None:
    version = get_project_version()
    names = [
        f"OwlEngine-{version}-abcdef1-linux-glibc_2.43-x64.tar.gz",
        f"OwlNest-{version}-abcdef1-linux-glibc_2.43-x64.tar.gz",
        f"OwlGameRunner-{version}-abcdef1-web.tar.gz",
    ]
    for index, name in enumerate(names):
        (tmp_path / name).write_bytes(bytes([index]) * 8)
    (tmp_path / f"OwlNest-{version}-1234567-windows-x64.zip").write_bytes(b"other commit")
    preset: Any = SimpleNamespace(cmake_preset="linux-clang-release", run_package=True, runner_target=None)
    args = ["--url=https://h", "--login=bob", "--dry-run=true", "--hash=abcdef1", f"--folder={tmp_path}"]
    assert PublishPackage().run(preset, args) == 0
    sums = parse_sums((tmp_path / SUMS_NAME).read_text(encoding="utf-8"))
    assert sums == {name: sha256_of(tmp_path / name) for name in names}
