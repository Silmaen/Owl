"""
Code-style and documentation-quality gate for the Owl Engine.

This action **only inspects** the tree — it never rewrites anything. A failing
check means the developer must fix the source themselves.

Sub-checks (all on by default):

* **clang-format** dry-run on every C++ source / header — fails if any file
  would be reformatted.
* **typos** — runs `codespell` on every source / header / docs file.
* **comment-quality** — Doxygen comment hygiene that doxygen itself does not
  flag: `///` only allowed on single-line member/enum-value comments,
  `@brief` / parameter / return descriptions must end with a sentence
  terminator (`.`, `?`, `!`).
* **private-member-docs** — every `m_*` / `mp_*` / `s_*` / `g_*` field needs
  a `///` line above or `///<` inline.
* **cpp-style** — project-specific conventions that clang-format misses:
  banned `std::shared_ptr` / `std::make_shared` (use `shared<T>` / `mkShared<T>()`);
  banned class-name suffixes `*Service` / `*Helper` / `*Util`; `UI*` identifier
  prefix (must be `Ui*`); `enum class` (must be `enum struct`); blank-line
  rule after `OWL_PROFILE_FUNCTION()` / around `OWL_DIAG_PUSH/POP`; logging
  message format (`Subsystem: capitalized message ending with .`).
* **structural** — file header (`@file` tag, `Copyright (c) YYYY`); `OWL_API`
  warning for free functions in `source/owl/{public,private}` headers.
* **std-includes** — every file includes the standard header of each `std::`
  symbol (and `uint32_t` / `size_t`) it names, instead of relying on a
  transitive include (see `ci/utils/std_includes.py`). A `.cpp` may rely on
  its own header and on `owlpch.h`.
* **module-deps** — a public header includes only its own module and lower layers of the engine's layer stack
  (`ci/utils/module_deps.py`), so the public API stays acyclic; it includes no third-party header but EnTT
  (and imgui in `gui/`), the only ones the package provides.
* **test-assertions** — every `TEST` / `TEST_F` / `TEST_P` asserts something (gtest macro or an `expect…` /
  `assert…` / `check…` helper); a smoke test says so with `EXPECT_NO_THROW` (`ci/utils/test_assertions.py`).
* **nolint** — every check named by a `NOLINT(...)` marker is one `.clang-tidy` enables (`clang-tidy
  --list-checks`; static-analyzer checks always count), so no suppression is dead weight (`ci/utils/nolint.py`).
* **doc-identifiers** — every symbol, file or `OWL_*` option cited between backticks in `doc/pages` exists in the
  repository (the changelog, the roadmap and the design pages excepted; `ci/utils/doc_identifiers.py`).
* **ui-labels** — every button, menu or field the help names in bold is a label of Owl Nest
  (`ci/utils/ui_labels.py`).
* **mermaid** — every ```mermaid diagram of `doc/`, `README.md` and `CONTRIBUTING.md` is one the help renderer
  draws (`tools/doc/mermaid_svg.py`); the help bundle shows an error image in place of any other.
* **python** — `ruff check`, `ruff format --check`, `mypy` and the `ci/tests/` pytest suite on the CI's own
  code (`ci/`, `ci_action.py`),
  configured in `pyproject.toml` (see `ci/utils/python_lint.py`).
* **secrets** — every git-tracked text file is scanned for high-confidence
  credential shapes (private keys, GitHub / AWS / Slack tokens, passwords
  embedded in URLs), and a tracked `.env` fails outright. Only the kind and
  position of a finding are printed, never the matched text.

Doxygen is **deliberately not** run here — the project already has a separate
`Documentation` action that builds doxygen with `WARN_AS_ERROR=YES`.

Each sub-check can be disabled with extra args (`-- --no-<name>=true`):
`--no-format`, `--no-typos`, `--no-comment-quality`, `--no-doc-audit`,
`--no-cpp-style`, `--no-structural`, `--no-std-includes`, `--no-module-deps`, `--no-test-assertions`, `--no-nolint`,
`--no-doc-identifiers`, `--no-ui-labels`, `--no-mermaid`, `--no-python`, `--no-secrets`.

Every finding is reported through `_diag()` as a GNU/clang-style diagnostic —
`<repo-relative path>:<line>:<column>: error: <check>: <message>` — including
the ones clang-format and codespell produce themselves. The same lines are
written to the Code Quality report GitLab shows on the merge request
(`ci/utils/code_quality.py`); anything printed in another shape only ever
reaches the job log.
"""

from __future__ import annotations

import re
import shutil
import subprocess
from collections.abc import Iterable
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.jobs import default_jobs
from ci.utils.std_includes import audit_file, provided_to

# ────────────────────────────────────────────────────────────────────────────
# Source discovery
# ────────────────────────────────────────────────────────────────────────────

SOURCE_ROOTS: tuple[Path, ...] = (
    root / "source" / "owl" / "public",
    root / "source" / "owl" / "private",
    root / "source" / "owlnest" / "sources",
    root / "source" / "owlnest" / "runner",
    root / "source" / "owlnest" / "appimage_runtime",
    root / "test" / "unit",
    root / "test" / "bench",
)
"""Directories scanned by every sub-check that walks the tree."""

API_DOC_ROOTS: tuple[Path, ...] = tuple(r for r in SOURCE_ROOTS if r != root / "test" / "unit")
"""Directories whose comments are API documentation (comment-quality): every source root but the tests."""

CXX_EXTENSIONS: tuple[str, ...] = (".h", ".hpp", ".cpp", ".cc", ".cxx", ".inl")
"""File extensions inspected by `clang-format` and the cpp-style audit."""

HEADER_EXTENSIONS: tuple[str, ...] = (".h", ".hpp")
"""File extensions inspected by header-only audits."""

STD_INCLUDE_ROOTS: tuple[Path, ...] = (
    root / "source",
    root / "test" / "unit",
    root / "test" / "bench",
)
"""Directories scanned by the std-includes audit (tests and the runner included)."""

PCH_HEADER: Path = root / "source" / "owl" / "private" / "owlpch.h"
"""The engine's precompiled header: a `.cpp` that includes it may rely on its standard headers."""

DOC_ROOTS: tuple[Path, ...] = (
    root / "doc",
    root,  # README, CHANGELOG, ROADMAP, CONTRIBUTING at the root
)
"""Directories scanned by the typo check (in addition to source roots)."""


def _rel(path: Path | str) -> str:
    """
    Repo-relative POSIX path, as GitHub needs it. Already-relative paths are
    passed through, so a caller holding a `path.relative_to(root)` result can
    hand it over unchanged.
    """
    p = Path(path)
    try:
        return p.relative_to(root).as_posix()
    except ValueError:
        return p.as_posix()


_findings: list[str] = []
"""Every diagnostic `_diag()` printed during this run, for the Code Quality report."""


def _diag(
    path: Path | str,
    line: int,
    check: str,
    message: str,
    *,
    column: int = 1,
    level: str = "error",
) -> None:
    """
    Report one finding as a GNU/clang-style diagnostic:
    `<repo-relative path>:<line>:<column>: error: <check>: <message>`.

    The shape carries meaning beyond the log: every line is kept for the Code
    Quality report GitLab shows on the merge request. A finding printed in any
    other shape stays invisible outside the job log.

    :param path: File the finding is about, absolute or repo-relative.
    :param line: 1-based line number (use 1 for a whole-file finding).
    :param check: Sub-check name, kept as the first word of the message.
    :param message: What is wrong, on a single line.
    :param column: 1-based column, when the tool reports one.
    :param level: `error` (fails the gate) or `warning` (advisory only).
    """
    text = f"{_rel(path)}:{line}:{column}: {level}: {check}: {message}"
    _findings.append(text)
    if level == "warning":
        log.warning(text)
    else:
        log.error(text)


def _iter_sources(roots: Iterable[Path], extensions: tuple[str, ...]) -> list[Path]:
    """
    Walk the given roots and return every source file with one of `extensions`.
    Returned in deterministic (sorted) order so the report is stable.
    """
    out: list[Path] = []
    for r in roots:
        if not r.exists():
            # A missing root is a stale list, not an empty directory: say it instead of scanning nothing.
            raise FileNotFoundError(f"CodeStyle source root {r} does not exist")
        for path in sorted(r.rglob("*")):
            if path.is_file() and path.suffix in extensions:
                out.append(path)
    return out


