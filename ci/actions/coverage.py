"""
Action to run the code coverage analysis (gcovr, configured by `gcovr.cfg`) and publish its line and branch figures.

The HTML report covers the engine without its platform backends (Vulkan, OpenGL, OpenAL, GLFW, devices), which the
headless tests cannot reach: the published percentage is that scope. GitLab reads it from the job log (the
`coverage:` pattern of `.gitlab-ci.yml`) and marks the covered lines of the merge request diff from the Cobertura
report. Inside GitLab CI the action fails when the line coverage drops more than `MAX_DROP` points below the last
successful job of the same name on the default branch, and when the token to read that reference is missing.

The raw figures (`gcovr-raw.cfg`: the whole engine with its backends, the backends alone and Owl Nest) are logged
next to it, read first since `gcovr.cfg` deletes the coverage files; they do not gate.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig

MAX_DROP = 1.0
"""Line coverage points a job may lose against its reference before it fails."""

BACKEND_PATTERN = re.compile(r"vulkan|opengl|openal|glfw|input/video|windows|linux|io/serial|io/video", re.IGNORECASE)
"""Files of the platform backends, which `gcovr.cfg` leaves out of the gate figure."""


def coverage_statistics(summary: dict) -> dict[str, float]:
    """
    Line and branch percentages of a gcovr JSON summary.

    :param summary: The parsed `--json-summary` document.
    :return: `lines` and `branches`, in percent.
    """
    stats: dict[str, float] = {}
    for kind, key in (("line", "lines"), ("branch", "branches")):
        covered = float(summary.get(f"{kind}_covered", 0))
        total = float(summary.get(f"{kind}_total", 0))
        stats[key] = 100.0 * covered / total if total > 0 else 0.0
    return stats


def coverage_dropped(current: float, reference: float | None) -> bool:
    """
    Tell whether a line coverage fell too far below its reference.

    :param current: The line coverage of this job, in percent.
    :param reference: The one of the last successful job on the default branch, None when there is none.
    :return: True when the drop exceeds `MAX_DROP` points.
    """
    return reference is not None and current < reference - MAX_DROP


def publish_summary(summary_file: Path) -> float:
    """
    Log the coverage figures of a gcovr JSON summary.

    The `lines: <n>%` line is the one the `coverage:` pattern of `.gitlab-ci.yml` reads.

    :param summary_file: The `--json-summary` file.
    :return: The line coverage, in percent.
    """
    stats = coverage_statistics(json.loads(summary_file.read_text(encoding="utf-8")))
    log.info(
        f"Coverage (engine without backends, gcovr.cfg): lines: {stats['lines']:.2f}%, "
        f"branches: {stats['branches']:.2f}%."
    )
    return stats["lines"]


def raw_statistics(summary: dict) -> dict[str, float]:
    """
    Line percentages of the parts of a raw gcovr JSON summary (`gcovr-raw.cfg`).

    :param summary: The parsed `--json-summary` document, with its `files`.
    :return: `engine` (all of `source/owl`, backends included), `backends` and `nest` (`source/owlnest`), in percent.
    """
    totals = {"engine": [0, 0], "backends": [0, 0], "nest": [0, 0]}
    for entry in summary.get("files", []):
        name = str(entry.get("filename", "")).replace("\\", "/")
        counts = (int(entry.get("line_covered", 0)), int(entry.get("line_total", 0)))
        parts = ["nest"] if "source/owlnest/" in name else ["engine"]
        if parts == ["engine"] and BACKEND_PATTERN.search(name):
            parts.append("backends")
        for part in parts:
            totals[part][0] += counts[0]
            totals[part][1] += counts[1]
    return {part: 100.0 * covered / total if total > 0 else 0.0 for part, (covered, total) in totals.items()}


def publish_raw_summary(summary_file: Path) -> None:
    """
    Log the raw coverage figures, worded so that the `coverage:` pattern of `.gitlab-ci.yml` does not read them.

    :param summary_file: The `--json-summary` file of the raw pass.
    """
    stats = raw_statistics(json.loads(summary_file.read_text(encoding="utf-8")))
    log.info(
        f"Coverage, raw (gcovr-raw.cfg): engine with backends {stats['engine']:.2f} %, "
        f"backends {stats['backends']:.2f} %, Owl Nest {stats['nest']:.2f} % of the lines."
    )


def check_drop(lines: float) -> int:
    """
    Compare the line coverage with the reference GitLab holds for this job.

    :param lines: The line coverage of this job, in percent.
    :return: 1 when it dropped too far or the token is missing in GitLab CI, else 0 (no reference or outside GitLab
        included).
    """
    import os

    from ci.utils.gitlab import TOKEN_VARIABLE, in_gitlab_ci, reference_coverage

    if not in_gitlab_ci():
        return 0
    if not os.environ.get(TOKEN_VARIABLE):
        log.error(f"Coverage: no {TOKEN_VARIABLE} to read the reference of the default branch: the gate cannot run.")
        return 1
    reference = reference_coverage()
    if reference is None:
        log.warning("Coverage: no reference on the default branch, drop not checked.")
        return 0
    log.info(f"Coverage: reference {reference:.2f}% (last successful job of the default branch).")
    if coverage_dropped(lines, reference):
        log.error(f"Coverage: lines dropped from {reference:.2f}% to {lines:.2f}%, more than {MAX_DROP:g} point.")
        return 1
    return 0


class Coverage(BaseAction):
    """
    Action to run code coverage analysis and check it against the reference of the default branch.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Executes the coverage analysis and checks the drop.
        :param preset: The preset to use for the action.
        :param extra_args: Optional extra arguments (unused).
        :return:  Exit code indicating success or failure.
        """
        log.info("Starting code coverage analysis...")
        try:
            # we only need to run gcovr, assuming tests have already been run with coverage flags
            from ci.utils.run import run_command

            gcov_executable = "gcov"
            if preset.compiler and "clang" in preset.compiler:
                gcov_executable = "llvm-cov gcov"
            coverage_dir = preset.get_build_dir() / "Coverage"
            summary_file = coverage_dir / "summary.json"
            raw_file = coverage_dir / "summary-raw.json"
            coverage_dir.mkdir(parents=True, exist_ok=True)
            # Raw figures first: the gate pass below deletes the coverage files it reads. They are informative, a
            # failed raw pass leaves the gate to run.
            if (
                run_command(
                    [
                        "gcovr",
                        "--config",
                        f"{root / 'gcovr-raw.cfg'}",
                        "-j",
                        "0",
                        "-r",
                        f"{root}",
                        "--gcov-executable",
                        f"{gcov_executable}",
                        "--gcov-ignore-parse-errors",
                        "suspicious_hits.warn_once_per_file",
                        "--json-summary",
                        f"{raw_file}",
                        f"{preset.get_build_dir()}",
                    ]
                )
                != 0
            ):
                log.warning("Coverage: the raw pass failed, no raw figures.")
            else:
                publish_raw_summary(raw_file)
            exit_code = run_command(
                [
                    "gcovr",
                    "-j",
                    "0",
                    "-r",
                    f"{root}",
                    "-o",
                    f"{coverage_dir / 'index.html'}",
                    # Read by GitLab to mark the covered lines on the merge request diff.
                    "--cobertura",
                    f"{coverage_dir / 'cobertura.xml'}",
                    "--gcov-executable",
                    f"{gcov_executable}",
                    "--gcov-ignore-parse-errors",
                    "suspicious_hits.warn_once_per_file",
                    "--json-summary",
                    f"{summary_file}",
                    # Only this tree's notes: another compiler's tree in the same checkout breaks gcov.
                    f"{preset.get_build_dir()}",
                ]
            )
            if exit_code != 0:
                log.error("Coverage analysis failed.")
                return exit_code
            return check_drop(publish_summary(summary_file))
        except Exception as e:
            log.error(f"Coverage analysis failed: {e}")
            return 1
