"""Which content tests a build job runs (`ci.utils.content_tests`), and the list they come from."""

import re
from pathlib import Path

import pytest

from ci import root
from ci.utils import content_tests, gitlab
from ci.utils.content_tests import (
    ALL,
    content_project,
    label_exclude,
    projects,
    projects_to_test,
    tested_projects,
    without_samples,
)


@pytest.fixture
def repository(tmp_path: Path) -> Path:
    for folder in ("samples/breakout", "samples/sokoban", "engine_assets/project_templates/voxel", "engine_demo"):
        (tmp_path / folder).mkdir(parents=True)
    scenarios = tmp_path / "test" / "unit" / "scenarios"
    scenarios.mkdir(parents=True)
    (scenarios / "breakout_lose.owltest").write_text(
        "# A comment.\nscene: ../../../samples/breakout/scenes/level.owl\nproject: ../../../samples/breakout\n",
        encoding="utf-8",
    )
    (scenarios / "iso_town.owltest").write_text("scene: ../test_helper/assets/scenarios/town.owl\n", encoding="utf-8")
    return tmp_path


def test_a_changed_file_calls_for_the_content_tests_of_its_game(repository: Path) -> None:
    assert content_project("samples/breakout/scripts/ball.lua", repository) == "breakout"
    assert content_project("engine_assets/project_templates/voxel/scenes/main.owl", repository) == "template_voxel"
    assert content_project("engine_demo/scenes/hub.owl", repository) == "engine_demo"
    assert content_project("engine_assets/mods/mod_manager.owl", repository) == "engine_mods"
    assert content_project("test/unit/test_helper/assets/scenarios/town.owl", repository) == "fixtures"
    assert content_project("test/unit/scenarios/breakout_lose.owltest", repository) == "breakout"
    assert content_project("test/unit/scenarios/iso_town.owltest", repository) == "fixtures"


def test_what_every_game_uses_calls_for_them_all_and_engine_code_for_none(repository: Path) -> None:
    assert content_project("engine_assets/shaders/renderer2d/quad.slang", repository) == ALL
    assert content_project("test/unit/content_tests.txt", repository) == ALL
    assert content_project("test/unit/export_tests/GameExport_test.cpp", repository) == ALL
    assert content_project("source/owl/private/scene/Scene.cpp", repository) is None
    assert content_project("doc/pages/roadmap.md", repository) is None
    assert content_project("samples/README.md", repository) is None


def test_the_label_expression_leaves_out_the_untouched_games(repository: Path) -> None:
    assert projects(repository) == {"breakout", "sokoban", "template_voxel", "engine_demo", "engine_mods", "fixtures"}
    changes = ["samples/breakout/scenes/level.owl", "source/owl/private/app/Application.cpp"]
    tested = projects_to_test(changes, repository)
    assert tested == {"breakout"}
    expression = label_exclude(tested, repository)
    assert expression == "^content_(engine_demo|engine_mods|fixtures|sokoban|template_voxel)$"
    assert re.search(expression, "content_sokoban")
    assert not re.search(expression, "content_breakout")
    assert not re.search(expression, "content")
    assert label_exclude(None, repository) == ""
    assert label_exclude(projects(repository), repository) == ""


def test_a_job_without_the_samples_keeps_the_other_projects(repository: Path) -> None:
    assert without_samples(repository) == {"template_voxel", "engine_demo", "engine_mods", "fixtures"}
    assert label_exclude(without_samples(repository), repository) == "^content_(breakout|sokoban)$"


def test_an_unknown_diff_or_a_shared_file_runs_them_all(repository: Path) -> None:
    assert projects_to_test(None, repository) is None
    assert projects_to_test(["engine_assets/fonts/OpenSans-Regular.ttf"], repository) is None


def test_who_runs_which(monkeypatch: pytest.MonkeyPatch) -> None:
    for variable in ("GITLAB_CI", "CI_MERGE_REQUEST_IID", "OWL_CI_CONTENT_TESTS"):
        monkeypatch.delenv(variable, raising=False)
    assert tested_projects() is None, "outside CI, every test runs"
    monkeypatch.setenv("GITLAB_CI", "true")
    assert tested_projects() == set(), "a push pipeline leaves them to the nightly"
    monkeypatch.setenv("OWL_CI_CONTENT_TESTS", "true")
    assert tested_projects() is None, "the nightly runs them all"
    monkeypatch.setenv("OWL_CI_CONTENT_TESTS", "no-samples")
    assert tested_projects() == without_samples(), "a Debug or sanitizer job leaves the sample games to the slow suite"
    monkeypatch.delenv("OWL_CI_CONTENT_TESTS")
    monkeypatch.setenv("CI_MERGE_REQUEST_IID", "3")
    monkeypatch.setattr(gitlab, "merge_request_changes", lambda: None)
    assert tested_projects() is None, "a merge request whose diff cannot be read runs them all"
    monkeypatch.setattr(gitlab, "merge_request_changes", lambda: ["samples/sokoban/owl_project.yml"])
    assert tested_projects() == {"sokoban"}


def test_every_listed_test_exists() -> None:
    names = [
        line
        for line in (root / content_tests.CONTENT_TESTS_FILE).read_text(encoding="utf-8").splitlines()
        if line and not line.startswith("#")
    ]
    assert names == sorted(set(names)), "sorted, no duplicate"
    shipped = {folder.name for folder in (root / "samples").iterdir() if (folder / "owl_project.yml").is_file()}
    shipped |= {
        f"template_{folder.name}"
        for folder in (root / "engine_assets" / "project_templates").iterdir()
        if (folder / "owl_project.yml").is_file()
    }
    shipped.add("engine_demo")
    for name in names:
        if name.startswith("owl_scenario_"):
            scenario = root / "test" / "unit" / "scenarios" / f"{name.removeprefix('owl_scenario_')}.owltest"
            assert scenario.is_file(), name
        else:
            assert name.removeprefix("owl_export_tests_") in shipped, name


def test_merge_request_changes_reads_every_page(monkeypatch: pytest.MonkeyPatch) -> None:
    pages = {
        1: [{"old_path": f"a{i}", "new_path": f"a{i}"} for i in range(100)],
        2: [{"old_path": "old/name.lua", "new_path": "new/name.lua"}],
    }
    monkeypatch.setenv("CI_MERGE_REQUEST_IID", "12")
    monkeypatch.setattr(gitlab, "_api_get", lambda path: pages[int(path.rsplit("page=", 1)[1])])
    changes = gitlab.merge_request_changes()
    assert changes is not None and len(changes) == 102
    assert "old/name.lua" in changes and "new/name.lua" in changes
    monkeypatch.setattr(gitlab, "_api_get", lambda path: None)
    assert gitlab.merge_request_changes() is None
    monkeypatch.delenv("CI_MERGE_REQUEST_IID")
    assert gitlab.merge_request_changes() is None