# ────────────────────────────────────────────────────────────────────────────
# Sub-check 1 — clang-format dry-run
# ────────────────────────────────────────────────────────────────────────────


_TOOL_DIAG_RE = re.compile(
    r"^(?P<path>[^:]+):(?P<line>\d+):(?P<col>\d+):\s*(?:fatal error|error|warning|note)\s*:\s*(?P<msg>.+)$"
)
"""`clang-format --dry-run` output — a diagnostic with an absolute path."""

_CODESPELL_DIAG_RE = re.compile(r"^(?P<path>[^:]+):(?P<line>\d+):\s*(?P<msg>.+)$")
"""`codespell` output — `<path>:<line>: word ==> suggestion`, no column."""


def _check_clang_format() -> int:
    """
    Run `clang-format --dry-run --Werror` on every C++ source, in batches run at once. Returns 0 when
    every file is already formatted, or a non-zero count of failing batches.
    """
    log.info("code-style: clang-format dry-run...")
    if shutil.which("clang-format") is None:
        log.error("[clang-format] tool not found in PATH")
        return 1
    files = _iter_sources(SOURCE_ROOTS, CXX_EXTENSIONS)
    if not files:
        log.warning("[clang-format] no C++ sources discovered")
        return 0
    batch_size = 32
    batches = [[str(p) for p in files[i : i + batch_size]] for i in range(0, len(files), batch_size)]
    # The batches run at once, as many as the processors of the affinity mask; `map` yields them in batch order,
    # so the diagnostics are reported from this thread in file order.
    with ThreadPoolExecutor(max_workers=min(len(batches), default_jobs())) as pool:
        results = list(
            pool.map(
                lambda chunk: subprocess.run(
                    ["clang-format", "--dry-run", "--Werror", *chunk],
                    cwd=str(root),
                    capture_output=True,
                    text=True,
                ),
                batches,
            )
        )
    failures = 0
    for result in results:
        if result.returncode != 0:
            for line in (result.stderr or "").splitlines():
                if not line.strip():
                    continue
                # clang-format already speaks the diagnostic shape, but with an
                # absolute path — re-emit it repo-relative so the annotation
                # lands on a file GitHub knows.
                if m := _TOOL_DIAG_RE.match(line):
                    _diag(
                        m["path"],
                        int(m["line"]),
                        "clang-format",
                        m["msg"],
                        column=int(m["col"]),
                    )
                else:
                    log.error(f"clang-format: {line}")
            failures += 1
    return failures


# ────────────────────────────────────────────────────────────────────────────
# Sub-check 2 — codespell (typos)
# ────────────────────────────────────────────────────────────────────────────


def _resolve_codespell_command() -> list[str] | None:
    """
    Find codespell across the three deployment scenarios:

    1. `codespell` is on `PATH` (developer ran us via `poetry run …`).
    2. The `codespell` script lives next to `sys.executable` (we're already
       inside the poetry venv but `PATH` was scrubbed by the parent shell).
    3. Codespell is importable as `codespell_lib`, in which case we invoke
       it via `python -m codespell_lib` — same effect, no script needed.

    Returns the `argv[0..]` list, or `None` if codespell really isn't
    reachable from the current interpreter.
    """
    import sys

    if (path := shutil.which("codespell")) is not None:
        return [path]
    sibling = Path(sys.executable).parent / "codespell"
    if sibling.exists():
        return [str(sibling)]
    sibling_exe = Path(sys.executable).parent / "codespell.exe"
    if sibling_exe.exists():
        return [str(sibling_exe)]
    try:
        import codespell_lib  # noqa: F401  (probe only)

        return [sys.executable, "-m", "codespell_lib"]
    except ImportError:
        return None


def _check_typos() -> int:
    """
    Run `codespell` over the source + docs trees. Use a project-local ignore
    file so legitimate identifiers don't trip the dictionary.
    """
    log.info("code-style: codespell typo scan...")
    base_cmd = _resolve_codespell_command()
    if base_cmd is None:
        log.warning(
            "codespell: tool not reachable from this interpreter — run via "
            "`poetry run python ci_action.py …` or `poetry sync` first"
        )
        return 0
    targets: list[str] = []
    for r in SOURCE_ROOTS:
        if r.exists():
            targets.append(str(r))
    docs_dir = root / "doc"
    if docs_dir.exists():
        targets.append(str(docs_dir))
    for f in ("README.md", "CHANGELOG.md", "ROADMAP.md", "CONTRIBUTING.md"):
        p = root / f
        if p.exists():
            targets.append(str(p))
    if not targets:
        return 0
    cmd = [*base_cmd, "--quiet-level=2"]
    ignore_words = root / "ci" / "codespell-ignore-words.txt"
    if ignore_words.exists():
        cmd += [f"--ignore-words={ignore_words}"]
    cmd += targets
    result = subprocess.run(cmd, cwd=str(root), capture_output=True, text=True)
    misses = 0
    for line in (result.stdout or "").splitlines():
        if not line.strip():
            continue
        if m := _CODESPELL_DIAG_RE.match(line):
            _diag(m["path"], int(m["line"]), "codespell", m["msg"])
        else:
            log.error(f"codespell: {line}")
        misses += 1
    return misses


# ────────────────────────────────────────────────────────────────────────────
# Sub-check 3 — comment quality (`///` discipline + sentence punctuation)
# ────────────────────────────────────────────────────────────────────────────


# Match a `/**` block — captures everything up to the closing `*/`.
_DOXY_BLOCK_RE = re.compile(r"/\*\*(?!/)(?P<body>.*?)\*/", re.DOTALL)
_TRIPLE_SLASH_LINE_RE = re.compile(r"^\s*///(?!<)(?!\s*$).*$")
# A plain `/* */` block comment (excludes the Doxygen `/** */` form).
_PLAIN_BLOCK_RE = re.compile(r"/\*(?!\*).*?\*/", re.DOTALL)
# A `///` or `///<` Doxygen comment on its own line.
_TRIPLE_SLASH_ANY_RE = re.compile(r"^\s*///")
_CPP_EXTENSIONS = {".cpp", ".cc", ".cxx", ".inl"}
# A description "sentence" lives on a `* word ...` line inside a `/** */`.
_DOC_PROSE_LINE_RE = re.compile(r"^\s*\*\s*(?P<text>[^@\s].*?)\s*$")

# Detect a function declaration line. Heuristic: contains a `(` followed by a
# matching `)`, ends with `;` or `{` (or `= ...;`), and is not an obvious
# declaration of a local variable / member field (no `=` before the `(`).
# Also covers trailing-return-type form `auto name(...) -> T`.
_FUNCTION_DECL_RE = re.compile(
    r"^[^/=]*?\b\w+\s*\([^;]*\)\s*"
    r"(?:const\s*|noexcept\s*|override\s*|final\s*|=\s*default\s*|=\s*delete\s*|=\s*0\s*)*"
    r"(?:->[^;{]+)?\s*[;{]"
)
# Pull the return type out of a function declaration so we can detect `void`.
# Anchored on `)` (followed by optional cv-/noexcept-qualifiers) so an arrow
# operator in a body expression (e.g. `m_x->doThing()`) cannot be misread as
# a trailing return type.
_RETURN_TRAILING_RE = re.compile(r"\)\s*(?:const\s*|noexcept\s*|override\s*|final\s*)*->\s*([^;{]+?)\s*[;{]")
# Specifiers consumed BEFORE looking for the leading return type. Matched as a
# greedy block so a token like `explicit` can never be mistaken for the type.
# `OWL_API` (and conventional `*_API` export macros) are also accepted in
# leading position; they can also sit between the return type and the
# function name and are stripped from `_API_MACRO_RE` after capture.
_LEADING_SPECIFIERS_RE = re.compile(
    r"^\s*(?:\[\[[^\]]+\]\]\s*|explicit\s+|virtual\s+|inline\s+|constexpr\s+|"
    r"static\s+|friend\s+|extern\s+|noexcept\s+|OWL_API\s+|[A-Z][A-Z0-9_]+_API\s+)+"
)
# A function pointer type of a C interface: `typedef int (*Name)(args);` returns `int`.
_FUNCTION_POINTER_TYPEDEF_RE = re.compile(r"^\s*typedef\s+(?P<ret>[\w:<>,&\*\s]+?)\s*\(\s*\*")
_RETURN_LEADING_RE = re.compile(r"^\s*(?P<ret>[\w:<>,&\*\s]+?)\s+\w+\s*\(")
# Strip export-macro tokens that happen to be captured inside the return type
# (e.g. `void OWL_API foo(...)` → captured `ret = "void OWL_API"`).
_API_MACRO_RE = re.compile(r"\b(?:OWL_API|[A-Z][A-Z0-9_]+_API)\b")


