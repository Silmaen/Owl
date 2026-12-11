"""
Action writing the triage report of a nightly pipeline.
"""

import os

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig

REPORT = root / "output" / "nightly-triage.md"
"""The report, kept as an artifact of the job."""


def triage(jobs: list[dict]) -> tuple[list[dict], list[dict]]:
    """
    Sort the failed jobs of a pipeline.

    :param jobs: The jobs of the pipeline, as the GitLab API lists them.
    :return: The failures that block (to fix the next morning) and the unstable jobs (`allow_failure`), by name.
    """
    failed = [job for job in jobs if job.get("status") == "failed"]
    blocking = sorted((job for job in failed if not job.get("allow_failure")), key=lambda job: job.get("name", ""))
    unstable = sorted((job for job in failed if job.get("allow_failure")), key=lambda job: job.get("name", ""))
    return blocking, unstable


def report(blocking: list[dict], unstable: list[dict]) -> str:
    """
    The Markdown triage report.

    :param blocking: The failures that block.
    :param unstable: The unstable jobs that failed.
    :return: The report.
    """
    lines = ["# Nightly triage", ""]
    if not blocking and not unstable:
        lines.append("Every job passed.")
    for title, jobs in (("To fix", blocking), ("Unstable (allow_failure)", unstable)):
        if not jobs:
            continue
        lines += [f"## {title}", ""]
        lines += [f"- [{job.get('name', '?')}]({job.get('web_url', '')}) ({job.get('stage', '?')})" for job in jobs]
        lines.append("")
    return "\n".join(lines).rstrip() + "\n"


class NightlyTriage(BaseAction):
    """
    List the failed jobs of the nightly child pipeline in `output/nightly-triage.md`: the blocking failures, to fix
    the next morning, apart from the jobs marked unstable (`allow_failure: true` with the reason in a comment), which
    fail without making the nightly red. Run in the last stage of the nightly; it always passes.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Read the jobs of the running pipeline and write the report.
        :param preset: Unused, kept for the common action signature.
        :param extra_args: Optional extra arguments (unused).
        :return: Always 0.
        """
        from ci.utils.gitlab import _api_get

        pipeline = os.environ.get("CI_PIPELINE_ID", "")
        jobs = _api_get(f"pipelines/{pipeline}/jobs?per_page=100") if pipeline else None
        if not isinstance(jobs, list):
            log.warning("NightlyTriage: the jobs of the pipeline cannot be read, no report.")
            return 0
        blocking, unstable = triage(jobs)
        REPORT.parent.mkdir(parents=True, exist_ok=True)
        REPORT.write_text(report(blocking, unstable), encoding="utf-8")
        log.info(f"NightlyTriage: {len(blocking)} failure(s) to fix, {len(unstable)} unstable job(s) failed.")
        for job in blocking:
            log.error(f"NightlyTriage: to fix: {job.get('name')} ({job.get('web_url', '')}).")
        return 0
