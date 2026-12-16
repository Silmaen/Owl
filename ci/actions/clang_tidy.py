"""
Action running clang-tidy over the project's translation units.

The analysis is driven from `compile_commands.json` of a configured tree rather
than hooked into the compiler through `CMAKE_CXX_CLANG_TIDY`, because that is
what makes the set of analysed translation units selectable. Two scopes:

* **full** — every C++ translation unit of the repository in `compile_commands.json`. Runs on
  `main`, on a manual run, and whenever the diff scope cannot be established
  with certainty.
* **diff** — only the translation units a merge request can change the verdict
  of: the `.cpp` files it touches, plus every `.cpp` that includes — directly
  or transitively — a header it touches. That closure is the complete include
  set of each object file: ninja's dependency database (`ninja -t deps`) when
  the tree was built, else `clang-scan-deps` over the compilation database
  (preprocessing only, seconds instead of a build), so a header edit is never
  missed because the `.cpp` consuming it lies outside the diff.

The diff base is the merge request's **merge base**, published by GitLab as
`CI_MERGE_REQUEST_DIFF_BASE_SHA` (the job clones the full history for it).
Diffing against the target branch's head instead would also pick up everything
that landed on `main` since the branch started, and report other people's
findings on this merge request.

Anything that makes the narrowing untrustworthy — no merge request, no merge
base, no git, no include closure, a merge base that does not configure, or a
change to the dependencies or to `.clang-tidy` itself — degrades to the full
scope. A CMake change adds the translation units whose compile command it
moves: the merge base is configured too and the two databases compared.
Narrowing is an optimisation; missing a finding is not an acceptable failure
mode.

Within the scope, a unit whose preprocessed text, compile command, checks and
configuration all match a run where it passed is not analysed again
(`ci.utils.analysis_cache`): the verdict of clang-tidy depends on nothing else.
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import time
from collections.abc import Iterator
from concurrent.futures import ThreadPoolExecutor
from logging import ERROR, INFO, WARNING
from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.analysis_cache import CACHE_DIR, VerdictCache, fetch_shared, tool_salt
from ci.utils.run import MODE_BY_COLOR, run_command

# Suffixes clang-tidy is invoked on. Mirrors what `CMAKE_CXX_CLANG_TIDY` used
# to cover: C++ translation units only.
TU_SUFFIXES: tuple[str, ...] = (".cpp", ".cc", ".cxx")

# Suffixes treated as "a header some translation unit may include".
HEADER_SUFFIXES: tuple[str, ...] = (".h", ".hpp", ".hxx", ".inl", ".ipp")

# How many selected translation units are named in the log before the list is
# summarised. The point is to show a reviewer what was analysed, which the first
# few dozen entries plus a count already do.
LISTED_UNITS: int = 40

# clang-tidy arguments per tool: the analyzer mode keeps only the Clang static
# analyzer checks and makes each of them an error.
TOOL_ARGS: dict[str, list[str]] = {
    "tidy": [],
    # optin.performance.Padding is a field-order suggestion, not a defect: it would
    # flag every translation unit including Scene.h and stays a performance topic.
    "analyzer": [
        "--checks=-*,clang-analyzer-*,-clang-analyzer-optin.performance.Padding",
        "--warnings-as-errors=clang-analyzer-*",
    ],
}
TOOL_LABELS: dict[str, str] = {"tidy": "clang-tidy", "analyzer": "clang static analyzer"}
# Code Quality report file of each tool, beside the other jobs' ones.
REPORT_NAMES: dict[str, str] = {"tidy": "clang-tidy", "analyzer": "static-analyzer"}

# Analyzer checks a unit is right to trip, per folder or file. Jolt's `EAllowedDOFs` is a bit mask: its `|` builds
# values with no enumerator, which the analyzer reports inside the Jolt header, where no `NOLINT` can reach. The
# analyzer set is given on the command line, which overrides any configuration file, so the exclusions are added here.
ANALYZER_EXCLUSIONS: dict[Path, tuple[str, ...]] = {
    root / "source" / "owl" / "private" / "physics" / "JoltWorld.cpp": (
        "clang-analyzer-optin.core.EnumCastOutOfRange",
    ),
}


# The tests stay out of the analyzer: clang-tidy covers them, and they are about 40 % of the units of a night.
ANALYZER_SKIPPED: tuple[Path, ...] = (root / "test",)

# Units analysed between two writes of the verdict cache: a job killed by its timeout keeps what it verified.
SAVE_EVERY: int = 50


def tool_scope(tool: str, units: set[Path]) -> set[Path]:
    """
    Keep the translation units a tool analyses.

    :param tool: ``tidy`` or ``analyzer``.
    :param units: The selected units.
    :return: The units, without the `ANALYZER_SKIPPED` folders for the analyzer.
    """
    if tool != "analyzer":
        return units
    return {unit for unit in units if not any(unit.is_relative_to(folder) for folder in ANALYZER_SKIPPED)}


def _time_budget(requested: str) -> float | None:
    """
    Read the ``--time_budget`` value.

    :param requested: Minutes; empty, ``0`` or invalid means no budget.
    :return: The budget in seconds, or None.
    """
    try:
        minutes = float(requested) if requested else 0.0
    except ValueError:
        log.warning(f"clang-tidy: ignoring invalid --time_budget={requested!r}.")
        return None
    return minutes * 60.0 if minutes > 0 else None


def tool_arguments(tool: str, source: Path) -> list[str]:
    """
    clang-tidy arguments selecting the check set of a tool for one translation unit.

    :param tool: ``tidy`` or ``analyzer``.
    :param source: The translation unit.
    :return: The arguments; analyzer runs also exclude the `ANALYZER_EXCLUSIONS` of the unit.
    """
    arguments = list(TOOL_ARGS[tool])
    if tool == "analyzer":
        for path, checks in ANALYZER_EXCLUSIONS.items():
            if path == source or path in source.parents:
                arguments[0] += "".join(f",-{check}" for check in checks)
    return arguments


# Repo-relative paths whose change invalidates the file-level mapping: dependency
# versions, their recipes and profiles, or the check list itself moved, so every
# translation unit needs re-analysing regardless of what else the diff touches.
FULL_SCOPE_FILES: tuple[str, ...] = (
    ".clang-tidy",
    "conanfile.py",
    "conan.lock",
)

# Same, as patterns: the local Conan recipes and profiles.
FULL_SCOPE_PATTERNS: tuple[re.Pattern[str], ...] = (re.compile(r"^conan/"),)

# The CMake inputs: their change reaches the translation units whose compile command it moves, found by
# configuring the merge base too and comparing the two compilation databases.
BUILD_INPUT_PATTERNS: tuple[re.Pattern[str], ...] = (
    re.compile(r"(?:^|/)CMakeLists\.txt$"),
    re.compile(r"\.cmake$"),
    re.compile(r"(?:^|/)CMakePresets[^/]*\.json$"),
)


def _rel(path: Path | str) -> str:
    """
    Repo-relative form of a path, for log lines.

    :param path: Absolute or already-relative path.
    :return: The path relative to the repository root when it lies inside it,
        its string form otherwise.
    """
    try:
        return str(Path(path).relative_to(root))
    except ValueError:
        return str(path)


def _norm(path: str, base: Path) -> str:
    """
    Absolute, `..`-free form of a path from a dependency file.

    `os.path.normpath` and not `Path.resolve()` on purpose: this runs on every
    line of a dependency dump (six figures on this project) and `resolve()` would
    make a `realpath` syscall for each. Both ends of every comparison go
    through this same function, so the two agree without needing symlinks
    expanded.

    :param path: Path as recorded by the compiler, absolute or relative to
        `base`.
    :param base: Directory a relative path is relative to (the build dir).
    :return: Normalised absolute path.
    """
    return os.path.normpath(path if os.path.isabs(path) else os.path.join(base, path))


# ────────────────────────────────────────────────────────────────────────────
# git
# ────────────────────────────────────────────────────────────────────────────


def _git(*args: str, quiet: bool = False) -> str | None:
    """
    Run a git command in the repository and capture its stdout.

    :param args: Arguments passed to git.
    :param quiet: Do not log anything when git exits non-zero (for probes whose
        failure is an expected answer rather than a problem).
    :return: The command's stdout, or None when git is missing or failed.
    """
    try:
        proc = subprocess.run(
            ["git", "-C", str(root), *args],
            capture_output=True,
            text=True,
        )
    except OSError as err:
        log.warning(f"clang-tidy: cannot run git ({err}).")
        return None
    if proc.returncode != 0:
        if not quiet:
            log.warning(f"clang-tidy: `git {' '.join(args)}` exited {proc.returncode}: {proc.stderr.strip()}")
        return None
    return proc.stdout


def _is_commit(ref: str) -> bool:
    """
    Tell whether a ref or SHA resolves to a commit present in this checkout.

    :param ref: Ref name or SHA.
    :return: True when the object is available locally.
    """
    out = _git("rev-parse", "--verify", "--quiet", f"{ref}^{{commit}}", quiet=True)
    return out is not None and out.strip() != ""


def _changed_files(base: str) -> list[str] | None:
    """
    List the files the current checkout changes with respect to `base`.

    Uses the three-dot form, so the comparison starts at the merge base of
    `base` and `HEAD` even if the checkout is a merge commit — a two-dot diff
    would then also report what came in from the target branch.

    :param base: Ref or SHA to compare against.
    :return: Repo-relative paths (deletions excluded), or None when git failed.
    """
    out = _git("diff", "--name-only", "--diff-filter=d", f"{base}...HEAD")
    if out is None:
        return None
    return [line.strip() for line in out.splitlines() if line.strip()]


# ────────────────────────────────────────────────────────────────────────────
# Translation units and their include closure
# ────────────────────────────────────────────────────────────────────────────


def _load_translation_units(build_dir: Path) -> dict[str, Path] | None:
    """
    Read `compile_commands.json` and map each object file to its source.

    :param build_dir: Configured build directory.
    :return: Object path (normalised, absolute) → source path, or None when the
        database is missing or unreadable.
    """
    database = build_dir / "compile_commands.json"
    if not database.is_file():
        log.error(
            f"clang-tidy: {_rel(database)} not found — configure the "
            "preset first (the compilation database is what drives the analysis)."
        )
        return None
    try:
        entries = json.loads(database.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as err:
        log.error(f"clang-tidy: cannot read {_rel(database)}: {err}")
        return None

    units: dict[str, Path] = {}
    build_root = build_dir.resolve()
    for entry in entries:
        directory = entry.get("directory", str(build_dir))
        source = Path(entry.get("file", ""))
        if source.suffix not in TU_SUFFIXES or not source.is_file():
            continue
        # Third-party sources compiled into the build (Conan cache, copied imgui backends) are not ours to analyse.
        resolved = (Path(directory) / source).resolve()
        if not resolved.is_relative_to(root) or resolved.is_relative_to(build_root):
            continue
        output = entry.get("output")
        if not output:
            continue
        units[_norm(output, Path(directory))] = source
    return units


def _ninja_dependencies(build_dir: Path) -> str | None:
    """
    Dump ninja's dependency database: the include list the compiler reported for every object built here.

    :param build_dir: Build directory holding `.ninja_deps`.
    :return: The `ninja -t deps` output, or None when it could not be produced.
    """
    ninja = shutil.which("ninja")
    if ninja is None:
        log.warning("clang-tidy: ninja not found in PATH.")
        return None
    try:
        proc = subprocess.run(
            [ninja, "-C", str(build_dir), "-t", "deps"],
            capture_output=True,
            text=True,
        )
    except OSError as err:
        log.warning(f"clang-tidy: cannot run `ninja -t deps` ({err}).")
        return None
    if proc.returncode != 0:
        log.warning(f"clang-tidy: `ninja -t deps` exited {proc.returncode}: {proc.stderr.strip()}")
        return None
    return proc.stdout


def _scan_deps_executable() -> str | None:
    """
    Locate `clang-scan-deps`: in PATH, else beside the real clang-tidy (the LLVM `bin/` folder).

    :return: The executable, or None when the image has none.
    """
    found = shutil.which("clang-scan-deps")
    if found is not None:
        return found
    tidy = shutil.which("clang-tidy")
    if tidy is None:
        return None
    sibling = Path(tidy).resolve().parent / "clang-scan-deps"
    return str(sibling) if sibling.is_file() else None


def _scanned_dependencies(build_dir: Path) -> str | None:
    """
    Compute every translation unit's include closure from the compilation database, without compiling.

    `clang-scan-deps` only preprocesses: a few seconds for the whole tree, where the build that fills
    `.ninja_deps` takes tens of minutes on a CI agent.

    :param build_dir: Configured build directory holding `compile_commands.json`.
    :return: The closures in Makefile form, or None when they could not be computed.
    """
    scanner = _scan_deps_executable()
    if scanner is None:
        log.warning("clang-tidy: clang-scan-deps not found beside clang-tidy.")
        return None
    try:
        proc = subprocess.run(
            [
                scanner,
                f"-compilation-database={build_dir / 'compile_commands.json'}",
                "-format=make",
                "-j",
                str(_available_cores()),
            ],
            capture_output=True,
            text=True,
        )
    except OSError as err:
        log.warning(f"clang-tidy: cannot run clang-scan-deps ({err}).")
        return None
    if proc.returncode != 0:
        log.warning(f"clang-tidy: clang-scan-deps exited {proc.returncode}: {proc.stderr.strip()[:2000]}")
        return None
    return proc.stdout


def _ninja_closures(text: str, build_dir: Path) -> Iterator[tuple[str, list[str]]]:
    """
    Split `ninja -t deps` output into (object, dependencies) pairs.

    :param text: The `ninja -t deps` output: an unindented object line, then one indented dependency per line.
    :param build_dir: Directory the relative paths are relative to.
    :return: Normalised object path and its raw dependency paths, per object.
    """
    current: str | None = None
    dependencies: list[str] = []
    for line in text.splitlines():
        if not line:
            continue
        if line[0] in " \t":
            dependencies.append(line.strip())
            continue
        if current is not None:
            yield current, dependencies
        current = _norm(line.split(":", 1)[0], build_dir)
        dependencies = []
    if current is not None:
        yield current, dependencies


def _make_closures(text: str, build_dir: Path) -> Iterator[tuple[str, list[str]]]:
    """
    Split Makefile dependency rules (`clang-scan-deps -format=make`) into (object, dependencies) pairs.

    :param text: Rules `object: dep dep \\` continued on indented lines; no path of the project holds a space.
    :param build_dir: Directory the relative paths are relative to.
    :return: Normalised object path and its raw dependency paths, per object.
    """
    current: str | None = None
    dependencies: list[str] = []
    for line in text.splitlines():
        if not line.strip():
            continue
        if line[0] not in " \t":
            if current is not None:
                yield current, dependencies
            target, _, line = line.partition(":")
            current = _norm(target.strip(), build_dir)
            dependencies = []
        dependencies.extend(token for token in line.split() if token != "\\")
    if current is not None:
        yield current, dependencies


def _dependent_objects(build_dir: Path, headers: set[str]) -> set[str] | None:
    """
    Find the object files whose include closure contains one of `headers`.

    The closure is the full transitive include list of every object: from ninja's dependency database when the
    preset was built, else from `clang-scan-deps` over the compilation database (a configured tree is enough).
    This is what catches a header change reaching a `.cpp` that the diff does not touch, including through
    several intermediate headers.

    :param build_dir: Configured (or built) build directory.
    :param headers: Normalised absolute paths of the changed headers.
    :return: Normalised absolute object paths, or None when no closure could be read (caller must then fall back
        to the full scope).
    """
    closures: Iterator[tuple[str, list[str]]]
    if (build_dir / ".ninja_deps").is_file():
        text = _ninja_dependencies(build_dir)
        if text is None:
            return None
        closures = _ninja_closures(text, build_dir)
    else:
        log.info("clang-tidy: no ninja dependency database, scanning the includes with clang-scan-deps.")
        text = _scanned_dependencies(build_dir)
        if text is None:
            return None
        closures = _make_closures(text, build_dir)
    return {obj for obj, dependencies in closures if any(_norm(path, build_dir) in headers for path in dependencies)}


# ────────────────────────────────────────────────────────────────────────────
# Scope resolution
# ────────────────────────────────────────────────────────────────────────────


def _forces_full_scope(path: str) -> bool:
    """
    Tell whether a changed file invalidates the per-file narrowing.

    :param path: Repo-relative path of a changed file.
    :return: True when every translation unit must be re-analysed.
    """
    if path in FULL_SCOPE_FILES:
        return True
    return any(pattern.search(path) for pattern in FULL_SCOPE_PATTERNS)


def _resolve_base(parsed: dict[str, str]) -> str | None:
    """
    Determine the commit the diff scope is computed against.

    Order: an explicit `--diff_base` (local use), then the merge request's merge
    base, then the target branch as a last resort — each candidate kept only if
    the commit is actually present in the checkout.

    :param parsed: Parsed extra arguments.
    :return: Ref or SHA to diff against, or None to run the full scope.
    """
    if parsed.get("full", "").lower() == "true":
        log.info("clang-tidy: --full requested, analysing every translation unit.")
        return None

    explicit = parsed.get("diff_base", "").strip()
    if explicit:
        if _is_commit(explicit):
            return explicit
        log.warning(
            f"clang-tidy: --diff_base='{explicit}' is not a commit in this checkout; falling back to the full scope."
        )
        return None

    if parsed.get("merge_request", "").strip() == "":
        log.info("clang-tidy: no merge request context, analysing every translation unit.")
        return None

    candidates: list[str] = []
    merge_base = parsed.get("merge_base", "").strip()
    if merge_base:
        candidates.append(merge_base)
    else:
        log.warning(
            "clang-tidy: merge request build with no merge base published "
            "(CI_MERGE_REQUEST_DIFF_BASE_SHA is empty) — deriving it locally "
            "from the target branch instead. "
            "That stays a merge-base comparison: the diff below uses the "
            "three-dot form, so git recomputes the divergence point itself."
        )
    target = parsed.get("target_branch", "").strip()
    if target:
        candidates += [f"origin/{target}", target]

    for candidate in candidates:
        if _is_commit(candidate):
            return candidate
        log.warning(f"clang-tidy: diff base '{candidate}' is not a commit in this checkout.")
    log.warning("clang-tidy: no usable diff base, falling back to the full scope.")
    return None


def _is_build_input(path: str) -> bool:
    """
    Tell whether a changed file is a CMake input, whose effect is measured on the compile commands.

    :param path: Repo-relative path of a changed file.
    :return: True for a `CMakeLists.txt`, a `*.cmake` module or a preset file.
    """
    return any(pattern.search(path) for pattern in BUILD_INPUT_PATTERNS)


def _compile_commands(build_dir: Path, replacements: list[tuple[str, str]]) -> dict[str, str] | None:
    """
    Read a compilation database as source → command, with paths rewritten so two trees compare.

    :param build_dir: Configured build directory.
    :param replacements: (old, new) prefixes applied in order to every source path and command.
    :return: Normalised source path → command line, or None when the database cannot be read.
    """
    try:
        entries = json.loads((build_dir / "compile_commands.json").read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as err:
        log.warning(f"clang-tidy: cannot read the compilation database of {_rel(build_dir)}: {err}")
        return None

    def rewrite(text: str) -> str:
        for old, new in replacements:
            text = text.replace(old, new)
        return text

    commands: dict[str, str] = {}
    for entry in entries:
        command = entry.get("command") or " ".join(entry.get("arguments", []))
        source = rewrite(_norm(entry.get("file", ""), Path(entry.get("directory", str(build_dir)))))
        commands[source] = rewrite(command)
    return commands


def _units_with_moved_commands(build_dir: Path, base: str, preset: PresetConfig) -> set[Path] | None:
    """
    Find the translation units whose compile command differs between the merge base and this tree.

    The merge base is checked out in a temporary worktree and configured with the same preset beside this build
    directory (`<build>.base`, so the paths derived from the build folder compare too); both are removed afterwards.

    :param build_dir: This tree's configured build directory.
    :param base: The merge base commit.
    :param preset: The analysed preset.
    :return: The sources whose command moved or that are new, or None when the base tree could not be configured
        (caller must then fall back to the full scope).
    """
    sources = build_dir.parent / "merge-base-sources"
    base_build = build_dir.with_name(f"{build_dir.name}.base")
    shutil.rmtree(base_build, ignore_errors=True)
    if sources.exists():
        _git("worktree", "remove", "--force", str(sources), quiet=True)
        shutil.rmtree(sources, ignore_errors=True)
    if _git("worktree", "add", "--detach", str(sources), base) is None:
        return None
    try:
        command = ["cmake", "--preset", preset.cmake_preset, "-S", str(sources), "-B", str(base_build)]
        if preset.cmake_generator:
            command += ["-G", preset.cmake_generator]
        log.info(f"clang-tidy: configuring the merge base {base[:12]} to compare the compile commands.")
        if run_command(command, detection_mode=MODE_BY_COLOR) != 0:
            log.warning("clang-tidy: the merge base does not configure.")
            return None
        before = _compile_commands(base_build, [(str(sources), str(root)), (str(base_build), str(build_dir))])
        after = _compile_commands(build_dir, [])
        if before is None or after is None:
            return None
    finally:
        _git("worktree", "remove", "--force", str(sources), quiet=True)
        shutil.rmtree(sources, ignore_errors=True)
        shutil.rmtree(base_build, ignore_errors=True)
    return {Path(source) for source, line in after.items() if before.get(source) != line}


def _select(
    units: dict[str, Path],
    base: str,
    build_dir: Path,
    preset: PresetConfig,
) -> set[Path] | None:
    """
    Narrow the translation units to those the diff can change the verdict of.

    :param units: Object path → source path, from the compilation database.
    :param base: Commit the diff is computed against.
    :param build_dir: Configured build directory (compilation database, include closures).
    :param preset: The analysed preset (to configure the merge base when a CMake input changed).
    :return: The selected sources, or None when the narrowing is not
        trustworthy and the caller must analyse everything.
    """
    changed = _changed_files(base)
    if changed is None:
        log.warning("clang-tidy: could not list the changed files.")
        return None
    if not changed:
        # A merge request always changes something, so an empty diff means the
        # base is not the one we think it is (a squashed or re-pointed branch,
        # a checkout that already contains the base). Analysing nothing would
        # silently pass the gate; analyse everything instead.
        log.warning(f"clang-tidy: no file changed against {base} — suspicious base.")
        return None

    log.info(f"clang-tidy: {len(changed)} file(s) changed against {base}.")
    forcing = [path for path in changed if _forces_full_scope(path)]
    if forcing:
        log.info(
            "clang-tidy: dependencies or check list changed "
            f"({', '.join(sorted(forcing))}) — analysing every translation unit."
        )
        return None

    sources = set(units.values())
    selected = {path for path in (root / entry for entry in changed) if path.suffix in TU_SUFFIXES and path in sources}
    build_inputs = sorted(path for path in changed if _is_build_input(path))
    if build_inputs:
        moved = _units_with_moved_commands(build_dir, base, preset)
        if moved is None:
            log.info(f"clang-tidy: build configuration changed ({', '.join(build_inputs)}) — analysing every unit.")
            return None
        moved &= sources
        log.info(f"clang-tidy: {', '.join(build_inputs)} changed the compile command of {len(moved)} unit(s).")
        selected |= moved
    headers = {_norm(str(root / entry), root) for entry in changed if Path(entry).suffix in HEADER_SUFFIXES}
    if not headers:
        return selected

    objects = _dependent_objects(build_dir, headers)
    if objects is None:
        return None
    if not objects:
        log.warning(
            "clang-tidy: none of the changed headers appears in any translation "
            "unit's include closure — nothing includes them in this preset "
            f"({', '.join(sorted(_rel(header) for header in headers))})."
        )
    selected |= {units[obj] for obj in objects if obj in units}
    return selected


# ────────────────────────────────────────────────────────────────────────────
# Running clang-tidy
# ────────────────────────────────────────────────────────────────────────────


def _log_level(line: str) -> int:
    """
    Map one clang-tidy output line to a log level.

    Keeps the GNU/clang diagnostic shape intact — the Code Quality report is
    built from the same lines — while giving the job log the level of each one.

    :param line: One line of clang-tidy output.
    :return: The logging level to emit it at.
    """
    if ": error:" in line or ": fatal error:" in line:
        return ERROR
    if ": warning:" in line:
        return WARNING
    return INFO


def _available_cores() -> int:
    """Return the number of cores this process may run on.

    The scheduler affinity mask is preferred over ``os.cpu_count()``: in a
    container or under ``taskset`` it is the number of cores actually usable.

    :return: The usable core count, at least 1.
    """
    if hasattr(os, "sched_getaffinity"):
        try:
            return max(1, len(os.sched_getaffinity(0)))
        except OSError:
            pass
    return os.cpu_count() or 1


def _job_count(requested: str) -> int:
    """Return the number of parallel clang-tidy processes to run.

    :param requested: The ``--jobs`` value; empty, ``0`` or invalid means one
        job per available core.
    :return: The job count, at least 1.
    """
    if requested:
        try:
            jobs = int(requested)
        except ValueError:
            log.warning(f"clang-tidy: ignoring invalid --jobs={requested!r}.")
            jobs = 0
        if jobs > 0:
            return jobs
    return _available_cores()


def _entries_by_source(build_dir: Path) -> dict[Path, dict]:
    """
    Read the compilation database as source → entry, the key `_load_translation_units` gives each source.

    :param build_dir: Configured build directory.
    :return: The entries; empty when the database cannot be read (no unit is then looked up in the cache).
    """
    try:
        entries = json.loads((build_dir / "compile_commands.json").read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return {}
    return {Path(entry.get("file", "")): entry for entry in entries}


def _verdict_cache(parsed: dict[str, str], executable: str, tool: str) -> VerdictCache | None:
    """
    Open the verdict cache of a tool, unless `--no_cache` asks for every unit to be analysed.

    :param parsed: Parsed extra arguments.
    :param executable: The clang-tidy executable.
    :param tool: ``tidy`` or ``analyzer``.
    :return: The cache, or None when it is turned off or its fingerprint cannot be computed.
    """
    if parsed.get("no_cache", "").lower() == "true":
        log.info("clang-tidy: --no_cache requested, analysing every selected unit.")
        return None
    salt = tool_salt(executable, TOOL_ARGS[tool])
    if salt is None:
        return None
    return VerdictCache(CACHE_DIR / f"{REPORT_NAMES[tool]}.json", salt)


def _analyse(executable: str, build_dir: Path, source: Path, tool_args: list[str]) -> tuple[Path, int, str]:
    """
    Run clang-tidy on a single translation unit.

    :param executable: clang-tidy executable.
    :param build_dir: Build directory holding the compilation database.
    :param source: Source file to analyse.
    :param tool_args: Extra clang-tidy arguments selecting the check set.
    :return: The source, clang-tidy's exit code, and its combined output.
    """
    command = [
        executable,
        "-p",
        str(build_dir),
        "--quiet",
        "-extra-arg=-Wno-unknown-warning-option",
        *tool_args,
        str(source),
    ]
    try:
        proc = subprocess.run(command, capture_output=True, text=True)
    except OSError as err:
        return source, 1, f"failed to run clang-tidy: {err}"
    return source, proc.returncode, proc.stdout + proc.stderr


# ────────────────────────────────────────────────────────────────────────────
# Action
# ────────────────────────────────────────────────────────────────────────────


class ClangTidy(BaseAction):
    """Run clang-tidy over the preset's translation units.

    Extra arguments (after ``--``):
      * ``--merge_request`` / ``--merge_base`` / ``--target_branch`` — the
        merge request context, wired in `.gitlab-ci.yml` from
        ``CI_MERGE_REQUEST_IID`` / ``CI_MERGE_REQUEST_DIFF_BASE_SHA`` /
        ``CI_MERGE_REQUEST_TARGET_BRANCH_NAME``. With a non-empty
        ``merge_request`` and a resolvable merge base, only the translation
        units the merge request can change the verdict of are analysed.
      * ``--diff_base=<ref>`` — analyse the diff against this ref instead.
        Meant for local use: ``-- --diff_base=main``.
      * ``--full`` — force the full scope even in a merge request.
      * ``--jobs=N`` — parallel clang-tidy processes (default: one per
        available core).
      * ``--tool=tidy|analyzer`` — ``tidy`` (default) runs the check set of
        ``.clang-tidy``; ``analyzer`` runs the same binary restricted to the
        Clang static analyzer checks (``clang-analyzer-*``), every finding an
        error.
      * ``--dry_run`` — list the translation units that would be analysed and
        stop. Cheap way to check the scoping without paying for the analysis.
      * ``--no_cache`` — analyse every selected unit, even one whose
        preprocessed text passed before (`ci.utils.analysis_cache`).
      * ``--shared_cache=<job>`` — in GitLab CI, add the verdict cache of the
        last job of that name on the default branch to the local one, so a
        job landing on another runner does not start empty.
      * ``--time_budget=<minutes>`` — start no unit after that time: the units
        left are reported and analysed by the next run, the verdicts already
        found are kept. A finding still fails the run.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """Analyse the preset's translation units with clang-tidy.

        :param preset: The preset to analyse. Must have been configured: the
            compilation database is the input (a built tree also brings ninja's
            dependency database, used for the diff scope instead of a scan).
        :param extra_args: Optional extra arguments. See the class docstring.
        :return: Exit code indicating success or failure.
        """
        parsed = self.parse_extra_args(extra_args)
        # The preset's `binaryDir` is relative to the source tree; every path
        # comparison below is against absolute paths from the compilation
        # database, so anchor it once here.
        build_dir = preset.get_build_dir()
        if not build_dir.is_absolute():
            build_dir = root / build_dir

        units = _load_translation_units(build_dir)
        if units is None:
            return 1
        if not units:
            log.error(f"clang-tidy: no C++ translation unit found in {_rel(build_dir)}.")
            return 1

        base = _resolve_base(parsed)
        selected: set[Path] | None = None
        if base is not None:
            selected = _select(units, base, build_dir, preset)
        if selected is None:
            selected = set(units.values())
            log.info(f"clang-tidy: full scope, {len(selected)} translation unit(s).")
        else:
            log.info(f"clang-tidy: diff scope, {len(selected)} of {len(set(units.values()))} translation unit(s):")
            listed = sorted(selected)
            for source in listed[:LISTED_UNITS]:
                log.info(f"  {_rel(source)}")
            if len(listed) > LISTED_UNITS:
                log.info(f"  ... and {len(listed) - LISTED_UNITS} more")

        tool = parsed.get("tool", "tidy").lower() or "tidy"
        if tool not in TOOL_ARGS:
            log.error(f"clang-tidy: unknown --tool={tool!r}, expected tidy or analyzer.")
            return 1
        scoped = tool_scope(tool, selected)
        if len(scoped) != len(selected):
            log.info(f"{TOOL_LABELS[tool]}: {len(selected) - len(scoped)} test unit(s) left to clang-tidy.")
            selected = scoped
        from ci.utils.code_quality import write_report

        if not selected:
            log.info("clang-tidy: nothing to analyse.")
            write_report(REPORT_NAMES[tool], f"clang-{tool}", [])
            return 0

        if parsed.get("dry_run", "").lower() == "true":
            log.info("clang-tidy: --dry_run requested, stopping before the analysis.")
            return 0

        executable = shutil.which("clang-tidy")
        if executable is None:
            log.error(
                "clang-tidy: executable not found in PATH. It belongs to the "
                "build image — do not install it on the host."
            )
            return 1

        jobs = _job_count(parsed.get("jobs", ""))
        cache = _verdict_cache(parsed, executable, tool)
        entries = _entries_by_source(build_dir) if cache is not None else {}
        if cache is not None and (shared_job := parsed.get("shared_cache", "")):
            shared = CACHE_DIR / f"{REPORT_NAMES[tool]}.shared.json"
            ref = os.environ.get("CI_DEFAULT_BRANCH", "main")
            if fetch_shared(shared_job, ref, f"output/analysis_cache/{REPORT_NAMES[tool]}.json", shared):
                log.info(f"{TOOL_LABELS[tool]}: {cache.merge(shared)} verdict(s) added from the shared cache.")
                shared.unlink(missing_ok=True)
        budget = _time_budget(parsed.get("time_budget", ""))
        deadline = time.monotonic() + budget if budget is not None else None

        def check(source: Path) -> tuple[Path, int, str, str]:
            arguments = tool_arguments(tool, source)
            fingerprint = None
            if cache is not None and source in entries:
                fingerprint = cache.fingerprint(entries[source], arguments)
                if cache.passed(fingerprint):
                    return source, 0, "", " (unchanged, passed before)"
            if deadline is not None and time.monotonic() > deadline:
                return source, 0, "", " (left for the next run)"
            source, status, output = _analyse(executable, build_dir, source, arguments)
            if cache is not None and status == 0 and not output.strip():
                cache.record(fingerprint)
            return source, status, output, ""

        ordered = sorted(selected)
        log.info(f"Running {executable} on {len(ordered)} translation unit(s) with {jobs} parallel job(s).")
        failed: list[Path] = []
        findings: list[str] = []
        left = 0
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            for index, (source, status, output, note) in enumerate(pool.map(check, ordered), start=1):
                log.info(f"[{index}/{len(ordered)}] {_rel(source)}{note}")
                left += note == " (left for the next run)"
                for line in output.splitlines():
                    if line.strip():
                        log.log(_log_level(line), line)
                        findings.append(line)
                if status != 0:
                    failed.append(source)
                if cache is not None and index % SAVE_EVERY == 0:
                    cache.save()
        write_report(REPORT_NAMES[tool], f"clang-{tool}", findings)
        if cache is not None:
            cache.save()
            log.info(f"{TOOL_LABELS[tool]}: {cache.hits} of {len(ordered)} unit(s) unchanged since they passed.")
        if left:
            log.warning(
                f"{TOOL_LABELS[tool]}: time budget of {parsed.get('time_budget')} min spent, {left} unit(s) left "
                "for the next run."
            )

        if failed:
            log.error(
                f"{TOOL_LABELS[tool]} reported findings in {len(failed)} translation unit(s): "
                f"{', '.join(_rel(source) for source in failed)}"
            )
            return 1
        log.info(f"{TOOL_LABELS[tool]}: no finding.")
        return 0