def _check_comment_quality() -> int:
    """
    Five checks:

    1. **`///` discipline** — `///` is reserved for single-line comments. Two
       or more consecutive `///` lines on member declarations are an
       anti-pattern (use `/** ... */` instead).
    2. **Sentence punctuation** — the last prose line of a `/** ... */`
       description must end with `.`, `?`, or `!`. Single-fragment / short
       declarations (less than 16 chars) are tolerated.
    3. **Function comment style** — a function declaration must be documented
       with a `/** ... */` block, never with a `///` line above it.
    4. **Missing `@return`** — when a `/** ... */` block sits above a
       function with a non-`void` return type, the block must contain a
       `@return` tag.
    5. **`@brief` on its own line** — `@brief` must NOT carry text on the
       same line. The description belongs on the next line indented one
       extra space after the `*`.

    Helpers in an anonymous namespace (`namespace { ... }`) and `static`
    free functions inside a `.cpp` are skipped — they're translation-unit
    locals and don't need to be documented.
    """
    log.info("code-style: comment-quality audit...")
    issues = 0
    for path in _iter_sources(API_DOC_ROOTS, CXX_EXTENSIONS):
        text = path.read_text(errors="replace")
        lines = text.splitlines()

        # --- check 1: consecutive `///` lines outside `/** */` blocks
        block_ranges: list[tuple[int, int]] = []
        for m in _DOXY_BLOCK_RE.finditer(text):
            block_ranges.append((m.start(), m.end()))

        def _in_doxy_block(byte_offset: int) -> bool:
            return any(s <= byte_offset < e for s, e in block_ranges)

        offset = 0
        run_start = -1
        for i, line in enumerate(lines):
            line_offset = offset
            offset += len(line) + 1  # +1 for newline
            in_block = _in_doxy_block(line_offset)
            if not in_block and _TRIPLE_SLASH_LINE_RE.match(line):
                if run_start == -1:
                    run_start = i
            else:
                if run_start != -1 and i - run_start >= 2:
                    _diag(
                        path,
                        run_start + 1,
                        "slash-discipline",
                        f"`///` block spans {i - run_start} lines — use `/** */`",
                    )
                    issues += 1
                run_start = -1
        if run_start != -1 and len(lines) - run_start >= 2:
            _diag(
                path,
                run_start + 1,
                "slash-discipline",
                f"`///` block spans {len(lines) - run_start} lines — use `/** */`",
            )
            issues += 1

        # --- check 5: `@brief` must be on its own line
        for m in _DOXY_BLOCK_RE.finditer(text):
            body = m.group("body")
            block_offset = m.start()
            block_line_index = text.count("\n", 0, block_offset)
            for offset, raw in enumerate(body.splitlines()):
                stripped = raw.strip().lstrip("*").strip()
                if not stripped.startswith("@brief"):
                    continue
                rest = stripped[len("@brief") :].lstrip()
                if rest:
                    _diag(
                        path,
                        block_line_index + offset + 1,
                        "brief-on-own-line",
                        "`@brief` carries text on the same line — content must "
                        "go on the next line indented one extra space",
                    )
                    issues += 1

        # --- check 2: sentence-terminator on `/** */` blocks
        for m in _DOXY_BLOCK_RE.finditer(text):
            body = m.group("body")
            block_lines = body.splitlines()
            # Group prose into "paragraphs" — every sequence of non-tag
            # `* word ...` lines forms one logical sentence whose final char
            # must be a terminator.
            paragraph: list[str] = []
            block_offset = m.start()
            block_line_index = text.count("\n", 0, block_offset)

            def _flush_paragraph() -> int:
                nonlocal issues
                if not paragraph:
                    return 0
                joined = " ".join(paragraph).strip()
                # Allow short / fragmentary descriptions.
                if len(joined) < 16:
                    return 0
                if joined.endswith((".", "?", "!", ":", ";")):
                    return 0
                # Skip fenced lists like `- foo`.
                if joined.startswith(("- ", "* ", "1. ")):
                    return 0
                _diag(
                    path,
                    block_line_index + 1,
                    "doc-punct",
                    f"comment paragraph does not end with `.`: {joined[:80]}",
                )
                issues += 1
                return 1

            for raw in block_lines:
                stripped = raw.strip().lstrip("*").strip()
                if not stripped:
                    _flush_paragraph()
                    paragraph = []
                    continue
                if stripped.startswith("@"):
                    # Tag line: also describe its tail prose.
                    # `@brief Foo bar` / `@param[in] iX something something`.
                    _flush_paragraph()
                    paragraph = []
                    # Collect the tag's description into a fresh paragraph.
                    tag_text = re.sub(r"^@\w+(\[[^\]]+\])?\s*\S*\s*", "", stripped, count=1)
                    # `@brief` on its own line (project rule) — text is on the next line.
                    if tag_text:
                        paragraph.append(tag_text)
                else:
                    paragraph.append(stripped)
            _flush_paragraph()

        # --- checks 3 & 4: function-declaration comment style + missing @return
        issues += _check_function_doc_style(path, lines, text)

        # --- check 6: implementation files must not carry Doxygen blocks /
        # `///` lines / multi-line `/* */` comments. Documentation lives in
        # the matching header; comments inside bodies stay as single-line `//`.
        issues += _check_cpp_comment_discipline(path, text)

    return issues


def _check_cpp_comment_discipline(path: Path, text: str) -> int:
    """
    Enforce the rule that .cpp/.cc/.cxx/.inl files contain only:

    - One file-header `/** @file ... */` block at the top.
    - Single-line `//` comments inside the body.

    Anything else — additional `/** ... */` blocks, `///` or `///<` lines,
    multi-line `/* ... */` blocks — must move to the matching header (the
    documentation belongs alongside the declaration, not duplicated in the
    implementation).
    """
    if path.suffix not in _CPP_EXTENSIONS:
        return 0
    issues = 0
    rel = path.relative_to(root)

    # The first `/** ... */` block at the top is the file-header (it carries
    # `@file`); skip exactly that one and flag any other Doxygen block.
    header_end_offset = -1
    first_block = _DOXY_BLOCK_RE.search(text)
    if first_block is not None and "@file" in first_block.group("body"):
        header_end_offset = first_block.end()

    for m in _DOXY_BLOCK_RE.finditer(text):
        if m.end() == header_end_offset:
            continue
        block_line = text.count("\n", 0, m.start()) + 1
        _diag(
            rel,
            block_line,
            "cpp-doxy-block",
            "`/** */` Doxygen block in implementation file — move the documentation to the matching header",
        )
        issues += 1

    header_end_line = text.count("\n", 0, header_end_offset) if header_end_offset >= 0 else -1
    for i, line in enumerate(text.splitlines()):
        if i <= header_end_line:
            continue
        if _TRIPLE_SLASH_ANY_RE.match(line):
            _diag(
                rel,
                i + 1,
                "cpp-triple-slash",
                "`///` Doxygen comment in implementation file — use single-line `//` only inside `.cpp`",
            )
            issues += 1

    for m in _PLAIN_BLOCK_RE.finditer(text):
        body = m.group()
        if "\n" not in body:
            continue
        comment_line = text.count("\n", 0, m.start()) + 1
        _diag(
            rel,
            comment_line,
            "cpp-multi-comment",
            "multi-line `/* */` comment in implementation file — use single-line `//` only",
        )
        issues += 1

    # Runs of two or more consecutive `//` lines are multi-line comments in
    # disguise. Single `//` lines are fine; anything taller wants a header
    # doc or a code refactor instead.
    lines = text.splitlines()
    run_start = -1
    for i, ln in enumerate(lines):
        if i <= header_end_line:
            continue
        stripped = ln.lstrip()
        is_line_comment = stripped.startswith("//") and not stripped.startswith("///")
        if is_line_comment:
            if run_start == -1:
                run_start = i
        else:
            if run_start != -1 and i - run_start >= 2:
                _diag(
                    rel,
                    run_start + 1,
                    "cpp-line-comment-run",
                    f"{i - run_start} consecutive `//` lines — collapse to one "
                    f"line, move to the header, or refactor the code",
                )
                issues += 1
            run_start = -1
    if run_start != -1 and len(lines) - run_start >= 2:
        _diag(
            rel,
            run_start + 1,
            "cpp-line-comment-run",
            f"{len(lines) - run_start} consecutive `//` lines — collapse to one "
            f"line, move to the header, or refactor the code",
        )
        issues += 1

    return issues


