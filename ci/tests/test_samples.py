"""
Tests of the sample catalog: the metadata read from the sample pages, the archives, the catalog, and its
publication (mocked: nothing leaves the machine).
"""

from __future__ import annotations

import json
import tarfile
from pathlib import Path
from typing import Any

import pytest

from ci import root
from ci.actions.package_samples import exported_file
from ci.actions.publish_samples import CATALOG_FLAVOR, SAMPLE_REVISION_TYPE, PublishSamples, catalog_revisions
from ci.tests.conftest import FAKE_PASSWORD
from ci.utils import publish
from ci.utils.publish import DEPLOY_PASSWORD_ENV, Revision
from ci.utils.samples import (
    CATALOG_NAME,
    CATALOG_SCHEMA,
    artifact_name,
    catalog_bundle_name,
    file_entry,
    list_samples,
    make_catalog,
    png_size,
    read_catalog,
    sample_metadata,
    sha256_of,
    site_errors,
    write_catalog,
    write_source_archive,
)


def _project(folder: Path) -> Path:
    """A small project with a cache folder the archive must leave out."""
    (folder / "scenes").mkdir(parents=True)
    (folder / "cache").mkdir()
    (folder / "owl_project.yml").write_text("OwlProject:\n  name: Tiny\n  description: A tiny game\n")
    (folder / "scenes" / "title.owl").write_text("Scene: Title\n")
    (folder / "cache" / "cooked.bin").write_bytes(b"\0" * 8)
    return folder


def _png(width: int, height: int) -> bytes:
    """The signature and the `IHDR` chunk of a PNG image, all `png_size` reads."""
    ihdr = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes([8, 6, 0, 0, 0])
    return b"\x89PNG\r\n\x1a\n" + len(ihdr).to_bytes(4, "big") + b"IHDR" + ihdr + b"\0\0\0\0"


def test_every_sample_of_the_repository_is_listed() -> None:
    samples = list_samples(root)
    assert "breakout" in samples
    assert samples == sorted(samples)


def test_the_metadata_comes_from_the_sample_page() -> None:
    metadata = sample_metadata(root, "breakout")
    assert metadata["name"] == "Breakout"
    assert metadata["level"] == "Beginner"
    assert metadata["description"].startswith("A Breakout and Arkanoid game")
    assert metadata["images"], "the page shows screenshots"
    assert all(image.is_file() for image in metadata["images"])


def test_a_sample_id_the_site_refuses_is_left_out(tmp_path: Path) -> None:
    for name in ("tiny", "Bad_Name", "with space"):
        _project(tmp_path / "samples" / name)
    assert list_samples(tmp_path) == ["tiny"]


def test_only_png_images_with_a_valid_name_are_kept(tmp_path: Path) -> None:
    _project(tmp_path / "samples" / "tiny")
    (tmp_path / "doc" / "images").mkdir(parents=True)
    (tmp_path / "doc" / "pages").mkdir()
    for name in ("shot.png", "Shot Two.png", "photo.jpg"):
        (tmp_path / "doc" / "images" / name).write_bytes(b"\x89PNG")
    (tmp_path / "doc" / "pages" / "sample_tiny.md").write_text(
        "# Sample: Tiny\n\nA tiny game.\n\n![a](../images/shot.png)\n![b](../images/Shot Two.png)\n"
        "![c](../images/photo.jpg)\n"
    )
    assert [image.name for image in sample_metadata(tmp_path, "tiny")["images"]] == ["shot.png"]


def test_a_sample_without_page_takes_its_project(tmp_path: Path) -> None:
    _project(tmp_path / "samples" / "tiny")
    metadata = sample_metadata(tmp_path, "tiny")
    assert metadata == {"name": "Tiny", "description": "A tiny game", "level": "", "images": []}


@pytest.mark.parametrize(
    "target, name",
    [
        ("source", "OwlSample-tiny-0.8.0-abcdef1-source.tar.gz"),
        ("windows-x64", "OwlSample-tiny-0.8.0-abcdef1-windows-x64.zip"),
        ("android-arm64", "OwlSample-tiny-0.8.0-abcdef1-android-arm64.apk"),
        ("web", "OwlSample-tiny-0.8.0-abcdef1-web.tar.gz"),
    ],
)
def test_artifact_names(target: str, name: str) -> None:
    assert artifact_name("tiny", "0.8.0", "abcdef1", target) == name


