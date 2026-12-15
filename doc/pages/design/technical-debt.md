# Technical debt {#page-design-technical-debt}

[TOC]

The known defects of the engine, the editor and the CI, fixed first in [v1.0.0](../roadmap.md): each section is one
roadmap line. An item leaves this page in the pull request that fixes it.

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

- The Vulkan transfers and the submissions order memory with barriers scoped to stages, not to the resources they
  touch: barriers per resource, derived from the reads and writes the frame graph declares.

## Debugging tools {#technical-debt-tools}

- The build image lacks `heaptrack`, `renderdoccmd`, `hyperfine`, `tracy-profiler` and `tracy-capture`: added by the
  maintainer.

## Documentation {#technical-debt-docs}

- CodeStyle checks the identifiers cited in the pages, not the prose (menus, ribbon) nor the design pages: the help
  pages are checked against screenshots of Owl Nest.
