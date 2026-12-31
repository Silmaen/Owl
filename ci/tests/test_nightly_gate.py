"""Child pipeline written by `NightlyGate`."""

import re

import pytest
import yaml

from ci.actions import nightly_gate
from ci.actions.nightly_gate import NightlyGate, nightly_pipeline
from ci.utils.preset import PresetConfig


def test_a_new_commit_gets_every_nightly_job_with_its_templates() -> None:
    pipeline = yaml.safe_load(nightly_pipeline(unchanged=False))

    assert ".build-linux" in pipeline
    assert {"linux-clang-debug", "slow-suite", "package-linux-x64", "package-windows-x64"} <= pipeline.keys()
    globals_ = ("variables", "default", "stages")
    jobs = {name: job for name, job in pipeline.items() if not name.startswith(".") and name not in globals_}
    assert all(pipeline[job["extends"]]["stage"] in pipeline["stages"] for job in jobs.values())


def test_a_quick_nightly_keeps_the_jobs_up_to_the_assembled_package() -> None:
    pipeline = yaml.safe_load(nightly_pipeline(unchanged=False, quick=True))

    globals_ = ("variables", "default", "stages")
    jobs = {name: job for name, job in pipeline.items() if not name.startswith(".") and name not in globals_}
    assert jobs.keys() == nightly_gate.QUICK_JOBS
    for job in jobs.values():
        needs = pipeline[job["extends"]].get("needs", [])
        assert all((need["job"] if isinstance(need, dict) else need) in jobs for need in needs)


def test_the_gate_reads_the_quick_scope(monkeypatch: pytest.MonkeyPatch, tmp_path) -> None:
    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    monkeypatch.setenv("CI_PIPELINE_SOURCE", "web")
    monkeypatch.setenv("NIGHTLY_SCOPE", "quick")
    monkeypatch.setattr(nightly_gate, "OUTPUT", tmp_path / "nightly.yml")

    assert NightlyGate().run(PresetConfig("linux-clang-release")) == 0
    pipeline = yaml.safe_load((tmp_path / "nightly.yml").read_text())
    assert "assemble-nest" in pipeline
    assert "slow-suite" not in pipeline


def test_a_release_tag_gets_the_quick_jobs(monkeypatch: pytest.MonkeyPatch, tmp_path) -> None:
    from ci.utils.publish import get_project_version

    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    monkeypatch.setenv("CI_PIPELINE_SOURCE", "push")
    monkeypatch.setenv("CI_COMMIT_TAG", get_project_version())
    monkeypatch.delenv("NIGHTLY_SCOPE", raising=False)
    monkeypatch.setattr(nightly_gate, "OUTPUT", tmp_path / "nightly.yml")

    assert NightlyGate().run(PresetConfig("linux-clang-release")) == 0
    pipeline = yaml.safe_load((tmp_path / "nightly.yml").read_text())
    assert "assemble-nest" in pipeline
    assert "slow-suite" not in pipeline


def test_a_tag_that_is_not_the_project_version_fails(monkeypatch: pytest.MonkeyPatch, tmp_path) -> None:
    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    monkeypatch.setenv("CI_COMMIT_TAG", "0.0.1")
    monkeypatch.setattr(nightly_gate, "OUTPUT", tmp_path / "nightly.yml")

    assert NightlyGate().run(PresetConfig("linux-clang-release")) == 1
    assert not (tmp_path / "nightly.yml").exists()


def test_an_unchanged_commit_gets_a_single_job() -> None:
    pipeline = yaml.safe_load(nightly_pipeline(unchanged=True))

    assert [name for name in pipeline if not name.startswith(".")] == ["unchanged"]


@pytest.mark.parametrize(
    ("last", "expected"), [("abc123", "unchanged"), ("def456", "slow-suite"), (None, "slow-suite")]
)
def test_the_gate_compares_with_the_last_nightly(
    monkeypatch: pytest.MonkeyPatch, tmp_path, last: str | None, expected: str
) -> None:
    from ci.utils import gitlab

    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    monkeypatch.setenv("CI_PIPELINE_SOURCE", "schedule")
    monkeypatch.setattr(gitlab, "last_scheduled_sha", lambda: last)
    monkeypatch.setattr(nightly_gate, "OUTPUT", tmp_path / "nightly.yml")

    assert NightlyGate().run(PresetConfig("linux-clang-release")) == 0
    assert expected in yaml.safe_load((tmp_path / "nightly.yml").read_text())


