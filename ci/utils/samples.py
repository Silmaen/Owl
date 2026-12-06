"""
The sample games published on the delivery site: their source archives, their games built for every target and the
catalog Owl Nest reads (`catalog.json`, schema in `doc/pages/design/sample-catalog.md`).

The folder `PackageSamples` writes is laid out as the site serves it under `/samples/<version>/`:

    catalog.json
    images/<id>/<image>.png
    <hash>/OwlSample-<id>-<version>-<hash>-<target>.<ext>

plus `OwlSamples-<version>-<hash>-catalog.tar.gz`, the catalog and its images in one archive for the upload.
"""

from __future__ import annotations

import gzip
import hashlib
import io
import json
import re
import tarfile
from pathlib import Path
from typing import Any

from ci import log

CATALOG_SCHEMA = 1
"""The schema of `catalog.json`; Owl Nest refuses a catalog of a newer one."""

CATALOG_NAME = "catalog.json"
"""The catalog, at the root of `/samples/<version>/`."""

SAMPLE_BASE_NAME = "OwlSample"
"""The base name of a sample file: `OwlSample-<id>-<version>-<hash>-<target>.<ext>`."""

SOURCE_TARGET = "source"
"""The target name of the source archive of a sample."""

EXTENSIONS: dict[str, str] = {
    SOURCE_TARGET: "tar.gz",
    "linux-x64": "tar.gz",
    "linux-arm64": "tar.gz",
    "windows-x64": "zip",
    "android-arm64": "apk",
    "web": "tar.gz",
}
"""The format of each file of a sample: what the export writes (zip, apk, the portable Linux tar.gz) or a tar.gz."""

SITE_CATALOG_MAX_BYTES = 4 * 1024 * 1024
"""The largest `catalog.json` the delivery site accepts."""

SITE_BUNDLE_MAX_BYTES = 64 * 1024 * 1024
"""The most bytes the members of a catalog bundle may hold on the delivery site."""

SITE_BUNDLE_MAX_MEMBERS = 1000
"""The most members a catalog bundle may have on the delivery site."""

SITE_IMAGE_MAX_SIDE = 4096
"""The largest side, in pixels, of an image the delivery site re-encodes."""

_PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"

EXCLUDED_NAMES = frozenset({".cache", "cache", "__pycache__", ".owl_cache", ".DS_Store"})
"""Folders and files of a project never put in its source archive (caches the editor rebuilds)."""

_IMAGE = re.compile(r"!\[[^\]]*\]\((\.\./images/[^)\s]+\.png)\)")
# The delivery site accepts these ids and image names only (`doc/specs/sample-catalog.md` of OwlDelivery).
SAMPLE_ID = re.compile(r"^[a-z0-9_-]{1,32}$")
IMAGE_NAME = re.compile(r"^[a-z0-9_-]+\.png$")
_IMAGE_MEMBER = re.compile(r"^images/[a-z0-9_-]{1,32}/[a-z0-9_-]+\.png$")
_LEVEL = re.compile(r"\*\*Level:\*\*\s*([A-Za-z ]+?)\.")


def list_samples(repository: Path) -> list[str]:
    """
    The sample games of the repository.

    :param repository: The root of the repository.
    :return: The folder name of every `samples/<id>/owl_project.yml` whose name the site accepts as an id, sorted.
    """
    folder = repository / "samples"
    samples = sorted(path.parent.name for path in folder.glob("*/owl_project.yml"))
    for sample in samples:
        if not SAMPLE_ID.match(sample):
            log.warning(f"Samples: {sample} is not a valid sample id (lowercase, digits, '_' or '-'), left out.")
    return [sample for sample in samples if SAMPLE_ID.match(sample)]


def artifact_name(sample: str, version: str, git_hash: str, target: str) -> str:
    """
    Name of a file of a sample on the delivery site.

    :param sample: The sample id.
    :param version: The engine version.
    :param git_hash: The abbreviated commit hash.
    :param target: One of :data:`EXTENSIONS`.
    :return: `OwlSample-<id>-<version>-<hash>-<target>.<ext>`.
    """
    return f"{SAMPLE_BASE_NAME}-{sample}-{version}-{git_hash}-{target}.{EXTENSIONS[target]}"


