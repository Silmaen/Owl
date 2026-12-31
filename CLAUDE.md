# CLAUDE.md

Owl is a C++23 game engine (`OwlEngine`) with an editor (Owl Nest), a game runner, a Python CI wrapper and
GitLab CI pipelines. Version: `project(... VERSION ...)` in `CMakeLists.txt`; plan and last release in
`doc/pages/roadmap.md`, every release in `doc/pages/changelog.md`. Backends: graphics OpenGL 4.5 / Vulkan 1.3+ /
Null, input GLFW / Null, sound OpenAL / Null. ECS on EnTT with parent-child hierarchy. Platforms: Linux x64/arm64,
Windows x64 (MinGW), Android arm64, Web (exported games).

## Rules by area

`.claude/rules/<name>.md` loads by itself when a matching file is read **with the Read tool**. A file read through the
shell (`cat`, `sed`, `grep`) loads nothing: read the rule of the area yourself before changing anything there. Read
the matching `doc/pages/*.md` page before changing a subsystem.

| Rule                                        | Read it before touching                                   |
|---------------------------------------------|-----------------------------------------------------------|
| `cpp-style`                                 | any C++ file                                              |
| `module-layout`                             | a new, moved or included file of `source/owl/`            |
| `renderer`, `slang-shaders`                 | `renderer/`, GPU backends, shaders                        |
| `scene`, `script`, `data-pack`, `core-task` | the module of that name; Lua files and `engine_demo/` too |
| `editor`                                    | `source/owlnest/`                                         |
| `testing`                                   | `test/`                                                   |
| `cmake`, `dependencies`                     | CMake files, presets, Conan                               |
| `python-ci`                                 | `ci/`, `tools/`, any Python                               |
| `documentation`                             | any Markdown, changelog, roadmap, Doxygen                 |
| `ongoing-quality` (always loaded)           | everything: the bar of every PR                           |

## Build, test, run: Docker only

Every compiler, CMake, CTest, Poetry, clang-tidy or clang-format call runs **inside the build image**
through `./docker_run.sh`, which mirrors CLion's *Docker Owl* toolchain (image pinned by digest, your UID/GID, repo
mounted at its host path, `$HOME` = `../fake_home` → `/fhome` holding the Poetry venv, the Conan cache and ccache).
Never build natively, never install a tool on the host; if a tool is missing from the image, say so.

The script bounds the container to 8 cores at low priority, since the workstation is shared with the IDE: never lift it
(`OWL_DOCKER_CPUS=all`) without being asked, and run one heavy command (build, ctest, clang-tidy, bench) at a time.
`--gui` is not bounded: no build nor test suite through it.

```bash
./docker_run.sh cmake --preset linux-clang-release -S .          # configure (fetches deps)
./docker_run.sh cmake --build output/build/linux-clang-release --target <touched>
./docker_run.sh ctest --test-dir output/build/linux-clang-release --output-on-failure -j8 -R <touched>
./docker_run.sh bash -c 'cd output/build/linux-clang-release && bin/owl_<cat>_tests_unit_test --gtest_filter="Suite.*"'
./docker_run.sh --gui output/build/linux-clang-release/bin/OwlNest   # GPU + display + audio + host network
./docker_run.sh --perf perf ...                                      # ptrace / perf events
```

- **Presets**: `linux-clang-release` (default for dev and tests), `linux-clang-debug`, `linux-gcc-{debug,release}`,
  `windows-{gcc,clang}-{release,debug}`, `{linux,windows}-clang-tidy`, `linux-sanitizer-{address,thread,undefined-behavior}`,
  `linux-cross-arm64` (tests under QEMU), `linux-clang-minimal` (every `OWL_MODULE_*` off), `linux-bench`, `linux-fuzz`,
  `linux-include-check`, `web-release`, `web-minimal`, `android-arm64`. Coverage: `linux-gcc-debug` gates the merge
  requests, `linux-clang-debug` the nightly. `cpack` works in any release tree.
- Web and Android build in their own image:
  `OWL_DOCKER_IMAGE=registry.argawaen.net/builder/builder-{web,android}-ubuntu2604 ./docker_run.sh …`.
- Warnings are errors in the CI only: configure with `-DOWL_WARNINGS_AS_ERRORS=ON` before calling a branch ready.
- Output: `output/build/<preset>/{bin,lib}`, install in `output/install/<preset>/`. A root-owned build dir is chowned
  back through a throwaway root container.
