"""
Action to run the libFuzzer targets (`owl_*_fuzzer`) for a fixed time each, several at once.

The preset must build them (`OWL_FUZZING=ON` with AddressSanitizer, e.g. `linux-fuzz`). Each fuzzer runs on
`output/fuzz/<fuzzer>/corpus`, kept between runs on the same agent, seeded from `test/fuzz/corpus/<fuzzer>/` when that
folder exists. A crash, a leak or a timeout leaves its input in `output/fuzz/<fuzzer>/artifacts/` and fails the
action; replay it with `bin/<fuzzer> <input>`.

The fuzzers run concurrently, and each one's output is captured and logged whole when it ends, so the lines of two
fuzzers never interleave. The failures are reported sorted by name.
"""

from __future__ import annotations

from collections.abc import Iterable
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.jobs import default_jobs
from ci.utils.run import run_command_capture_output
from ci.utils.secrets import redact, redact_command

DEFAULT_SECONDS = 300
FUZZER_GLOB = "owl_*_fuzzer"


def find_fuzzers(bin_dir: Path, only: str | None = None) -> list[Path]:
    """
    The fuzzer executables of a build.

    :param bin_dir: The `bin/` folder of the build.
    :param only: Keep only the fuzzer of this name (``owl_pack_reader_fuzzer``), if given.
    :return: The fuzzers, sorted by name.
    """
    found = sorted(p.resolve() for p in bin_dir.glob(FUZZER_GLOB) if p.is_file())
    return [p for p in found if only is None or p.name == only]


def fuzzer_command(binary: Path, work_dir: Path, seed_dir: Path, seconds: int) -> list[str]:
    """
    Command line running one fuzzer for a fixed time.

    :param binary: The fuzzer executable.
    :param work_dir: Its folder under `output/fuzz/` (corpus and artifacts).
    :param seed_dir: Its committed seed corpus, used only when the folder exists.
    :param seconds: Total fuzzing time.
    :return: The command, the growing corpus first so that new inputs are written there.
    """
    command = [
        str(binary),
        f"-max_total_time={seconds}",
        f"-artifact_prefix={work_dir / 'artifacts'}/",
        "-print_final_stats=1",
        str(work_dir / "corpus"),
    ]
    if seed_dir.is_dir():
        command.append(str(seed_dir))
    return command


def _run_one(binary: Path, work_root: Path, seed_root: Path, seconds: int) -> tuple[str, int, str]:
    """
    Run one fuzzer for its time, with its output captured.

    :param binary: The fuzzer executable.
    :param work_root: The folder holding one `<fuzzer>/` work folder per fuzzer.
    :param seed_root: The folder holding one seed corpus per fuzzer name.
    :param seconds: Total fuzzing time.
    :return: The fuzzer name, its exit code and its redacted output.
    """
    name = binary.name.removeprefix("owl_").removesuffix("_fuzzer")
    work_dir = work_root / binary.name
    (work_dir / "corpus").mkdir(parents=True, exist_ok=True)
    (work_dir / "artifacts").mkdir(parents=True, exist_ok=True)
    command = fuzzer_command(binary, work_dir, seed_root / name, seconds)
    log.info(f"Fuzz: running {redact_command(command)}")
    code, output = run_command_capture_output(command)
    return binary.name, code, redact(output)


def run_fuzzers(fuzzers: Iterable[Path], work_root: Path, seed_root: Path, seconds: int, jobs: int) -> list[str]:
    """
    Run every fuzzer, at most `jobs` at once, and log each one's output when it ends.

    A failing fuzzer does not stop the others: all of them run their time.

    :param fuzzers: The fuzzer executables.
    :param work_root: The folder holding one work folder per fuzzer (corpus and artifacts).
    :param seed_root: The folder holding one seed corpus per fuzzer name.
    :param seconds: Fuzzing time per fuzzer.
    :param jobs: Number of fuzzers run at once.
    :return: The names of the fuzzers that found a failing input, sorted.
    """
    failed: list[str] = []
    with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        pending = [pool.submit(_run_one, binary, work_root, seed_root, seconds) for binary in fuzzers]
        for future in as_completed(pending):
            name, code, output = future.result()
            log.info(f"Fuzz: output of {name}:")
            for line in output.splitlines():
                if line.strip():
                    log.info(f"  {line}")
            if code != 0:
                log.error(f"Fuzz: {name} found a failing input, see {work_root / name / 'artifacts'}.")
                failed.append(name)
    return sorted(failed)


class Fuzz(BaseAction):
    """Run every fuzzer of a preset for a fixed time, several at once.

    Extra arguments (after ``--``):
      * ``--time=<seconds>`` — fuzzing time per fuzzer, default 300;
      * ``--fuzzer=<name>`` — run only this fuzzer;
      * ``--jobs=<n>`` — number of fuzzers run at once, default the processors available.
    """

    def run(self, preset: PresetConfig, extra_args: list[str] | None = None) -> int:
        """Run the fuzzers.

        :param preset: A preset building the fuzzers.
        :param extra_args: Optional extra arguments, see the class docstring.
        :return: 0 when every fuzzer ran its time without finding anything, 1 otherwise or on failure.
        """
        args = self.parse_extra_args(extra_args)
        seconds = int(args.get("time", DEFAULT_SECONDS))
        jobs = max(1, int(args.get("jobs", default_jobs())))
        fuzzers = find_fuzzers(preset.get_build_dir() / "bin", args.get("fuzzer"))
        if not fuzzers:
            log.error(
                f"Fuzz: no {FUZZER_GLOB} in {preset.get_build_dir() / 'bin'}; build the preset with "
                f"OWL_FUZZING=ON first."
            )
            return 1
        log.info(f"Fuzz: {len(fuzzers)} fuzzer(s) for {seconds} s each, {min(jobs, len(fuzzers))} at once.")
        failed = run_fuzzers(fuzzers, root / "output" / "fuzz", root / "test" / "fuzz" / "corpus", seconds, jobs)
        if failed:
            log.error(f"Fuzz: {len(failed)} fuzzer(s) failed: {', '.join(failed)}.")
            return 1
        log.info(f"Fuzz: {len(fuzzers)} fuzzer(s), nothing found.")
        return 0
