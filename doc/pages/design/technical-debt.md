# Technical debt {#page-design-technical-debt}

[TOC]

The known defects of the engine, the editor and the CI, fixed first in [v1.0.0](../roadmap.md): each section is one
roadmap line. An item leaves this page in the pull request that fixes it.

## Engine context and public API {#technical-debt-context}

- The YAML readers without an engine context (widget boxes, particle looks, HUD themes, animation clips, list icons)
  resolve their textures through the application's renderer (`scene::loadApplicationTexture`): they resolve by GUID at
  draw time. The clip-space helpers read the graphics API of the process (`gpu::getProcessApi()`), the one process-wide
  value left.
- `shared<>` is the default ownership, single owners included: `uniq<>` by default, `shared<>` for assets, measured
  before touching a hot path.

## Editor editing {#technical-debt-editor}

- The scene hierarchy selects one entity: no multi-selection, so no move or delete of a group, and no copy and paste of
  entities. The selection becomes a list of UUIDs; copy and paste are registry commands.
- An entity undo command stores a YAML snapshot of the whole entity before and after: per-component snapshots
  (`serializeComponentToString`).
- Gestures still push to the `UndoManager` without a named command: `SceneHierarchy` (revert to prefab, layer, apply
  prefab), the voxel paint of `Viewport`, `TilemapDocument`, `TilesetDocument`, `FontDocument`, `PluginDocument`, the
  link waypoints of `NodeGraphDocument`; the file gestures of the content browser (import, drop) and the scene import
  are neither commands nor undoable, and an import overwrites a same-name asset without asking: each gesture becomes a
  `CommandRegistry` command.

## Editor documents {#technical-debt-documents}

- Eleven documents (sequence, material, data table, dialogue, sound, localisation, action map, PCG graph, behaviour
  tree, visual script, font) each declare their own `Modify<X>Command` with a whole-document snapshot, the same
  `mergeWith` and `apply()`: one snapshot command template.
- Every document repeats the `save`, `saveAs`, undo and load skeleton; `CodeEditorDocument` and `Macro` write in place
  through a truncating stream, the others through `platform::writeFileAtomic`: one document base that saves atomically.
- The graph editors (`VisualScriptCanvas`, `MaterialDocumentGraph`, `PcgGraphDocument`, `BehaviourTreeDocument`,
  `NodeGraphDocument`) each keep their own canvas, selection and link drag: one node canvas.
- Other aggregators: `VisualScriptDocument.cpp` (about 2 850 lines), `CommandRegistry.cpp` (about 2 200, with the entity
  and scene commands), `VisualScriptCanvas.cpp` (about 1 700), `PluginHost.cpp` (about 1 100, the host commands
  inside): split per concern.

## Rendering {#technical-debt-rendering}

- Every Vulkan transfer of a frame (upload, clear outside a pass, transition, copy, picking) is wrapped in a full
  `ALL_COMMANDS` barrier (`recordFullBarrier`): barriers per resource and stage, derived from the frame graph,
  synchronization2.
- The GPU raycaster draws the worst case (`numRays * kMaxHitsPerColumn` instances): an indirect draw fed by the hit
  counter.
- The OpenGL count variant of `drawIndexedIndirect` needs OpenGL 4.6 and is skipped on 4.5: on 4.5 it draws through
  `GL_ARB_indirect_parameters` when the driver has it, and an image test covers it.
- Multisampling is accepted on the swapchain only, every off-screen target has one sample: anti-aliasing goes through
  the post-process, which the renderer page says.
- Swapchain recreation passes no `oldSwapchain`: it passes the previous one.

## Simulation and scripts {#technical-debt-simulation}

- A flock of 1 000 agents costs 9.8 ms per frame against 2 ms targeted: the neighbour grid cell comes from the avoidance
  reach (about 10 m, 400 neighbours sorted per agent); it comes from the neighbour radius, with the k nearest
  neighbours and no full sort.
- A dense 2D scene costs 3 to 6 times a Box2D step on one thread: Jolt stays the 2D engine; the settings of a dense 2D
  scene (`solverSubSteps`, workers) are documented and measured.
- The `Trigger` component is tested by hand-made AABB next to the Jolt sensors, a tilemap is one box per cell: `Trigger`
  becomes a sensor, tilemap cells merge into rectangles.
- Each simulated scene creates its own solver `tf::Executor` next to the one of the `Scheduler`: one shared executor,
  keeping the deterministic order.
- The task queue runs the termination of a failed action as a success, waits by `yield`, has neither priority nor
  cancellation: exceptions propagate, priority and cancellation added, Taskflow kept.
- A Luau state costs 126 KiB per scripted entity (one state per entity is kept, for isolation): what weighs in it is
  measured and reduced.
- Outside an update pass, `isEffectivelyVisible` walks the parent chain: only a very deep hierarchy pays it.

## Network sessions {#technical-debt-network}