- In a worktree add `-DOWL_CONAN_HOME=/fhome/.conan2-owl` at configure.
- New `.cpp` files of `source/` and `test/unit/<cat>_tests/` are picked up at the next build (`CONFIGURE_DEPENDS`).

## CI actions

`./docker_run.sh poetry run python ci_action.py <Action> <preset> [-- --opt=value]`; every action is a file of
`ci/actions/`, described in the `python-ci` rule and `doc/pages/continuous_integration.md`. The ones used locally:

- `CodeStyle`: read-only gate (format, typos, comments, docs, C++ style, headers, ruff, mypy). Cheap: run it first.
- `ClangTidy linux-clang-tidy -- --diff_base=main`: once, at the end, on **committed** work (`check` skill).
- `Test`, `Coverage`, `Documentation` (Doxygen, warnings are errors), `Bench`, `Fuzz`, `IncludeCheck`.

Before calling C++ work done: the `check` skill.

## Python

Poetry only (`pyproject.toml`): `poetry run …`, `poetry sync --no-root`. Never `pip`, never the system
Python, never a bare `conan`.

In a worktree Poetry creates a new, empty virtualenv of its own in the shared `/fhome`: reuse the one of the main checkout
(`./docker_run.sh poetry env info -p` there) with `./docker_run.sh env VIRTUAL_ENV=<that path> poetry run …`.

## Repository map

- `source/owl/public/`: public API, one folder per module = one namespace; `source/owl/private/`: implementation,
  mirrors it, third-party header wrappers in `core/external/`.
- `source/owlnest/`: editor (`sources/`: panels, documents, undo commands) and runner (`runner/`).
- `test/unit/<cat>_tests/`: Google Test; `test/unit/scenarios/`: `.owltest`; `test/unit/test_helper/`: helpers, fixtures.
- `test/{bench,fuzz,package}/`: `owl_bench` and its baseline, libFuzzer targets, Conan package test.
- `engine_assets/`: what the engine ships (fonts, Slang shaders, project templates, logo).
- `engine_demo/`: Engine Demo, the all-in-one showcase; `samples/`: one self-contained sample game per folder.
- `tools/`: Python tools, not installed (asset and sample generators, icons, documentation, coverage).
- `ci/`, `ci_action.py`, `.gitlab-ci.yml`, `ci/gitlab/`: Python CI and GitLab pipelines.
- `cmake/`, `CMakePresets.json`, `conanfile.py`, `conan.lock`: build modules, presets, dependencies.
- `doc/pages/`: user documentation (Doxygen + GitHub), `design/` for the design pages.

## Workflow

- Commits: one short imperative line, no body unless needed, **no `Co-Authored-By` or any attribution**.
  Commit locally on a branch (never on `main`); **never push nor open a merge request**: the maintainer does.
- Branch names: **`Feature/*` or `Experiment/*` only**, one branch per goal, linear history (rebase or cherry-pick,
  never a merge commit). A branch never tracks `origin/main` (`--no-track`).
- Never `git add -A`: other work may sit in the tree; add files by name.
- Merge request descriptions (when asked): a few bullets, what and why.
- Every PR updates `doc/pages/changelog.md` (`[Unreleased]`, one line per change), the `doc/pages/roadmap.md` badges
  and the relevant pages; root `CHANGELOG.md` / `ROADMAP.md` change at release. Moving items between release sections
  is the user's call.
- Comments and docs describe what exists, never its history; only the roadmap and the changelog carry history.
- A release cycle starts with a kickoff PR (version bump + roadmap reorg) before any feature code.
- When the user says "CI is green" / "main is clean", the merged code is the truth, even if the roadmap
  says otherwise. Confirm before modifying a working render path.

## Pitfalls

- `math::mat4{1.f}` is **not** identity (positional fill). Use `math::identity<float, 4>()`.
- `getRootPath()` (test helper) loops forever when CWD is the project root: run test binaries from the build dir.
- After changing the layout of a widely included public header (`Scene.h`, components), an incremental
  build can keep a stale object → heap corruption in an unrelated test. Rebuild with `--clean-first`
  before trusting the results.
- Code under `OWL_PLATFORM_WINDOWS`, Android or WebGPU is compiled by no Linux preset: after a public API change, grep
  the old calls in `source/owl/private/**/{windows,android,webgpu}`.
- A comment-stripping script keeps `// NOLINT*`, `// clang-format on/off` and `// IWYU pragma`, every pair balanced.
