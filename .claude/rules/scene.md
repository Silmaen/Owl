---
paths:
  - "source/owl/*/scene/**"
  - "test/unit/scene_tests/**"
  - "engine_demo/**"
---

# Scene, hierarchy, prefab, save & settings

User-facing reference: `doc/pages/scene.md`. Keep it in sync when behaviour changes.

## Engine context

- `Scene::getRenderer()` and `getSound()` give the instances of the engine context (null without one). Component
  deserializers read textures through the serializer's engine context (`core::Serializer::setEngineContext`,
  `ComponentRegistry` `bindEngineContext`); a YAML reader without a context (widget boxes, particle looks, HUD themes,
  animation clips, list icons) keeps the texture reference only, resolved at draw time by the drawing renderer
  (`Renderer::getTexture`).
- A component is declared by `scene::component::ComponentTraits` and listed once in `EngineComponents` (`components.h`);
  its entity references are declared by `entityRefs()` and remapped by `ComponentRegistry` (`remapEntityRefs`).

## Data, rendering and the registry

- `Scene` keeps the data, the hierarchy and the simulation; the frame passes and their state live in the private
  `scene::render::SceneRenderer` (`private/scene/render/`), a friend of `Scene` that reads it through its API, the
  world-transform cache and the spatial index. A new pass goes there, never back into `Scene.cpp`; `Scene` methods
  are split by theme (`SceneWorld.cpp`: world transforms and spatial index, `SceneTilemapAssets.cpp`,
  `SceneComponentHooks.cpp`).
- The `entt::registry` is private (`m_registry`): the editor, the games and the tests iterate with
  `Scene::view<...>()` and reach one entity through `Entity`; engine code that needs groups, storages or signals
  uses the private `scene::RegistryAccess::get(scene)`.
- `Scene` gives no meaning to the end of a session: `Scene::endPlay(PlayOutcome)` sets `Status::Ended` and an
  outcome (`name` for the game, `message` drawn by `owl.game_over`), cleared by `onEndRuntime`.
- `core/Core.h` and `core/Assert.h` do not include the logger: a header that logs includes `core/Log.h`.

## File formats (versioning and writes)

- **Every file format the engine writes is versioned**: a root `FormatVersion` integer written through
  `core::emitFormatVersion`, read through `core::upgradeYamlDocument` / `upgradeDocument` with the format's
  `core::DocumentFormat` (absent ⇒ 1, newer ⇒ refused, older ⇒ migration chain). A new format gets its own
  descriptor and a `format()` accessor; changing a layout means appending a `MigrationStep` (never editing
  an old one) plus a test loading an old-version fixture.
- **Every write of these files goes through `platform::writeFileAtomic`** (temp file + flush + rename): no
  `std::ofstream` on a user document. A failed write keeps the old file and is reported (`false` /
  `WriteError`), never silent.

## Runtime systems

`Scene::onUpdateRuntime()` only runs the scene's `SystemSchedule` phase by phase (`SystemPhase`), then renders.
Runtime gameplay goes into a system (engine ones: `private/scene/systems/`, named `owl.*`, registered by
`registerEngineSystems`), never back into `Scene.cpp`. Only `Scripts` to `PostPhysics` may mutate the world;
`Late` runs with the per-pass caches armed. Reference: `doc/pages/scene.md#systems`.

## Components

`scene::ComponentRegistry` drives serialization, copies (`Scene::copy`, duplication), prefabs and the editor
commands: never iterate the component types for those again. `component::EngineComponents` (`components.h`) is the one
list of engine components, in serialization order; each component declares its `ComponentTraits` (`serializable`,
`optional`, `copiable`) as a `static constexpr traits` member when it differs from the defaults. A new engine component
goes into that list and gets its `onComponentAdded` specialisation declared at the end of `Scene.h`.

## Hierarchy

Every entity carries the mandatory `Hierarchy` component (`parentId` UUID + `childrenIds`); roots have
`parentId == 0`.

- `component::Transform` is the **local** transform; world = `Scene::getWorldTransform()`.
- Visibility is inherited: `Scene::isEffectivelyVisible()`, cached until a change. Change a flag through
  `Scene::setVisible`; code that edits a `Visibility` or a `Hierarchy` in place calls `Scene::markVisibilityChanged()`.
