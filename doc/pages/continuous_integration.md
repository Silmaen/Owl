# Continuous Integration {#page-ci}

[TOC]

**Level:** Expert. **Read first:** [Contributing](contributing.md).

This page documents the Owl Engine Continuous Integration: what GitLab CI runs and when, where the configuration
lives, and the analyses it relies on. For local build instructions see [Building Owl Engine](building.md); for
contribution conventions see [Contributing](contributing.md).

## Overview

Owl Engine is built and tested by **GitLab CI** on [gitlab.argawaen.net](https://gitlab.argawaen.net) (project
argawaen/Owl). Every job is one `ci_action.py` call (`ci/actions/`); the YAML only says which preset runs where and
when:

| File                              | Content                                                                       |
|-----------------------------------|-------------------------------------------------------------------------------|
| `.gitlab-ci.yml`                  | Merge request and `main` pipeline: rules, stages, the jobs.                   |
| `ci/gitlab/templates.yml`         | Shared blocks (runners, artifacts, analysis, bench) and the secrets they use. |
| `ci/gitlab/nightly-jobs.yml`      | What each nightly job does, as hidden jobs the two pipelines extend.          |
| `ci/gitlab/nightly.yml`           | The nightly child pipeline.                                                   |
| `ci/gitlab/nightly-unchanged.yml` | The child pipeline written when `main` did not move.                          |

| Area         | Coverage                                                                                                          |
|--------------|-------------------------------------------------------------------------------------------------------------------|
| Build / Test | Linux x64 — Clang Release, GCC Debug, Clang Debug (nightly); Windows x64 — Clang Release; Linux ARM64 (cross compiled) |
| Quality      | Code Style, clang-tidy, static analyzer, 3 sanitizers (Address + Leak, Thread, UB), include check, fuzzing, bench |
| Packaging    | Engine + Owl Nest archives of the tested release tree, per platform, published by the nightly                     |
| Reporting    | Findings as Code Quality reports, tests as JUnit, line coverage as Cobertura, all on the merge request            |

## Pipelines

```mermaid
flowchart TD
    subgraph MR["Merge request / main push (.gitlab-ci.yml)"]
        CS["code-style"] --> LCR["linux-clang-release"]
        CS --> GCC["linux-gcc-debug (coverage gate)"]
        CS --> WIN["windows-clang-release"]
        CS --> TIDY["clang-tidy (diff)"]
        CS --> BENCH["bench"]
        CS --> ASAN["sanitizer-address (main only)"]
    end
    subgraph NIGHT["Schedule 02:00 on main"]
        GATE["nightly-gate"] -->|"main moved"| CHILD["nightly child pipeline"]
        GATE -->|"unchanged"| SKIP["single job, nothing built"]
        CHILD --> N0["build: Clang Debug coverage, arm64 under qemu-user"]
        CHILD --> N1["analysis: TSan, UBSan, tidy, analyzer, include check, dependency report"]
        CHILD --> N3["validation: slow suite, bench, fuzz"]
        CHILD --> N4["package: Linux x64 and arm64, Windows, Android, Web (SDK and runners)"]
        N4 --> N5["smoke: Web game played, Android packages checked, every target exported from Windows and arm64"]
        N5 --> N6["release: assemble-nest (publish Owl Nest)"]
    end
```

## What runs when

| Job                                                                                          | Draft MR / `Experiment/*` | Ready MR | Doc-only ready MR | `main` push | Nightly |
|----------------------------------------------------------------------------------------------|---------------------------|----------|-------------------|-------------|---------|
| `code-style`                                                                                 | ✅                         | ✅        | ✅                 | ✅           | —       |
| `linux-clang-release` (Doxygen)                                                              | ✅                         | ✅        | ✅                 | ✅           | —       |
| `linux-gcc-debug` (coverage gate)                                                            | ▶                         | ✅        | ▶                 | ✅           | —       |
| `windows-clang-release`                                                                      | ▶                         | ✅        | ▶                 | ✅           | —       |
| `clang-tidy` (diff scope)                                                                    | ▶                         | ✅ (C++)  | ▶                 | ▶           | full    |
| `bench` (runner tag `bench`)                                                                 | ▶                         | ✅ (C++)  | ▶                 | ✅           | ✅       |
| `sanitizer-address`                                                                          | ▶                         | ▶        | ▶                 | ✅           | —       |
| `windows-{gcc,clang}-debug`, `windows-gcc-release`, `linux-gcc-release`                      | ▶                         | ▶        | ▶                 | ▶           | —       |
| `linux-clang-debug` (Clang coverage), `linux-cross-arm64` (qemu-user)                        | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `slow-suite` (Release, every test)                                                           | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `sanitizer-thread`, `sanitizer-undefined-behavior`                                           | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `static-analyzer`                                                                            | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `include-check`                                                                              | ▶                         | ✅ (C++)  | ▶                 | ▶           | ✅       |
| `fuzz`, `dependency-report`, `abi-report`                                                    | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `conan-package`                                                                              | ▶                         | ✅ (C++)  | ▶                 | ▶           | ✅       |
| `android-arm64`                                                                              | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `web-release` (Node tests)                                                                   | ▶                         | ✅ (C++)  | ▶                 | ▶           | ✅       |
| `package-linux-x64`, `-linux-arm64`, `-windows-x64`                                          | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `smoke-web`, `smoke-android`, `smoke-windows-host`, `smoke-arm64-host`                       | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `assemble-nest`                                                                              | ▶                         | ▶        | ▶                 | ▶           | ✅       |
| `sample-catalog`                                                                             | ▶                         | ▶        | ▶                 | ▶           | ✅       |

