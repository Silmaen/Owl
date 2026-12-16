"""Verdicts of clang-tidy kept between runs (`ci.utils.analysis_cache`)."""

import json
import sys
from datetime import date
from pathlib import Path

from ci.utils import analysis_cache
from ci.utils.analysis_cache import PREPROCESS, VerdictCache, normalised, path_rewrites, preprocess_command


def _entry(tmp_path: Path, header: Path, status: int = 0) -> dict:
    # A "compiler" printing the header it includes: its output stands for the preprocessed text.
    compiler = tmp_path / "compiler.py"
    compiler.write_text(f"import sys\nprint(open(sys.argv[1]).read())\nsys.exit({status})\n", encoding="utf-8")
    arguments = [sys.executable, str(compiler), str(header), "-o", "unit.o", "-c", "unit.cpp"]
    return {"directory": str(tmp_path), "arguments": arguments}


def test_the_compile_command_becomes_a_preprocessing_one() -> None:
    entry = {"command": "clang++ -DX=1 -Iinc -o obj/a.o -c ../src/a.cpp"}
    assert preprocess_command(entry) == ["clang++", "-DX=1", "-Iinc", "../src/a.cpp", *PREPROCESS]
    assert preprocess_command({"arguments": ["clang++", "-c", "b.cpp", "-o", "b.o"]}) == [
        "clang++",
        "b.cpp",
        *PREPROCESS,
    ]


def test_a_unit_passes_again_until_its_text_changes(tmp_path: Path) -> None:
    header = tmp_path / "header.h"
    header.write_text("int x; // NOLINT(check)\n", encoding="utf-8")
    entry = _entry(tmp_path, header)
    path = tmp_path / "cache" / "tidy.json"
    cache = VerdictCache(path, "salt")
    first = cache.fingerprint(entry, ["--checks=a"])
    assert first is not None and not cache.passed(first)
    cache.record(first)
    cache.save()

    reloaded = VerdictCache(path, "salt")
    assert reloaded.passed(reloaded.fingerprint(entry, ["--checks=a"])) and reloaded.hits == 1
    assert not reloaded.passed(reloaded.fingerprint(entry, ["--checks=b"])), "other checks, other verdict"
    assert not VerdictCache(path, "other").passed(VerdictCache(path, "other").fingerprint(entry, ["--checks=a"]))
    header.write_text("int x;\n", encoding="utf-8")
    assert not reloaded.passed(reloaded.fingerprint(entry, ["--checks=a"])), "a removed NOLINT is analysed again"


def test_a_unit_that_does_not_preprocess_is_analysed(tmp_path: Path) -> None:
    header = tmp_path / "header.h"
    header.write_text("int x;\n", encoding="utf-8")
    cache = VerdictCache(tmp_path / "tidy.json", "salt")
    assert cache.fingerprint(_entry(tmp_path, header, status=1), []) is None
    assert cache.fingerprint({"directory": str(tmp_path), "arguments": [str(tmp_path / "missing")]}, []) is None
    assert not cache.passed(None)
    cache.record(None)
    cache.save()
    assert json.loads((tmp_path / "tidy.json").read_text(encoding="utf-8"))["passed"] == {}


def test_an_unreadable_or_older_cache_starts_empty_and_stale_verdicts_go(tmp_path: Path) -> None:
    path = tmp_path / "tidy.json"
    path.write_text("not json", encoding="utf-8")
    assert not VerdictCache(path, "salt").passed("a")
    path.write_text(json.dumps({"format": analysis_cache.FORMAT - 1, "passed": {"a": 0}}), encoding="utf-8")
    assert not VerdictCache(path, "salt").passed("a")

    today = date.today().toordinal()
    stale = today - analysis_cache.KEEP_DAYS - 1
    path.write_text(json.dumps({"format": analysis_cache.FORMAT, "passed": {"old": stale, "new": today}}), "utf-8")
    VerdictCache(path, "salt").save()
    assert json.loads(path.read_text(encoding="utf-8"))["passed"] == {"new": today}


