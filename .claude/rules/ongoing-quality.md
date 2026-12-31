# Ongoing Quality Priorities

The bar of **every** PR; no feature regresses it. Full text: `doc/pages/design/ongoing-quality.md`, summary in the
*Ongoing* section of `doc/pages/roadmap.md`; keep the three in sync.

- **Render-style mixing**: Owl is the engine that mixes rendering styles (2D, raycast, voxel, isometric, 3D) in one
  game. A new rendering mode is a renderer-stack layer composing with the others and the HUD, in editor and Play; the
  Engine Demo keeps at least one scene mixing styles.
- **Code**: clang-tidy and clang-format clean, no `NOLINT` without its reason, touched files left cleaner, no
  abstraction for a hypothetical need.
- **Tests**: no new public API without tests, every bug fix with its regression test. Line coverage may not drop more
  than one point below `main` (`gcovr.cfg`). Tests stay short: minimal data, one scenario per scene.
- **Performance**: measure first (`OWL_PROFILE_SCOPE`, frame bench, `test/bench/`), algorithmic wins before
  micro-optimizations, no per-frame allocation. A new hot path adds its benchmark and its budget.
- **Documentation**: every public element documented (Doxygen fails otherwise), `doc/pages/` updated in the same PR,
  mermaid for diagrams.
- **Demo**: every new feature is playable in `engine_demo/`, with a scenario, in the same PR.

## Editor coverage for authored objects

Anything a user **authors** (component, asset, sub-object such as a tilemap cell or a keyframe) ships with full
Owl Nest support **in the same PR**; YAML-only or Lua-only authoring is a regression. Minimum bar:

- **Selection** in its natural surface, with a visible highlight; **inspection** of every property
- **Editing** of every property from the inspector, undoable
- **Bulk operations** in a collection: select-many, move-group, delete-group; resizing a parent keeps its contents
- **Discoverability**: context menu, drag-drop or shortcut, as comparable objects have

Check: the object can be authored end to end in Owl Nest alone, without docs, YAML, Lua or a shell.

Scripts follow the same bar (`doc/pages/design/editor-reach.md`): every script of a scene is listed with an **Open**
button; every Lua function the engine calls shows where it is bound, defined or not, and opens at its line; a value a
designer tunes is a script property or a component field, never a top-level `local`; a behaviour found in two scripts
becomes an engine component.

**Every edit gesture is a named `CommandRegistry` command**, never a direct `UndoManager` push from a panel, so the
console, the journal, macros, MCP and editor scripts see it (`doc/pages/design/editor-scripting.md`). Existing gestures
move over in the PRs that touch them.
