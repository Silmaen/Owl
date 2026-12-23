"""
Action deciding whether the nightly pipeline has anything to build.
"""

import os

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig

TEMPLATES = root / "ci" / "gitlab" / "templates.yml"
"""The building blocks the nightly jobs extend: an artifact-generated pipeline cannot include the repository's files."""

JOBS = root / "ci" / "gitlab" / "nightly-jobs.yml"
"""What each nightly job does, as hidden jobs the nightly pipeline and the merge requests extend."""

NIGHTLY = root / "ci" / "gitlab" / "nightly.yml"
"""The nightly jobs, run as a child pipeline of the scheduled one."""

UNCHANGED = root / "ci" / "gitlab" / "nightly-unchanged.yml"
"""The child pipeline of a night with no new commit: a single job saying so (a child needs at least one)."""

OUTPUT = root / "output" / "nightly.yml"
"""The file the `nightly` trigger job includes."""

QUICK_JOBS = frozenset(
    {
        "package-linux-x64",
        "package-linux-arm64",
        "package-windows-x64",
        "android-arm64",
        "web-release",
        "smoke-web",
        "smoke-android",
        "smoke-windows-host",
        "smoke-arm64-host",
        "assemble-nest",
        "sample-catalog",
    }
)
"""The jobs of a quick nightly (`NIGHTLY_SCOPE` = `quick`): the packages up to the assembled Owl Nest, the samples."""


def quick_jobs(nightly: str) -> str:
    """
    Keep the stages and the quick jobs of the nightly jobs file.

    :param nightly: The text of `ci/gitlab/nightly.yml`: top-level keys, each with its indented body.
    :return: The same text without the jobs left out of a quick nightly.
    """
    kept: list[str] = []
    keep = True
    for line in nightly.splitlines():
        if line and not line[0].isspace() and not line.startswith("#"):
            name = line.split(":", 1)[0]
            keep = name == "stages" or name in QUICK_JOBS
        if keep:
            kept.append(line)
    return "\n".join(kept) + "\n"


def nightly_pipeline(unchanged: bool, quick: bool = False) -> str:
    """
    The child pipeline of tonight.

    :param unchanged: True when the commit already passed the last nightly.
    :param quick: True for the packages, smoke tests and release jobs only.
    :return: The YAML of the child pipeline: the templates, what the jobs do and the jobs, or the single no-change job.
    """
    if unchanged:
        return UNCHANGED.read_text(encoding="utf-8")
    jobs = NIGHTLY.read_text(encoding="utf-8")
    if quick:
        jobs = quick_jobs(jobs)
    return "\n".join([TEMPLATES.read_text(encoding="utf-8"), JOBS.read_text(encoding="utf-8"), jobs])


class NightlyGate(BaseAction):
    """
    Write the child pipeline of the scheduled pipeline: the nightly jobs when the default branch moved since the last
    successful nightly, else a single job saying there is nothing new. Run by hand, it always writes the nightly jobs,
    only the packages, smoke tests and release jobs when `NIGHTLY_SCOPE` is `quick`. A release tag `X.Y.Z` always
    gets the quick jobs, and fails when it is not the project version.

    A night without a reference (first nightly, no `OWL_GITLAB_API_TOKEN`, API unreachable) builds: skipping is an
    optimisation, missing a nightly is not.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Compare the commit with the last successful nightly and write `output/nightly.yml`.
        :param preset: Unused, kept for the common action signature.
        :param extra_args: Optional extra arguments (unused).
        :return: 0, or 1 for a release tag that is not the project version.
        """
        from ci.utils.gitlab import last_scheduled_sha
        from ci.utils.publish import get_project_version

        tag = os.environ.get("CI_COMMIT_TAG", "")
        if tag and tag != get_project_version():
            log.error(f"NightlyGate: tag {tag} is not the project version {get_project_version()} (CMakeLists.txt).")
            return 1
        commit = os.environ.get("CI_COMMIT_SHA", "")
        # A nightly run by hand always builds: it is there to check a branch.
        last = last_scheduled_sha() if os.environ.get("CI_PIPELINE_SOURCE", "schedule") == "schedule" else None
        unchanged = commit != "" and commit == last
        if unchanged:
            log.info(f"NightlyGate: {commit[:8]} already passed the last nightly, nothing to build.")
        else:
            log.info(f"NightlyGate: building {commit[:8] or 'HEAD'} (last nightly: {(last or 'none')[:8]}).")
        # A release tag publishes a commit whose nightly already passed: the packages are rebuilt, not rechecked.
        quick = tag != "" or os.environ.get("NIGHTLY_SCOPE", "full") == "quick"
        if quick and not unchanged:
            log.info(f"NightlyGate: quick scope, {len(QUICK_JOBS)} jobs.")
        OUTPUT.parent.mkdir(parents=True, exist_ok=True)
        OUTPUT.write_text(nightly_pipeline(unchanged, quick), encoding="utf-8")
        return 0
