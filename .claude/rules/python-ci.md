---
paths:
  - "**/*.py"
  - "pyproject.toml"
---

# Python & CI Conventions

## Environment

- **Always** `poetry run`, inside the build image; never `pip` nor the system Python.
- Install/sync: `poetry sync --no-root`
- Python version: >=3.12

## CI Entry Point

```bash
./docker_run.sh poetry run python ci_action.py <Action> <preset> [-v] [-q] [-- --extra=args]
```

| Action                                                    | What it does                                                                           |
|-----------------------------------------------------------|----------------------------------------------------------------------------------------|
| `Build`, `Test`, `Clean`, `Documentation`, `Help`         | As named; `Test` takes `--jobs=<n>`, else the CPU affinity mask.                       |
| `Coverage`                                                | gcovr via `gcovr.cfg` (never CLI filters).                                             |
| `CodeStyle`                                               | Read-only gate, see below.                                                             |
| `ClangTidy`                                               | clang-tidy or `--tool=analyzer`, see below.                                            |
| `IncludeCheck`                                            | Every header and source compiled alone, strict libc++, no PCH.                         |
| `Bench`, `Fuzz`                                           | `owl_bench` against `test/bench/baseline/<preset>.json`; each fuzzer for a fixed time. |
| `BuildAndTest`                                            | One CI build job: configure, build, test, cover, document, package.                    |
| `NightlyGate`, `NightlyTriage`, `Reuse`                   | Pipeline plumbing: child pipeline, failure report, job reuse.                          |
| `DependencyReport`, `AbiReport`                           | Informative: newer dependencies, ABI changes against `main`.                           |
| `SdkCheck`, `ConanPackage`                                | The SDK archive and the Conan package used as a third party does.                      |
| `Package`, `PackageRunner`, `AssembleNest`, `SmokeExport` | Archives, game runners, Owl Nest with its runners, exported template played.           |
| `PackageSamples`, `PublishSamples`                        | Archives and exported games of every sample, then their upload.                        |
| `PublishDoc`, `PublishPackage`                            | Upload to the delivery site.                                                           |

Jobs, stages and what runs when: `doc/pages/continuous_integration.md`.

### ClangTidy

Reads the preset's `compile_commands.json` (configured, not built; reconfigure after adding a `.cpp`, or it is skipped
in silence). A merge request, or `--diff_base=<ref>`, analyses the units the **committed** diff can affect; a unit whose
fingerprint passed before is skipped (`ci/utils/analysis_cache.py`). Two invariants when changing it: a doubtful case
falls back to the full run, never to a narrower scope; anything the verdict reads stays in the fingerprint. Details:
`doc/pages/continuous_integration.md#clang-tidy-scoping`.

### CodeStyle

It only inspects. The docstring of `ci/actions/code_style.py` describes every sub-check; each one is disabled with
`-- --no-<name>=true`. What to do about the less obvious ones:

- **comment-quality**, **private-member-docs**, **cpp-style**, **std-includes**: see the `cpp-style` rule.
- **typos**: a legitimate identifier goes in `ci/codespell-ignore-words.txt`.
- **module-deps** / **public-deps**: see the `module-layout` rule.
- **test-assertions**: every `TEST*` asserts something; a smoke test uses `EXPECT_NO_THROW`.
- **nolint**: a `NOLINT(...)` naming a check `.clang-tidy` does not enable is dead, remove it.
- **doc-identifiers**: a symbol, file or option between backticks in `doc/pages` must exist; fix the page, never
  widen `EXCEPTIONS` for a renamed symbol.
- **ui-labels**: bold in the Owl Nest pages is for its labels only (whole words of a string of `source/`); emphasis is
  written in italics.
- **mermaid**: the diagram must be drawn by `tools/doc/mermaid_svg.py`.
- **python**: fix with `poetry run ruff check --fix` and `poetry run ruff format`; `mypy` and `pytest ci/tests` too.

Doxygen is not run here: `Documentation` does it, warnings being errors.

**Report findings through `_diag()`**, never `log.error()` directly. It prints
`<repo-relative path>:<line>:<column>: error: <check>: <message>` — the
GNU/clang diagnostic shape `ci/utils/code_quality.py` turns into the GitLab Code Quality
report shown on the merge request. A finding printed in any other shape never
leaves the job log. Whole-file findings go on line 1; advisory ones pass
`level="warning"`.

## Adding a New CI Action

1. Create `ci/actions/myaction.py`
2. Define a class inheriting from `BaseAction`:

```python
from ci.actions.base.action import BaseAction
from ci.utils.preset import PresetConfig


class MyAction(BaseAction):
    def run(self, preset: PresetConfig, extra_args: list[str] | None = None) -> int:
        # return 0 for success, non-zero for failure
        return 0
```

3. Action is auto-discovered (no registration needed)

## Code Conventions

- Type hints on all function signatures; the code passes `ruff` and `mypy` (CodeStyle `python` sub-check)
- Build output through `run_command(..., MODE_FOR_NINJA)`: only `: error:`, `FAILED:`, a stopped build and link
  errors are logged as errors, `: warning:` as warnings, the rest as information
- Use `pathlib.Path` for file paths (not string concatenation)
- Logging via `ci.log` (standard Python logging, autoconfigured for GitLab CI/Rich)
- Return `int` exit codes from actions (0 = success)
- Use `from __future__ import annotations` if needed for forward refs
- Stateless actions: instantiated once, reused across calls

## Secrets

- **Never a secret in argv or in a log.** A password, token or key is read from an environment variable
  with `ci.utils.secrets.get_secret()` (which registers it for masking), never from an extra argument;
  refuse one passed as an argument with `reject_secret_args()`. GitLab provides it as a masked CI/CD
  variable of the project (the list is in `ci/gitlab/templates.yml`).
- Never hand a secret to a child process on its command line: call the library in process (`requests`) or pass it through the child's environment.
- Log commands only through `run_command` / `redact_command()`, never `' '.join(cmd)`; anything else that
  may echo a secret (server responses, exceptions) goes through `redact()`. Do not log a dict or object
  that holds a secret.
- Never download and execute code at CI time; publication uses the in-repository client in
  `ci/utils/publish.py` (HTTPS only).

## Tests

`./docker_run.sh poetry run pytest` runs `ci/tests/`. Tests use fake values and mocks only (no network, no real
credential, no real publication) and write only to `tmp_path`. They also run in the CI with the real `CI_*` variables: a
test of code reading them clears or sets each one.