def test_a_nightly_run_by_hand_always_builds(monkeypatch: pytest.MonkeyPatch, tmp_path) -> None:
    from ci.utils import gitlab

    monkeypatch.setenv("CI_COMMIT_SHA", "abc123")
    monkeypatch.setenv("CI_PIPELINE_SOURCE", "web")
    monkeypatch.setattr(gitlab, "last_scheduled_sha", lambda: "abc123")
    monkeypatch.setattr(nightly_gate, "OUTPUT", tmp_path / "nightly.yml")

    assert NightlyGate().run(PresetConfig("linux-clang-release")) == 0
    assert "slow-suite" in yaml.safe_load((tmp_path / "nightly.yml").read_text())


def _merge_request_pipeline() -> dict:
    """The jobs of `.gitlab-ci.yml` with its includes, `!reference` read as a plain list."""
    from ci import root

    class Loader(yaml.SafeLoader):
        pass

    Loader.add_constructor("!reference", lambda loader, node: loader.construct_sequence(node))
    pipeline: dict = {}
    for name in ("ci/gitlab/templates.yml", "ci/gitlab/nightly-jobs.yml", ".gitlab-ci.yml"):
        pipeline.update(yaml.load((root / name).read_text(encoding="utf-8"), Loader=Loader))
    return pipeline


_GLOBALS = ("variables", "default", "stages")


def _jobs(pipeline: dict) -> dict:
    return {name: job for name, job in pipeline.items() if not name.startswith(".") and name not in _GLOBALS}


# The nightly jobs a ready merge request runs when it changes the C++.
_READY_ONLY = ("include-check", "web-release", "conan-package")

_CHAINS = (
    "smoke-web",
    "smoke-android",
    "smoke-windows-host",
    "smoke-arm64-host",
    "assemble-nest",
    "sample-catalog",
)
"""The jobs that read archives: ▶ on one starts the whole chain it needs, in a child pipeline."""


def test_a_merge_request_offers_every_nightly_job_on_its_play_button() -> None:
    pipeline = _merge_request_pipeline()
    nightly = yaml.safe_load(nightly_pipeline(unchanged=False))
    # The merge requests run these two already, scoped to their diff.
    offered = set(_jobs(nightly)) - {"clang-tidy", "bench"} - set(_READY_ONLY)
    assert set(_CHAINS) <= offered

    for job in offered - set(_CHAINS):
        # The job's own definition comes last, so its stage and `needs` win over the defaults of the ▶.
        assert pipeline[job]["extends"] == [".nightly-on-demand", f".night-{job}"]
        assert pipeline[f".night-{job}"]["stage"] in pipeline["stages"]


def test_a_ready_merge_request_runs_the_checks_that_broke_main_at_night() -> None:
    pipeline = _merge_request_pipeline()
    for job in _READY_ONLY:
        assert pipeline[job]["extends"] == [".ready-only", f".night-{job}"]
        assert pipeline[job]["needs"] == []


def _starts_by_hand(pipeline: dict, job: str, variables: dict[str, str]) -> bool:
    """Whether a pipeline run by hand on a branch starts a job by itself, from its `rules`."""

    def rules_of(name: str) -> list | None:
        spec = pipeline[name]
        if "rules" in spec:
            return spec["rules"]
        parents = spec.get("extends", [])
        for parent in reversed([parents] if isinstance(parents, str) else parents):
            if (found := rules_of(parent)) is not None:
                return found
        return None

    def flat(rules: list) -> list[dict]:
        return [
            leaf for rule in rules for leaf in (flat(pipeline[rule[0]][rule[1]]) if isinstance(rule, list) else [rule])
        ]

    values = {"CI_PIPELINE_SOURCE": "web", "CI_COMMIT_BRANCH": "Feature/x", "CI_DEFAULT_BRANCH": "main", **variables}

    def holds(condition: str) -> bool:
        code = re.sub(r"\$(\w+)", lambda name: f"values.get({name[1]!r}, '')", condition)
        code = re.sub(r"=~ /(.*?)/i?(?= |$)", r"in ()", code).replace("&&", "and").replace("||", "or")
        return bool(eval(code, {"values": values}))  # noqa: S307

    for rule in flat(rules_of(job) or []):
        if "if" not in rule or holds(rule["if"]):
            return rule.get("when", "on_success") in ("on_success", "always")
    return False


def test_a_bench_only_pipeline_runs_the_benchmarks_and_nothing_else() -> None:
    pipeline = _merge_request_pipeline()

    def started(**variables: str) -> set[str]:
        jobs = [job for job in _jobs(pipeline) if job not in ("include", "workflow")]
        return {job for job in jobs if _starts_by_hand(pipeline, job, variables)}

    assert started(BENCH_ONLY="true") == {"bench-by-hand"}
    assert started(BENCH_ONLY="true", BENCH_FILTER="physics/", NIGHTLY="true") == {"bench-by-hand"}
    assert pipeline["bench-by-hand"]["needs"] == []
    usual = started()
    assert {"code-style", "linux-clang-release", "bench"} <= usual
    assert "bench-by-hand" not in usual
    # A part of the benchmarks or a calibration never runs under the name whose success `Reuse` trusts.
    assert started(BENCH_CALIBRATE="true") == usual - {"bench"} | {"bench-by-hand"}
    assert started(BENCH_FILTER="physics/") == usual - {"bench"} | {"bench-by-hand"}
    assert started(NIGHTLY="true", BENCH_FILTER="physics/") == {"nightly-gate", "nightly"}


