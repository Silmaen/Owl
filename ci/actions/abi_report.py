"""
Action reporting the ABI changes of the engine library against a reference dump.

Informative only: a change, compatible or not, never fails the job (`doc/pages/api_stability.md` promises source
compatibility, not binary). Steps:

- `abidw` dumps the ABI of `libOwlEngine.so` from its debug information, restricted to the types of the public
  headers (`source/owl/public/`), to `output/abi/OwlEngine.abi.xz`, the file the next jobs compare with;
- the reference is `--reference=<file>` (`.abi` or `.abi.xz`), else the same file in the artifacts of the last
  successful job of the default branch named `--reference_job` (default: this job, `CI_JOB_NAME`);
- `abidiff` compares them, without the experimental API (`ci/abi_experimental.abignore`), into
  `output/abi/abi_report.txt`, its summary in the log.

The preset must build a shared engine with debug information (`linux-clang-debug`); without a reference, the dump
alone is written. Options (after `--`): `--reference=<file>`, `--reference_job=<name>`, `--output=<folder>`.
"""

from __future__ import annotations

import lzma
import os
import shutil
from dataclasses import dataclass
from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.preset import get_build_dir
from ci.utils.run import run_command, run_command_capture_output

DUMP_ARTIFACT = "output/abi/OwlEngine.abi.xz"
REPORT_ARTIFACT = "output/abi/abi_report.txt"
DUMP_NAME = Path(DUMP_ARTIFACT).name
REPORT_NAME = Path(REPORT_ARTIFACT).name
SUPPRESSIONS = root / "ci" / "abi_experimental.abignore"

# abidiff exit status bits (libabigail `abidiff_status`).
_ERROR = 1
_USAGE_ERROR = 2
_CHANGE = 4
_INCOMPATIBLE_CHANGE = 8


@dataclass(frozen=True)
class AbiVerdict:
    """What an `abidiff` exit status says."""

    failed: bool
    changed: bool
    incompatible: bool


def verdict(status: int) -> AbiVerdict:
    """
    Read the exit status of `abidiff`.

    :param status: Its exit status, a set of bits.
    :return: Whether the comparison failed, found a change, and whether a change certainly breaks the binary
        compatibility (a removed function or variable); a changed layout or enum is a change only.
    """
    return AbiVerdict(
        failed=bool(status & (_ERROR | _USAGE_ERROR)),
        changed=bool(status & (_CHANGE | _INCOMPATIBLE_CHANGE)),
        incompatible=bool(status & _INCOMPATIBLE_CHANGE),
    )


def summary(report: str) -> list[str]:
    """
    The summary lines of an `abidiff` report: the counts of removed, changed and added functions, variables and
    symbols.

    :param report: The report text.
    :return: Its lines holding `summary:`, stripped.
    """
    return [line.strip() for line in report.splitlines() if "summary:" in line]


def find_engine_library(build_dir: Path) -> Path | None:
    """
    The shared engine library of a build tree.

    :param build_dir: The build tree.
    :return: The path of `libOwlEngine.so` under `bin/` or `lib/`, None when the tree has none.
    """
    for folder in ("bin", "lib"):
        if (library := build_dir / folder / "libOwlEngine.so").is_file():
            return library
    return None


def expand_dump(source: Path, destination: Path) -> None:
    """
    Write the plain XML of an ABI dump.

    :param source: The dump, compressed with xz (`.xz`) or not.
    :param destination: The `.abi` file written.
    """
    if source.suffix == ".xz":
        with lzma.open(source, "rb") as compressed, destination.open("wb") as plain:
            shutil.copyfileobj(compressed, plain, 1 << 20)
    else:
        shutil.copyfile(source, destination)


class AbiReport(BaseAction):
    """
    Dump the ABI of the engine library and report its changes against a reference, without failing on any change.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Dump, fetch the reference, compare and log the summary.
        :param preset: A built preset with a shared engine and debug information.
        :param extra_args: Optional extra arguments, see the module docstring.
        :return: 0 whatever the changes; 1 when the library is missing or cannot be dumped.
        """
        args = self.parse_extra_args(extra_args)
        output = Path(args.get("output", str(root / "output" / "abi")))
        output.mkdir(parents=True, exist_ok=True)
        library = find_engine_library(get_build_dir(preset.cmake_preset))
        if library is None:
            log.error(f"AbiReport: no libOwlEngine.so in the {preset.cmake_preset} tree, build it first.")
            return 1
        current = output / "OwlEngine.abi"
        dump = [
            "abidw",
            "--headers-dir",
            str(root / "source" / "owl" / "public"),
            "--drop-private-types",
            "--no-show-locs",
            "--out-file",
            str(current),
            str(library),
        ]
        if run_command(dump) != 0 or not current.is_file():
            log.error(f"AbiReport: abidw cannot dump {library}.")
            return 1
        with current.open("rb") as plain, lzma.open(output / DUMP_NAME, "wb", preset=3) as compressed:
            shutil.copyfileobj(plain, compressed, 1 << 20)
        log.info(f"AbiReport: ABI of {library.name} dumped to {output / DUMP_NAME}.")

        reference = self._reference(args, output)
        if reference is None:
            current.unlink()
            return 0
        report = output / REPORT_NAME
        status, text = run_command_capture_output(
            ["abidiff", "--suppressions", str(SUPPRESSIONS), "--no-show-locs", str(reference), str(current)]
        )
        report.write_text(text, encoding="utf-8")
        reference.unlink()
        current.unlink()
        result = verdict(status)
        if result.failed:
            log.warning(f"AbiReport: abidiff failed (status {status}), no report.")
            return 0
        for line in summary(text):
            log.info(f"AbiReport: {line}")
        if result.incompatible:
            log.warning(f"AbiReport: functions or variables were removed (informative, report: {report}).")
        elif result.changed:
            log.warning(f"AbiReport: the ABI changed (informative, report: {report}).")
        else:
            log.info("AbiReport: no ABI change.")
        return 0

    @staticmethod
    def _reference(args: dict[str, str], output: Path) -> Path | None:
        """The plain reference dump, None when there is none."""
        from ci.utils.gitlab import download_reference_artifact

        reference = output / "reference.abi"
        if given := args.get("reference"):
            source = Path(given)
            if not source.is_file():
                log.warning(f"AbiReport: no reference file {source}, the dump alone is written.")
                return None
            expand_dump(source, reference)
            return reference
        job = args.get("reference_job") or os.environ.get("CI_JOB_NAME", "")
        if not job:
            log.info("AbiReport: no reference given, the dump alone is written.")
            return None
        downloaded = output / f"reference_{DUMP_NAME}"
        job_id = download_reference_artifact(job, DUMP_ARTIFACT, downloaded)
        if job_id is None:
            log.info(f"AbiReport: no dump of a recent {job} job of the default branch, the dump alone is written.")
            downloaded.unlink(missing_ok=True)
            return None
        expand_dump(downloaded, reference)
        downloaded.unlink()
        log.info(f"AbiReport: reference from job #{job_id} ({job}).")
        return reference
