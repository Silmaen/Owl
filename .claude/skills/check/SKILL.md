---
name: check
description: Pre-handoff gate for Owl changes — CodeStyle, build, tests and clang-tidy inside Docker, bounded to 8 cores. Use before calling a change done; `--quick` for the loop while working, `--fix` to apply the formatters first
---

# Check the current change before handing it back

Arguments: `--quick` checks the touched code only; `--fix` applies the formatters first. Without `--quick`, the full gate
runs: **once**, when the work is finished, never between two iterations nor for a small fix after a red CI job.

`RUN` below is `./docker_run.sh`, which bounds the cores itself. One heavy command at a time. Stop at the first failure.

1. `git diff --stat main...HEAD` and `git status` to know what changed (C++, Python, docs, shaders, CI).
2. `--fix`, on the changed files: `./docker_run.sh clang-format -i <C++ files>`,
   `./docker_run.sh poetry run ruff check --fix ci ci_action.py`, `./docker_run.sh poetry run ruff format ci ci_action.py`.
3. `RUN poetry run python ci_action.py CodeStyle linux-clang-release`.
4. C++, shaders or CMake changed:
   - `--quick`: build the touched targets, run the touched test categories and scenarios.
   - full: `./docker_run.sh cmake --preset linux-clang-release -S . -DOWL_WARNINGS_AS_ERRORS=ON` (the CI has it on), then
     `RUN cmake --build output/build/linux-clang-release -- -k 0` to see every error at once, then
     `RUN ctest --test-dir output/build/linux-clang-release --output-on-failure -j8 -LE slow`.
5. `--quick` stops here.
6. C++ changed: **commit first** (the scope ignores the working tree), `./docker_run.sh cmake --preset linux-clang-tidy
   -S .` when not configured or when a `.cpp` was added (a missing file is skipped in silence), then
   `RUN poetry run python ci_action.py ClangTidy linux-clang-tidy -- --diff_base=main`.
7. Public API changed: grep the old calls in `source/owl/private/**/{windows,android,webgpu}` and in `test/bench/`, which
   the Linux release preset does not compile.
8. Docs or public API changed: `RUN poetry run python ci_action.py Documentation linux-clang-release`. An Owl Nest help
   page is also looked at in the help panel (`tools/doc/capture_nest.py`).
9. `doc/pages/changelog.md` `[Unreleased]` and `doc/pages/roadmap.md` reflect the change.

Report each step as passed / failed / skipped (with the reason), quoting the first error of a failure.
