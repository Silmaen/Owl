"""Verdicts of clang-tidy kept between runs (`ci.utils.analysis_cache`)."""

import json
import sys
from datetime import date
from pathlib import Path

from ci.utils import analysis_cache
from ci.utils.analysis_cache import PREPROCESS, VerdictCache, preprocess_command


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