- ▶: the job shows, waiting for its ▶ (`when: manual`, `allow_failure: true`); left alone, it blocks neither the
  pipeline nor the merge. —: the job is not in that pipeline.
- **Draft merge requests** (title `Draft:`) and **`Experiment/*` branches** run Code Style and Linux Clang Release
  only: the fast verdict. An experiment is not meant to be merged as such; move the work to a `Feature/*` branch for
  the full one.
- **Ready merge requests** add the GCC Debug build (coverage gate), Windows Clang Release, clang-tidy and the
  benchmarks. Every job but Code Style and Linux Clang Release waits for its ▶ when only documentation moved (`rules:
  changes`: everything outside `doc/`, `.claude/`, the root Markdown files and `LICENSE`). clang-tidy and the
  benchmarks (C++) also wait for it when nothing but the sample games, the Engine Demo or `tools/` moved: neither
  reads them.
- **Presets no job builds** (MinGW GCC and Clang Debug, `linux-gcc-release`) have a job of their own in every
  pipeline but the nightly ones, waiting for its ▶ and never blocking (`.on-demand`).
- **Content tests**: the export and scenario cases listed in `test/unit/content_tests.txt` cover no engine line the
  other tests miss (measured test by test, `tools/coverage/per_test_coverage.py`): they check a game. A merge request
  runs those of the games its diff changes (a sample, a template, the Engine Demo, a scenario, read from the GitLab diff
  of the merge request), every one when it changes what all games use (`engine_assets/`, the export tests, the list) or
  when its diff cannot be read; a `main` push none. At night the slow suite runs them all, in release;
  `linux-clang-debug` and the sanitizers all but those of the sample games (`OWL_CI_CONTENT_TESTS=no-samples`), whose
  exports and scenarios cost several times more there; `linux-cross-arm64` none, the games being the x64 ones
  (`ci/utils/content_tests.py`). A test missing from the list runs everywhere.
- **A draft marked ready**: GitLab starts no pipeline when the draft status changes; *Run pipeline* on the merge
  request starts the ready set, which reuses what the draft already passed (see **Reuse**): only the jobs the draft
  left to their ▶ build. A pipeline run by hand always runs the ready set.
- **Merging** needs the last pipeline to succeed (*Settings > Merge requests > Pipelines must succeed*); this
  replaces any composite check.