def test_a_chain_job_starts_its_whole_chain_in_a_child_pipeline_without_waiting_for_anything() -> None:
    pipeline = _merge_request_pipeline()
    nightly = yaml.safe_load(nightly_pipeline(unchanged=False))
    for job in _CHAINS:
        play = pipeline[job]
        assert play["extends"] == ".on-demand"
        assert play["needs"] == []
        assert play["stage"] == nightly[f".night-{job}"]["stage"]
        assert play["trigger"]["include"] == f"ci/gitlab/chain-{job}.yml"
        assert play["trigger"]["strategy"] == "depend"
        # The variables of the includes name `CI_PROJECT_DIR`, which this trigger job does not have.
        assert play["trigger"]["forward"] == {"yaml_variables": False}


def _closure(nightly: dict, job: str) -> set[str]:
    """The job and everything it needs, directly or not, as the nightly pipeline chains them."""
    found: set[str] = set()
    todo = [job]
    while todo:
        name = todo.pop()
        if name in found:
            continue
        found.add(name)
        todo += _needs(nightly[f".night-{name}"])
    return found


@pytest.mark.parametrize("job", _CHAINS)
def test_a_chain_runs_every_job_its_target_needs_and_only_those(job: str) -> None:
    from ci import root

    nightly = yaml.safe_load(nightly_pipeline(unchanged=False))
    chain = yaml.safe_load((root / "ci" / "gitlab" / f"chain-{job}.yml").read_text(encoding="utf-8"))
    chain_jobs = {
        name: spec for name, spec in chain.items() if not name.startswith(".") and name not in ("include", "stages")
    }
    assert set(chain_jobs) == _closure(nightly, job)
    assert [entry["local"] for entry in chain["include"]] == [
        "ci/gitlab/templates.yml",
        "ci/gitlab/nightly-jobs.yml",
        "ci/gitlab/chain-jobs.yml",
    ]
    used = {nightly[f".night-{name}"]["stage"] for name in chain_jobs}
    assert set(chain["stages"]) == used
    assert chain["stages"] == [stage for stage in nightly["stages"] if stage in used]
    for name, spec in chain_jobs.items():
        assert spec["extends"] == f".chain-{name}"


def _chain_definitions() -> dict:
    from ci import root

    return yaml.safe_load((root / "ci" / "gitlab" / "chain-jobs.yml").read_text(encoding="utf-8"))


def test_every_job_of_a_chain_has_its_chain_definition_and_only_the_archive_ones_restore() -> None:
    definitions = _chain_definitions()
    nightly = yaml.safe_load(nightly_pipeline(unchanged=False))
    names = set().union(*(_closure(nightly, job) for job in _CHAINS))
    assert {name.removeprefix(".chain-") for name in definitions if name != ".chain"} == names
    for name in names:
        spec = definitions[f".chain-{name}"]
        assert spec["extends"] == [".chain", f".night-{name}"]
        writes_archives = nightly[f".night-{name}"].get("variables", {}).get("OWL_CI_PACKAGE") == "true"
        # What builds archives puts back the ones an earlier job made; what plays or assembles always runs.
        assert (spec.get("variables", {}).get("OWL_CI_RESTORE") == "true") == writes_archives, name


def test_a_chain_job_has_rules_or_a_merge_request_would_leave_the_child_pipeline_empty() -> None:
    # In a merge request pipeline GitLab creates only the jobs that have `rules`, and the child pipeline inherits that:
    # the nightly jobs have none (they run on `main`), so the base of the chain gives them one. Without it GitLab
    # refuses the chain: "The resulting pipeline would have been empty".
    definitions = _chain_definitions()
    nightly = yaml.safe_load(nightly_pipeline(unchanged=False))
    assert definitions[".chain"]["rules"] == [{"when": "on_success"}]
    for name, spec in nightly.items():
        if name.startswith(".night-"):
            assert "rules" not in spec, f"{name} has rules of its own, which would override the ones of the chain"


def test_the_stages_run_from_the_builds_to_the_release_in_the_same_order_everywhere() -> None:
    merge_request = _merge_request_pipeline()["stages"]
    nightly = yaml.safe_load(nightly_pipeline(unchanged=False))["stages"]
    assert nightly == ["build", "analysis", "validation", "package", "smoke", "release"]
    assert merge_request[:2] == ["style", "build"]
    assert [stage for stage in merge_request if stage in nightly] == nightly


