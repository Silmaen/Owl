# Owl Engine benchmarks

`owl_bench` is a single executable of CPU micro-benchmarks for the engine, run headless on the Null render
backend. It uses a small in-house harness
(`test/bench/harness/Bench.h`): `steady_clock`, warm-up samples, auto-calibrated batch size, median, quartiles,
CSV / JSON output. It is off by default (`OWL_BENCHMARK=OFF`); the CI runs it against a baseline in every ready merge
request, on every push to `main` and in the nightly (see [In CI](#in-ci)).

## Build

Use a build directory of its own, inside the Docker image:

```bash
./docker_run.sh cmake --preset linux-clang-release -S . -B output/build/linux-clang-release-bench -DOWL_BENCHMARK=ON
./docker_run.sh cmake --build output/build/linux-clang-release-bench --target owl_bench
```

## Run

Run from the `bin/` directory (the dummy application looks up `engine_assets/` and `engine_demo/` from
its working directory). Pin it to one performance core to cut the noise (CPUs 0-15 are P-cores on the
reference i9-13950HX):

```bash
cd output/build/linux-clang-release-bench/bin
../../../../docker_run.sh taskset -c 6 ./owl_bench --csv=bench.csv --json=bench.json
```

| Option              | Default | Meaning                                               |
|---------------------|---------|-------------------------------------------------------|
| `--filter=<text>`   | (all)   | Run only the benchmarks whose name contains `<text>`. |
| `--exclude=<text>`  | (none)  | Skip the benchmarks whose name contains `<text>`.     |
| `--samples=<n>`     | 15      | Timed samples per benchmark.                          |
| `--warmup=<n>`      | 2       | Minimum untimed samples before the timed ones.        |
| `--warmup-ms=x`     | 50      | Minimum duration of the untimed samples.              |
| `--min-sample-ms=x` | 10      | Minimum duration of one sample (sets the batch size). |
| `--csv=<file>`      | (none)  | Write the results as CSV.                             |
| `--json=<file>`     | (none)  | Write the results, metrics and load average as JSON.  |
| `--verbose`         | off     | Keep engine warnings and errors in the output.        |

Groups (name prefixes): `scene`, `serialize`, `prefab`, `renderer2d`, `hud`, `tilemap`, `frame`, `voxel`,
`script`, `physics`, `sample` (the Engine Demo scenes), `budget` (Play frames of reference views of the large-world
scenes, rendering included: the cockpit of the far orbit, the eye 400 m from the free-shaped Pebble, the ground of the
planet walk; `_eye_offset` checks that the eye stayed where it was placed), `assembly` (an assembly of 500 parts drawn part by part,
merged, and far assemblies as impostors), `slang`, `iso`, `path`, `mcp`, `culling`, `ai`, `replay`. The first Slang compilation is only "cold" when `slang` is the first group to
merged, and far assemblies as impostors; `assembly/exposure` draws the exposed areas of 500 parts along a new direction
merged, merged with 200 parts heated each frame (`_heated`), and far assemblies as impostors; `assembly/exposure` draws
merged, merged with 200 parts heated each frame (`_heated`), merged and pushed as one body with a straight or a bending
drawing (`_pushed_rigid`, `_pushed_bending`), and far assemblies as impostors; `assembly/exposure` draws
the exposed areas of 500 parts along a new direction
or reads the kept ones, `assembly/heat` is one implicit step of their temperatures, `assembly/bend` one step of the
deflections of their drawing,
`assembly/loads` a step of them with and without the loads read), `planet` (the chunks of a planet selected, built, culled
and drawn; `planet/sea/patches` chooses the chunks of an open sea and places them as instances of one grid),
`slang`, `iso`, `path`, `mcp`, `culling`, `ai`, `replay`. The first Slang compilation is only "cold" when `slang` is the first group to
merged, and far assemblies as impostors; `assembly/exposure` draws the exposed areas of 500 parts along a new direction
or reads the kept ones, `assembly/heat` is one implicit step of their temperatures,
`assembly/loads` a step of them with and without the loads read),
compile a shader in the process, which is the case for a full run. `voxel/streaming` streams a procedural world
through a real `RendererVoxel` layer with frames paced at 60 Hz (about 12 s) and reports the main-thread CPU time per
frame (p50, p99, peak), the meshing work and the chunk appearance latency.
`mcp/*` posts JSON-RPC messages to a real `McpServer` on `127.0.0.1` (kept-alive connection with `TCP_NODELAY`, bearer
token) from a client thread while the bench thread plays the editor main loop, calling `McpServer::onUpdate` without
pause: `mcp/ping` is the transport and dispatcher alone, `mcp/tools_call/entity_rename` a full `tools/call` of a
registry command on a headless session. The wait for the next frame of a real editor is excluded, so the median is the
"+5 ms" part of the MCP budget "≤ one frame + 5 ms". Both ends set `TCP_NODELAY`: without it, Nagle's algorithm and the
delayed ACK add 40 ms to every call. The libraries of the server are built with `OWL_BENCHMARK` even when
`OWL_BUILD_NEST` is off (never the editor).