def _file_anon_namespace_ranges(lines: list[str]) -> list[tuple[int, int]]:
    """
    Return inclusive `(start_line, end_line)` ranges (0-based) covering every
    anonymous namespace body in the file. Tracking is brace-based and very
    rough — good enough to skip helpers inside `namespace { ... }`.
    """
    ranges: list[tuple[int, int]] = []
    depth = 0
    anon_open_at: int | None = None
    anon_open_depth = -1
    for i, line in enumerate(lines):
        stripped = line.strip()
        if anon_open_at is None and re.match(r"^\s*namespace\s*\{", stripped):
            anon_open_at = i
            anon_open_depth = depth
        opens = stripped.count("{")
        closes = stripped.count("}")
        depth += opens - closes
        if anon_open_at is not None and depth <= anon_open_depth:
            ranges.append((anon_open_at, i))
            anon_open_at = None
            anon_open_depth = -1
    return ranges


def _check_function_doc_style(path: Path, lines: list[str], text: str) -> int:
    """
    Walk the file and, for every function declaration:
      * if a `///` comment sits directly above, complain (use `/** */`).
      * if a `/** */` block sits above and the function returns non-void,
        require a `@return` tag inside the block.

    Free functions / methods that are TU-local (anonymous namespace, or
    `static` free function inside a `.cpp`) are skipped.
    """
    issues = 0
    is_cpp = path.suffix in {".cpp", ".cc", ".cxx", ".inl"}
    anon_ranges = _file_anon_namespace_ranges(lines) if is_cpp else []

    def _in_anon_ns(line_no: int) -> bool:
        return any(s <= line_no <= e for s, e in anon_ranges)

    rel = path.relative_to(root)

    for i, line in enumerate(lines):
        stripped = line.strip()
        # Cheap reject: the line must look like a function decl. We require
        # `(` and `)` and a terminator (`;` or `{`).
        if "(" not in stripped or ")" not in stripped:
            continue
        if not (
            stripped.endswith(";")
            or stripped.endswith("{")
            or stripped.endswith("}")
            or "= delete" in stripped
            or "= default" in stripped
        ):
            continue
        # Filter out lines that are clearly not function declarations:
        # keywords, control flow, macro calls, calls used as expressions.
        first_token = stripped.split("(", 1)[0]
        if any(
            k in first_token
            for k in (
                "if ",
                "else",
                "while ",
                "for ",
                "switch ",
                "case ",
                "return ",
                "throw ",
                "do ",
                "catch ",
                "try ",
                "do{",
                "//",
                "/*",
            )
        ):
            continue
        if first_token.strip().startswith(("#", "@", "//")):
            continue
        # Skip friend declarations — they document the befriended target,
        # not the current scope.
        if first_token.strip().startswith("friend"):
            continue
        # Skip in-cpp TU-local helpers.
        if is_cpp and "static " in stripped[:64]:
            continue
        if _in_anon_ns(i):
            continue
        # Skip operator overloads — Doxygen handles them differently.
        if "operator" in stripped:
            continue
        # Reject variable declarations with function-call initializers
        # (`Foo bar = baz();`, `Foo bar = std::numeric_limits<...>::max();`,
        # `std::function<void()> m_callback = ...;`). We require the FIRST
        # `(` to come BEFORE any `=` and to be preceded by an identifier
        # (the function name) — variable initializers always have `=`
        # before their `(`.
        first_paren = stripped.index("(")
        first_eq = stripped.find("=", 0, first_paren)
        if 0 <= first_eq < first_paren:
            continue
        # Reject `std::function<...>` style member fields where the `()`
        # belongs to the template type, not to a function being declared.
        # Pattern: the `(` is part of `<something()>` so the angle-bracket
        # nesting is non-zero at the `(` position.
        prefix = stripped[:first_paren]
        if prefix.count("<") > prefix.count(">"):
            continue
        # The token immediately before the first `(` must be an identifier
        # (the function name). Reject when there's a non-identifier char
        # right before — that's almost always an expression, not a decl.
        prev_char_idx = first_paren - 1
        while prev_char_idx >= 0 and stripped[prev_char_idx].isspace():
            prev_char_idx -= 1
        if prev_char_idx < 0 or not (stripped[prev_char_idx].isalnum() or stripped[prev_char_idx] == "_"):
            continue
        # Scan upward for the comment block above this declaration.
        j = i - 1
        while j >= 0 and lines[j].strip() == "":
            j -= 1
        if j < 0:
            continue
        prev = lines[j].rstrip()
        prev_stripped = prev.strip()
        # Case A: previous line is a `///` line (single triple-slash doc).
        if prev_stripped.startswith("///") and not prev_stripped.startswith("///<"):
            _diag(
                rel,
                i + 1,
                "slash-on-fn",
                f"function declaration documented with `///` (must use `/** */`): {stripped[:80]}",
            )
            issues += 1
            continue
        # Case B: previous line ends a `/** */` block. Walk up to its `/**`,
        # but only across lines that are part of the same comment (start with
        # `*` or contain `/**`). A non-comment line above means the `*/` was
        # the trailing end of an unrelated comment (e.g. C-style `/* */` at a
        # different scope) and we must NOT pretend it documents this function.
        if prev_stripped.endswith("*/"):
            block_end_line = j
            block_start_line = j
            while block_start_line >= 0 and "/**" not in lines[block_start_line]:
                line_strip = lines[block_start_line].lstrip()
                if not (line_strip.startswith("*") or line_strip.startswith("/*")):
                    block_start_line = -1
                    break
                block_start_line -= 1
            if block_start_line < 0:
                continue
            # Reject single-asterisk `/* */` comments (only `/**` opens a
            # Doxygen block).
            if "/**" not in lines[block_start_line]:
                continue
            block_text = "\n".join(lines[block_start_line : block_end_line + 1])
            # Determine the function's return type. Try trailing-return
            # syntax first, fall back to leading (after stripping specifiers
            # like `explicit` / `virtual` / attributes that would otherwise
            # be captured as the "type").
            ret = ""
            if mp := _FUNCTION_POINTER_TYPEDEF_RE.match(stripped):
                ret = mp.group("ret").strip()
            elif mt := _RETURN_TRAILING_RE.search(stripped):
                ret = mt.group(1).strip()
            else:
                # Strip leading specifiers / attributes before extracting
                # the type. After this, a constructor (`Foo(args);`) leaves
                # only one identifier before `(` and the leading regex fails.
                no_specs = _LEADING_SPECIFIERS_RE.sub("", stripped, count=1)
                if ml := _RETURN_LEADING_RE.match(no_specs):
                    ret = ml.group("ret").strip()
            if not ret or ret == "void":
                continue
            # Strip residual attributes from the return type.
            ret_clean = re.sub(r"\[\[[^\]]+\]\]\s*", "", ret).strip()
            ret_clean = _API_MACRO_RE.sub("", ret_clean).strip()
            if ret_clean == "void":
                continue
            # Skip destructors (start with `~`) explicitly.
            if "~" in stripped.split("(", 1)[0]:
                continue
            # `@copydoc` / `@copybrief` inherit doc from the referenced symbol
            # — skip them.
            if "@copydoc" in block_text or "@copybrief" in block_text:
                continue
            if "@return" not in block_text and "@returns" not in block_text:
                _diag(
                    rel,
                    i + 1,
                    "missing-return-doc",
                    f"non-void function missing `@return`: {stripped[:80]}",
                )
                issues += 1
            elif re.search(r"@returns?\s+TODO\.?\s*$", block_text, re.MULTILINE):
                # Author dropped a placeholder and never came back to fill it.
                _diag(
                    rel,
                    i + 1,
                    "return-todo",
                    f"`@return TODO.` placeholder left unfilled: {stripped[:80]}",
                )
                issues += 1

    return issues