def catalog_bundle_name(version: str, git_hash: str) -> str:
    """
    Name of the archive holding the catalog and its images, as uploaded.

    :param version: The engine version.
    :param git_hash: The abbreviated commit hash.
    :return: `OwlSamples-<version>-<hash>-catalog.tar.gz`.
    """
    return f"{SAMPLE_BASE_NAME}s-{version}-{git_hash}-catalog.tar.gz"


def _project_name(project: Path) -> str:
    """The `name` of an `owl_project.yml`, read without a YAML parser (one key of the top mapping)."""
    for line in (project / "owl_project.yml").read_text(encoding="utf-8").splitlines():
        if match := re.match(r"^\s{2}name:\s*(.+?)\s*$", line):
            return match.group(1)
    return project.name


def sample_metadata(repository: Path, sample: str) -> dict[str, Any]:
    """
    What the catalog says of a sample, read from its user page `doc/pages/sample_<id>.md`.

    The name is the page title after `Sample:`, the level the `**Level:**` line, the description the first paragraph of
    prose, the images those of the page (`doc/images/...`), the first one the thumbnail. A sample without a page
    takes its project name and description.

    :param repository: The root of the repository.
    :param sample: The sample id.
    :return: `name`, `description`, `level` and `images` (paths of the image files).
    """
    project = repository / "samples" / sample
    page = repository / "doc" / "pages" / f"sample_{sample}.md"
    metadata: dict[str, Any] = {"name": _project_name(project), "description": "", "level": "", "images": []}
    if not page.is_file():
        for line in (project / "owl_project.yml").read_text(encoding="utf-8").splitlines():
            if match := re.match(r"^\s{2}description:\s*(.+?)\s*$", line):
                metadata["description"] = match.group(1)
        return metadata
    text = page.read_text(encoding="utf-8")
    if title := re.search(r"^#\s+(?:Sample:\s*)?(.+?)\s*(?:\{#[^}]*\})?\s*$", text, re.MULTILINE):
        metadata["name"] = title.group(1)
    if level := _LEVEL.search(text):
        metadata["level"] = level.group(1).strip()
    images: list[Path] = []
    for reference in _IMAGE.findall(text):
        image = (page.parent / reference).resolve()
        if image.is_file() and IMAGE_NAME.match(image.name) and image not in images:
            images.append(image)
    metadata["images"] = images
    metadata["description"] = _first_paragraph(text)
    return metadata


def _first_paragraph(text: str) -> str:
    """The first paragraph of prose of a page: no title, table, list, image, `[TOC]` nor `**Level:**` line."""
    paragraph: list[str] = []
    for line in text.splitlines():
        stripped = line.strip()
        prose = stripped and not stripped.startswith(("#", "|", "-", "*", "!", "[TOC]", "```", ">"))
        if prose:
            paragraph.append(stripped)
        elif paragraph:
            break
    plain = " ".join(paragraph)
    plain = re.sub(r"\[([^\]]+)\]\([^)]*\)", r"\1", plain)
    return plain.replace("`", "").replace("**", "")


def _reset(info: tarfile.TarInfo) -> tarfile.TarInfo:
    """A tar member without the owner and date of the machine: the archive of a tree is always the same."""
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    info.mtime = 0
    return info


def _write_tar_gz(members: list[tuple[Path | bytes, str]], output: Path) -> None:
    """
    Write a deterministic tar.gz (no date in the gzip header, members in the given order).

    :param members: A file or some bytes, and its name in the archive.
    :param output: The archive.
    """
    output.parent.mkdir(parents=True, exist_ok=True)
    with (
        open(output, "wb") as raw,
        gzip.GzipFile(fileobj=raw, mode="wb", mtime=0, filename="") as compressed,
        tarfile.open(fileobj=compressed, mode="w", format=tarfile.PAX_FORMAT) as tar,
    ):
        for content, name in members:
            if isinstance(content, bytes):
                info = _reset(tarfile.TarInfo(name))
                info.size = len(content)
                info.mode = 0o644
                tar.addfile(info, io.BytesIO(content))
            else:
                tar.add(content, arcname=name, recursive=False, filter=_reset)