def test_the_source_archive_is_the_project_under_its_id(tmp_path: Path) -> None:
    project = _project(tmp_path / "tiny")
    first, second = tmp_path / "a.tar.gz", tmp_path / "b.tar.gz"
    write_source_archive(project, first)
    write_source_archive(project, second)
    assert first.read_bytes() == second.read_bytes(), "the archive of a tree is always the same"
    with tarfile.open(first) as archive:
        names = archive.getnames()
    assert "tiny/owl_project.yml" in names
    assert "tiny/scenes/title.owl" in names
    assert not any("cache" in name for name in names)


def test_the_exported_file_of_each_target(tmp_path: Path) -> None:
    (tmp_path / "Tiny").mkdir()
    assert exported_file(tmp_path, "web") == tmp_path / "Tiny"
    assert exported_file(tmp_path, "linux-x64") is None
    (tmp_path / "Tiny.tar.gz").write_bytes(b"x")
    (tmp_path / "Tiny.zip").write_bytes(b"x")
    assert exported_file(tmp_path, "linux-arm64") == tmp_path / "Tiny.tar.gz"
    assert exported_file(tmp_path, "windows-x64") == tmp_path / "Tiny.zip"
    assert exported_file(tmp_path / "missing", "web") is None


def _catalog_folder(tmp_path: Path) -> tuple[Path, dict]:
    """An output folder as `PackageSamples` writes it, with one sample, its sources and its Web game."""
    folder = tmp_path / "out"
    (folder / "abcdef1").mkdir(parents=True)
    source = folder / "abcdef1" / artifact_name("tiny", "0.8.0", "abcdef1", "source")
    write_source_archive(_project(tmp_path / "tiny"), source)
    web = folder / "abcdef1" / artifact_name("tiny", "0.8.0", "abcdef1", "web")
    web.write_bytes(b"web game")
    image = tmp_path / "shot.png"
    image.write_bytes(_png(1280, 720))
    sample = {
        "id": "tiny",
        "name": "Tiny",
        "description": "A tiny game",
        "level": "",
        "thumbnail": "images/tiny/shot.png",
        "screenshots": ["images/tiny/shot.png"],
        "source": file_entry(source, f"abcdef1/{source.name}"),
        "platforms": {"web": file_entry(web, f"abcdef1/{web.name}")},
    }
    catalog = make_catalog("0.8.0", "abcdef1", "2026-12-05T02:00:00", [sample])
    write_catalog(folder, catalog, {"images/tiny/shot.png": image})
    return folder, catalog


def test_the_catalog_and_its_bundle(tmp_path: Path) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    assert read_catalog(folder) == catalog
    assert catalog["schema"] == CATALOG_SCHEMA
    assert png_size(folder / "images" / "tiny" / "shot.png") == (1280, 720)
    entry = catalog["samples"][0]["platforms"]["web"]
    assert entry["size"] == len(b"web game")
    assert entry["sha256"] == sha256_of(folder / entry["url"])
    with tarfile.open(folder / catalog_bundle_name("0.8.0", "abcdef1")) as bundle:
        assert sorted(bundle.getnames()) == [CATALOG_NAME, "images/tiny/shot.png"]
        member = bundle.extractfile(CATALOG_NAME)
        assert member is not None
        assert json.loads(member.read()) == catalog


def test_an_unknown_schema_is_not_read(tmp_path: Path) -> None:
    (tmp_path / CATALOG_NAME).write_text(json.dumps({"schema": CATALOG_SCHEMA + 1}))
    assert read_catalog(tmp_path) is None
    assert read_catalog(tmp_path / "missing") is None


def test_the_catalog_is_published_last(tmp_path: Path) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    revisions = catalog_revisions(folder, catalog, "2026-12-05")
    assert revisions is not None
    assert [revision.flavor_name for revision in revisions] == ["source", "web", CATALOG_FLAVOR]
    assert all(revision.rev_type == SAMPLE_REVISION_TYPE for revision in revisions)
    assert all(revision.branch == "0.8.0" and revision.hash == "abcdef1" for revision in revisions)