# ────────────────────────────────────────────────────────────────────────────
# Sub-check 4 — private-member doc audit
# ────────────────────────────────────────────────────────────────────────────


_SKIP_KEYWORDS = re.compile(
    r"^\s*(?:friend|using|namespace|template|enum|struct|class|public|private|"
    r"protected|return|if|else|while|for|switch|case|default|throw|operator|"
    r"static_assert|OWL_|@\w+|//|/\*|\*|#)\b"
)
_ACCESS_RE = re.compile(r"^\s*(public|private|protected)\s*:\s*$")
_FIELD_RE = re.compile(
    # Field heuristic: storage qualifiers (optional) + type token (must contain
    # at least one non-whitespace char so a stray indent doesn't pass) + space
    # + member identifier + opener.
    r"^\s*(?:mutable\s+|static\s+|constexpr\s+|inline\s+|const\s+|volatile\s+)*"
    r"[\w:<>,&\*][\w:<>,&\*\s]*\s+(m_\w+|mp_\w+|s_\w+|g_\w+)\s*[=;{]"
)


def _has_doc_above(lines: list[str], idx: int) -> bool:
    """True when the line(s) directly above `idx` form a Doxygen comment block."""
    j = idx - 1
    while j >= 0 and lines[j].strip() == "":
        j -= 1
    if j < 0:
        return False
    s = lines[j].strip()
    return s.startswith("///") or s.endswith("*/")


def _has_inline_doc(line: str) -> bool:
    """True when the line itself ends with a `///<` or `//!<` Doxygen comment."""
    return "///<" in line or "//!<" in line


def _check_private_member_docs() -> int:
    """
    Walk every header and report private member fields with no `///` doc above.
    """
    log.info("code-style: private-member doc audit...")
    files = _iter_sources(SOURCE_ROOTS, HEADER_EXTENSIONS)
    misses = 0
    for path in files:
        try:
            lines = path.read_text(errors="replace").splitlines()
        except OSError:
            continue
        access = "public"
        for i, line in enumerate(lines):
            if re.match(r"^\s*(?:template[^>]*>\s*)?(?:class|struct)\s+\w", line):
                access = "private" if "class " in line.split("//")[0] else "public"
            m = _ACCESS_RE.match(line)
            if m:
                access = m.group(1)
                continue
            if access == "public":
                continue
            stripped = line.strip()
            if not stripped or _SKIP_KEYWORDS.match(line):
                continue
            if not _FIELD_RE.match(line):
                continue
            if _has_doc_above(lines, i) or _has_inline_doc(line):
                continue
            _diag(
                path,
                i + 1,
                "doc-audit",
                f"undocumented private member: {stripped[:80]}",
            )
            misses += 1
    return misses


# ────────────────────────────────────────────────────────────────────────────
# Sub-check 5 — cpp-style audit (project conventions clang-format misses)
# ────────────────────────────────────────────────────────────────────────────


# Banned standard-library aliases that the project has its own wrappers for.
# Patterns require a `<` / `(` after to skip mentions inside comments / strings
# (e.g. "std::shared_ptr" in a doc comment is fine).
# `std::print` / `std::println` reach the console through functions the MinGW libc++ does not ship: a Windows binary
# using them fails to link (only the `main` and nightly pipelines build Windows).
_STD_PRINT_RE = re.compile(r"\bstd::print(?:ln)?\s*\(")
_WINDOWS_LINKED: tuple[str, ...] = ("source/owl/", "source/owlnest/sources/", "source/owlnest/runner/", "test/package/")
"""Path prefixes of the code a Windows build links."""

_BANNED_STD_PTR = (
    (re.compile(r"\bstd::shared_ptr\s*<"), "std::shared_ptr<", "shared<"),
    (re.compile(r"\bstd::make_shared\s*<"), "std::make_shared<", "mkShared<"),
    (re.compile(r"\bstd::unique_ptr\s*<"), "std::unique_ptr<", "uniq<"),
    (re.compile(r"\bstd::make_unique\s*<"), "std::make_unique<", "mkUniq<"),
    (re.compile(r"\bstd::weak_ptr\s*<"), "std::weak_ptr<", "weak<"),
)

# Banned class-name suffixes per `.claude/rules/cpp-style.md`.
_BANNED_SUFFIX_RE = re.compile(r"\b(?:class|struct)\s+(\w+(?:Service|Helper|Util))\b")

# `UI*` identifier prefix (project wants `Ui*`). We match `UI` followed by
# uppercase to avoid matching legitimate macros like `UIDS`.
_UI_PREFIX_RE = re.compile(r"\b(UI(?:Layer|Panel|Text|Widget|Button|Slider|Element|Manager|Helper)\w*)")

# `enum class` (project uses `enum struct`).
_ENUM_CLASS_RE = re.compile(r"\benum\s+class\b")

# Logging macros — capture the format string to lint its content.
_LOG_MACRO_RE = re.compile(r'\bOWL_(?:CORE_)?(?:TRACE|INFO|WARN|ERROR|CRITICAL)\s*\(\s*"((?:[^"\\]|\\.)*)"')

# `OWL_PROFILE_FUNCTION()` should be followed by a blank line.
_PROFILE_FN_RE = re.compile(r"^\s*OWL_PROFILE_FUNCTION\s*\(\s*\)\s*$")

# Diagnostic block markers.
_DIAG_PUSH_RE = re.compile(r"^\s*OWL_DIAG_PUSH\s*$")
_DIAG_POP_RE = re.compile(r"^\s*OWL_DIAG_POP\s*$")


