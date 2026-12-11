"""The triage report of a nightly (`NightlyTriage`)."""

from ci.actions.nightly_triage import report, triage

JOBS = [
    {"name": "fuzz", "status": "failed", "allow_failure": True, "stage": "analysis", "web_url": "u/1"},
    {"name": "bench", "status": "failed", "allow_failure": False, "stage": "analysis", "web_url": "u/2"},
    {"name": "linux-clang-debug", "status": "success", "allow_failure": False, "stage": "build", "web_url": "u/3"},
]


def test_failures_and_unstable_jobs_are_apart() -> None:
    blocking, unstable = triage(JOBS)
    assert [job["name"] for job in blocking] == ["bench"]
    assert [job["name"] for job in unstable] == ["fuzz"]


def test_the_report_lists_both_and_a_green_night() -> None:
    text = report(*triage(JOBS))
    assert "## To fix" in text and "[bench](u/2)" in text
    assert "## Unstable (allow_failure)" in text and "[fuzz](u/1)" in text
    assert report([], []).strip().endswith("Every job passed.")
