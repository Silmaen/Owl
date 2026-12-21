"""
SHA-256 of the archives published to the delivery server, and the `sha256sums.txt` that lists them.

The list has the format of `sha256sum` (`<64 hex digits>  <file name>`, one line per archive, sorted by name), so a
tool checks a download with `sha256sum -c --ignore-missing sha256sums.txt`, or reads the lines itself.
"""

from __future__ import annotations

import hashlib
import re
from pathlib import Path

SUMS_NAME = "sha256sums.txt"
"""The checksum list of the archives of one revision, written beside them."""

_SUM_LINE = re.compile(r"^([0-9a-f]{64}) [ *](\S+)$")
"""One line of a `sha256sum` list: the digest, a space, the text or binary mode marker, the file name."""


def sha256_of(path: Path) -> str:
    """
    SHA-256 of a file.

    :param path: The file.
    :return: Lower-case hexadecimal.
    """
    digest = hashlib.sha256()
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def parse_sums(text: str) -> dict[str, str]:
    """
    Read a `sha256sum` list.

    :param text: The list.
    :return: The digest of each file name; blank lines and lines of another shape are skipped.
    """
    sums: dict[str, str] = {}
    for line in text.splitlines():
        if match := _SUM_LINE.match(line.strip()):
            sums[match.group(2)] = match.group(1)
    return sums


def format_sums(sums: dict[str, str]) -> str:
    """
    Write a `sha256sum` list.

    :param sums: The digest of each file name.
    :return: One `<digest>  <name>` line per file, sorted by name.
    """
    return "".join(f"{digest}  {name}\n" for name, digest in sorted(sums.items()))


def write_sums(folder: Path, sums: dict[str, str]) -> Path:
    """
    Add digests to the `sha256sums.txt` of a folder, keeping the lines of the other files.

    :param folder: The folder receiving the list.
    :param sums: The digest of each file name to list.
    :return: The list file.
    """
    output = folder / SUMS_NAME
    merged = parse_sums(output.read_text(encoding="utf-8")) if output.is_file() else {}
    merged.update(sums)
    output.write_text(format_sums(merged), encoding="utf-8")
    return output