def _check_cpp_style() -> int:
    """
    Project-specific style rules that clang-format does not enforce.

    Catches:
      - `std::shared_ptr` / `make_shared` / `unique_ptr` / `make_unique` /
        `weak_ptr` (must use `shared` / `mkShared` / `uniq` / `mkUniq` / `weak`)
      - class names with banned suffixes `*Service` / `*Helper` / `*Util`
      - `UI*` identifiers (must be `Ui*`)
      - `enum class` (must be `enum struct`)
      - `OWL_PROFILE_FUNCTION()` not followed by a blank line
      - missing blank line before `OWL_DIAG_PUSH` / after `OWL_DIAG_POP`
      - blank line directly after `OWL_DIAG_PUSH` or before `OWL_DIAG_POP`
        (the block must be contiguous)
      - logging messages without a trailing period (when length ≥ 16 chars)
      - `std::print` / `std::println` in code a Windows build links
    """
    log.info("code-style: cpp-style audit...")
    issues = 0
    for path in _iter_sources((*SOURCE_ROOTS, root / "test" / "package"), CXX_EXTENSIONS):
        try:
            text = path.read_text(errors="replace")
        except OSError:
            continue
        rel = path.relative_to(root)

        # Strip line-comments and block-comments before pattern checks so we
        # don't flag `std::shared_ptr` inside a docstring.
        # (We keep the line numbers by replacing comment content with spaces.)
        code = _strip_comments(text)
        code_lines = code.splitlines()

        # --- banned std:: aliases (skip the header that defines the wrappers and the plugin header, built without them)
        rel_str = str(rel).replace("\\", "/")
        if not rel_str.endswith(("public/core/Core.h", "public/app/plugin/Plugin.h")):
            for line_no, line in enumerate(code_lines, start=1):
                for pat, banned, replacement in _BANNED_STD_PTR:
                    if pat.search(line):
                        _diag(
                            rel,
                            line_no,
                            "smart-ptr",
                            f"use `{replacement}` instead of `{banned}`",
                        )
                        issues += 1

        # --- std::print in code a Windows build links
        if rel_str.startswith(_WINDOWS_LINKED):
            for m in _STD_PRINT_RE.finditer(code):
                ln = code.count("\n", 0, m.start()) + 1
                _diag(rel, ln, "std-print", "`std::print` does not link on MinGW: use `std::fputs(std::format(...))`")
                issues += 1

        # --- banned class-name suffixes
        for m in _BANNED_SUFFIX_RE.finditer(code):
            ln = code.count("\n", 0, m.start()) + 1
            _diag(
                rel,
                ln,
                "class-suffix",
                f"forbidden class-name suffix on `{m.group(1)}` — fold helpers into a `utils` namespace",
            )
            issues += 1

        # --- UI* prefix
        for m in _UI_PREFIX_RE.finditer(code):
            ln = code.count("\n", 0, m.start()) + 1
            ident = m.group(1)
            _diag(rel, ln, "ui-prefix", f"use `Ui*` instead of `UI*` (found `{ident}`)")
            issues += 1

        # --- enum class
        for m in _ENUM_CLASS_RE.finditer(code):
            ln = code.count("\n", 0, m.start()) + 1
            _diag(rel, ln, "enum-style", "use `enum struct` instead of `enum class`")
            issues += 1

        # --- profile / diag blanks
        for i, line in enumerate(code_lines):
            # Next line should be blank.
            if _PROFILE_FN_RE.match(line) and i + 1 < len(code_lines) and code_lines[i + 1].strip():
                _diag(
                    rel,
                    i + 1,
                    "profile-blank",
                    "`OWL_PROFILE_FUNCTION()` must be followed by a blank line",
                )
                issues += 1
            if _DIAG_PUSH_RE.match(line):
                # Previous line must be blank (or top of file).
                if i > 0 and code_lines[i - 1].strip():
                    _diag(
                        rel,
                        i + 1,
                        "diag-block",
                        "`OWL_DIAG_PUSH` must be preceded by a blank line",
                    )
                    issues += 1
                # Next line must NOT be blank.
                if i + 1 < len(code_lines) and not code_lines[i + 1].strip():
                    _diag(
                        rel,
                        i + 2,
                        "diag-block",
                        "no blank line allowed directly after `OWL_DIAG_PUSH`",
                    )
                    issues += 1
            if _DIAG_POP_RE.match(line):
                # Previous line must NOT be blank.
                if i > 0 and not code_lines[i - 1].strip():
                    _diag(
                        rel,
                        i,
                        "diag-block",
                        "no blank line allowed directly before `OWL_DIAG_POP`",
                    )
                    issues += 1
                # Next line must be blank (or end of file / closing brace).
                if (
                    i + 1 < len(code_lines)
                    and code_lines[i + 1].strip()
                    and not code_lines[i + 1].lstrip().startswith(("}", ")", ";"))
                ):
                    _diag(
                        rel,
                        i + 2,
                        "diag-block",
                        "`OWL_DIAG_POP` must be followed by a blank line",
                    )
                    issues += 1

        # --- logging message format
        for m in _LOG_MACRO_RE.finditer(code):
            msg = m.group(1)
            if len(msg) < 16:
                continue  # tolerate short flags / one-word events
            # Skip banner/separator messages (mostly repeated punctuation
            # characters like "----------" or "===").
            non_alnum = sum(1 for c in msg if not c.isalnum() and c != " ")
            if len(msg) and non_alnum / len(msg) >= 0.6:
                continue
            # Strip format placeholders so the period check works.
            stripped_msg = re.sub(r"\{[^{}]*\}", "X", msg).rstrip()
            if not stripped_msg.endswith((".", "?", "!", ":")):
                ln = code.count("\n", 0, m.start()) + 1
                _diag(
                    rel,
                    ln,
                    "log-msg",
                    f'log message should end with `.`: "{msg[:80]}"',
                )
                issues += 1

    return issues


# Helper: strip `//` and `/* */` comments while keeping line counts intact.
def _strip_comments(text: str) -> str:
    """
    Replace every comment span with the same number of space characters
    (preserving newlines) so byte offsets / line numbers are unchanged.
    """
    out = list(text)
    n = len(text)
    i = 0
    while i < n:
        # `//` line comment
        if text[i : i + 2] == "//":
            j = text.find("\n", i)
            if j == -1:
                j = n
            for k in range(i, j):
                out[k] = " "
            i = j
        # `/* */` block comment
        elif text[i : i + 2] == "/*":
            j = text.find("*/", i + 2)
            if j == -1:
                j = n
            else:
                j += 2
            for k in range(i, j):
                if text[k] != "\n":
                    out[k] = " "
            i = j
        elif text[i] == '"':
            # Skip string literals so `//` / `/*` inside them aren't replaced.
            j = i + 1
            while j < n and text[j] != '"':
                if text[j] == "\\" and j + 1 < n:
                    j += 2
                else:
                    j += 1
            i = j + 1
        else:
            i += 1
    return "".join(out)


# ────────────────────────────────────────────────────────────────────────────
# Sub-check 6 — structural audit (file headers + OWL_API hint)
# ────────────────────────────────────────────────────────────────────────────


_FILE_HEADER_RE = re.compile(r"^\s*\*?\s*@file\s+\S+", re.MULTILINE)
_COPYRIGHT_RE = re.compile(r"Copyright\s*\(c\)\s+\d{4}", re.IGNORECASE)
_FREE_FUNCTION_DECL_RE = re.compile(
    r"^(?:\[\[[^\]]+\]\]\s*)*(?:inline\s+|constexpr\s+|static\s+)*"
    r"(?:auto|void|bool|int|float|double|char|unsigned|signed|"
    r"std::\w+|owl::[\w:]+|shared|uniq|weak|[\w:]+<[^>]*>|[A-Z]\w*)"
    r"\s+\w+\s*\([^)]*\)\s*(?:->\s*[^;{]+)?\s*;\s*$"
)