- **`main` push**: Code Style, the three builds and the address sanitizer, on the merged result.
- **Nightly**: a pipeline schedule on `main` at 02:00 runs `nightly-gate` (`NightlyGate`), which writes the child
  pipeline only when `main` moved since the last successful scheduled pipeline, a single no-op job otherwise. The
  child pipeline builds nothing in the three package jobs beyond their own tree: each builds its release tree without
  testing it (the build jobs test the same presets, `linux-cross-arm64` the arm64 one, beside it), checks its
  `OwlEngine` SDK archive as a third party uses it (`SdkCheck`: unpacked in an empty folder, `test/package/` configured
  with CMake alone against it, built, and run where no cross toolchain is involved), then publishes the archives to the
  site (Linux x64 also publishes the documentation); `android-arm64` and `web-release` check and publish their SDK
  the same way. `conan-package` creates the OwlEngine Conan package and runs its `test_package` (`ConanPackage`). The five trees with a
  runner target (vendor `runner`: Linux x64 and arm64, Windows x64, Android, Web) also write their game runner archive
  (`PackageRunner`), published as a revision of type `r`, once per commit: a runner the site already serves for that
  commit is not pushed again, so it keeps matching the `runners.json` of the Owl Nest packages already published;
  `assemble-nest` waits for all five, adds `runners.json`
  (size and SHA-256 of each runner archive) and the Web runner to every Owl Nest package (`AssembleNest`) and
  publishes them ([Game export](design/game-export.md#game-export-templates)).
  `smoke-web` and `smoke-android` (stage `smoke`) wait for the Linux x64 package and for the Web or Android runner
  archive (kept as an artifact: a few MB): the Owl Nest of the package exports a template project on that runner
  (`SmokeExport`), then the Web game is played in the headless Chrome of the Web image (`tools/web/browser_run.py`, every
  scene of the pack), and the APK and the App Bundle are read by `apksigner`, `aapt2` and `bundletool`, which also
  rebuilds the universal APK ([Game export](design/game-export.md#game-export-smoke-tests)). `smoke-windows-host` (on
  the Windows agent) and `smoke-arm64-host` (under qemu-user, in the arm64 cross image) wait for every package and
  runner job (each keeps its runner archive as an artifact): the Owl Nest of that host exports the template for every
  target (`SmokeExport --host=… --target=all`), each export checked by the files it wrote. `assemble-nest` (stage
  `release`) waits for the four: an Owl Nest that cannot export is not published.
  `sample-catalog` (stage `release`) waits for every package and runner job and the four smoke tests: `PackageSamples`
  has the Linux x64 Owl Nest export each sample on every target (`--input` the package archives, `--url` the runners
  of the delivery server) and writes the source archives, the games, `catalog.json` and its bundle; `PublishSamples`
  checks every file against the catalog and pushes them as revisions of type `s`, the bundle last. On `main` the
  runners come from the server and the files are published; elsewhere a `--partial` rehearsal publishes nothing
  ([Sample catalog](design/sample-catalog.md)).
- **Stages and chains**: the same stages in a merge request and in the nightly pipeline. `style` holds Code Style;
  `build` the compilations that run their tests (the Clang Debug one measures its coverage, the arm64 one runs under
  qemu-user); `analysis` clang-tidy, the static analyzer, the include check, the
  three sanitizers and the dependency report; `validation` what is too long for a build (the slow suite, the
  benchmarks, the fuzzers); `package` the packages and the runners, untested; `smoke` and `release` after
  them. What really orders the jobs is `needs`, so a job starts as soon as what it reads is there, not when its stage
  begins. A package job writes its archives wherever it runs (`OWL_CI_PACKAGE=true`, `main` otherwise), but only `main`
  and the release tags publish them (`OWL_PUBLISH`, set by the job templates).
- **Nightly jobs in a merge request**: every nightly job but `clang-tidy` and `bench` (already in the merge request,
  scoped to its diff) waits for its ▶ in its own stage, under its own name, never blocking. The package and runner jobs
  are single jobs, playable alone. The ones that read their archives, the `smoke-*` jobs, `assemble-nest` and
  `sample-catalog`, start **the whole chain they need** in a child pipeline (`ci/gitlab/chain-*.yml`): one ▶ on `smoke-web` runs
  `package-linux-x64`, `web-release`, then the smoke test. A job of the chain whose work already ran on this very commit,
  played by hand in the merge request or by an earlier chain, puts its archives back instead of building them
  (`OWL_CI_RESTORE`, from the artifacts of that job, read with `OWL_GITLAB_API_TOKEN`; without the token or the
  artifacts it builds). Off `main` `assemble-nest` is a rehearsal: it assembles with the runners the jobs kept as
  artifacts (the Web and Android ones, a few MB each) and publishes nothing.
- **Nightly by hand**: *Build > Pipelines > Run pipeline* on any branch with `NIGHTLY` = `true` runs the gate and the
  whole child pipeline on that branch, whether it moved or not, and none of the usual jobs; only `main` publishes.
  `NIGHTLY_SCOPE` = `quick` keeps the packages, the smoke tests, `assemble-nest` and `sample-catalog`: an assembled
  Owl Nest (published on `main`) without the builds, analyses and sanitizers.
- **Release tag**: a tag `X.Y.Z` runs the gate and the quick child pipeline on the tagged commit, and nothing else; the
  gate fails when the tag is not the version of `CMakeLists.txt`. It publishes the packages, the runners, the sample
  catalog and the documentation of the release, before the version is marked stable on the site.
- **Released version**: the site keeps a version marked stable as it is and refuses (`406`, "is a release (stable)")
  any commit it does not hold and any documentation. `push_revision` (`ci/utils/publish.py`) takes that answer as a
  skip and sends nothing more to that version. It writes the version in `output/frozen_release`, an artifact of the
  package jobs: `assemble-nest` and `sample-catalog` then take every runner from the artifacts instead of the site
  (which never got those of this commit), play their exports and upload nothing. The nightlies of `main` between a
  release and the version bump stay green. Any other refusal still fails the job.
- **Reuse**: in a pipeline a push or a merge request started, a job that a successful job of the same name already
  ran on a commit with exactly the same tree (GitLab's `compare`, no diff) builds nothing and keeps that verdict: the
  pipeline of a draft marked ready, the `main` pipeline of an up-to-date merge request, a push of the same content.
  The builds check it in `BuildAndTest` (which also keeps the coverage figure), Code Style, clang-tidy and the
  benchmarks call `Reuse` first (`ci_action.py Reuse <preset> && exit 0`); clang-tidy only on the very same commit,
  its scope being the diff from the merge base. Never a job that packages, one started by ▶, a pipeline run by hand,
  a nightly one, nor with `OWL_CI_REUSE=false`; no artifact is kept for it.

Code Style and Linux Clang Release run on documentation-only merge requests because those paths are their input:

- **Code Style** — codespell and the markdown checks read `doc/` and the root markdown files; `doc-identifiers`
  checks that every symbol, file or `OWL_*` option cited between backticks in `doc/pages` exists in the repository
  (`ci/utils/doc_identifiers.py`: the changelog, the roadmap and the design pages are skipped, the short list of
  names living elsewhere is `EXCEPTIONS`, each with its reason); `ui-labels` checks that every button, menu or field
  the help names in bold is a label of Owl Nest (`ci/utils/ui_labels.py`).
- **Linux Clang Release** — the only job whose preset (`linux-clang-release`) sets `OWL_ENABLE_DOCUMENTATION=ON`;
  Doxygen documents it, with `WARN_AS_ERROR=YES` over `doc/`, `README.md`, `CHANGELOG.md`, `ROADMAP.md` and
  `CONTRIBUTING.md`.

## Published archives and their checksums {#ci-checksums}

Every archive the CI publishes to the delivery site (the Owl Nest packages, the Engine SDK archives, the game
runners) has its SHA-256, computed by the job that publishes it (`PublishPackage`, `ci/utils/checksums.py`):

- the push of the archive carries it, in a `sha256` field beside `hash`, `branch` and `flavor_name`;
- the job adds it to `sha256sums.txt`, beside the archives of its tree, in the format of `sha256sum` (one
  `<digest>  <file>` line per archive, sorted by name; the lines of the archives other jobs published are kept);
- each Owl Nest package also lists its runners, with their size and SHA-256, in `runners.json`, and the sample
  catalog lists every sample file the same way in `catalog.json`.

The site (OwlDelivery, a repository of its own) stores the archive and answers with the revision page; showing the
`sha256` field there and serving the list of a revision as a file is a change on the site's side. A tool that holds
the list checks a download with `sha256sum -c --ignore-missing sha256sums.txt`.

The site serves the archives to one user agent, exactly `OwlNest/X.Y.Z` (the engine version), and answers 403 to any
other outside its home page: it keeps robots and anonymous scripts out. The prefix reserved for the build tools of a
game (a fetch script, the CI of a game) is `OwlTool/`, followed by the tool name and version (OwlTool/fetch-1.0); the
site lets it through once its known clients list it ([Downloading Owl from a build tool](building.md#building-download)).

## Reports

- **Findings** (Code Style, clang-tidy, static analyzer) are GitLab Code Quality reports
  (`ci/utils/code_quality.py`): the merge request shows the new ones on the diff.
- **Tests** are JUnit reports; a build job (`BuildAndTest`) reads from its preset what to build, test, cover,
  document and package.
- **Coverage** is a Cobertura report plus the `coverage:` regex of the job. The `Coverage` action fails the job when
  the line coverage of the engine (without backends, `gcovr.cfg`) is more than one point below the last successful
  job of the same name on `main`, read through the GitLab API (`OWL_GITLAB_API_TOKEN`); without the token the job
  fails. The raw figures (`gcovr-raw.cfg`: the engine with its backends, the backends alone, Owl Nest) are logged
  next to it and gate nothing.
- **Coverage jobs** (`linux-gcc-debug`, `linux-clang-debug`) leave the image tests out (label `render`): they measure
  the graphics backends `gcovr.cfg` leaves out of the gate, run in the release jobs, and took 5 to 6 minutes of the
  merge request's debug job.
- **CI code coverage**: Code Style runs the pytest suites of `ci/` with pytest-cov and logs how much of `ci/` they
  cover; the figure is measured, not gated.
- **Benchmarks** compare with `test/bench/baseline/<preset>.json`; only the runner tagged `bench` measures them. A
  pipeline run by hand with `BENCH_CALIBRATE=true` (and `BENCH_ROUNDS=<n>`) publishes a proposed baseline instead
  (see `test/bench/README.md`).
- **Benchmarks alone**: *Build > Pipelines > Run pipeline* on any branch with `BENCH_ONLY` = `true` runs the
  `bench-by-hand` job and nothing else, without waiting for Code Style. `BENCH_FILTER` keeps the benchmarks whose name
  contains one of its texts (`physics/,serialize/save`), with or without `BENCH_CALIBRATE`. Its success is never reused
  for the `bench` job, which measures everything.
  The bench job fails before measuring when a CPU of its runner has a frequency governor other than `performance`:
  the cores of a thread pool would idle at their lowest frequency and the multithreaded benchmarks run about three
  times slower. The runner boots with `cpufreq.default_governor=performance` so a reboot or a kernel upgrade keeps it.

## Build images {#ci-images}

Every image a job runs in, and the development image of `docker_run.sh`, is pinned by its digest
(`registry.argawaen.net/builder/<image>@sha256:…`), the same digest in every file (`ci/tests/test_image_pins.py`). A
new image reaches the CI only through a commit that bumps its digest: the tree changes, so `Reuse` never takes a
verdict given in another image.
The development image is public ([Development image](building.md#building-dev-image)). Read the digest of a pushed image with
`docker buildx imagetools inspect registry.argawaen.net/builder/<image>:latest --format '{{.Manifest.Digest}}'`.

## GitHub status and nightly triage {#ci-github-triage}

- `github-pending` (first) and `github-success` or `github-failure` (last) publish the state of the pipeline on its
  commit in the GitHub mirror (`PublishStatus`, check `gitlab/pipeline`, linked to the pipeline). They need
  `GITHUB_STATUS_TOKEN`; without it, or when GitHub refuses, they warn and pass. GitLab gives no job the credentials of
  the push mirror: the variable holds a copy of the mirror's token, which needs the *Commit statuses: write*
  permission (`repo:status` for a classic token) besides *Contents: write*.
- The last job of a nightly, `nightly-triage` (`NightlyTriage`), writes `output/nightly-triage.md`: the failures to
  fix the next morning, apart from the jobs marked unstable. A job is marked unstable with `allow_failure: true` and the
  reason in a comment above it: it fails without turning the nightly red, and the triage still lists it.

## Runners and secrets {#ci-runners}

Jobs take tagged runners: `linux` + `docker` + `amd64` (an arm64 runner never takes an x64 image), `windows`, and
`bench` (one machine, so timings stay comparable). The runner configuration provides `CONAN_HOME` and `CCACHE_DIR` on persistent volumes, `SYS_PTRACE` and
`seccomp=unconfined` for the sanitizers, and qemu-user (`binfmt_misc`) for the arm64 tests; the YAML sets none of them. The YAML sets `CCACHE_MAXSIZE` to 100 GiB, since every preset of a runner shares the one cache.
The runners share their compiled objects and their GitLab caches through two optional servers, see
[CI Cache Servers](ci_cache_servers.md).
Conan's cache takes one writer at a time, so each concurrent slot of a runner uses its own `$CONAN_HOME/slot-<n>`.

The secrets are masked project CI/CD variables, never in the repository:

| Variable                                                                            | Used for                                                                             |
|-------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------|
| `OWL_DEPLOY_URL`, `OWL_DEPLOY_LOGIN`, `OWL_DEPLOY_PASSWORD`                         | Publishing packages and documentation                                                |
| `OWL_CONAN_CACHE_URL`, `CONAN_LOGIN_USERNAME_OWL_CACHE`, `CONAN_PASSWORD_OWL_CACHE` | The Conan binary cache                                                               |
| `OWL_GITLAB_API_TOKEN`                                                              | Coverage reference and nightly gate (`read_api`)                                     |
| `CCACHE_REMOTE_STORAGE`                                                             | The compiled objects shared by the runners ([CI Cache Servers](ci_cache_servers.md)) |

## Fuzzing {#ci-fuzzing}

`linux-fuzz` builds every `test/fuzz/*_fuzzer.cpp` (libFuzzer, `OWL_FUZZING=ON`) with AddressSanitizer. The `Fuzz` action
runs the `owl_*_fuzzer` programs, one per processor at a time (`-- --jobs=<n>`), each for five minutes, a minute in the
nightly job (`-- --time=<seconds>`, `-- --fuzzer=<name>` for one) on `output/fuzz/<fuzzer>/corpus`, seeded from `test/fuzz/corpus/<name>/` when that folder exists. A crash, a leak or a
timeout fails the job; its input lands in `output/fuzz/<fuzzer>/artifacts/`, kept as the job's artifacts, and
replays with `bin/<fuzzer> <input>`.

One target per file format the engine parses itself, each feeding arbitrary bytes to the loader and, on success,
writing the result back: `pack_reader`, `net_session`, `yaml` and `yaml_binary` (the parser under every document),
`scene`, `prefab`, `entity`, `save`, `tilemap`, `tileset`, `animation_clip`, `hud_theme`, `sound_cue`, `voxel_block`, `voxel_structure`,
`font_settings`, `dialogue`, `sequence`, `data_table`, `localisation`, `asset_meta`, `asset_registry`, `action_map`,
`match_rules`, `replay`, `pcg_graph`, `behaviour_tree`, `visual_script`, `extension_manifest`, `material`,
`render_stack`, `isometric_objects`, `color_lut`, `node_canvas`, `pixel_art` and `settings`. A new loader of an
untrusted file gets its target in the same change; an input that once crashed stays in `test/fuzz/corpus/<name>/` as
a regression seed.

```bash
./docker_run.sh poetry run python ci_action.py Build linux-fuzz
./docker_run.sh poetry run python ci_action.py Fuzz linux-fuzz -- --time=60
```

## ABI report {#ci-abi-report}

Informative: an ABI change never fails the job, the 1.x versions promise source compatibility only
([API Stability](api_stability.md)). The `abi-report` job builds the engine alone in `linux-clang-debug` (about a
minute and 3 GB for the dump: GCC's debug information takes six times as long and 10 GB), then `AbiReport`:

- `abidw` dumps the ABI of `libOwlEngine.so`, the types of `source/owl/public/` only, to `output/abi/OwlEngine.abi.xz`;
  the job keeps it a month;
- the reference is that file in the artifacts of the last successful `abi-report` job of `main` (the nightly one), or
  `-- --reference=<file>`; without one, the dump alone is written;
- `abidiff` compares them into `output/abi/abi_report.txt`, its summary in the log, without the experimental API (none in 1.0.0) and
  the standard library instantiations (`ci/abi_experimental.abignore`, kept in step with the `@ingroup experimental`
  headers).

A merge request runs it on its ▶ to see what it changes against `main`. A removed function or variable is logged as
a warning; a changed layout or enumeration is a change, read in the report.

```bash
./docker_run.sh poetry run python ci_action.py Build linux-clang-debug -- --target=OwlEngine
./docker_run.sh poetry run python ci_action.py AbiReport linux-clang-debug -- --reference=output/OwlEngine-main.abi.xz
```

## Dependency report

On `main`, Build Linux x64 / Clang ends with the `DependencyReport` action. It never fails the job.

- ConanCenter: `conan graph outdated` on `conanfile.py` (every option on) resolves the whole graph, transitive
  packages and build tools included, the local recipes through the `owl-local` remote (registered as
  `cmake/Conan.cmake` does, so the result does not depend on the cache); every version of each flagged package is
  then listed on ConanCenter, because Conan's own "latest" sorts `cci.<date>` snapshots above semantic versions and
  can hide a real update.
- Upstream: the tags of the GitHub or GitLab repository of each source of `conan/recipes/` (second sources
  included); sources pinned to a commit or hosted elsewhere are not checked.

An update counts within its scheme (semantic or date), with the same flavour (`-docking`), and as a pre-release only
after a pre-release; `KNOWN_FALSE_POSITIVES` keeps the few older versions that sort higher (ImGuizmo 1.83). Each update
is logged as a warning, the list written to `output/dependency_report.json` and its count logged (`-- --no-upstream` skips the tags).

```bash
./docker_run.sh poetry run python ci_action.py DependencyReport linux-clang-release
```

## Include check

A recent libstdc++ (MSYS2 MinGW) does not include `<cstdint>`, `<mutex>`, … transitively, so a file that
names `uint32_t` or `std::mutex` without including the header breaks the Windows build while every Linux
configuration stays green — the precompiled header `owlpch.h` hides the gap. Two complementary gates catch it
on Linux:

- **`std-includes` (Code Style)** — a lexical audit (`ci/utils/std_includes.py`): every file under `source/`,
  `test/unit/` and `test/bench/` must include the standard header of each `std::` symbol, `uint*_t` and `size_t` it names.
  A `.cpp` may rely on its own header and on `owlpch.h`. Fast, runs on every merge request, any platform.
- **Include Check (`linux-include-check`)** — `ci_action.py IncludeCheck` configures the preset (it sets
  `OWL_INCLUDE_CHECK=ON`) and builds `owl_include_check`, defined in `cmake/IncludeCheck.cmake`:
  - `owl_header_check` compiles every header of `source/owl/{public,private}`, `source/owlnest/{sources,runner}`,
    `test/unit/test_helper` and `test/bench/` alone in a generated translation unit;
  - `owl_source_check` compiles every `.cpp` of the engine, the editor, the runner, the tests and the bench again;
  - both with the flags of the real target, **without the PCH**, against libc++ with
    `_LIBCPP_REMOVE_TRANSITIVE_INCLUDES` (`-Wno-everything`: only the hard errors matter). Nothing is linked, so
    the libstdc++-built dependencies are no obstacle.

Run it locally (the build image ships libc++):

```bash
./docker_run.sh poetry run python ci_action.py IncludeCheck linux-include-check
./docker_run.sh cmake --build output/build/linux-include-check --target owl_header_check   # headers only
```

The compile check catches project headers that are not self-contained too (a missing `core/Macros.h`), which
the lexical audit cannot see; the lexical audit catches what libc++ happens to provide transitively.

## Clang-tidy scoping

`linux-clang-tidy` configures the tests too (`OWL_TESTING=ON`) but never runs them (`run_tests: false` in its
`vendor.silmaen` block, which wins over `OWL_TESTING`), so clang-tidy covers `test/` (about 510 translation units):
`test/unit/.clang-tidy` inherits the root configuration minus the checks whose pattern is the point of a test
(suspicious argument order, copies and moves under test, float loop counters, …). The static analyzer leaves `test/`
to clang-tidy (`ANALYZER_SKIPPED`) and analyses the engine and the editor only.

The `clang-tidy` job of a ready merge request is the one this concerns. It analyses only the translation units that
merge request can change the verdict of. The nightly `clang-tidy` and `static-analyzer` jobs, a pipeline run by hand
and every case where the narrowing cannot be trusted analyse all of them.

The analysis is **not** hooked into the compiler. `cmake/Sanitizers.cmake`
deliberately leaves `CMAKE_CXX_CLANG_TIDY` unset (for the two `*-clang-tidy`
presets, the only ones that set `OWL_ENABLE_CLANG_TIDY`) and only turns on
`CMAKE_EXPORT_COMPILE_COMMANDS`; the job's `ClangTidy` action then drives
clang-tidy from `compile_commands.json`. The compiler hook has no way to skip a
file, so selecting a subset is only possible from outside it.

The tree is **configured, not compiled** (`build_args` = `-- --configure_only`): clang-tidy needs the compilation
database and the headers, all of them in the sources or staged by the configure (imgui bindings), and the tidy
presets have no precompiled header nor C++ module scan whose build outputs a command would point at.

### How the subset is built

```mermaid
flowchart TD
    MB["mergeBase..HEAD<br/>(git diff)"] --> CPP[".cpp touched"]
    MB --> HDR["headers touched"]
    MB --> CMK["CMakeLists / *.cmake / presets"]
    CMK --> CMP["merge base configured too:<br/>units whose compile command moved"]
    MB --> CFG[".clang-tidy / conanfile.py<br/>conan.lock / conan/"]
    HDR --> DEPS["clang-scan-deps or ninja -t deps<br/>reverse include closure"]
    DEPS --> TU["every .cpp that includes them,<br/>directly or transitively"]
    CPP --> RUN["clang-tidy -p build_dir"]
    TU --> RUN
    CMP --> RUN
    CFG --> FULL["full scope<br/>(flags or check list moved)"]
```

The header step is the one that matters: a `.cpp` outside the diff still gets
analysed when it includes a header the merge request touched. The closure is the
complete include list of every object file — so an indirect include, several
headers deep, is covered too. In a configured tree it comes from `clang-scan-deps`
over the compilation database (preprocessing only, about 5 s for the whole tree on
four cores); in a built tree, from ninja's own dependency database. In practice a change to a core header
(`math/matrices.h`) selects nearly every unit, and a change confined to an
editor panel selects a handful.

A CMake input (`CMakeLists.txt`, `*.cmake`, a preset file) does not widen to everything: the merge base is checked
out in a temporary worktree and configured with the same preset beside the build folder (about 15 s, its Conan
binaries are cached), and the units whose compile command differs between the two databases join the scope. A
change that moves no flag adds nothing; one that moves a global flag adds every unit.

### Diff base

The base is the merge request's **merge base**, `CI_MERGE_REQUEST_DIFF_BASE_SHA`, passed to the action as
`--merge_base`. Not the target branch's head: that head
also carries everything that landed on `main` since the branch started, so
diffing against it would report other contributors' findings on this pull
request. When it is empty the action derives the merge base locally from
`--target_branch` using git's three-dot form, which is the same comparison.

### Falling back to the full scope

Narrowing is an optimisation; missing a finding is not an acceptable failure
mode. Any of these analyses everything:

| Situation                                                                       | Why                                    |
|---------------------------------------------------------------------------------|----------------------------------------|
| not a merge request (nightly, `main`, manual run)                                         | nothing to narrow against              |
| no usable diff base                                                             | the range would be a guess             |
| the diff is empty against the base                                              | a real merge request changes something — bad base |
| `conanfile.py`, `conan.lock`, `conan/` (recipes, profiles)                      | dependencies moved                     |
| `.clang-tidy`                                                                   | the check list itself changed          |
| git, `clang-scan-deps` (or ninja) unavailable, or a scan error                  | the mapping cannot be built            |
| a CMake input changed and the merge base does not configure                     | the moved commands cannot be compared  |

Every fallback is logged with its reason, so a run that looks unexpectedly long
says why in the job log.

### Units that passed before

Inside the scope, full or narrowed, a unit is analysed only when its verdict can have changed
(`ci/utils/analysis_cache.py`). Its fingerprint hashes:
- the preprocessed text, which keeps its comments (`NOLINT`, `IWYU pragma`), its macro definitions and its
  `#include` lines (`-E -C -dD -dI`, about 0.3 s per unit);
- the compile command, the checks of the unit;
- the clang-tidy version and every `.clang-tidy` file.

The paths that change from one runner, Conan slot or package build to the next are rewritten before hashing: a
Conan package folder (`<home>/p/b/imguic711cc0596e9a`) becomes `<conan>/imgui`, the checkout becomes `<root>`. The
content of every header is still hashed, so only where it lies is ignored.

A fingerprint found among the units that passed is reported `(unchanged, passed before)`. Any other unit, a
unit with a finding included, is analysed. The fingerprints of each tool are kept in
`output/analysis_cache/<report>.json`, a GitLab cache of the job, kept even when the job fails, and in the job's
artifacts. A GitLab cache stays on its runner, so the job also adds the verdicts of the last job of its name on the
default branch, child pipelines included (`--shared_cache=<job>`): a night on another runner starts from them. A
verdict unused for 30 days is dropped. A night where only an editor panel changed analyses a handful of units instead
of about 700.

The nightly `static-analyzer` has a time budget (`ANALYSIS_BUDGET`, `--time_budget=<minutes>`, 150 for a 3 h
timeout). No unit starts after it: the units left are logged `(left for the next run)` and counted in a warning, the
verdicts found are kept, and the next night, which finds them in the cache, analyses the rest. The cache is written
every 50 units too, so a job killed by its timeout keeps what it verified. A finding still fails the job.

### Running it locally

```bash
poetry run python ci_action.py Build linux-clang-tidy -- --configure_only  # the compilation database
poetry run python ci_action.py ClangTidy linux-clang-tidy  # full scope

# What would a merge request against main analyse? (--dry_run stops before the analysis)
poetry run python ci_action.py ClangTidy linux-clang-tidy -- --diff_base=main --dry_run
```

`--full` forces the full scope, `--no_cache` analyses every unit of the scope even when it passed before,
`--jobs=N` caps the parallel clang-tidy processes (default: one per available core, from the scheduler affinity
mask).

The findings are written as a GitLab Code Quality report (`output/code-quality/*.json`): the merge request lists the new ones, and a finding fails the job.


## Cross-references

- [Building Owl Engine](building.md) — local CMake invocations and CI action wrappers
- [Contributing](contributing.md) — coding conventions and merge request workflow
- [Roadmap](roadmap.md) — ongoing-quality priorities and per-release goals