def source_files(project: Path) -> list[Path]:
    """
    The files and folders of a project its source archive holds, sorted, the caches left out.

    :param project: The project folder.
    :return: Every path under it, folders included.
    """
    found: list[Path] = []
    for path in sorted(project.rglob("*")):
        relative = path.relative_to(project)
        if any(part in EXCLUDED_NAMES for part in relative.parts) or path.is_symlink():
            continue
        found.append(path)
    return found


def write_source_archive(project: Path, output: Path) -> None:
    """
    Write the source archive of a sample: the project under a folder of its id, as Owl Nest unpacks it.

    :param project: The project folder (`samples/<id>`).
    :param output: The tar.gz to write.
    """
    members: list[tuple[Path | bytes, str]] = [(project, project.name)]
    members += [(path, f"{project.name}/{path.relative_to(project).as_posix()}") for path in source_files(project)]
    _write_tar_gz(members, output)


def write_folder_archive(folder: Path, output: Path) -> None:
    """
    Write a folder as a tar.gz under its own name (the Web game).

    :param folder: The folder.
    :param output: The tar.gz to write.
    """
    members: list[tuple[Path | bytes, str]] = [(folder, folder.name)]
    members += [(path, f"{folder.name}/{path.relative_to(folder).as_posix()}") for path in sorted(folder.rglob("*"))]
    _write_tar_gz(members, output)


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


def file_entry(path: Path, url: str) -> dict[str, Any]:
    """
    The catalog entry of a file.

    :param path: The file.
    :param url: Its address, relative to the catalog.
    :return: `file`, `url`, `size` and `sha256`.
    """
    return {"file": path.name, "url": url, "size": path.stat().st_size, "sha256": sha256_of(path)}


def image_url(sample: str, image: Path) -> str:
    """
    Address of an image of a sample, relative to the catalog.

    :param sample: The sample id.
    :param image: The image file.
    :return: `images/<id>/<file name>`.
    """
    return f"images/{sample}/{image.name}"


def make_catalog(version: str, git_hash: str, date: str, samples: list[dict[str, Any]]) -> dict[str, Any]:
    """
    The catalog document.

    :param version: The engine version.
    :param git_hash: The abbreviated commit hash.
    :param date: The ISO date of the build.
    :param samples: The sample entries (`id`, `name`, ..., `source`, `platforms`).
    :return: The `catalog.json` content.
    """
    return {"schema": CATALOG_SCHEMA, "engineVersion": version, "hash": git_hash, "date": date, "samples": samples}


def write_catalog(folder: Path, catalog: dict[str, Any], images: dict[str, Path]) -> Path:
    """
    Write `catalog.json`, the images and the catalog bundle into the output folder.

    :param folder: The output folder (the layout of `/samples/<version>/`).
    :param catalog: The catalog document.
    :param images: The image files by their address relative to the catalog.
    :return: The catalog bundle.
    """
    content = (json.dumps(catalog, indent=2) + "\n").encode()
    (folder / CATALOG_NAME).write_bytes(content)
    for url, image in images.items():
        destination = folder / url
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(image.read_bytes())
    bundle = folder / catalog_bundle_name(catalog["engineVersion"], catalog["hash"])
    _write_tar_gz([(content, CATALOG_NAME)] + [(images[url], url) for url in sorted(images)], bundle)
    return bundle


def read_catalog(folder: Path) -> dict[str, Any] | None:
    """
    Read the catalog of an output folder.

    :param folder: The folder `PackageSamples` wrote.
    :return: The catalog, None when it is missing or not of a schema this tool knows.
    """
    path = folder / CATALOG_NAME
    if not path.is_file():
        return None
    catalog = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(catalog, dict) or catalog.get("schema") != CATALOG_SCHEMA:
        return None
    return catalog


def png_size(path: Path) -> tuple[int, int] | None:
    """
    The size of a PNG image, read from its header.

    :param path: The image.
    :return: (width, height), None when the file is not a PNG.
    """
    with open(path, "rb") as stream:
        header = stream.read(24)
    if len(header) < 24 or not header.startswith(_PNG_SIGNATURE) or header[12:16] != b"IHDR":
        return None
    return int.from_bytes(header[16:20], "big"), int.from_bytes(header[20:24], "big")


