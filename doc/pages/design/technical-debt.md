# Technical debt {#page-design-technical-debt}

[TOC]

The known defects of the engine, the editor and the CI, fixed first in [v1.0.0](../roadmap.md): each section is one
roadmap line. An item leaves this page in the pull request that fixes it.

## Engine context and public API {#technical-debt-context}

- The clip-space helpers read the graphics API of the process (`gpu::getProcessApi()`), the one process-wide value
  left.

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

- Outside an update pass, `isEffectivelyVisible` walks the parent chain: only a very deep hierarchy pays it.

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

- The build image lacks `heaptrack`, `renderdoccmd`, `hyperfine`, `tracy-profiler` and `tracy-capture`: added by the
  maintainer.

## Build {#technical-debt-build}

- Windows copies the Vulkan, Slang and OpenAL DLLs by hand next to `$<TARGET_RUNTIME_DLLS>`: `$<TARGET_RUNTIME_DLLS>`
  alone.

## Documentation {#technical-debt-docs}

- CodeStyle checks the identifiers cited in the pages, not the prose (menus, ribbon) nor the design pages: the help
  pages are checked against screenshots of Owl Nest.