def test_the_fingerprint_ignores_where_the_conan_packages_lie(monkeypatch) -> None:
    monkeypatch.setenv("CONAN_HOME", "/cache/conan/slot-2")
    rewrites = path_rewrites()

    built = b"-isystem /cache/conan/slot-2/p/b/imguic711cc0596e9a/p/include"
    other_slot = b"-isystem /cache/conan/slot-0/p/b/imgui0a1b2c3d4e5f6/p/include"
    local = b'# 1 "/fhome/.conan2-owl/p/b/imgui99aa88bb77cc6/p/include/imgui.h"'

    assert normalised(built, rewrites) == normalised(other_slot, rewrites) == b"-isystem <conan>/imgui/p/include"
    assert normalised(local, rewrites) == b'# 1 "<conan>/imgui/p/include/imgui.h"'
    assert normalised(b"-I/usr/include", rewrites) == b"-I/usr/include"


def test_the_fingerprint_ignores_where_the_checkout_lies(tmp_path: Path, monkeypatch) -> None:
    header = tmp_path / "header.h"
    header.write_text("int x;\n", encoding="utf-8")
    monkeypatch.setattr(analysis_cache, "root", tmp_path)
    here = VerdictCache(tmp_path / "a.json", "salt").fingerprint(_entry(tmp_path, header), [])
    elsewhere = tmp_path / "elsewhere"
    elsewhere.mkdir()
    moved = elsewhere / "header.h"
    moved.write_text("int x;\n", encoding="utf-8")
    monkeypatch.setattr(analysis_cache, "root", elsewhere)
    assert VerdictCache(tmp_path / "b.json", "salt").fingerprint(_entry(elsewhere, moved), []) == here


def test_merging_another_cache_adds_its_verdicts(tmp_path: Path) -> None:
    first = VerdictCache(tmp_path / "first.json", "salt")
    first.record("a")
    first.save()
    second = VerdictCache(tmp_path / "second.json", "salt")
    second.record("b")

    assert second.merge(tmp_path / "first.json") == 1
    assert second.merge(tmp_path / "missing.json") == 0
    assert second.passed("a") and second.passed("b")
    (tmp_path / "old.json").write_text(json.dumps({"format": 1, "passed": {"c": 1}}), encoding="utf-8")
    assert second.merge(tmp_path / "old.json") == 0, "an older fingerprint format never matches"


def test_no_shared_cache_outside_gitlab_ci(tmp_path: Path, monkeypatch) -> None:
    monkeypatch.delenv("CI_API_V4_URL", raising=False)
    assert not analysis_cache.fetch_shared("static-analyzer", "main", "x.json", tmp_path / "x.json")


def test_the_shared_cache_comes_from_the_newest_job_with_artifacts(tmp_path: Path, monkeypatch) -> None:
    monkeypatch.setenv("CI_API_V4_URL", "https://gitlab/api/v4")
    monkeypatch.setenv("CI_PROJECT_ID", "18")
    monkeypatch.setenv("CI_PIPELINE_ID", "12")
    archive = [{"file_type": "archive"}]
    answers = {
        "pipelines?ref=main&per_page=30": [{"id": 12}, {"id": 9}],
        "pipelines?ref=main&per_page=30&source=parent_pipeline": [{"id": 11}],
        "pipelines/11/jobs?per_page=100": [{"id": 110, "name": "static-analyzer", "status": "running"}],
        "pipelines/9/jobs?per_page=100": [
            {"id": 90, "name": "clang-tidy", "status": "success", "artifacts": archive},
            {"id": 91, "name": "static-analyzer", "status": "failed", "artifacts": archive},
        ],
    }
    asked: list[str] = []

    def get(url: str, timeout: float = 30.0) -> bytes:
        path = url.removeprefix("https://gitlab/api/v4/projects/18/")
        asked.append(path)
        if path.startswith("jobs/91/artifacts/"):
            return b'{"format": 2, "passed": {"a": 1}}'
        return json.dumps(answers[path]).encode()

    monkeypatch.setattr(analysis_cache, "_get", get)
    destination = tmp_path / "shared.json"

    assert analysis_cache.fetch_shared("static-analyzer", "main", "output/analysis_cache/s.json", destination)
    assert json.loads(destination.read_text(encoding="utf-8"))["passed"] == {"a": 1}
    assert "pipelines/12/jobs?per_page=100" not in asked, "the job's own pipeline is skipped"