def _bundle_errors(bundle: Path) -> tuple[list[str], set[str]]:
    """
    The checks the delivery site makes on the members of a catalog bundle before it extracts them.

    :param bundle: The catalog bundle.
    :return: The errors, and the image members of the bundle.
    """
    with tarfile.open(bundle) as tar:
        members = tar.getmembers()
    if len(members) > SITE_BUNDLE_MAX_MEMBERS:
        return [f"{bundle.name} has {len(members)} members, the site takes at most {SITE_BUNDLE_MAX_MEMBERS}"], set()
    errors: list[str] = []
    images: set[str] = set()
    total = 0
    for member in members:
        if not member.isreg() or not (member.name == CATALOG_NAME or _IMAGE_MEMBER.match(member.name)):
            errors.append(f"{bundle.name}: unexpected member {member.name!r}")
            continue
        if member.name == CATALOG_NAME and member.size > SITE_CATALOG_MAX_BYTES:
            errors.append(f"{CATALOG_NAME} is {member.size} bytes, the site takes at most {SITE_CATALOG_MAX_BYTES}")
        if member.name != CATALOG_NAME:
            images.add(member.name)
        total += member.size
    if total > SITE_BUNDLE_MAX_BYTES:
        errors.append(f"{bundle.name} holds {total} bytes, the site takes at most {SITE_BUNDLE_MAX_BYTES}")
    return errors, images


def _sample_errors(folder: Path, sample: dict[str, Any], images: set[str]) -> list[str]:
    """
    The checks the delivery site makes on one sample of the catalog, files aside.

    :param folder: The folder `PackageSamples` wrote.
    :param sample: The catalog entry of the sample.
    :param images: The image members of the bundle.
    :return: The errors.
    """
    sample_id = sample.get("id", "")
    errors: list[str] = []
    if not isinstance(sample.get("name"), str) or not sample["name"].strip():
        errors.append(f"{sample_id}: the site needs a non-empty name")
    for key in ("level", "description"):
        if not isinstance(sample.get(key, ""), str):
            errors.append(f"{sample_id}: {key} is not a text")
    named = ([sample["thumbnail"]] if "thumbnail" in sample else []) + list(sample.get("screenshots", []))
    for image in named:
        if image not in images:
            errors.append(f"{sample_id}: image {image!r} is not in the bundle")
            continue
        size = png_size(folder / image)
        if size is None:
            errors.append(f"{sample_id}: {image} is not a PNG")
        elif max(size) > SITE_IMAGE_MAX_SIDE:
            errors.append(f"{sample_id}: {image} is {size[0]}x{size[1]}, the site takes {SITE_IMAGE_MAX_SIDE} per side")
    for target in sample.get("platforms", {}):
        if target == SOURCE_TARGET or target not in EXTENSIONS:
            errors.append(f"{sample_id}: unknown platform {target!r}")
    return errors


def site_errors(folder: Path, catalog: dict[str, Any]) -> list[str]:
    """
    The reasons the delivery site would refuse this catalog at its switch, files aside (checked by size and SHA-256).

    Mirrors the rules of `doc/specs/sample-catalog.md` and `samples_utils.py` of OwlDelivery, so that a catalog is
    refused by the CI that writes it, not after its files are uploaded.

    :param folder: The folder `PackageSamples` wrote.
    :param catalog: Its catalog.
    :return: The errors, empty when the site would publish it.
    """
    bundle = folder / catalog_bundle_name(catalog.get("engineVersion", ""), catalog.get("hash", ""))
    if not bundle.is_file():
        return [f"no {bundle.name} in {folder}"]
    errors, images = _bundle_errors(bundle)
    seen: set[str] = set()
    for sample in catalog.get("samples", []):
        sample_id = sample.get("id")
        if not isinstance(sample_id, str) or not SAMPLE_ID.match(sample_id):
            errors.append(f"invalid sample id {sample_id!r}")
            continue
        if sample_id in seen:
            errors.append(f"{sample_id}: id listed twice")
            continue
        seen.add(sample_id)
        errors += _sample_errors(folder, sample, images)
    return errors
