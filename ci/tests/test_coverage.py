"""Coverage figures of a gcovr JSON summary and the drop gate."""

import pytest

from ci.actions.coverage import MAX_DROP, check_drop, coverage_dropped, coverage_statistics, raw_statistics


def test_lines_and_branches_become_percentages() -> None:
    stats = coverage_statistics({"line_covered": 750, "line_total": 1000, "branch_covered": 1, "branch_total": 4})

    assert stats["lines"] == 75.0
    assert stats["branches"] == 25.0


def test_an_empty_report_is_zero_not_a_division_error() -> None:
    assert coverage_statistics({})["lines"] == 0.0


def test_a_drop_beyond_the_margin_fails() -> None:
    assert coverage_dropped(80.0 - MAX_DROP - 0.01, 80.0)


def test_a_drop_within_the_margin_passes() -> None:
    assert not coverage_dropped(80.0 - MAX_DROP, 80.0)
    assert not coverage_dropped(85.0, 80.0)


def test_no_reference_never_fails() -> None:
    assert not coverage_dropped(0.0, None)


def test_the_raw_figures_split_the_backends_and_owl_nest() -> None:
    stats = raw_statistics(
        {
            "files": [
                {"filename": "source/owl/private/scene/Scene.cpp", "line_covered": 90, "line_total": 100},
                {"filename": "source/owl/private/renderer/vulkan/Device.cpp", "line_covered": 10, "line_total": 100},
                {"filename": "source/owlnest/sources/EditorLayer.cpp", "line_covered": 1, "line_total": 4},
            ]
        }
    )

    assert stats["engine"] == 50.0
    assert stats["backends"] == 10.0
    assert stats["nest"] == 25.0
    assert raw_statistics({})["engine"] == 0.0


def test_a_missing_token_fails_in_gitlab(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("GITLAB_CI", "true")
    monkeypatch.delenv("OWL_GITLAB_API_TOKEN", raising=False)
    assert check_drop(90.0) == 1
    monkeypatch.delenv("GITLAB_CI")
    assert check_drop(90.0) == 0