- `Scene::setParent()` rejects cycles and recomputes the local transform to keep the world position.
- `destroyEntity()` reparents children to the grandparent; `destroyEntityWithChildren()` cascades.
  Both are immediate (editor). Runtime code (Lua, triggers) must use `destroyEntityDeferred()`: the
  subtree is destroyed by `flushPendingDestructions()` at the end of `onUpdateRuntime()`. All three run
  `on_destroy`, remove physics bodies and stop sounds before destroying anything.
- Each scene owns its runtime world: Jolt world (`PhysicCommand::init(scene)`, kept in `Scene`, destroyed
  with it), script instances bound to it (`ScriptInstance::setScene`), UI mouse state
  (`Scene::getUiInputState()`). Never keep a scene pointer in static state. State shared by the scenes of an
  application (screen transition, settings, voxel mesh cache) lives in `app::EngineContext`, never in a static; a test
  creates its own context and gives it to its scenes.
- In Play, EnTT hooks tie runtime resources to components (`PhysicCommand::init` for bodies,
  `onStartRuntime` for scripts and sounds): never create or destroy a physics body, script instance or
  runtime sound by hand next to an `addComponent` / `removeComponent`.
- `duplicateEntity()` makes a root copy; `duplicateSubtree()` duplicates recursively with new UUIDs and points the
  `EntityLink`s between the copies at the copies (prefab instantiation does the same). Entity references are UUIDs,
  never names alone.
- Only `parentId` is serialized; `childrenIds` is rebuilt after load by `rebuildHierarchyChildren()`.
- Physics: Jolt bodies ignore the hierarchy. `PhysicCommand` works in world space and converts back to
  local. A non-physics child follows its physics parent; two physics entities move independently.

## Prefab (`.owlprefab`)

- `PrefabSerializer` (static): serialize, instantiate, readInfo, applyToInstance, revertInstance.
- YAML with `Prefab:` / `Version:` / `Entities:`, same entity format as scenes.
- `PrefabLink` on the instance root: `prefabAssetPath`, `syncedVersion`, `uuidMapping`
  (instance ↔ canonical), `overriddenComponents`.
- Instantiation: load into a temp scene, fresh UUIDs, remap `parentId`, copy components through a
  serialization round-trip, add `PrefabLink`.
- `applyToInstance()` updates **in place** (`uuidMapping` + `applyEntityFromString`, never destroy /
  recreate): non-overridden components from the prefab, overridden ones kept, the root Transform always
  kept (implicit override), new prefab entities created under their parent, removed ones destroyed,
  instance-only entities kept. `revertInstance()` clears overrides then applies; `revertComponent()`
  reverts one component.
- Overrides are recorded by `recordOverrides()` (diff against the pre-edit YAML); the editor calls it on
  every entity edit through `PrefabOverrideChange` so the undo removes the mark too.

## Game state & saves

- `GameState`: key-value store (`variant<int64_t, float, string, bool>`) living on `Scene`, copied across
  transitions, serialized in saves.
- `SaveManager` (static): `.owl_save` YAML in `platform::getGameDirectory(<game>) / "saves"` (user directory, `user/`
  beside the executable, `doc/pages/architecture.md#architecture-user-directory`): header, GameState, full scene,
  physics snapshots.
- Lua `save.load_game(slot)` only sets `Scene::saveLoadRequest`; RunnerLayer / EditorLayer apply it after
  `onUpdateRuntime()`. Physics velocities are restored via `PhysicCommand::applySnapshot` after
  `onStartRuntime()`.

## Settings

- `SettingsManager` (one per `app::EngineContext`, reached through `Scene::getEngineContext()` or
  `Application::getEngineContext()`, two layers): defaults from `game_settings.yml` (project assets) + user
  overrides in `games/<game>/settings.yml` of the user directory.
- Built-in keys auto-applied by `applyBuiltins()`: `resolution_width`, `resolution_height`, `fullscreen`,
  `resizable`, `language` (the `EngineContext` language, `localisation.yml`), `volume_master` / `volume_music` /
  `volume_sfx` / `volume_ambient` / `volume_voice`, the player's volume of the mixer buses (`applyVolumes`), and
  `reduced_motion` to the screen transition. The accessibility keys are read each frame by `scene::Accessibility`
  (`Scene::getAccessibility`), their defaults registered by `Accessibility::setDefaults`.
- Runner order: `runner.yml` defaults → `game_settings.yml` → user `settings.yml` → `applyBuiltins()` →
  first scene load.

## Engine Demo

`engine_demo/` is the feature showcase: every engine feature must be demonstrated there. Validate YAML
edits with `poetry run python -c 'import yaml; yaml.safe_load(open("<file>"))'`.