## In CI

The `bench` job (a ready merge request, a push to `main`, the nightly) builds the `linux-bench` preset (release, no
tests, no editor) on the bench runner and runs `ci_action.py Bench linux-bench`. A benchmark without a baseline entry is
ignored by the comparison: a new one gets its entry from a calibration on that runner, not from an estimate.

```mermaid
flowchart LR
    B[owl_bench] --> J[output/bench/linux-bench.json<br/>artifact]
    J --> C{median over baseline<br/>by more than 15 %?}
    C -->|no| OK[pass]
    C -->|yes| A[measure the failed cases again alone,<br/>5 rounds, keep the fastest median]
    A --> C2{still over?}
    C2 -->|no| OK
    C2 -->|yes| G{3+ of its family,<br/>or +10 % beyond<br/>its threshold?}
    G -->|no| W[pass, warning]
    G -->|yes| F[build fails,<br/>linux-bench.proposed-baseline.json<br/>artifact]
```

- A confirmed case fails the build when it belongs to a family shift (3 cases or more of the same first name component,
  `frame/…`, `renderer2d/…`) or stays more than 10 points beyond its threshold alone. A lone case just over its
  threshold is the state of the agent that day (its disk, the placement of the code in the binary), which every
  confirmation round measures again: the job warns and passes.

- A failure leaves `output/bench/linux-bench.proposed-baseline.json`: the baseline with each failed case set to the
  median of its confirmation rounds and the cases the baseline lacks added. When the slowdown is expected (a new
  shader, more work by design), commit it as the baseline; `-- --confirm_rounds=<n>` changes the number of rounds.

- Baseline: `test/bench/baseline/linux-bench.json`; without one the run only reports. Commit the artifact of a
  nightly run (or run the action with `-- --update-baseline` on the same agent) and refresh it when a change is
  deliberately slower or the agent changes.
- `test/bench/thresholds.json` widens the threshold by name pattern (multi-threaded physics steps and world creation
  of 100 bodies and the step of 5000 falling bodies, the `mcp` round trips, `sample/load/game_over`, the flat
  `path/long_query` cases and the path-queue update, a few script and prefab cases); it is not part of the baseline,
  so a refresh keeps it.
- Agent: pinned to `linux-build-hephaistos` (8 cores). The committed baseline is the median of the 5 rounds of the
  calibration of 2026-12-16 (job 5944, `main` at `d35cb4c51`). Timings from another agent do not compare (artemis is 20 % faster but
  varies 10.7 % between runs, against 1.7 % here).
- The save cases (`serialize/save/*`) write to `/dev/shm`: a save flushes its file, and the disk of the agent would
  decide of the result.
- CPU governor: `performance` on every core, set at boot by `cpufreq.default_governor=performance` on the kernel
  command line; the action fails before measuring in CI with any other governor.
- Every group is in the baseline, `mcp`, `path` and `hud/frame/1000_row_list` included.

```bash
./docker_run.sh poetry run python ci_action.py Build linux-bench
./docker_run.sh poetry run python ci_action.py Bench linux-bench -- --threshold=0.15
```

### The benchmarks alone

*Build > Pipelines > Run pipeline* on a branch with `BENCH_ONLY=true` runs the `bench-by-hand` job and nothing else, at
once: a change on a hot path is measured before the rest of the pipeline, and a baseline is refreshed without it.

| Variable               | Default | Meaning                                                                                     |
|------------------------|---------|---------------------------------------------------------------------------------------------|
| `BENCH_ONLY`           | `false` | The benchmarks and no other job.                                                            |
| `BENCH_FILTER`         | (all)   | Texts the names contain, separated by commas: `physics/,serialize/save`. No match fails.    |
| `BENCH_CALIBRATE`      | `false` | Propose a baseline and thresholds instead of comparing (below).                             |
| `BENCH_ROUNDS`         | 5       | Runs of a calibration.                                                                      |