def _needs(job: dict) -> list[str]:
    return [need if isinstance(need, str) else need["job"] for need in job.get("needs", [])]


def test_each_chained_job_comes_in_a_later_stage_than_what_it_needs() -> None:
    pipeline = yaml.safe_load(nightly_pipeline(unchanged=False))
    jobs = _jobs(pipeline)
    stage_of = {name: pipeline[job["extends"]]["stage"] for name, job in jobs.items()}
    stage_of = {name: pipeline["stages"].index(stage) for name, stage in stage_of.items()}
    needs = {name: _needs(pipeline[job["extends"]]) for name, job in jobs.items()}
    chained = {name: wanted for name, wanted in needs.items() if wanted}
    assert {"smoke-web", "smoke-android", "assemble-nest"} <= chained.keys()
    for name, wanted in chained.items():
        for need in wanted:
            assert need in jobs, f"{name} needs {need}, which is not a job of the pipeline"
            assert stage_of[need] < stage_of[name], f"{name} needs {need}, in a later or the same stage"


def test_the_smoke_tests_read_what_the_package_jobs_write_and_gate_the_release() -> None:
    pipeline = yaml.safe_load(nightly_pipeline(unchanged=False))
    assert _needs(pipeline[".night-smoke-web"]) == ["package-linux-x64", "web-release"]
    assert _needs(pipeline[".night-smoke-android"]) == ["package-linux-x64", "android-arm64"]
    every_target = ["package-linux-x64", "package-linux-arm64", "package-windows-x64", "android-arm64", "web-release"]
    for host in ("windows", "arm64"):
        assert sorted(_needs(pipeline[f".night-smoke-{host}-host"])) == sorted(every_target)
    smoke = {"smoke-web", "smoke-android", "smoke-windows-host", "smoke-arm64-host"}
    assert smoke <= set(_needs(pipeline[".night-assemble-nest"]))
    # Every job that writes archives asks for them, so a merge request that plays one gets them.
    for name in ("package-linux-x64", "package-linux-arm64", "package-windows-x64", "android-arm64", "web-release"):
        assert pipeline[f".night-{name}"]["variables"]["OWL_CI_PACKAGE"] == "true"
        assert pipeline[f".night-{name}"]["stage"] == "package"


def test_each_job_sits_in_the_stage_of_its_family() -> None:
    pipeline = yaml.safe_load(nightly_pipeline(unchanged=False))
    jobs = _jobs(pipeline)
    stage_of = {name: pipeline[job["extends"]]["stage"] for name, job in jobs.items()}
    families = {
        "analysis": {
            "clang-tidy",
            "static-analyzer",
            "include-check",
            "sanitizer-thread",
            "sanitizer-undefined-behavior",
        },
        "build": {"linux-clang-debug"},
        "validation": {"slow-suite", "bench", "fuzz"},
        "package": {"package-linux-x64", "package-linux-arm64", "package-windows-x64", "android-arm64", "web-release"},
        "smoke": {"smoke-web", "smoke-android", "smoke-windows-host", "smoke-arm64-host"},
        "release": {"assemble-nest"},
    }
    for stage, names in families.items():
        for name in names:
            assert stage_of[name] == stage, name
    # Every job of the earlier stages starts at once: nothing waits for a whole stage.
    for name, job in jobs.items():
        if stage_of[name] in ("build", "analysis", "validation", "package"):
            assert pipeline[job["extends"]].get("needs") == [], name


def test_a_release_tag_pipeline_runs_only_the_nightly_gate_and_its_child() -> None:
    pipeline = _merge_request_pipeline()

    def rules_of(job: dict) -> list[dict] | None:
        """The rules of a job, else those of its last template that has some, every `!reference` expanded."""
        rules = job.get("rules")
        if rules is None:
            extends = job.get("extends", [])
            for parent in reversed([extends] if isinstance(extends, str) else extends):
                if (found := rules_of(pipeline[parent])) is not None:
                    return found
            return None
        flat: list[dict] = []
        for rule in rules:
            flat += (rules_of({"rules": pipeline[rule[0]][rule[1]]}) or []) if isinstance(rule, list) else [rule]
        return flat

    assert any("CI_COMMIT_TAG" in rule.get("if", "") for rule in pipeline["workflow"]["rules"])
    assert {"if": "$CI_COMMIT_TAG"} in pipeline[".nightly"]["rules"]
    for name, job in _jobs(pipeline).items():
        if name in ("nightly-gate", "nightly", "workflow") or ("stage" not in job and "extends" not in job):
            continue
        # The first rule a tag matches is a `when: never`.
        matching = (rule for rule in rules_of(job) or [] if "if" not in rule or "CI_COMMIT_TAG" in rule["if"])
        first = next(matching, {})
        assert first.get("when") == "never", name