def test_a_file_that_differs_from_the_catalog_stops_the_publication(tmp_path: Path) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    (folder / catalog["samples"][0]["platforms"]["web"]["url"]).write_bytes(b"other")
    assert catalog_revisions(folder, catalog, "2026-12-05") is None


def test_publish_samples_pushes_every_file(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    folder, _ = _catalog_folder(tmp_path)
    pushed: list[Revision] = []

    def fake_push(url: str, login: str, password: str, revision: Revision) -> int:
        assert password == FAKE_PASSWORD
        pushed.append(revision)
        return 0

    monkeypatch.setenv(DEPLOY_PASSWORD_ENV, FAKE_PASSWORD)
    monkeypatch.setattr("ci.actions.publish_samples.push_revision", fake_push)
    code = PublishSamples().run(None, ["--url=delivery.example.org", "--login=ci", f"--folder={folder}"])  # type: ignore[arg-type]
    assert code == 0
    assert [revision.file.name for revision in pushed][-1] == catalog_bundle_name("0.8.0", "abcdef1")
    assert publish.normalize_server_url("delivery.example.org") == "https://delivery.example.org"


def test_publish_samples_refuses_a_password_argument(tmp_path: Path) -> None:
    code = PublishSamples().run(None, ["--url=delivery.example.org", "--login=ci", "--password=x"])  # type: ignore[arg-type]
    assert code == 1


def test_publish_samples_dry_run_needs_no_password(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    folder, _ = _catalog_folder(tmp_path)
    monkeypatch.delenv(DEPLOY_PASSWORD_ENV, raising=False)
    code = PublishSamples().run(None, ["--url=delivery.example.org", "--login=ci", f"--folder={folder}", "--dry-run"])  # type: ignore[arg-type]
    assert code == 0


def test_the_catalog_written_by_the_ci_passes_the_site_checks(tmp_path: Path) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    assert site_errors(folder, catalog) == []


def test_the_screenshots_of_the_repository_pass_the_site_checks() -> None:
    for sample in list_samples(root):
        for image in sample_metadata(root, sample)["images"]:
            size = png_size(image)
            assert size is not None and max(size) <= 4096, f"{image.name}: {size}"


@pytest.mark.parametrize(
    "change, reason",
    [
        (lambda s: s.update(name=" "), "non-empty name"),
        (lambda s: s.update(level=None), "level is not a text"),
        (lambda s: s.update(thumbnail="images/tiny/missing.png"), "not in the bundle"),
        (lambda s: s["platforms"].update(ios={}), "unknown platform"),
        (lambda s: s.update(id="Tiny"), "invalid sample id"),
    ],
)
def test_a_catalog_the_site_would_refuse_is_not_published(tmp_path: Path, change: Any, reason: str) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    change(catalog["samples"][0])
    errors = site_errors(folder, catalog)
    assert any(reason in error for error in errors), errors
    assert catalog_revisions(folder, catalog, "2026-12-05") is None


def test_an_image_larger_than_the_site_takes_is_refused(tmp_path: Path) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    (folder / "images" / "tiny" / "shot.png").write_bytes(_png(4097, 720))
    assert any("4097x720" in error for error in site_errors(folder, catalog))


def test_a_sample_listed_twice_is_refused(tmp_path: Path) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    catalog["samples"].append(dict(catalog["samples"][0]))
    assert any("listed twice" in error for error in site_errors(folder, catalog))


def test_a_bundle_member_the_site_does_not_take_is_refused(tmp_path: Path) -> None:
    folder, catalog = _catalog_folder(tmp_path)
    image = tmp_path / "Shot.png"
    image.write_bytes(_png(10, 10))
    write_catalog(folder, catalog, {"images/tiny/shot.png": tmp_path / "shot.png", "images/tiny/Shot.png": image})
    assert any("unexpected member 'images/tiny/Shot.png'" in error for error in site_errors(folder, catalog))