- The host takes the tick of an `Input` or `Hash` message as sent, in any state: a client grows the lockstep buffer and
  the hash table without bound, and every `Hello` broadcasts the roster, with no cap on the name: messages checked
  against the session state and a tick window.
- An `Rpc` message calls any global Lua function of the host by name: only functions a script declares remote.
- The ENet intercept gives a datagram the address of any peer with the same source port, the WebSocket client connects
  without a timeout and keeps its finished reader threads until `close`, which joins them on the main thread.
- `GameSession.cpp` and `GameSessionMatch.cpp` (about 1 400 lines together) mix the lobby, the lockstep, the snapshots
  and the hits; the protocol decoders have no direct test, nor a hostile client.

## Game packaging {#technical-debt-export}

- `PackWriter::addFile` returns nothing and skips an unreadable file with a log line; the Android `readFile` returns an
  empty buffer on failure; the APK, AAB, Authenticode and keystore writers check the stream before it is flushed,
  `signExecutable` rewrites the `.exe` in place, `writeTarGz` ignores `gzclose`: an export reports success after a
  failure. Each step returns its error into the `ExportReport`.
- The zip writer of the APK and AAB has no zip64, SquashFS writes 32-bit table offsets: a game over 4 GiB or 65 535
  files is written corrupt without an error.
- An APK or AAB holds the whole game three to four times in memory and deflates every file at level 9, PNG and Ogg
  included; `readFile` is written four times, the little-endian helpers in four files.
- `AssetScanner` tests the assets folder as a string prefix (`assets_extra/` passes as inside); the cook cache key
  ignores the scene format version, only the hand-bumped cooker versions invalidate it.
- The archive readers (`extractTarGz`, `extractSquashFs`) have no malformed or hostile archive test.

## Audio {#technical-debt-audio}

- Each play allocates an OpenAL source (`alGenSources`), reclaimed only on `AL_OUT_OF_MEMORY`, and decodes the whole
  file: a pool of sources and streaming for long sounds.

## Voxel memory {#technical-debt-voxel}

- A chunk holds 8 KiB of block ids and 8 KiB of metadata even when empty, a CPU vertex is 44 bytes: palette or RLE
  storage, no array for an empty chunk, compact vertices.
- A uniform chunk (full or underground) costs as much to mesh as a surface chunk, the mesher calls a `std::function` per
  neighbour: a shortcut for uniform chunks and a direct access with a copied border.

## Debugging tools {#technical-debt-tools}

- The memory tracker (`OWL_ENABLE_MEMORY_TRACKER`) locks one global mutex per `new` and `delete`, reads `globals()`
  without a lock and returns an unchecked `malloc`: replaced by Tracy or heaptrack.
- The `chrome` profiler formats a `std::stringstream` and takes a lock at every scope: a per-thread buffer, written at
  the end of the session.
- The build image lacks `heaptrack`, `renderdoccmd`, `hyperfine`, `tracy-profiler` and `tracy-capture`: added by the
  maintainer.

## CI and coverage {#technical-debt-ci}

- `gcovr.cfg` excludes the Vulkan, OpenGL, OpenAL and GLFW backends although the image tests run them, and measures
  `source/owl/` only: the coverage of the backends and of `source/owlnest` is published next to the gate figure.
- The coverage drop gate compares the filtered figure only and only warns without its reference or token: the raw figure
  is published too, and a missing token fails in CI.
- The `ci/` wrapper (about 8 500 lines, 3 000 more of pytest) has no measured coverage.
- `Reuse` takes an empty `diffs` of the GitLab compare as the same tree, `compare_timeout` included.
- The `.*Dialog.*` pattern of `gcovr.cfg`, meant for `FileDialog`, takes the dialogue module out of the coverage.
- Public headers without a test: `OutlinePass`, `NetworkHook`, `NavDebugDraw`, `BehaviourTreeLibrary`, `LookupTable`,
  `GradientEditor`.
- A ready merge request waits 84 to 88 minutes, 41 to 61 of them for `linux-gcc-debug` and its coverage: the coverage
  runs in parallel or sampled.
- The CI builds on `builder-ubuntu2604`, `docker_run.sh` on `devel-ubuntu2604:latest`, neither pinned: the image is
  pinned by digest and part of the reuse key.
- A red nightly blocks nothing: each failure is triaged the next morning, an unstable job is marked as such.
- The pipelines are not visible from GitHub: their status is published on the GitHub mirror.

## Build {#technical-debt-build}

- Windows copies the Vulkan, Slang and OpenAL DLLs by hand next to `$<TARGET_RUNTIME_DLLS>`: `$<TARGET_RUNTIME_DLLS>`
  alone.

## Documentation {#technical-debt-docs}

- CodeStyle checks the identifiers cited in the pages, not the prose (menus, ribbon) nor the design pages: the help
  pages are checked against screenshots of Owl Nest.
