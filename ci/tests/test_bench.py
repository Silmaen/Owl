"""Regression detection of the `Bench` action."""

import json
from pathlib import Path

import pytest

from ci.actions.base.action import PresetConfig
from ci.actions.bench import (
    Bench,
    baseline_changes,
    best_of,
    check_governors,
    compare,
    cpu_governors,
    exact_results,
    filters_of,
    gating,
    governor_problem,
    medians,
    proposed_medians,
    proposed_report,
    proposed_thresholds,
    refreshed_baseline,
    spreads,
    with_measured,
)


def _report(**values: float) -> dict:
    return {"results": [{"name": name.replace("__", "/"), "median_ns": value} for name, value in values.items()]}


def test_only_growth_beyond_the_threshold_is_a_regression() -> None:
    baseline = _report(scene__create=100.0, voxel__mesh=200.0, slang__cold=1000.0)
    current = _report(scene__create=114.0, voxel__mesh=260.0, slang__cold=900.0)

    regressions = compare(baseline, current, 0.15)

    assert [r.name for r in regressions] == ["voxel/mesh"]
    assert round(regressions[0].ratio, 2) == 1.3


def test_benchmarks_on_one_side_only_are_ignored() -> None:
    baseline = _report(old__case=10.0)
    current = _report(new__case=1000.0)

    assert compare(baseline, current, 0.15) == []


def test_unmeasured_benchmarks_are_skipped() -> None:
    assert medians(_report(empty=0.0, kept=5.0)) == {"kept": 5.0}


def test_a_confirmation_run_keeps_the_faster_median() -> None:
    first = _report(scene__create=130.0, voxel__mesh=260.0)
    second = _report(scene__create=101.0, voxel__mesh=290.0)

    assert medians(best_of(first, second)) == {"scene/create": 101.0, "voxel/mesh": 260.0}


def test_a_pattern_widens_the_threshold_of_its_benchmarks() -> None:
    baseline = _report(physics__mt2__small=100.0, physics__mt2__large=100.0)
    current = _report(physics__mt2__small=130.0, physics__mt2__large=130.0)

    regressions = compare(baseline, current, 0.15, {"physics/mt*/small": 0.4})

    assert [r.name for r in regressions] == ["physics/mt2/large"]


def test_a_lone_benchmark_fails_only_beyond_the_lone_margin() -> None:
    baseline = _report(serialize__save=100.0, script__update=100.0)
    current = _report(serialize__save=122.0, script__update=130.0)

    failing, tolerated = gating(compare(baseline, current, 0.15), 0.15)

    assert [r.name for r in failing] == ["script/update"]
    assert [r.name for r in tolerated] == ["serialize/save"]


def test_a_family_shift_fails_at_the_threshold() -> None:
    baseline = _report(frame__editor__a=100.0, frame__editor__b=100.0, frame__runtime__a=100.0, voxel__mesh=100.0)
    current = _report(frame__editor__a=120.0, frame__editor__b=121.0, frame__runtime__a=119.0, voxel__mesh=120.0)

    failing, tolerated = gating(compare(baseline, current, 0.15), 0.15)

    assert sorted(r.name for r in failing) == ["frame/editor/a", "frame/editor/b", "frame/runtime/a"]
    assert [r.name for r in tolerated] == ["voxel/mesh"]


def test_the_lone_margin_adds_to_a_wider_threshold() -> None:
    baseline = _report(physics__mt2=100.0)
    current = _report(physics__mt2=148.0)

    failing, tolerated = gating(compare(baseline, current, 0.15, {"physics/*": 0.4}), 0.15, {"physics/*": 0.4})

    assert failing == [] and [r.name for r in tolerated] == ["physics/mt2"]


def _rounds() -> list[dict]:
    return [
        {"context": {"agent": "a"}, **_report(scene__create=100.0, voxel__mesh=200.0)},
        _report(scene__create=130.0, voxel__mesh=201.0),
        _report(scene__create=110.0, voxel__mesh=199.0),
    ]


def test_the_proposed_median_is_the_median_of_the_round_medians() -> None:
    assert proposed_medians(_rounds()) == {"scene/create": 110.0, "voxel/mesh": 200.0}


def test_the_proposed_report_keeps_the_context_and_the_closest_result() -> None:
    rounds = _rounds()
    rounds[1]["results"][0]["samples"] = 7

    report = proposed_report(rounds, {"scene/create": 125.0, "voxel/mesh": 200.0})

    assert report["context"] == {"agent": "a"}
    assert medians(report) == {"scene/create": 125.0, "voxel/mesh": 200.0}
    assert report["results"][0]["samples"] == 7


def test_only_baseline_moves_beyond_five_percent_are_listed() -> None:
    moved, unchanged = baseline_changes(_report(a=100.0, b=100.0, c=100.0), {"a": 104.0, "b": 90.0, "d": 5.0})

    assert [(m[0], round(m[3], 2)) for m in moved] == [("b", -0.1)]
    assert unchanged == 2


def test_the_spread_is_max_over_min_of_the_round_medians() -> None:
    assert {k: round(v, 2) for k, v in spreads(_rounds()).items()} == {"scene/create": 0.3, "voxel/mesh": 0.01}