def _check_structural() -> int:
    """
    File header + OWL_API audits. The header check is a hard error; the
    OWL_API check emits warnings only because the regex has false positives.
    """
    log.info("code-style: structural audit...")
    issues = 0

    for path in _iter_sources(SOURCE_ROOTS, CXX_EXTENSIONS):
        head = "\n".join(path.read_text(errors="replace").splitlines()[:12])
        # Whole-file findings are reported on line 1 — that is where the header
        # is missing from, and where an annotation on the diff belongs.
        if not _FILE_HEADER_RE.search(head):
            _diag(path, 1, "file-header", "missing `@file` tag")
            issues += 1
        if not _COPYRIGHT_RE.search(head):
            _diag(path, 1, "file-header", "missing `Copyright (c) YYYY` line")
            issues += 1

    # OWL_API is only mandatory for symbols declared in PUBLIC headers — those
    # are the ones consumed by external translation units (test binaries,
    # Owl Nest, downstream apps). Private headers are linked against from
    # within the same shared library and don't need the export tag.
    for path in _iter_sources(
        (root / "source" / "owl" / "public",),
        HEADER_EXTENSIONS,
    ):
        try:
            text = path.read_text(errors="replace")
        except OSError:
            continue
        # Strip comments + string literals so braces inside them don't break
        # the scope tracker.
        code = _strip_comments(text)
        lines = code.splitlines()

        # `brace_depth` is the total brace nesting; `class_open_depths`
        # records the brace depth at which each currently-open class/struct
        # body lives, so we can tell "am I inside a class body?" from "am I
        # in any `{}` block?". `pending_class` tracks `class Foo` / `struct
        # Foo : Base` declarations that span multiple lines so we register
        # the scope when its opening brace finally arrives.
        brace_depth = 0
        class_open_depths: list[int] = []
        pending_class = False

        # `class\s+\w+` (and `struct\s+\w+`) matches both single-line
        # (`class Foo {`) and multi-line (`class Foo\n: public Bar {`) forms;
        # we then look at whether the same line carries `{` or `;`.
        class_intro_re = re.compile(r"\b(?:class|struct)\s+\w[\w<>:]*")

        for line_no, line in enumerate(lines, start=1):
            stripped = line.strip()

            # Open a class scope on the line that finally contains `{`.
            opened_here = False
            if (
                class_intro_re.search(stripped)
                and "{" in stripped
                and not stripped.endswith(";")
                or pending_class
                and "{" in stripped
            ):
                class_open_depths.append(brace_depth)
                opened_here = True
                pending_class = False
            elif class_intro_re.search(stripped) and "{" not in stripped and ";" not in stripped:
                # Class header line, body opens later.
                pending_class = True

            opens = stripped.count("{")
            closes = stripped.count("}")
            new_depth = brace_depth + opens - closes
            while class_open_depths and class_open_depths[-1] >= new_depth:
                class_open_depths.pop()
            brace_depth = max(0, new_depth)
            _ = opened_here  # kept for readability above

            if class_open_depths:
                continue  # inside a class body — methods inherit OWL_API
            # Skip lines that live inside a function body (heuristic: brace
            # depth deeper than the namespace nesting). Free function decls
            # at namespace scope sit at depth 0 or 1; anything ≥ 2 is most
            # likely an in-body construct that happens to look like a decl.
            if brace_depth >= 2:
                continue
            if not stripped or stripped.startswith(("//", "/*", "*", "#")):
                continue
            if "OWL_API" in stripped:
                continue
            if _FREE_FUNCTION_DECL_RE.match(stripped):
                if "operator" in stripped or stripped.startswith(("using ", "typedef ")):
                    continue
                # `main` is the C++ program entry point — defined by the
                # application binary, not the engine DLL — so it never carries
                # `OWL_API`.
                if re.match(r"^\s*auto\s+main\s*\(", stripped):
                    continue
                # An `inline` free function is defined in the header and
                # compiled into every translation unit, so it is never exported
                # from the DLL and takes no `OWL_API`.
                leading = _LEADING_SPECIFIERS_RE.match(stripped)
                if leading and "inline" in leading.group(0):
                    continue
                # Warning only — heuristic is broad and we don't want to block
                # the build on every suspect signature.
                _diag(
                    path,
                    line_no,
                    "owl-api",
                    f"free function may need `OWL_API`: {stripped[:80]}",
                    level="warning",
                )

    return issues


# ────────────────────────────────────────────────────────────────────────────
# Sub-check 7 — standard-library includes (include what you use)
# ────────────────────────────────────────────────────────────────────────────


def _check_std_includes() -> int:
    """
    Every file must include the standard header of each `std` symbol it names:
    a recent libstdc++ does not provide `<cstdint>`, `<mutex>`, … transitively,
    so relying on another header breaks the Windows (MSYS2) build.
    """
    log.info("code-style: std-includes audit...")
    issues = 0
    for path in _iter_sources(STD_INCLUDE_ROOTS, CXX_EXTENSIONS):
        if "assets" in path.relative_to(root).parts:
            continue
        for finding in audit_file(path, provided_to(path, PCH_HEADER)):
            _diag(
                path,
                finding.line,
                "std-includes",
                f"`{finding.symbol}` is used but `<{finding.header}>` is not included",
            )
            issues += 1
    return issues


# Sub-check 8 — committed secrets
# ────────────────────────────────────────────────────────────────────────────

SECRET_PATTERNS: tuple[tuple[str, re.Pattern[str]], ...] = (
    ("private key", re.compile(r"-----BEGIN (?:[A-Z]+ )*PRIVATE KEY(?: BLOCK)?-----")),
    ("GitHub token", re.compile(r"\b(?:gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{60,})\b")),
    ("AWS access key", re.compile(r"\b(?:AKIA|ASIA)[0-9A-Z]{16}\b")),
    ("Slack token", re.compile(r"\bxox[abposr]-[A-Za-z0-9-]{10,}\b")),
    ("credentials in URL", re.compile(r"\b[a-z][a-z0-9+.-]*://[^\s/:@'\"]+:[^\s/@'\"%$<>{}]{4,}@[\w.-]+")),
)
"""High-confidence secret shapes; broad heuristics would drown the gate in false positives."""

_SECRET_FORBIDDEN_FILES: tuple[str, ...] = (".env",)
"""File names that must never be tracked, whatever their content."""

_SECRET_MAX_FILE_SIZE = 2 * 1024 * 1024
"""Larger tracked files (assets) are skipped."""


def _tracked_files() -> list[Path]:
    """
    List the files tracked by git, falling back to a tree walk without `.git` / `output`.

    :return: Absolute paths, sorted.
    """
    try:
        ret = subprocess.run(["git", "ls-files", "-z"], cwd=root, capture_output=True, check=False)
        if ret.returncode == 0:
            names = [n for n in ret.stdout.decode("utf-8", errors="replace").split("\0") if n]
            return sorted(root / n for n in names)
    except OSError:
        pass
    skipped = {".git", "output", ".venv", "node_modules"}
    return sorted(p for p in root.rglob("*") if p.is_file() and not skipped.intersection(p.relative_to(root).parts))


def scan_text_for_secrets(text: str) -> list[tuple[int, int, str]]:
    """
    Find secret-looking strings in a text.

    :param text: The file content.
    :return: One ``(line, column, kind)`` per finding, 1-based; the secret itself is never returned.
    """
    findings: list[tuple[int, int, str]] = []
    for line_no, line in enumerate(text.splitlines(), start=1):
        for kind, pattern in SECRET_PATTERNS:
            match = pattern.search(line)
            if match:
                findings.append((line_no, match.start() + 1, kind))
    return findings


def _check_secrets() -> int:
    """
    Fail on any tracked file that looks like it holds a credential.

    The matched text is never printed — only its kind and position — so a real
    leak is not copied a second time into the build log.

    :return: Number of findings.
    """
    issues = 0
    for path in _tracked_files():
        if path.name in _SECRET_FORBIDDEN_FILES:
            _diag(path, 1, "secrets", f"`{path.name}` must not be tracked (it is meant for local credentials)")
            issues += 1
            continue
        try:
            if not path.is_file() or path.stat().st_size > _SECRET_MAX_FILE_SIZE:
                continue
            data = path.read_bytes()
        except OSError:
            continue
        if b"\0" in data[:8192]:
            continue
        for line_no, column, kind in scan_text_for_secrets(data.decode("utf-8", errors="replace")):
            _diag(path, line_no, "secrets", f"possible {kind} committed", column=column)
            issues += 1
    return issues


# ────────────────────────────────────────────────────────────────────────────
# Action entry point
# ────────────────────────────────────────────────────────────────────────────


def _check_module_deps() -> int:
    """
    Flag the public headers that include a module of the same or a higher layer.

    :return: The number of upward includes.
    """
    from ci.utils.module_deps import LAYER_OF, third_party_includes, upward_includes

    log.info("code-style: module layering audit...")
    public = root / "source" / "owl" / "public"
    found = upward_includes(public, _iter_sources([public], HEADER_EXTENSIONS))
    for entry in found:
        if entry.module not in LAYER_OF or entry.target not in LAYER_OF:
            message = f"module `{entry.module if entry.module not in LAYER_OF else entry.target}` has no layer"
        else:
            message = f"`{entry.module}` (layer {LAYER_OF[entry.module]}) must not include `{entry.target}` "
            message += f"(layer {LAYER_OF[entry.target]}): forward-declare, or move the code to its layer"
        _diag(entry.path, entry.line, "module-deps", message)
    leaks = third_party_includes(public, _iter_sources([public], HEADER_EXTENSIONS))
    for entry in leaks:
        message = f"public header includes `<{entry.target}>`, which the package does not provide: "
        message += "keep the dependency private (pimpl, text, forward declaration)"
        _diag(entry.path, entry.line, "public-deps", message)
    return len(found) + len(leaks)


