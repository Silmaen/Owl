"""
The content tests a CI build job runs.

`test/unit/content_tests.txt` lists the export and scenario cases that cover no engine line the other tests miss: they
check a game, not the engine. CMake labels each `content` and `content_<project>`. Outside GitLab CI every one runs; a
merge request runs those of the projects its diff changes (all of them when the diff cannot be read, or when it changes
what every game uses); any other pipeline none. `OWL_CI_CONTENT_TESTS` overrides that: `true` runs them all,
`no-samples` all but those of the sample games (the slow suite plays these in release, where they cost a fraction).
"""

from __future__ import annotations

import os
import re
from pathlib import Path

from ci import root

CONTENT_TESTS_FILE = Path("test/unit/content_tests.txt")
"""The list of content tests, relative to the repository."""

NO_SAMPLES = "no-samples"
"""The `OWL_CI_CONTENT_TESTS` value of a Debug or sanitizer job: every content test but those of the sample games."""

ALL = "*"
"""What `content_project` answers for a file every game depends on."""

_SCENARIOS = "test/unit/scenarios/"
_EVERY_GAME = ("engine_assets/", "test/unit/export_tests/", "test/unit/CMakeLists.txt", str(CONTENT_TESTS_FILE))


def project_of_source(source: str) -> str:
    """
    The project of a scenario, from the path of its first `project:` or `scene:` line (the rule of
    `test/unit/CMakeLists.txt`).

    :param source: That path, as written in the scenario.
    :return: A sample name, `template_<name>`, `engine_demo`, `engine_mods` or `fixtures`.
    """
    if match := re.search(r"samples/([^/]+)", source):
        return match.group(1)
    if match := re.search(r"project_templates/([^/]+)", source):
        return f"template_{match.group(1)}"
    if "engine_demo" in source:
        return "engine_demo"
    if "engine_assets/" in source:
        return "engine_mods"
    return "fixtures"


def scenario_project(scenario: Path) -> str:
    """
    The project a scenario plays.

    :param scenario: The `.owltest` file.
    :return: Its project, `fixtures` when it names none.
    """
    for line in scenario.read_text(encoding="utf-8").splitlines():
        if line.startswith(("project:", "scene:")):
            return project_of_source(line.split(":", 1)[1].strip())
    return "fixtures"


def content_project(path: str, repository: Path = root) -> str | None:
    """
    The project whose content tests a changed file calls for.

    :param path: A repository-relative path of the diff.
    :param repository: The repository the scenarios are read from.
    :return: The project, `ALL` for a file every game depends on, None for engine code (covered by the other tests).
    """
    for prefix, name in (("samples/", ""), ("engine_assets/project_templates/", "template_")):
        if path.startswith(prefix) and "/" in path[len(prefix) :]:
            return name + path[len(prefix) :].split("/", 1)[0]
    if path.startswith("engine_demo/"):
        return "engine_demo"
    if path.startswith("engine_assets/mods/"):
        return "engine_mods"
    if path.startswith("test/unit/test_helper/assets/scenarios/"):
        return "fixtures"
    if path.startswith(_SCENARIOS) and path.endswith(".owltest"):
        scenario = repository / path
        return scenario_project(scenario) if scenario.is_file() else None
    if path.startswith(_EVERY_GAME):
        return ALL
    return None


def projects(repository: Path = root) -> set[str]:
    """
    Every project a content test may belong to.

    :param repository: The repository to read.
    :return: The samples, the templates, the Engine Demo, the engine mods and the fixtures.
    """
    found = {"engine_demo", "engine_mods", "fixtures"}
    found |= {folder.name for folder in (repository / "samples").glob("*") if folder.is_dir()}
    found |= {
        f"template_{folder.name}"
        for folder in (repository / "engine_assets" / "project_templates").glob("*")
        if folder.is_dir()
    }
    return found


def without_samples(repository: Path = root) -> set[str]:
    """
    Every project but the sample games.

    :param repository: The repository to read.
    :return: The templates, the Engine Demo, the engine mods and the fixtures.
    """
    return projects(repository) - {folder.name for folder in (repository / "samples").glob("*") if folder.is_dir()}


def projects_to_test(changes: list[str] | None, repository: Path = root) -> set[str] | None:
    """
    The projects whose content tests a merge request runs.

    :param changes: The files its diff changes, None when unknown.
    :param repository: The repository to read.
    :return: Their names, None for every project.
    """
    if changes is None:
        return None
    wanted: set[str] = set()
    for path in changes:
        project = content_project(path, repository)
        if project == ALL:
            return None
        if project is not None:
            wanted.add(project)
    return wanted


def label_exclude(tested: set[str] | None, repository: Path = root) -> str:
    """
    The CTest label regular expression that leaves out the content tests of the other projects.

    :param tested: The projects to test, None for every one.
    :param repository: The repository to read.
    :return: The expression, empty when every content test runs.
    """
    if tested is None:
        return ""
    others = sorted(projects(repository) - tested)
    return f"^content_({'|'.join(others)})$" if others else ""


def tested_projects() -> set[str] | None:
    """
    The projects whose content tests this job runs.

    :return: Their names, None for every project.
    """
    from ci.utils.gitlab import in_gitlab_ci, merge_request_changes

    wanted = os.environ.get("OWL_CI_CONTENT_TESTS", "").lower()
    if not in_gitlab_ci() or wanted == "true":
        return None
    if wanted == NO_SAMPLES:
        return without_samples()
    if os.environ.get("CI_MERGE_REQUEST_IID", ""):
        return projects_to_test(merge_request_changes())
    return set()