def test_a_threshold_is_proposed_only_above_the_current_one() -> None:
    spread = {"quiet": 0.1, "noisy": 0.32, "covered": 0.25, "exact": 0.2}

    proposed = proposed_thresholds(spread, 0.15, {"covered": 0.3})

    assert proposed == {"noisy": 0.4, "exact": 0.25}


def test_a_filtered_run_keeps_only_the_exact_name() -> None:
    report = _report(frame__flat1000=10.0, frame__flat10000=100.0)
    assert medians(exact_results(report, "frame/flat1000")) == {"frame/flat1000": 10.0}


def test_the_refreshed_baseline_takes_the_round_median_of_the_failures_and_adds_new_benchmarks() -> None:
    baseline = _report(slang__all=700.0, scene__create=100.0)
    current = _report(slang__all=900.0, scene__create=101.0, culling__query=50.0)
    rounds = [_report(slang__all=880.0), _report(slang__all=860.0), _report(slang__all=870.0)]
    refreshed = refreshed_baseline(baseline, current, rounds, ["slang/all"])
    assert medians(refreshed) == {"slang/all": 870.0, "scene/create": 100.0, "culling/query": 50.0}


def _cpus(tmp_path: Path, *governors: str) -> Path:
    for index, governor in enumerate(governors):
        folder = tmp_path / f"cpu{index}" / "cpufreq"
        folder.mkdir(parents=True)
        (folder / "scaling_governor").write_text(f"{governor}\n", encoding="utf-8")
    return tmp_path


def test_the_governors_are_read_per_cpu(tmp_path: Path) -> None:
    assert cpu_governors(_cpus(tmp_path, "performance", "schedutil")) == {"cpu0": "performance", "cpu1": "schedutil"}


def test_only_a_governor_other_than_performance_is_a_problem() -> None:
    assert governor_problem({}) is None
    assert governor_problem({"cpu0": "performance", "cpu1": "performance"}) is None
    problem = governor_problem({"cpu0": "schedutil", "cpu1": "performance", "cpu2": "schedutil"})
    assert problem is not None
    assert "schedutil (2 CPU)" in problem


def test_a_wrong_governor_stops_the_bench_in_ci_only(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    cpus = _cpus(tmp_path, "schedutil")
    monkeypatch.delenv("GITLAB_CI", raising=False)
    assert check_governors(cpus)
    monkeypatch.setenv("GITLAB_CI", "true")
    assert not check_governors(cpus)


def test_a_filter_lists_texts_separated_by_commas() -> None:
    assert filters_of("") == [""]
    assert filters_of("physics/, serialize/save,") == ["physics/", "serialize/save"]


def test_a_partial_run_keeps_the_baseline_of_the_other_benchmarks() -> None:
    merged = with_measured(_report(a__x=1.0, b__x=2.0), _report(b__x=3.0, c__x=4.0))

    assert medians(merged) == {"a/x": 1.0, "b/x": 3.0, "c/x": 4.0}


@pytest.fixture
def bench_tree(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> list[str]:
    """A tree with a baseline and an `owl_bench` that runs the benchmarks `physics/step` and `scene/create`."""
    from ci.actions import bench

    filters: list[str] = []

    def fake_run(command: list[str], cwd: Path) -> int:
        options = dict(option.removeprefix("--").split("=", 1) for option in command[1:])
        text = options.get("filter", "")
        filters.append(text)
        report = _report(physics__step=300.0, scene__create=100.0)
        report["results"] = [r for r in report["results"] if text in r["name"]]
        Path(options["json"]).write_text(json.dumps(report), encoding="utf-8")
        return 0

    baseline = tmp_path / "test" / "bench" / "baseline" / "linux-bench.json"
    baseline.parent.mkdir(parents=True)
    baseline.write_text(json.dumps(_report(physics__step=100.0, scene__create=100.0)), encoding="utf-8")
    (tmp_path / "bin").mkdir()
    (tmp_path / "bin" / "owl_bench").touch()
    monkeypatch.setattr(bench, "root", tmp_path)
    monkeypatch.setattr(bench, "run_command", fake_run)
    monkeypatch.setattr(bench, "check_governors", lambda: True)
    monkeypatch.setattr(PresetConfig, "get_build_dir", lambda self: tmp_path)
    return filters


def test_a_filtered_run_compares_only_what_it_measured(bench_tree: list[str]) -> None:
    preset = PresetConfig("linux-bench")
    assert Bench().run(preset, ["--filter="]) == 1
    assert Bench().run(preset, ["--filter=scene/"]) == 0
    assert Bench().run(preset, ["--filter=scene/,physics/"]) == 1
    assert Bench().run(preset, ["--filter=scene/,no_such_bench"]) == 1
    assert bench_tree[0] == ""


def test_a_filtered_calibration_proposes_a_whole_baseline(bench_tree: list[str], tmp_path: Path) -> None:
    preset = PresetConfig("linux-bench")
    assert Bench().run(preset, ["--calibrate=true", "--rounds=2", "--filter=physics/"]) == 0
    proposed = tmp_path / "output" / "bench" / "linux-bench.proposed-baseline.json"
    assert medians(json.loads(proposed.read_text(encoding="utf-8"))) == {"physics/step": 300.0, "scene/create": 100.0}
    assert bench_tree == ["physics/", "physics/"]