def _check_test_assertions() -> int:
    """
    Flag the tests whose body asserts nothing.

    :return: The number of such tests.
    """
    from ci.utils.test_assertions import empty_tests

    log.info("code-style: test-assertion audit...")
    empty = empty_tests(_iter_sources([root / "test" / "unit"], (".cpp",)))
    for test in empty:
        _diag(
            test.path,
            test.line,
            "test-assertions",
            f"{test.name} asserts nothing (use EXPECT_NO_THROW for a smoke test)",
        )
    return len(empty)


def _check_nolint() -> int:
    """
    Flag `NOLINT(...)` markers naming a clang-tidy check that never runs.

    :return: The number of dead check names.
    """
    from ci.utils.nolint import active_checks, dead_suppressions

    log.info("code-style: dead NOLINT audit...")
    active = active_checks(root)
    if active is None:
        log.warning("nolint: clang-tidy not found, audit skipped")
        return 0
    dead = dead_suppressions(_iter_sources(SOURCE_ROOTS, CXX_EXTENSIONS), active)
    for entry in dead:
        _diag(
            entry.path, entry.line, "nolint", f"`{entry.check}` is not enabled in .clang-tidy: drop it from the NOLINT"
        )
    return len(dead)


def _check_doc_identifiers() -> int:
    """
    Flag the identifiers cited in `doc/pages` that name nothing of the repository.

    :return: The number of stale citations.
    """
    from ci.utils.doc_identifiers import build_index, doc_pages, stale_identifiers, tracked_files

    log.info("code-style: identifiers cited in the documentation...")
    index = build_index(root, tracked_files(root))
    found = stale_identifiers(doc_pages(root), index)
    for entry in found:
        _diag(
            entry.path,
            entry.line,
            "doc-identifiers",
            f"`{entry.span}` ({entry.kind}) does not exist: update the page, or add a justified exception",
            column=entry.column,
        )
    return len(found)


def _check_ui_labels() -> int:
    """
    Flag the labels of Owl Nest the help names in bold that Owl Nest does not show.

    :return: The number of stale labels.
    """
    from ci.utils.ui_labels import build_index, help_pages, stale_labels

    log.info("code-style: labels of Owl Nest cited in the help...")
    found = stale_labels(*help_pages(root), build_index(root))
    for entry in found:
        _diag(
            entry.path.relative_to(root),
            entry.line,
            "ui-labels",
            f"**{entry.label}** is no label of Owl Nest: update the page, or write it plainly if it names no control",
            column=entry.column,
        )
    return len(found)


def _check_mermaid() -> int:
    """
    Flag the mermaid diagrams of the documentation that the help renderer cannot draw.

    :return: The number of diagrams that cannot be drawn.
    """
    from tools.doc.mermaid_svg import check_pages

    log.info("code-style: mermaid diagrams of the documentation...")
    pages = [*sorted((root / "doc").rglob("*.md")), root / "README.md", root / "CONTRIBUTING.md"]
    found = check_pages([page for page in pages if page.is_file()])
    for entry in found:
        _diag(entry.path, entry.line, "mermaid", f"the help renderer cannot draw this diagram: {entry.message}")
    return len(found)


def _check_python() -> int:
    """
    Lint and type-check the CI code with ruff and mypy (configuration in `pyproject.toml`).

    :return: The number of findings.
    """
    from ci.utils.python_lint import lint_python

    log.info("code-style: ruff, mypy and pytest on the CI code...")
    findings = lint_python()
    for finding in findings:
        _diag(finding.path, finding.line, finding.tool, finding.message, column=finding.column)
    return len(findings)


class CodeStyle(BaseAction):
    """
    Aggregate code-style and doc-quality gate (read-only — never rewrites
    sources). See module docstring for the full check list.

    Extra args (passed after `--` on the command line):

        --no-format=true            skip clang-format dry-run
        --no-typos=true             skip codespell typo check
        --no-comment-quality=true   skip `///` / sentence-punctuation audit
        --no-doc-audit=true         skip private-member doc audit
        --no-cpp-style=true         skip cpp-style convention audit
        --no-structural=true        skip file-header / OWL_API audit
        --no-std-includes=true      skip standard-library include audit
        --no-module-deps=true       skip the module layering audit
        --no-test-assertions=true   skip the test-without-assertion audit
        --no-nolint=true            skip the dead NOLINT audit
        --no-doc-identifiers=true   skip the check of the identifiers cited in doc/pages
        --no-ui-labels=true         skip the check of the Owl Nest labels the help names
        --no-mermaid=true           skip the check of the mermaid diagrams of the documentation
        --no-python=true            skip ruff / mypy on the CI code
        --no-secrets=true           skip committed-secret scan
    """

    def run(
        self,
        preset: PresetConfig,
        extra_args: list[str] | None = None,
    ) -> int:
        """
        Run every enabled sub-check sequentially and aggregate exit codes.
        :param preset: The preset to use (only the doc-build step needs the build dir).
        :param extra_args: Optional extra arguments (`--no-<check>=true`).
        :return: 0 when every enabled check passes, non-zero otherwise.
        """
        opts = self.parse_extra_args(extra_args)
        skip = {
            "format": opts.get("no-format", "false") == "true",
            "typos": opts.get("no-typos", "false") == "true",
            "comments": opts.get("no-comment-quality", "false") == "true",
            "doc-audit": opts.get("no-doc-audit", "false") == "true",
            "cpp-style": opts.get("no-cpp-style", "false") == "true",
            "structural": opts.get("no-structural", "false") == "true",
            "std-includes": opts.get("no-std-includes", "false") == "true",
            "module-deps": opts.get("no-module-deps", "false") == "true",
            "test-assertions": opts.get("no-test-assertions", "false") == "true",
            "nolint": opts.get("no-nolint", "false") == "true",
            "doc-identifiers": opts.get("no-doc-identifiers", "false") == "true",
            "ui-labels": opts.get("no-ui-labels", "false") == "true",
            "mermaid": opts.get("no-mermaid", "false") == "true",
            "python": opts.get("no-python", "false") == "true",
            "secrets": opts.get("no-secrets", "false") == "true",
        }

        log.info(f"Running CodeStyle gate for preset: {preset.cmake_preset}")
        _findings.clear()

        results: list[tuple[str, int]] = []
        if not skip["format"]:
            results.append(("clang-format", _check_clang_format()))
        if not skip["typos"]:
            results.append(("typos (codespell)", _check_typos()))
        if not skip["comments"]:
            results.append(("comment-quality", _check_comment_quality()))
        if not skip["doc-audit"]:
            results.append(("private-member-docs", _check_private_member_docs()))
        if not skip["cpp-style"]:
            results.append(("cpp-style", _check_cpp_style()))
        if not skip["structural"]:
            results.append(("structural", _check_structural()))
        if not skip["std-includes"]:
            results.append(("std-includes", _check_std_includes()))
        if not skip["module-deps"]:
            results.append(("module-deps", _check_module_deps()))
        if not skip["test-assertions"]:
            results.append(("test-assertions", _check_test_assertions()))
        if not skip["nolint"]:
            results.append(("nolint", _check_nolint()))
        if not skip["doc-identifiers"]:
            results.append(("doc-identifiers", _check_doc_identifiers()))
        if not skip["ui-labels"]:
            results.append(("ui-labels", _check_ui_labels()))
        if not skip["mermaid"]:
            results.append(("mermaid", _check_mermaid()))
        if not skip["python"]:
            results.append(("python (ruff, mypy, pytest)", _check_python()))
        if not skip["secrets"]:
            results.append(("secrets", _check_secrets()))

        from ci.utils.code_quality import write_report

        write_report("code-style", "code-style", _findings)
        log.info("─" * 60)
        log.info("CodeStyle summary:")
        total = 0
        for name, code in results:
            status = "OK" if code == 0 else f"FAILED ({code} issue(s))"
            log.info(f"  • {name:<22} {status}")
            total += code

        if total == 0:
            log.info("CodeStyle gate passed — no issues.")
            return 0
        log.error(f"CodeStyle gate failed — {total} issue(s) total.")
        return total