With a filter, the proposed baseline is the whole one: the benchmarks left out keep their entries. The green of
`bench-by-hand` does not stand for the `bench` job of the merge request, which still measures every benchmark. The action
takes the same filter: `ci_action.py Bench linux-bench -- --filter=physics/,serialize/save`.

### Calibrating

A new baseline or wider thresholds come from several runs on the bench agent, not from one:

```bash
./docker_run.sh poetry run python ci_action.py Bench linux-bench -- --calibrate=true --rounds=5
```

The action runs `owl_bench` `--rounds` times (default 5, at least 2) and never compares. It writes
`output/bench/linux-bench.proposed-baseline.json` (the median of the round medians of each benchmark) and
`output/bench/linux-bench.proposed-thresholds.json` (for each benchmark whose spread between rounds exceeds its
threshold: the spread rounded up to the next 0.05, plus 0.05), and logs the benchmarks moving by more than 5 % from the
current baseline. In GitLab, run a pipeline by hand on the branch (*Run pipeline*) with `BENCH_ONLY=true` and
`BENCH_CALIBRATE=true` (and `BENCH_ROUNDS=<n>`), then review and commit the two proposed files from the
`bench-by-hand` job's artifacts (the baseline as `baseline/linux-bench.json`, the thresholds merged
into `thresholds.json`).

## Reading the output

Each line gives the median time of one body call, the fastest sample, the interquartile range in percent
of the median, the median divided by the number of items (entities, quads, frames...) and the batch size.
Lines without a time are metrics (sizes, counts, memory, correctness checks). The load average at start
and end is printed: a loaded machine makes the numbers unreliable.

## Profiling a case

`perf` is not usable in the image yet; use callgrind on one filtered case:

```bash
../../../../docker_run.sh valgrind --tool=callgrind --toggle-collect='*Scene::onUpdateEditor*' \
    ./owl_bench --samples=1 --warmup=0 --warmup-ms=0 --min-sample-ms=1 --filter=frame/editor_update/flat10000
```

## Frame bench (GPU, real runner)

`owl_bench` never touches a GPU. Whole frames on Vulkan or OpenGL are measured by the runner itself, in its
`--frame-bench` mode (built with the default presets, no `OWL_BENCHMARK` needed):

```bash
./docker_run.sh --gui output/build/linux-clang-release/bin/OwlRunner \
    --frame-bench engine_demo/scenes/raycast_demo.owl --backend vulkan --frames 1000 --warmup 120 \
    --out output/frame-bench/raycast_demo.vulkan.json
```

| Option                | Default    | Meaning                                                                          |
|-----------------------|------------|----------------------------------------------------------------------------------|
| `--frame-bench <f>`   | required   | Scene to load; relative paths are resolved from the caller's directory.          |
| `--frames <n>`        | 1000       | Measured frames; with `--replay` and no `--frames`, up to the end of the replay. |
| `--warmup <n>`        | 120        | Frames run before the measure (shader cache, streaming, first uploads).          |
| `--backend <b>`       | vulkan     | `vulkan`, `opengl` or `null` (headless: null window, no GUI).                    |
| `--out <file>`        | (none)     | JSON report: options, device, summary and one record per frame.                  |
| `--project <dir>`     | (auto)     | Project with `owl_project.yml`; found by walking up from the scene otherwise.    |
| `--assets <dir>`      | (none)     | Extra asset directory searched after the project, repeatable (fixtures).         |
| `--mods <dir>`        | (none)     | Extension packs mounted after those the project enables, repeatable.             |
| `--size <WxH>`        | 1280x720   | Window size.                                                                     |
| `--timestep-ms <t>`   | 16.667     | Fixed step fed to the scene; a replay plays its recorded durations instead.      |
| `--vsync`             | off        | Keep vertical synchronisation (the present mode is reported either way).         |
| `--validation`        | off        | Vulkan validation layers.                                                        |
| `--replay <file>`     | (none)     | Replay played from the first warm-up frame (see below); same scene only.         |
| `--capture <png>`     | (none)     | Render offscreen and write the last frame as a PNG (image tests).                |

