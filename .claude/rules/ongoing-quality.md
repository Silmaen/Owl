# Ongoing Quality Priorities

These are **cross-cutting efforts maintained across every release** — they are never "done" and no
feature should regress the baseline. Every PR is expected to move the needle forward on these axes
(or at minimum not backward).

Mirrors the *Ongoing across all releases* section of `doc/pages/roadmap.md`; keep both in sync.

## Render-Style Mixing

- Owl's positioning: the engine that mixes rendering styles (2D, raycast, voxel, isometric, 3D) in one game
- Every new rendering mode ships as a renderer-stack layer composing with the others and the HUD, in editor and Play
- The Engine Demo keeps at least one scene mixing two or more rendering styles

## Code Quality

- Keep `clang-tidy` and `clang-format` clean — no new warnings, no `// NOLINT` without a comment
  explaining why the check is suppressed
- Follow `.claude/rules/cpp-style.md` strictly (naming, trailing return types, smart-pointer
  aliases, `@brief` on every public API element)
- Refactor duplication and dead code as it appears, but only what the current task justifies —
  do not introduce abstractions for hypothetical future needs
- Leave every touched file cleaner than you found it (naming, comments, unused includes)
- Prefer modern C++23 idioms: `std::optional`, structured bindings, `if constexpr`, `std::format`,
  init-statements in `if`, early returns, `constexpr`/`noexcept` where applicable

## Test Coverage

- **No new public API without tests** — add unit or integration tests alongside the feature, in
  the same PR
- Coverage trend must go up over time, never down — measure with
  `./docker_run.sh poetry run python ci_action.py Coverage linux-gcc-debug` (or `linux-clang-debug`); the Linux GCC
  build of a merge request, and the nightly Clang Debug build, fail when the line coverage (engine without backends,
  `gcovr.cfg`) drops more than one point below the last successful job of `main`
- Unit tests for pure logic; integration tests for anything crossing module boundaries (scene +
  renderer, script + physics, pack + loader, etc.)
- Opportunistically backfill tests for untested paths when you touch them
- Follow `.claude/rules/testing.md` for placement and naming conventions

## Performance

- **Measure before optimizing** — use the in-editor profiler, `OWL_PROFILE_SCOPE`, or external
  tools; never optimize blind
- Watch for regressions in hot paths: renderer draw loop, physics step, scene update, script tick,
  asset loading
- Prefer algorithmic wins (better data layout, avoiding O(n²) scans, caching derived state) over
  micro-optimizations
- Avoid per-frame allocations — reuse buffers, pool short-lived objects, stream large assets
- Document any non-obvious performance tradeoff with a one-line comment explaining *why*

## Performance Budgets

- `test/bench/` runs in CI against a stored baseline; a regression beyond the threshold fails the build
- A release that adds a hot path adds its benchmark and its budget

## Documentation Quality

- Every public class, method, enum value, and struct field has a `@brief` or `///` comment; destructors and
  defaulted or deleted special members get theirs from the Doxygen filter, not from the source
  — enforced: Doxygen extracts the public API only (`EXTRACT_ALL=NO`, `EXTRACT_PRIVATE=NO`) and the `documentation` target fails on any undocumented element
- Function parameters documented with `@param[in]` / `@param[out]` / `@param[in,out]`; return
  values with `@return`
- Private members get at least a `///` one-liner describing intent
- Keep `doc/pages/*.md` in sync with behaviour — update the relevant page in the **same PR** as
  the code change, not a follow-up
- Prefer mermaid diagrams (```` ```mermaid ````) over ASCII art or external images for
  architecture, flow, or sequence diagrams
- Update `doc/pages/changelog.md` (Unreleased section) and `doc/pages/roadmap.md` as features land —
  roadmap items flip Planned → In Progress → Done in the PR that performs the work

## Editor Coverage for Authored Objects

Any new object the engine lets the user **author** (component, asset, sub-object inside a
component such as a tilemap cell or animation keyframe) ships with full editor support in
Owl Nest **in the same PR** as the engine-side feature. "Editor support" is not optional —
authoring through YAML or Lua only is treated as a regression of the same severity as a
missing test or missing public-API doc.

Minimum bar for every authored object:

- **Selection** — clickable in the natural surface (viewport / hierarchy / asset browser
  / tile grid / keyframe row) with visible highlight
- **Inspection** — every property of the object readable in the inspector panel
- **Editing** — every property modifiable from the inspector, undoable through the
  existing `UndoCommand` pipeline (`ModifyEntityCommand` for components,
  asset-equivalent for assets)
- **Bulk operations** — when the object lives in a collection: at least *select-many* +
  *move-group* + *delete-group*; resizing a parent (e.g. tilemap grid resize) preserves
  / shifts contents instead of clipping
- **Discoverability** — context-menu, drag-drop, or keyboard shortcut consistent with
  comparable objects that already have one

Pre-merge check: the new object can be authored end-to-end in Owl Nest alone, without docs, YAML, Lua
or a shell. If it can't, the PR isn't done.

Scripts follow the same bar (`doc/pages/design/editor-reach.md`):

- Every script a scene runs is listed (scene script in Scene Settings, entity scripts on their entity) with an
  **Open** button; no "global" script parked on the camera
- Every Lua function the engine calls (lifecycle hooks, HUD handlers, trigger and timer callbacks) shows where it is
  bound, defined or not, and opens the code editor at the line of its `function`
- A value a designer tunes is a script property or a component field drawn by the inspector, never a top-level
  `local` of the script; a behaviour found in two scripts becomes an engine component

## Every Edit Gesture Is an Editor Command

- Every gesture that changes a scene or an asset in Owl Nest goes through a named `CommandRegistry` command, never a
  direct `UndoManager` push from a panel, so the console, the journal, macros, MCP and editor scripts all see it
  (`doc/pages/design/editor-scripting.md`)
- Existing gestures move over in the PRs that touch them

## When Implementing a New Feature

Checklist to run through before considering a feature complete:

1. Code follows `.claude/rules/cpp-style.md` (naming, headers, smart-pointer aliases)
2. Every new public symbol has Doxygen documentation
3. Tests added for the new public API (unit + integration as appropriate)
4. Coverage did not drop on affected modules
5. `doc/pages/*.md` updated (existing page edited or new page added + linked)
6. `doc/pages/changelog.md` has an entry under `[Unreleased]`
7. `doc/pages/roadmap.md` entry flipped to `![Done][done]` if the feature was on the roadmap
8. No new clang-tidy warnings introduced
9. Performance of hot paths verified unchanged (or improved)
10. **Editor support shipped** — selection, inspection, editing, bulk ops, discoverability
    (see *Editor Coverage for Authored Objects* above) — for any object the user is
    expected to author, every edit gesture a registry command