Without `--replay` the run is deterministic: fixed time step, null input backend (no keyboard, mouse or cursor
capture), the scene's own primary camera, null sound, no `config.yml` and no user `settings.yml`; the extension packs
of the project's `extensions/` folder are mounted, but its `disabledExtensions`. With `--capture`, asynchronous loads
are finished before every frame so the image does not depend on timing. It exits with 0 on success, 2 on a bad option
or scene, 3 when the scene quits early, 4 when the renderer cannot start, 5 when the report cannot be written, 6 when
the capture cannot be read back or written.

With `--replay <file>` (an `.owlreplay` recorded on the same scene), the recorded inputs drive the scene from the first
warm-up frame, as in the session that was recorded; the measure covers the frames after the warm-up, as without it. The
measure ends at the first of `--frames` and the end of the replay, or at the end of the replay alone when `--frames` is
not given. The JSON report adds `replay` (the file name) and `replay_ticks` (the replay frames played, one per runtime
frame of the recording); its `frames_requested` is 0 when the replay bounds the measure. The recorded frame durations
are the step of the scene while the replay plays, so `--timestep-ms` does not apply to it; the replay also sets the
tick rate and the tick bound of the simulation. A replay that cannot be read, or that records another scene, stops the
run with exit code 2. A replay shorter than the warm-up measures no frame.

Per frame it records the wall time between two frame starts and its phases (`beginFrame`, scene update, scripts,
physics, render preparation, GUI, submission, present), the draw calls, the queue submissions, the
`vkQueueWaitIdle` / `vkDeviceWaitIdle` calls, the blocking fence waits besides the frame pacing (`fence_wait`: one-shot
uploads, mid-frame read-backs), the CPU time the frame pacing itself blocks (`cpu_pace_wait_ms`, Vulkan: frame fence
and `vkAcquireNextImageKHR`, inside `cpu_begin_frame_ms`; OpenGL blocks in the swap, inside `cpu_present_ms`), and
the GPU time from timestamp queries: `vkCmdWriteTimestamp` around every Vulkan command buffer (`gpu_busy_ms` is their
sum, `gpu_span_ms` first to last timestamp), `glQueryCounter` (`GL_TIMESTAMP`) at `beginFrame` / `endFrame` on
OpenGL. The text summary gives count, median, p95, p99,
interquartile range and maximum of every series.

It also measures the cold start of the real runner (`startup_ms` in the report, `start-up:` line in the summary):
`engine_ready` from the entry of `createApplication` to an engine able to load a scene (window, renderer, shader
compilation or cache), `first_frame` to the start of the first frame (scene loaded, render stack installed). The
dynamic loader and static initialisers before `main` are not counted. On lavapipe / llvmpipe (October 2026, warm
SPIR-V cache) the `mixed` image-test scene starts in about 365 ms to an engine ready and 400 ms to the first frame,
with either backend.

Pick the device with the driver's own variables: `VK_ICD_FILENAMES=/etc/vulkan/icd.d/nvidia_icd.json` (or
`/usr/share/vulkan/icd.d/intel_icd.json`, `lvp_icd.json`) for Vulkan,
`__NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia` or `__GLX_VENDOR_LIBRARY_NAME=mesa
MESA_LOADER_DRIVER_OVERRIDE=iris` for OpenGL. The `device` field of the report says which one actually ran.

## Measurement protocol

A comparison between two builds holds only on the same machine, pinned, at low load, and cites the load average: at a
load average of 64 to 164 the CPU times are 1.5 to 4 times longer.

- `owl_bench`: `linux-clang-release` with `-DOWL_BENCHMARK=ON`, the whole process on one performance-core thread
  (`taskset -c 6`), the default 2 warm-up and 15 measured samples; two campaigns of the same build differ by 0.5 % at
  the median, 10 % at most.
- Frame bench: the whole process on the performance cores (`taskset -c 2-7`), vsync off, 3 to 5 runs of 1 000 frames per
  configuration, then the median of the per-run medians (`summary.<series>.median` of each report). Compare
  `cpu_total_ms`, `gpu_busy_ms`, `gpu_span_ms`, `queue_wait_idle` and `device_wait_idle`; the `gpu_busy_ms` of the two
  backends do not compare (pure GPU work on Vulkan, an upper bound waiting on the driver on OpenGL).

```bash
./docker_run.sh --gui env VK_ICD_FILENAMES=/etc/vulkan/icd.d/nvidia_icd.json taskset -c 2-7 \
    output/build/linux-clang-release/bin/OwlRunner --frame-bench engine_demo/scenes/platformer_house.owl \
    --backend vulkan --frames 1000 --warmup 120 --out output/frame-bench/platformer_house.vulkan.nvidia.json
```
