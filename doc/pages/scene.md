# Scene and Components {#page-scene}

[TOC]

**Level:** Confirmed. **Read first:** [The Owl Nest window](editor.md).

This page documents the Entity-Component-System (ECS), scene lifecycle, component
reference, and serialization.

## Overview

Owl Engine uses an ECS built on [EnTT](https://github.com/skypjack/entt). A `Scene` owns an
`entt::registry` containing all entities and their components. Entities are lightweight
handles (`Entity` wraps `entt::entity` + `Scene*`). Each entity automatically receives
five mandatory components: `ID`, `Tag`, `Transform`, `Visibility`, and `Hierarchy`.

The registry is private: code outside the engine iterates the entities through `Scene::view<Components...>()`
(optionally `entt::exclude<...>`), checks a handle with `Scene::isValid()` and reads or edits one entity through
`Entity`. The engine internals that need groups, storages, signals or a raw `emplace` (systems, physics, scripts,
serializers, renderer layers) reach the store through the private `scene::RegistryAccess`.

`Scene` keeps the data, the hierarchy and the simulation; its frame is drawn by the private
`scene::render::SceneRenderer` it owns, which records the passes of the renderer stack
([Renderer](renderer.md#renderer-stack)) and keeps their state from frame to frame (shadow maps, reflection probes,
environment, previous view of the motion blur).

Scenes are serialized to and from YAML files (`.owl` extension).

## Entity Lifecycle

### Creation

| Method                                    | Description                            |
|-------------------------------------------|----------------------------------------|
| `Scene::createEntity(name)`               | Create entity with auto-generated UUID |
| `Scene::createEntityWithUUID(uuid, name)` | Create with explicit UUID              |

### Destruction

| Method                                     | Behaviour                                                                        |
|--------------------------------------------|----------------------------------------------------------------------------------|
| `Scene::destroyEntity(entity)`             | Children reparented to grandparent in its sibling slot; world position preserved |
| `Scene::destroyEntityWithChildren(entity)` | Cascade delete of entire subtree                                                 |
| `Scene::destroyEntityDeferred(entity)`     | Runtime path: subtree queued, destroyed by `flushPendingDestructions()`          |

The first two are immediate (editor). Runtime code (Lua `scene.destroy_entity`, trigger callbacks) uses the deferred
form, flushed at the end of `onUpdateRuntime()` and at the start of `onEndRuntime()`. All three run `on_destroy`,
remove the physics bodies and stop the sounds while the whole subtree is still intact.

While the scene runs, runtime resources follow their components through EnTT `on_construct` / `on_destroy` hooks
(connected by `onStartRuntime()`, disconnected by `onEndRuntime()`): removing a `LuaScript` or `NativeScript` calls
its `on_destroy`, a `SoundSource` stops, a `PhysicBody`, `Tilemap`, raycast door or pushwall loses its body, and an
added (or duplicated) `PhysicBody` gets a body at the next physics frame.

### Component API

| Method                                  | Description                |
|-----------------------------------------|----------------------------|
| `entity.addComponent<T>(args)`          | Attach a new component     |
| `entity.addOrReplaceComponent<T>(args)` | Attach or overwrite        |
| `entity.getComponent<T>()`              | Get reference to component |
| `entity.hasComponent<T>()`              | Check if component exists  |
| `entity.removeComponent<T>()`           | Detach a component         |

### Queries

| Method                   | Returns                             |
|--------------------------|-------------------------------------|
| `getAllEntities()`       | All entities as `vector<Entity>`    |
| `getRootEntities()`      | Entities with `parentId == 0`       |
| `getChildren(entity)`    | Direct children as `vector<Entity>` |
| `findEntityByUUID(uuid)` | Entity matching UUID, or null       |
| `getEntityCount()`       | Total entity count                  |

### Duplication

| Method                     | Behaviour                                                |
|----------------------------|----------------------------------------------------------|
| `duplicateEntity(entity)`  | Create root copy with new UUID, no children              |
| `duplicateSubtree(entity)` | Recursive duplicate with new UUIDs and correct hierarchy |

## Scene Lifecycle

```mermaid
stateDiagram-v2
    [*] --> Editing : Scene loaded
    Editing --> Playing : onStartRuntime()
    Playing --> Editing : onEndRuntime()
    Playing --> Playing : onUpdateRuntime() each frame
    Playing --> Ended : endPlay(outcome)
    Ended --> Editing : onEndRuntime()
```

`Editing` runs no simulation, `Playing` runs physics, scripts and triggers. `Scene::endPlay(PlayOutcome)` ends the
session: the status becomes `Ended` and `Scene::getPlayOutcome()` holds the outcome until `onEndRuntime()`. An outcome
is a `name` the game or the runner interprets and a `message` the `owl.game_over` system draws (empty for none);
`Scene` gives no meaning to either. The `Victory` and `Death` triggers end the session with the outcomes `victory`
("Victory!") and `death` ("You loose!"); the headless session stops a scenario once the session ended.

### Lifecycle Methods

| Method                             | When Called        | What It Does                                                               |
|------------------------------------|--------------------|----------------------------------------------------------------------------|
| `onStartRuntime()`                 | Play pressed       | Init physics and `playOnStart` sounds, create scene and entity Lua scripts |
| `onUpdateRuntime(timestep)`        | Each frame (Play)  | Runs the scene's systems phase by phase (below), then renders              |
| `onRenderRuntime()`                | Each frame (Pause) | Render only, no simulation                                                 |
| `onUpdateEditor(timestep, camera)` | Each frame (Edit)  | Render with editor camera                                                  |
| `onEndRuntime()`                   | Stop pressed       | Stop sounds, destroy physics                                               |
| `onViewportResize(size)`           | Viewport resized   | Resize all cameras                                                         |

### Systems and phases {#systems}

`onUpdateRuntime()` holds no gameplay: it advances the scene's simulation clock, runs the systems of the scene's
`SystemSchedule` (`Scene::getSystems()`), phase by phase, then prepares the world transforms and renders. Within a
phase, systems run in insertion order. Once the session ended (`Scene::endPlay`), only the `Ended` phase
runs.

A system has an `update` function, run once per frame, and an optional `tick` function, run once per fixed
simulation tick (see [Fixed simulation tick](#fixed-tick)); either may be empty. A frame runs:

```mermaid
flowchart LR
    U1["update: Scripts, PrePhysics"] --> T{"tick left<br/>in the clock?"}
    T -->|yes| TK["tick: Scripts, PrePhysics,<br/>Physics, PostPhysics"] --> T
    T -->|no| U2["update: Physics,<br/>PostPhysics, Late"] --> R["world transforms,<br/>render"]
```

| Phase         | Engine systems                                                                                                                                     | Contract                                  |
|---------------|----------------------------------------------------------------------------------------------------------------------------------------------------|-------------------------------------------|
| `Scripts`     | `owl.physics_poses` (simulated body poses), `owl.scripts` (native, Lua)                                                                            | May move, create or destroy entities      |
| `PrePhysics`  | `owl.oscillators`, `owl.patrols`, `owl.spline_followers`, `owl.walk_agents`, `owl.fly_cameras`, `owl.voxel_players`, `owl.raycast_walls`, `owl.player_input` | Gameplay controllers before the step      |
| `Physics`     | `owl.physics` (one Jolt update and `on_collision` per tick), `owl.physics_steps` (the `PhysicsSteps` of the game and of native plugins)              | Owns the physics step                     |
| `PostPhysics` | `owl.drift`, `owl.animation`, `owl.sockets`, `owl.light_flicker`, `owl.entity_links`, `owl.triggers`, `owl.floating_origin`, `owl.world_streaming` | Last phase allowed to change the world    |
| `Late`        | `owl.navigation`, `owl.sound`, `owl.sprite_animation`                                                                                              | Reads the settled world (caches armed)    |
| `Ended`       | `owl.game_over` (message of the play outcome)                                                                                                      | Replaces every other phase once game over |

`owl.scripts` calls `on_update` in its `update` and `on_tick` in its `tick`; `owl.physics` steps the world in its
`tick`. `Scene::getInputFrame()` gives the input of the running step (the tick frame in a `tick`, the frame one in an
`update`), with `isKeyJustPressed` / `isKeyJustReleased` edges seen once at either rate
([event and input](event_input.md)); `Scene::getActions()` gives the same split for the game's
[actions](event_input.md#actions), which engine systems and scripts read instead of keys. The `SystemContext` gives the frame (or tick) duration, the tick count of the frame, the index of the running
tick and the interpolation alpha. Every new scene copies `SystemSchedule::getDefault()`. A game changes it once,
before loading its scenes, or edits one scene's schedule; `Scene::copy()` (Play) keeps the scene's schedule:

```c++
auto& systems = scene::SystemSchedule::getDefault();
systems.add({.name = "game.score", .phase = scene::SystemPhase::PostPhysics, .update = &updateScore});
systems.add({.name = "game.ai", .phase = scene::SystemPhase::PrePhysics, .tick = &stepAi});
systems.insertBefore("owl.physics", {.name = "game.wind", .phase = {}, .tick = &applyWind});
systems.replace("owl.game_over", &showMyGameOverScreen);
systems.replaceTick("game.ai", &stepSmarterAi);
systems.remove("owl.voxel_players");
```

### Fixed simulation tick {#fixed-tick}

Each scene owns a `SimulationClock` (`Scene::getSimulationClock()`): every frame adds its duration to an accumulator
and runs as many ticks of `1 / tickRate` seconds as it holds, at most `maxTicksPerFrame` (the time beyond is
dropped, so a long frame slows the game down instead of stalling it). The leftover time over the tick duration is
the interpolation alpha (`SimulationClock::getAlpha()`, Lua `time.tick_alpha()`), used to draw the physics bodies
between their last two steps. A simulation run with the same ticks gives the same result however the frames are cut.

The scene clock runs at `Scene::setTimeScale(scale)` (0 to 100000, Lua `time.set_scale`; above `PhysicsSettings::railsTimeScale` the time warps, see [Time Warp](physics.md#time-warp)) and stops with
`Scene::setPaused(true)` (Lua `time.set_paused`): the frame duration the systems, the ticks and `getRuntimeSeconds()`
see is the real one times `getEffectiveTimeScale()`. Paused, the scripts still get `on_update` with a zero duration,
no tick nor physics step runs and the animations hold their frame; the UI input, the screen transitions and the toasts
keep the real time (`getRealFrameSeconds()`). `onStartRuntime()` resets the scale to 1 and resumes.

The rate is a project setting, edited in Owl Nest's *Project Settings* (**Simulation** section) and saved in
`owl_project.yml` when it differs from the defaults:

```yaml
OwlProject:
  name: MyGame
  simulation:
    tickRate: 60          # ticks per second, 1 to 1000 (default 60)
    maxTicksPerFrame: 8   # ticks one frame runs at most, 1 to 64 (default 8)
```

The editor and the runner hand it to the `app::EngineContext` (`setSimulationSettings`; *Pack Game* writes it to
`runner.yml` as `TickRate` / `MaxTicksPerFrame`), and `onStartRuntime()` gives it to the scene's clock and resets
it; a scene without engine context (tests) keeps the settings set on its clock. In the editor, **Step Frame** while
paused runs exactly one tick.

### Deterministic simulation {#deterministic-simulation}

The same scene, seed and inputs replay the same game. The randomness of the simulation comes from named streams
(`Scene::getRandomStream(name)`, `math::RandomStream`, xoshiro256** on integers only, the same values on every
target), one per system so that a system drawing one more value leaves the others unchanged:

| Stream       | Drawn by                                                                       |
|--------------|--------------------------------------------------------------------------------|
| `owl.entity` | The UUIDs of the entities created in Play (`Scene::generateEntityUUID`)        |
| `lua`        | Lua `math.random` / `math.randomseed` (no argument: back to the scene seed)    |

Every stream starts from the scene seed, set in Owl Nest's *Scene Settings* (**Simulation** section, command
`scene.set_random_seed`) and saved in the scene file when it is not 0; `onStartRuntime()` restarts them all. Lua
states use a fixed string hash seed, so `pairs` walks a table in the same order on every run.

```yaml
Simulation:
  seed: 1234
```

`scene::computeWorldHash(scene)` hashes the simulated state: tick count, seed and streams, game state, and every entity
in UUID order (its components as the scene file writes them, floats to the bit, and the velocities of its physics
body). Two runs of the same inputs give the same hash; a different one shows where a run diverged.

The hash matches across targets too: the engine builds without FMA contraction nor fast maths, and the scene systems
call `math::sin`, `math::atan2`, `math::exp`, `math::pow`… (`math/elementaryFunctions.h`, the same bits on every
target) instead of the libm; so do Lua `math.sin` to `math.log` and `math.pow`. The Lua `^` operator still uses the
libm: gameplay code writes `math.pow(x, y)`. `pairs` walks keys in the order of their insertion history;
`table.sorted_keys(t)` gives booleans, numbers then strings in a fixed order (a table, function or userdata key has
no stable order and raises an error).

Only the ticks are deterministic: `on_update` gets the duration of a frame, which varies from one run to the next, so
gameplay that must replay goes into `on_tick` and the systems' `tick`.

A session can be recorded and replayed frame-exact: `Scene::setRecordingReplay` and `takeRecordedReplay` capture the
duration, the devices, the typed text, the cursor capture and the HUD pointer of every frame, `setPlaybackReplay` plays a `scene::Replay`
(`.owlreplay`) in their place, and `getReplayProgress` tells whether the world still matches its world hash checkpoints
([design](design/simulation-networking.md#simulation-replay)). `getRecordedReplay` reads the recording so far, and
`takeOverReplay` stops a replay at the frame it reached and records live from there, the frames already replayed
becoming the start of the recording: the rewind of Owl Nest branches a session this way
([design](design/simulation-networking.md#simulation-rewind)).

The engine systems live in `scene::systems` (private, `source/owl/private/scene/systems/`).

## Component Reference {#components}

```mermaid
flowchart LR
    E[Entity] --> M["Mandatory<br/>ID, Tag, Transform,<br/>Visibility, Hierarchy"]
    E --> R["Rendering<br/>SpriteRenderer, MeshRenderer,<br/>Tilemap, Light, Text, ..."]
    E --> C["Camera<br/>Camera, RenderTarget"]
    E --> G["Gameplay<br/>Player, PhysicBody, Trigger,<br/>EntityLink, NativeScript"]
    E --> B["Behaviour<br/>Oscillator, Patrol, Drift,<br/>FollowTarget, LightFlicker"]
    E --> A["Audio<br/>SoundSource, SoundListener,<br/>ReverbZone, AdaptiveMusic"]
    E --> S["Scripting<br/>LuaScript"]
    E --> N["Network<br/>Replicated"]
    E --> U["UI<br/>Canvas, UiRect, UiText,<br/>UiButton, ..."]
    E --> P["Prefab<br/>PrefabLink"]
```

### Game components (open registry) {#component-registry}

`scene::ComponentRegistry` lists every component the scene saves, loads, copies and shows in the editor: the engine
ones first (in serialization order), then those a game registers at startup, before loading any scene. The engine ones
are the `scene::component::EngineComponents` list; each declares what the engine does with it in a
`static constexpr ComponentTraits traits` member (`serializable`, `optional`, `copiable`, all true by default). A game
component needs a `key()`, `serialize()` / `deserialize()` like the engine ones, and optionally a `name()`:

```c++
struct Score {
    int64_t points = 0;
    static auto key() -> const char* { return "Score"; }
    static auto name() -> const char* { return "Score"; }
    void serialize(const core::Serializer& iOut) const;    // writes `Score: {points: ...}`
    void deserialize(const core::Serializer& iNode);       // reads the value under `Score`
};

scene::ComponentRegistry::registerComponent<Score>(/* optional inspector body: */ [](scene::Entity& ioEntity) {
    return ImGui::DragScalar("Points", ImGuiDataType_S64, &ioEntity.getComponent<Score>().points);
});
```

It is then saved in scenes and prefabs, copied (duplication, Play), offered by "Add Component" and the
`component.add` / `component.remove` commands, and drawn in the inspector (its body, or a note), undoable like any
engine component. `ComponentRegistry::describe<T>()` + `registerDescriptor` give finer control (not optional, not
copied).

### Mandatory Components

These are automatically added to every entity and cannot be removed.

#### ID

| Field | Type   | Description       |
|-------|--------|-------------------|
| `id`  | `UUID` | Unique identifier |

Serialized directly as the entity key in YAML (`Entity: <uuid>`).

#### Tag

| Field | Type     | YAML Key | Description  |
|-------|----------|----------|--------------|
| `tag` | `string` | `Tag`    | Display name |

#### Transform

| Field       | Type              | YAML Key    | Description                         |
|-------------|-------------------|-------------|-------------------------------------|
| `transform` | `math::Transform` | `Transform` | Local position, rotation, and scale |

The **local** transform; `Scene::getWorldTransform(entity)` gives the world one through a persistent cache
([Transform Hierarchy](#transform-hierarchy)).

#### Visibility

| Field           | Type   | YAML Key     | Serialized | Description                              |
|-----------------|--------|--------------|------------|------------------------------------------|
| `gameVisible`   | `bool` | `Visibility` | Yes        | Rendered during gameplay                 |
| `editorVisible` | `bool` | —            | No         | Rendered in editor (always true on load) |
| `gameplay`      | `bool` | `Visibility` | Yes        | Matters to the game: never cut by quality |

An entity tagged `gameplay` (inspector *Gameplay*: cover, occluder, a light whose shadow hides a player) is never reduced
by a quality setting or a backend budget: a gameplay light takes a shadow slot before the others, up to the 4 slots
every backend has, so OpenGL and Vulkan draw the same gameplay shadows
([Fair play](design/simulation-networking.md#networking-fairness)).

#### Hierarchy

| Field         | Type           | YAML Key    | Description                        |
|---------------|----------------|-------------|------------------------------------|
| `parentId`    | `UUID`         | `Hierarchy` | Parent UUID (0 = root)             |
| `childrenIds` | `vector<UUID>` | —           | Rebuilt from `parentId` after load |

### Rendering Components

#### SpriteRenderer

| Field          | Type         | Default        | Description                                                                                                    |
|----------------|--------------|----------------|----------------------------------------------------------------------------------------------------------------|
| `color`        | `math::vec4` | `{1, 1, 1, 1}` | Tint colour                                                                                                    |
| `texture`      | `Texture2D`  | `nullptr`      | Sprite texture                                                                                                 |
| `tilingFactor` | `float`      | `1.0`          | Texture repetition                                                                                             |
| `normalMap`    | `Texture2D`  | `nullptr`      | Tangent-space normal map (OpenGL convention, green up) lighting the sprite under the 2D lights; flat when null |
| `castShadows`  | `bool`       | `false`        | The sprite quad blocks the 2D lights casting shadows; the sprite itself stays lit                              |
| `lit`          | `bool`       | `true`         | The 2D lights of the scene light the sprite; unlit it keeps its colour (glows, markers)                        |

YAML key: `SpriteRenderer`

#### AnimatedSpriteRenderer

YAML key: `AnimatedSpriteRenderer`: a spritesheet of `columns × rows` frames played from `firstFrame` to `lastFrame`
every `frameDuration` seconds, looping or not, tinted by `color`, lit by the 2D lights unless `lit` is false (written
only when false: badges and markers keep their colour). The optional `speedCurve` multiplies each frame's
`dt` by its value at the normalized progress inside `[firstFrame, lastFrame]` (omitted from the file when empty). Field
table, UVs and runtime behaviour: [Renderer > Animated Sprites](renderer.md#animated-sprites).

#### CircleRenderer

| Field       | Type         | Default        | Description          |
|-------------|--------------|----------------|----------------------|
| `color`     | `math::vec4` | `{1, 1, 1, 1}` | Circle colour        |
| `thickness` | `float`      | `1.0`          | Ring thickness (0–1) |
| `fade`      | `float`      | `0.005`        | Edge fade amount     |

YAML key: `CircleRenderer`

#### MeshRenderer

| Field         | Type        | Default        | Description                                                                                                                                                  |
|---------------|-------------|----------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `mesh`        | path        | empty          | Asset path of a `.gltf`, `.glb` or `.obj` file                                                                                                               |
| `color`       | `vec4`      | `{1, 1, 1, 1}` | Tint multiplied with the base colour of the file's material                                                                                                  |
| `texture`     | `Texture2D` | none           | Replaces the material's base-colour texture                                                                                                                  |
| `transparent` | `bool`      | `false`        | Alpha blending (the colour alpha), drawn after the opaque meshes, sorted back-to-front                                                                       |
| `materials`   | list        | empty          | One slot per submesh: `material` (`.owlmat` asset path, empty for the file's own material) and `overrides` (fields of the material replaced for this entity) |

YAML key: `MeshRenderer`. Drawn in 3D by a `RendererMesh` layer of the render stack; the file is loaded once per
engine context and shared by every entity drawing it ([Renderer > Static meshes](renderer.md#renderer-meshes)); each
slot's material is shared through the `MaterialLibrary` ([Renderer > Materials](renderer.md#renderer-materials)). Lua:
`entity.set_mesh` / `get_mesh`, `entity.set_tint` / `get_tint`, `entity.set_material` / `get_material`. A skinned mesh
is drawn in the pose of the `Animator` of the entity (bind pose without one), and a mesh with levels of detail draws the
level picked by its screen size ([Skinned meshes](skinned_meshes.md)).

#### AssemblyDrawing {#assembly-drawing}

| Field      | Type   | Default | Description                                                                                            |
|------------|--------|---------|--------------------------------------------------------------------------------------------------------|
| `merge`    | `bool` | `true`  | Merge the static parts of the subtree of the entity into one draw per material                         |
| `impostor` | `bool` | `false` | Far away (`QualitySettings::impostorScreenSize`), draw the merge as a card captured from 24 directions |

YAML key: `AssemblyDrawing`, on the root of an assembly of parts (a vehicle of hundreds of `MeshRenderer` children).
The parts that do not move relative to the root are drawn as one mesh per material and tint, built again on the workers
when a part is added, removed, detached or changes its mesh, material, tint or visibility; a part with a body of its
own, an `Animator`, or one that moved once (a joint, a servo, a script) is drawn on its own. Picking and the outline of
a part work as without the merge ([Renderer > Static meshes](renderer.md#renderer-meshes)). Owl Nest: *Add Component >
Rendering > Assembly Drawing*, **Merge Static Parts**, **Impostor When Far**. With `impostor`, identical assemblies
far away share one atlas of cards and one draw ([Renderer > Static meshes](renderer.md#renderer-meshes)).

#### Animator

| Field         | Type           | Default | Description                                                                                         |
|---------------|----------------|---------|-----------------------------------------------------------------------------------------------------|
| `playing`     | `bool`         | `true`  | Whether the state machine advances; off holds the pose                                              |
| `speed`       | `float`        | `1`     | Time scale of the machine                                                                           |
| `preview`     | `bool`         | `false` | Plays in Edit mode too (Owl Nest); written only when set                                            |
| `entry`       | string         | empty   | State entered first; empty for the first state                                                      |
| `parameters`  | list           | empty   | `name`, `type` (`Float`, `Bool`, `Trigger`) and default `value`                                     |
| `states`      | list           | empty   | `name`, `clip` (a clip of the mesh file, empty for the rest pose), `speed`, `loop`                  |
| `transitions` | list           | empty   | `from` (`*` for any state), `to`, `duration` (cross-fade), `exitTime` (-1 none), `conditions`       |

YAML key: `Animator`, system `owl.animation` (`PostPhysics`). Plays the clips of the skinned mesh of the
`MeshRenderer` of the entity: the first transition whose conditions all hold (`Greater` / `Less` than a threshold,
`IsTrue` / `IsFalse`; a fired trigger is cleared by the transition using it) cross-fades to its target; a transition
without condition nor exit time leaves at the end of the clip. Lua: the `animator` table
([Lua API: Animation and sockets](lua-api-animation.md)); guide: [Skinned meshes](skinned_meshes.md).

#### MeshSockets and SocketAttachment

`MeshSockets` lists named attachment points of the entity: `name`, `bone` (empty for the entity origin) and an offset
`translation`, `rotation`, `scale`; it adds to the `socket_*` nodes of the mesh file and hides one of the same name.
`SocketAttachment` (`socket`: a socket name) snaps the entity on that socket of its parent: system `owl.sockets`
(`PostPhysics`, after `owl.animation`) sets its local transform to the socket every frame, so a socket bound to a bone
carries it with the animation. `Scene::attachToSocket` parents the entity and adds the attachment (the hierarchy
changes in place, nothing is reloaded); `Scene::detachFromSocket` removes it. Lua: the `socket` table.

#### Light {#light-component}

| Field               | Type      | Default          | Description                                                                                                            |
|---------------------|-----------|------------------|------------------------------------------------------------------------------------------------------------------------|
| `type`              | `Type`    | `Directional`    | `Directional`, `Point`, `Spot`, `Rectangle`, `Disc` or `Sphere`                                                        |
| `enabled`           | `bool`    | `true`           | Whether the light shines; switched off it keeps its settings                                                           |
| `color`             | `vec3`    | `{1, 1, 1}`      | Colour, sRGB as authored                                                                                               |
| `intensity`         | `float`   | `100000` / `800` | Directional: illuminance in lux (default 100 000). Other types: luminous power in lumens (default 800)                 |
| `range`             | `float`   | `10`             | Distance where a point, spot or area light reaches zero                                                                |
| `size`              | `vec2`    | `{1, 1}`         | Rectangle: width (along X) and height (along Y), at least 0.001                                                        |
| `radius`            | `float`   | `0.1`            | Disc and sphere: radius, at least 0.001                                                                                |
| `innerAngle`        | `float`   | 20 degrees       | Half angle of the full-intensity spot cone (radians in YAML)                                                           |
| `outerAngle`        | `float`   | 30 degrees       | Half angle where the spot reaches zero (radians in YAML)                                                               |
| `castShadows`       | `bool`    | `true`           | First directional light: cascades; the other lights: the nearest to the camera, within a budget                        |
| `shadowDistance`    | `float`   | `60`             | Directional only: distance from the camera the shadows cover                                                           |
| `cascadeCount`      | `uint`    | `4`              | Directional only: number of shadow cascades, 1 to 4                                                                    |
| `cascadeSplits`     | `float[]` | `[]`             | Directional only: end distance of the first cascades from the camera, increasing (`[20, 200, 2000]`); empty: automatic |
| `cascadeSplitBlend` | `float`   | `0.75`           | Directional only: uniform (0) to logarithmic (1) distribution of the cascades without an explicit split                |
| `shadowResolution`  | `uint`    | `1024`           | Texels of each cascade, of a spot map or of each face of a point or area cube, 256 to 4096                             |
| `shadowBias`        | `float`   | `1.5`            | Normal-offset bias, in shadow-map texels                                                                               |
| `angularRadius`     | `float`   | `0`              | Directional only: apparent radius in radians (sun 0.0047), soft shadows (PCSS) and a wider highlight                   |
| `flare`             | `float`   | `0`              | Lens flare strength for a camera with `lensFlare`; 0 never flares                                                      |

YAML key: `Light`. `intensity` is in physical units (sun 100 000 lx, overcast 10 000, moon 0.25; candle 12 lm,
60 W bulb 800, fireplace 2 000); point, spot and sphere lights fall off with 1/d², every local light is cut off
smoothly at `range`, and the camera `ev100` brings the values back to the displayable range. Shines along -Z of the
entity's world transform; a point or sphere light ignores the rotation and a directional light the position. A
rectangle spans the X and Y axes of the entity and a disc lies in its XY plane, both emitting from their -Z face only
and spreading the power over their area. Lights the 3D layers only (`MeshRenderer` meshes, voxel worlds), up to 64 per frame;
the sun of the layer config lights only a scene without any `Light` component (none once the scene has one, even switched off), the ambient comes from the `Environment` or the layer config. See
[Renderer > Lights and shadows](renderer.md#renderer-lights). Lua: `entity.set_light_color` / `get_light_color`,
`entity.set_light_intensity` / `get_light_intensity`, `entity.set_light_enabled` / `is_light_enabled`,
`entity.set_light_range`.

#### Star {#star-component}

| Field               | Type     | Default            | Description                                                                              |
|---------------------|----------|--------------------|------------------------------------------------------------------------------------------|
| `referenceDistance` | `double` | `1.495978707e11`   | Distance where a receiver gets the `intensity` of the light, in metres; 0: everywhere    |
| `radius`            | `double` | `6.957e8`          | Radius of the star in metres: its apparent size from each receiver                       |
| `temperature`       | `float`  | `0`                | Surface temperature in kelvins giving the colour of the light (black body); 0: its color |

YAML key: `Star`. Added next to a directional `Light`, it makes that light a star standing at the world position of
the entity (its `WorldPosition` in double): every receiver takes the direction of the star from where it is, a mesh
from its own position, a planet from its centre, terrain included in scaled space, and the illuminance falls with the
square of the distance beyond `referenceDistance`. The apparent radius (`asin(radius / d)`) replaces `angularRadius`
for soft shadows, highlights and eclipses; the light keeps its colour (unless `temperature` sets it), shadows and
flare, the first one casting shadows draws the cascades from the direction it has at the eye. A planet without a
`sun` takes the two brightest directional lights at its centre for its atmosphere, clouds and rings: two stars of
different colours give it two-coloured skies ([Planets > The sun of a planet](planets.md#planets-sun)). A scene
without a `Star` draws as before. Owl Nest: **Add Component > Lights and Sky > Star**, the inspector shows the colour
of the temperature. Design: [Large worlds > Star systems](design/large-worlds.md#large-worlds-star-systems).

#### ReflectionProbe {#reflectionprobe-component}

| Field           | Type    | Default     | Description                                                                                  |
|-----------------|---------|-------------|----------------------------------------------------------------------------------------------|
| `shape`         | `Shape` | `Box`       | `Box` or `Sphere`: the volume of influence, centred on the entity, aligned on the world axes |
| `extents`       | `vec3`  | `{2, 2, 2}` | Box: half size along X, Y and Z, at least 0.01                                               |
| `radius`        | `float` | `3`         | Sphere: radius, at least 0.01                                                                |
| `blendDistance` | `float` | `0.5`       | Distance inside the volume over which the probe fades in from its border                     |
| `parallax`      | `bool`  | `true`      | Project the reflected ray on the volume, so a room reflects its walls in place               |
| `intensity`     | `float` | `1`         | Scale of the captured reflections                                                            |
| `resolution`    | `uint`  | `128`       | Texels of each face of the cube, a power of two from 16 to 512                               |
| `realtime`      | `bool`  | `false`     | Capture again while the scene runs, the realtime probes in turn, one per frame               |

YAML key: `ReflectionProbe`. The scene seen from the probe (sky and 3D layers, without the probes) is captured into a
cube and prefiltered by roughness; inside the volume it replaces the specular of the `Environment`, the diffuse still
comes from the environment. A point blends the two probes of largest influence, the environment fills what they
leave. A probe is captured when it first shows, moves, changes resolution, when the environment finishes loading, on
the **Bake** button of the inspector (`captureRequest`, not saved) or the `scene.capture_reflection_probes` command;
the probes nearest to the camera are used, 4 on OpenGL and 16 on Vulkan. See
[Renderer > Reflection probes](renderer.md#renderer-probes).

#### Light2D {#light2d-component}

| Field            | Type    | Default     | Description                                                                                |
|------------------|---------|-------------|--------------------------------------------------------------------------------------------|
| `type`           | `Type`  | `Point`     | `Ambient`, `Point` or `Spot`                                                               |
| `enabled`        | `bool`  | `true`      | Whether the light shines; switched off it keeps its settings                               |
| `color`          | `vec3`  | `{1, 1, 1}` | Colour, sRGB as authored                                                                   |
| `intensity`      | `float` | `1`         | Multiplier of the colour                                                                   |
| `radius`         | `float` | `5`         | Distance where a point or spot light reaches zero, in world units                          |
| `falloff`        | `float` | `2`         | Exponent of the fade `1 - d / radius`: 1 linear, 2 brighter near the light                 |
| `height`         | `float` | `1`         | Height above the sprite plane: the slant of the light on normal maps and isometric atlases |
| `innerAngle`     | `float` | 25 degrees  | Half angle of the full-intensity spot cone (radians in YAML)                               |
| `outerAngle`     | `float` | 40 degrees  | Half angle where the spot reaches zero (radians in YAML)                                   |
| `castShadows`    | `bool`  | `false`     | Sprites flagged `castShadows` block the light                                              |
| `shadowSoftness` | `float` | `1`         | Penumbra width in bins of the shadow map (0 hard, 1 to 3 soft)                             |

YAML key: `Light2D`. Lights the 2D layers (sprites, tilemaps, isometric sprites), up to 64 per frame; a scene without any enabled `Light2D` draws unlit, and a scene with lights but no `Ambient` one keeps a white ambient, so lights only add. A point or spot light sits at the world position of its entity, a spot points along the entity +X axis (its Z rotation). See [Renderer > 2D lighting](renderer.md#renderer-lighting2d). Lua: the `entity.*_light_*` functions below also reach a `Light2D`; `entity.has_component(id, 'Light2D')`.

#### Environment {#environment-component}

| Field       | Type    | Default              | Description                                                                                                                                                    |
|-------------|---------|----------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `hdri`      | path    | empty                | Asset path of the equirectangular `.hdr` image                                                                                                                 |
| `ambient`   | `vec3`  | `{0.63, 0.63, 0.67}` | Constant sky colour (sRGB) lighting the scene when `hdri` is empty                                                                                             |
| `intensity` | `float` | `10000`              | Luminance in cd/m² (nits) of a pixel value of 1 of the image, or of a white `ambient` (clear day 10 000, overcast 2 000, dusk 100, night 0.01; 0: lights only) |
| `rotation`  | `float` | `0`                  | Rotation about the vertical axis (radians)                                                                                                                     |
| `showSky`   | `bool`  | `true`               | Draw the image behind the scene as its sky                                                                                                                     |
| `filterSky` | `bool`  | `false`              | Draw the image of the sky filtered bilinearly (in the shader: the float image has no filtering sampler), a star of a few texels round and steady             |
| `sunDisc`   | `float` | `0`                  | Angular diameter in degrees of a sun disc drawn at screen resolution toward the sun of the scene, in every direction; 0 none                                  |
| `stars`     | `float` | `0`                  | Brightness of stars drawn at screen resolution in every direction, as a share of `intensity`; 0 none                                                          |

YAML key: `Environment`. The first visible one of the scene lights the 3D layers (`MeshRenderer` meshes, voxel worlds)
with the image, diffuse and reflections; without an image the `ambient` colour is a constant sky, and without any `Environment` the layer `Ambient` is. See
[Renderer > Image-based lighting](renderer.md#renderer-ibl).

The sun of `sunDisc` is the sun of the first visible `Planet` with an atmosphere ([Planets](planets.md#planets-atmosphere)),
else the brightest directional light; the disc takes the illuminance of that light over its solid angle, so its
radiance is physical whatever the `intensity`. `sunDisc` and `stars` draw nothing under a `ProceduralSky`, which draws
its own sun, moon and stars. A scene of space can thus ship a small image (or none of the stars) and keep sharp stars.
A script reads and writes these fields by their key with `entity.get_field(id, "Environment", key)` and
`entity.set_field` (the sun disc of a far planet, the stars as the exposure opens); a new `hdri` loads its image as a
scene file read does.

The image is prefiltered on a worker. The scenes of a process share it: a scene asking for the image (or procedural sky)
another one built or is building takes that one, so a level change does not filter the sky again (the file is told
apart by its time and size, an edit builds it again); a build nobody waits for anymore stops. On the Null backend
(headless runs, scenario tests) only the source level and the diffuse harmonics are built, a procedural sky at 64 px.

#### ProceduralSky {#proceduralsky-component}

| Field             | Type     | Default              | Description                                                             |
|-------------------|----------|----------------------|-------------------------------------------------------------------------|
| `enabled`         | `bool`   | `true`               | Off goes back to the image or the constant ambient of the `Environment` |
| `sunDirection`    | `vec3`   | `{0.3, 0.8, -0.5}`   | Direction towards the sun; a `DayNightCycle` writes it                  |
| `turbidity`       | `float`  | `3`                  | Haze of the air, from 2 (very clear) to 10 (hazy)                       |
| `groundColor`     | `vec3`   | `{0.38, 0.36, 0.33}` | Colour of the ground below the horizon (sRGB)                           |
| `nightColor`      | `vec3`   | `{0.42, 0.48, 0.66}` | Colour of the night sky (sRGB)                                          |
| `nightBrightness` | `float`  | `0.015`              | Brightness of the night sky against the zenith at noon                  |
| `stars`           | `float`  | `1`                  | Brightness of the stars, 0 for none                                     |
| `discSize`        | `float`  | `2.5`                | Angular diameter of the sun and moon discs, in degrees; 0 for none      |
| `resolution`      | `uint32` | `512`                | Width of the sky image, in pixels (its height is half)                  |

YAML key: `ProceduralSky`. Computes a clear sky (Preetham model), a dusk glow and a dark night, and replaces the image of the `Environment` of the same scene: it keeps the `intensity`, `rotation` and `showSky` of the
`Environment`, not its `hdri`. The sky is prefiltered on a worker like an HDRI, again whenever the sun moves; the
scene lights and reflects it as it does an image ([Renderer > Image-based lighting](renderer.md#renderer-ibl)). The sun,
the moon (opposite the sun, with seas and craters) and the stars are not in that image: the sky shader draws them at the
resolution of the screen (`renderer::skyBodiesOf`), so the sun moves smoothly and the stars stay about a pixel wide.

#### DayNightCycle {#daynightcycle-component}

| Field             | Type    | Default           | Description                                                                  |
|-------------------|---------|-------------------|------------------------------------------------------------------------------|
| `enabled`         | `bool`  | `true`            | Off freezes the time of day (the lighting still follows it)                  |
| `timeOfDay`       | `float` | `9`               | Hour of the day, from 0 to 24                                                |
| `dayLength`       | `float` | `600`             | Duration of a whole day, in seconds                                          |
| `azimuth`         | `float` | `90`              | Direction of the sunrise about the vertical axis, in degrees (0: -Z, 90: +X) |
| `maxElevation`    | `float` | `60`              | Height of the sun at noon, in degrees above the horizon                      |
| `sun`             | UUID    | `0`               | Directional `Light` turned with the sun and the moon (0: none)               |
| `sunIlluminance`  | `float` | `100000`          | Illuminance of the sun at its highest, in lux                                |
| `sunColor`        | `vec3`  | `{1, 0.96, 0.9}`  | Colour of the sun high in the sky (sRGB)                                     |
| `sunsetColor`     | `vec3`  | `{1, 0.55, 0.3}`  | Colour of the sun at the horizon (sRGB)                                      |
| `moonIlluminance` | `float` | `4000`            | Illuminance of the moon at its highest, in lux (brighter than nature)        |
| `moonColor`       | `vec3`  | `{0.62, 0.72, 1}` | Colour of the moonlight (sRGB)                                               |
| `nightExposure`   | `float` | `3`               | Exposure added to the cameras at night in Play, in EV                        |

YAML key: `DayNightCycle`, system `owl.day_night` (`PostPhysics`). The hours advance with the scene time; each frame the system turns the `sun` light (shadows
included) along the path of the sun by day and of the moon by night, sets its colour and illuminance, writes the
direction into the `ProceduralSky` of the scene (and the disc size, twice the `angularRadius` of the light when it is set) and, in Play, adds `nightExposure` to the exposure of the cameras as
the eye adapts to the dark. Lua: `entity.get_time_of_day(id)`, `entity.set_time_of_day(id, hours)`,
`entity.set_day_night_enabled(id, bool)`.

#### Text

| Field               | Type     | Default        | Description                                                                  |
|---------------------|----------|----------------|------------------------------------------------------------------------------|
| `text`              | `string` | `""`           | Text content                                                                 |
| `font`              | `Font`   | default font   | MSDF font                                                                    |
| `color`             | `vec4`   | `{1, 1, 1, 1}` | Text colour                                                                  |
| `kerning`           | `float`  | `0.0`          | Extra letter spacing, in ems                                                 |
| `lineSpacing`       | `float`  | `0.0`          | Extra line spacing, in ems                                                   |
| `outlineWidth`      | `float`  | `0.0`          | Outline reach, in text heights (`0.05` is about a pixel at 20 px); `0`: none |
| `outlineColor`      | `vec4`   | `{0, 0, 0, 1}` | Outline colour                                                               |
| `backgroundColor`   | `vec4`   | `{0, 0, 0, 0}` | Box behind the text, alpha `0`: none                                         |
| `backgroundPadding` | `float`  | `0.2`          | Margin of the box, in text heights                                           |

The outline and background keys are written only when set. YAML key: `TextRenderer`

#### Tilemap

| Field         | Type            | Default | Description                                           |
|---------------|-----------------|---------|-------------------------------------------------------|
| `tilesetPath` | `path`          | `""`    | Relative path (project root) to a `.owltileset` asset |
| `width`       | `uint32`        | `16`    | Grid width in cells                                   |
| `height`      | `uint32`        | `16`    | Grid height in cells                                  |
| `cellSize`    | `float`         | `1.0`   | World-space size of one cell                          |
| `layers`      | `vector<Layer>` | `[]`    | Ordered back-to-front layers (see below)              |

Each layer carries its own grid + parallax:

| Layer field | Type            | Default  | Description                                                             |
|-------------|-----------------|----------|-------------------------------------------------------------------------|
| `name`      | `string`        | `""`     | Designer-friendly layer name                                            |
| `visible`   | `bool`          | `true`   | Whether the layer is rendered                                           |
| `parallax`  | `vec2`          | `{1, 1}` | Per-axis camera multiplier (1 = world, 0 = camera-locked)               |
| cells       | `TileCell` grid | empty    | Terrain tile, overlay tile (`-1` = none, at most 65534) and 8-bit flags |

YAML key: `Tilemap`.

- The grid is centred on the entity origin (rows extend down along Y) and follows the full world transform.
- The renderer draws the terrain tile; the overlay and the flags are saved for the isometric tracks and roads and for
  games.
- Cells are reached only through `TilemapLayer::getTile` / `setTile` / `getCell` / `setCell` / `getChunk` /
  `setChunk` / `resize` / `assign` / `fill`, which keep one generation per 32 × 32 chunk for the renderer cache
  ([Chunked tilemaps](renderer.md)).
- Tiles index the atlas in row-major order; each collidable tile (declared in the tileset) becomes one box of the static compound
  body at `onStartRuntime`. The tileset resolves lazily against `Application::getAssetDirectories()`.

The **`Tileset`** asset (`.owltileset`, `scene::Tileset`, authored in the Tile Palette) holds the atlas texture,
`tileWidth` / `tileHeight`, `columns × rows`, sparse per-tile metadata (`collidable`, `name`) and its `kind`:
`Orthogonal` (default, omitted) or `Isometric` for the 2:1 diamond tiles of the isometric layer
([Isometric layer](renderer.md)). A tileset drawn by a voxel world may add `normalTexture` and `roughnessTexture`,
images on the same grid as the atlas (tangent-space normals; roughness, where 50 % grey keeps the roughness of the block):
`voxel.slang` reads them and averages the far texels of such atlases, and export packs them. Any tileset may add an
`opacityTexture` on the same grid: its red channel multiplies the alpha of the atlas (black cuts the texel out, grey
blends it), read by the tilemap, isometric, raycast wall and voxel shaders.

##### Tilemap storage and the `.owltilemap` file {#tilemap-storage}

A layer stores its cells in 32 × 32 chunks (`TilemapChunk`), each a structure of arrays: 1 024 `uint16` terrain ids,
1 024 `uint16` overlay ids, 1 024 `uint8` flags, 5 KiB in all. A chunk is allocated on its first write, so the memory
follows the painted area and not the grid: an empty 4096² layer costs its chunk tables (384 KiB), a full 1024² one
5 MiB. No call returns or takes the whole grid but `assign`, kept for small maps. Copies of a layer share their
chunks until one of them writes (copy on write); `getChunkRef` hands out a shared, read-only `TilemapChunkRef` that
later writes never change, and `setChunkRef` puts one back. Owl Nest's undo is built on it.

A `.owltilemap` file (format 3) is a YAML header, the YAML end-of-document line `...`, then a binary payload:

```yaml
Tilemap: world_map
FormatVersion: 3
tilesetPath: tilesets/world_platform.owltileset
width: 48
height: 24
cellSize: 1
layers:
  - name: ground
  - name: roads
    visible: false
payloadBytes: 10280
...
<binary payload>
```

An optional `generator` map in the header holds the procedural generation of the tilemap ([PCG graphs](pcg_graphs.md)):
`graph` (a `.owlpcg` path), `seed`, `layer`, `origin` and `size` (`[0, 0]` reaches the end of the grid).

The payload holds only the non-empty chunks, **little-endian whatever the host**:

| Field            | Type                             | Content                                                         |
|------------------|----------------------------------|-----------------------------------------------------------------|
| magic            | 8 bytes                          | `OWLTCHNK`                                                      |
| chunk side       | `u32`                            | 32                                                              |
| layer count      | `u32`                            | the number of layers of the header                              |
| per layer: count | `u32`                            | its stored chunks                                               |
| per chunk: x, y  | `u32`, `u32`                     | chunk coordinates, inside the layer's chunk grid                |
| per chunk: cells | 1 024 × (`u16`, `u16`, `u8`)     | terrain ids, then overlay ids (`0xFFFF` = none), then flags     |
| corner heights   | `u8`, then `u8` × (w + 1)(h + 1) | `0` for a flat map, else `1` and the corner heights, row by row |
| checksum         | `u32`                            | FNV-1a 32 of every payload byte before it                       |

A payload missing, shorter or longer than `payloadBytes`, a wrong magic, chunk side or layer count, a chunk outside
its layer or given twice, or a checksum mismatch is refused with a log, and the asset keeps its content. Format 1
files (one comma-separated `tiles` string per layer) migrate to 2, format 2 files load flat through the 2 → 3
migration; both are written back as format 3, while the `inline:` tilemaps of scenes keep the text form (terrain
only). A full 1024² layer loads in about 9 ms (bench `tilemap/load/1024x1024`).

Format 3 adds the **corner heights** of the isometric terrain, `(width + 1) × (height + 1)` bytes after the layers (one
flag byte when the map is flat). In memory the grid is private to `TilemapAsset`, empty while flat: `getCornerHeight`,
`getCellCorners`, `getCellSlope` and `getCellBaseHeight` read it, `setCornerHeight`, `raiseCorner`, `lowerCorner`,
`raiseArea`, `lowerArea` and `levelArea` edit it and return the `CornerHeightChange` list (undo / redo with
`applyCornerChanges`), `setCornerHeights` replaces it. The invariant is that corners next to each other differ by at
most one step, which gives every cell one of the 19 slopes of `scene/TilemapTerrain.h`; the edits pull the neighbours
along, a loaded grid that breaks it is repaired with a warning, and `resize` copies the border corners into the new
ones. Bit 0 of a cell's flags (`foundationFlag`) asks the isometric renderer for the foundation of the terrain
tile. `.owltileset` files of `kind: Isometric` may hold a `slopes` list (`id`, `tiles` and optional `foundations`, 19
tile indices each, `-1` for none) read by `Tileset::resolveTile`. See [Isometric renderer](design/isometric.md).

#### IsometricObject

| Field       | Type     | Default        | Description                                                                                          |
|-------------|----------|----------------|------------------------------------------------------------------------------------------------------|
| `atlasPath` | `path`   | `""`           | Relative path of an object sheet (`.json` of `tools/iso_atlas`); the texture is the `.png` beside it |
| `building`  | `string` | `""`           | Name of the object in the sheet                                                                      |
| `color`     | `vec4`   | `{1, 1, 1, 1}` | Tint multiplied with the sprites                                                                     |

YAML key: `IsometricObject`. A building of the sheet drawn by the isometric layer as one depth-correct slice per
footprint tile; the translation is the back corner of the footprint, rotation and scale are ignored. The sheet is
resolved lazily like a tilemap, from the open pack first, then the asset directories ([Objects](design/isometric.md)).

#### BackgroundTexture

| Field      | Type        | Default              | Description                         |
|------------|-------------|----------------------|-------------------------------------|
| `mode`     | `Mode`      | `Background`         | `Background` or `Skybox`            |
| `type`     | `Type`      | `SolidColor`         | `SolidColor`, `Gradient`, `Texture` |
| `color`    | `vec4`      | `{0.2, 0.3, 0.8, 1}` | Main / bottom colour                |
| `topColor` | `vec4`      | `{0.8, 0.9, 1, 1}`   | Top colour (gradient)               |
| `texture`  | `Texture2D` | `nullptr`            | Background or equirectangular       |

YAML key: `BackgroundTexture`. Only the first entity with this component is rendered.

#### Polyline {#polyline-component}

A line through points drawn in the world: a path, a route, a range ring, a measured distance.

| Field         | Type            | Default        | Description                                                                                                |
|---------------|-----------------|----------------|------------------------------------------------------------------------------------------------------------|
| `enabled`     | `bool`          | `true`         | Whether the line is drawn                                                                                  |
| `points`      | `vector<vec3d>` | `[]`           | The points, double precision, at most 65 536                                                               |
| `space`       | `Space`         | `World`        | `World`: world positions, the transform ignored; `Local`: follow the entity                                |
| `closed`      | `bool`          | `false`        | The last point joins the first one                                                                         |
| `color`       | `vec4`          | `{1, 1, 1, 1}` | Colour, sRGB as authored; its alpha blends the line                                                        |
| `width`       | `float`         | `0.1`          | World units, or pixels with `screenWidth`                                                                  |
| `screenWidth` | `bool`          | `false`        | Keep the width on screen whatever the distance                                                             |
| `dashLength`  | `float`         | `0`            | Length of a dash, in the unit of `width`; 0 draws a solid line                                             |
| `gapLength`   | `float`         | `4`            | Length of the gap between two dashes, in the unit of `width`; a closed line holds a whole number of dashes |
| `emissive`    | `float`         | `0`            | Luminance added to the colour, in nits (the bloom makes it glow)                                           |

YAML key: `Polyline`. A `RendererMesh` layer draws it as a ribbon facing the camera, its points made relative to the
camera in double precision, so a line of world points a hundred million kilometres from the world's zero keeps its
shape with the floating origin ([Renderer](renderer.md#renderer-meshes)); a 2D layer draws it one pixel wide and solid. Scripts
rewrite the points with the `polyline` table ([Lua reference](lua-api-data.md)): `polyline.set_points` from a flat
list of coordinates, `polyline.set_point` one at a time; neither allocates once the line has its length. In Owl Nest
the inspector lists the points (select several with Ctrl+click), moves or deletes the selected ones, clears the list
and makes a ring of a radius and a point count.

```yaml
Polyline:
  space: World
  closed: true
  color: [0.35, 0.85, 1, 0.8]
  width: 2
  screenWidth: true
  points:
    - [149600000350, -60, -420]
    - [149600000220, -60, -290]
    - [149600000090, -60, -420]
```

### Camera Component

| Field              | Type                  | Default | Description                                                                |
|--------------------|-----------------------|---------|----------------------------------------------------------------------------|
| `primary`          | `bool`                | `true`  | Active camera for rendering                                                |
| `enabled`          | `bool`                | `true`  | Draws its view; off, no world pass (shadows included), the HUD alone       |
| `fixedAspectRatio` | `bool`                | `false` | Lock aspect ratio                                                          |
| `camera`           | `SceneCamera`         | —       | Orthographic or perspective                                                |
| `toneMapping`      | `ToneMapping`         | `None`  | `None`, `PbrNeutral` or `Aces` (`camera.toneMapping`)                      |
| `postProcess`      | `PostProcessSettings` | all off | EV100, exposure, bloom, vignette, LUT, lens effects (`camera.postProcess`) |

YAML key: `Camera`. See [Renderer > Camera System](renderer.md). A disabled main camera (`enabled: false`, Lua
`entity.set_camera_enabled(id, false)`) draws none of its passes, the lights and shadows included: the frame is
cleared and the HUD drawn over it, for a full-screen map or menu that covers the scene. A disabled `RenderTarget`
camera keeps its last image.

| Field                          | Type    | Default     | Description                                                                                      |
|--------------------------------|---------|-------------|--------------------------------------------------------------------------------------------------|
| `ev100`                        | `float` | `15`        | Exposure value at ISO 100 (15 sunny, 12 overcast, 8 bright interior, 5 dim room, 3 candle light) |
| `autoExposure`                 | `bool`  | `false`     | Exposure follows the average brightness of the frame                                             |
| `autoExposureMin`              | `float` | `-2`        | Lowest EV100 of the automatic exposure                                                           |
| `autoExposureMax`              | `float` | `16`        | Highest EV100 of the automatic exposure                                                          |
| `autoExposureSpeed`            | `float` | `2`         | Adaptation speed, in EV per second                                                               |
| `exposure`                     | `float` | `0`         | Exposure compensation in EV, on top of `ev100` or the automatic exposure                         |
| `bloom`                        | `bool`  | `false`     | Glow of the bright parts                                                                         |
| `bloomThreshold`               | `float` | `1`         | Luminance above which the colour blooms                                                          |
| `bloomKnee`                    | `float` | `0.5`       | Softness of the threshold                                                                        |
| `bloomIntensity`               | `float` | `0.1`       | Strength of the glow                                                                             |
| `bloomScatter`                 | `float` | `0.7`       | Spread of the glow                                                                               |
| `vignette`                     | `bool`  | `false`     | Darkened edges                                                                                   |
| `vignetteIntensity`            | `float` | `0.3`       | Strength of the vignette                                                                         |
| `vignetteSmoothness`           | `float` | `0.4`       | Softness of its edge                                                                             |
| `vignetteColor`                | `vec3`  | `{0, 0, 0}` | Colour the edges fade to (sRGB)                                                                  |
| `lut`                          | path    | empty       | Asset path of a `.cube` colour-grading LUT                                                       |
| `lutContribution`              | `float` | `1`         | Weight of the LUT, 0 to 1                                                                        |
| `chromaticAberration`          | `bool`  | `false`     | Red and blue split towards the edges                                                             |
| `chromaticAberrationIntensity` | `float` | `0.3`       | Strength of the split, 0 to 1                                                                    |
| `filmGrain`                    | `bool`  | `false`     | Grain over the image, new each frame                                                             |
| `filmGrainIntensity`           | `float` | `0.15`      | Strength of the grain, 0 to 1                                                                    |
| `filmGrainSize`                | `float` | `1.5`       | Size of a grain in pixels, 1 to 4                                                                |
| `depthOfField`                 | `bool`  | `false`     | Blur away from the focus distance                                                                |
| `focusDistance`                | `float` | `5`         | Distance that stays sharp                                                                        |
| `focusRange`                   | `float` | `5`         | Distance from the focus to the largest blur                                                      |
| `bokehRadius`                  | `float` | `8`         | Largest blur radius, pixels of a 1080-pixel-high frame                                           |
| `motionBlur`                   | `bool`  | `false`     | Blur along the motion of the camera, in Play                                                     |
| `motionBlurIntensity`          | `float` | `0.5`       | Fraction of the frame the shutter stays open                                                     |
| `lensFlare`                    | `bool`  | `false`     | Flares of the lights with a `flare` strength, hidden ones excepted                               |
| `lensFlareIntensity`           | `float` | `1`         | Strength of every flare                                                                          |
| `lensFlareGhosts`              | `uint`  | `4`         | Ghosts per light, 0 to 8                                                                         |
| `lensFlareSpacing`             | `float` | `0.45`      | Distance between two ghosts, a fraction of the line centre to light                              |
| `lensFlareHalo`                | `float` | `0.6`       | Radius of the halo around the centre, a fraction of the image height                             |
| `lensFlareSize`                | `float` | `0.12`      | Size of the glow at a light, a fraction of the image height                                      |
| `antiAliasing`                 | `bool`  | `false`     | Smooth the edges of the image (FXAA), before the overlays and the HUD                            |
| `antiAliasingThreshold`        | `float` | `0.125`     | Contrast under which a pixel is not an edge, 0.063 to 0.333                                      |
| `antiAliasingSubpixel`         | `float` | `0.75`      | Smoothing of the details thinner than a pixel, 0 to 1                                            |

`postProcess` sits inside the `camera` map next to `toneMapping`; every key is optional. The passes and their order are in
[Renderer > Post-process](renderer.md#renderer-post-process).

#### RenderTarget {#rendertarget}

| Field            | Type       | Default        | Description                                       |
|------------------|------------|----------------|---------------------------------------------------|
| `enabled`        | `bool`     | `true`         | Off keeps the last image                          |
| `update`         | `enum`     | `EveryFrame`   | Every frame, or `OnRequest` for a still picture   |
| `targetName`     | `string`   | `minimap`      | Name the `UiImage` of the HUD refers to           |
| `size`           | `vec2ui`   | `{256, 256}`   | Size of the image, in pixels                      |
| `clearColor`     | `vec4`     | `{0, 0, 0, 1}` | Colour of the image where nothing is drawn        |
| `hiddenLayers`   | `string[]` | `[]`           | Layers of the renderer stack the image leaves out |
| `isolatedLayers` | `string[]` | `[]`           | Layers the image draws alone (isolated view)      |

YAML key: `RenderTarget`. On an entity with a `Camera`: that camera draws the scene into an off-screen image of `size`
pixels instead of the screen, each frame or, with `update: OnRequest`, only on request, and a `UiImage` whose
`renderTarget` is `targetName` shows it
([HUD system > Minimap](design/hud-system.md#minimap)), the right way up on every backend (the top of the camera view at
the top of the widget; the `hud_render_target` render test checks it on OpenGL and Vulkan). With a `FollowTarget` on
the same entity it makes a minimap; a turned widget (`ui.set_rotation`) shows it at an angle.
`hiddenLayers` keeps the markers drawn over the world (a build wheel, the hints of a tutorial) out of the image; the
inspector shows a **Draw** switch per layer of the stack.

`isolatedLayers` makes an isolated view: the image draws only those layers (a navball, a map or a preview living in
its own layer of the stack, its entities tagged by a `RendererTag`), and the main view and the other images leave them
out, so they never show in the world. The post-processing of the image is the one of its `Camera`
(`postProcess`, `toneMapping`), independent of the main camera. The inspector shows an **Isolate** switch per layer and
Lua `entity.set_render_target_isolated(entity, layer, isolated)` sets one.

An `OnRequest` image is a still picture: it is drawn for the next 8 frames after a request and then keeps its last image,
so a thumbnail costs nothing between requests. A request comes from a resize of `size`, from the engine when a preview
turns, or from Lua `entity.refresh_render_target(entity)`; a switched-off image (`enabled: false`) is never drawn.

#### Decal {#decal}

| Field       | Type    | Default        | Description                                                                                              |
|-------------|---------|----------------|----------------------------------------------------------------------------------------------------------|
| `enabled`   | `bool`  | `true`         | Off hides the decal                                                                                      |
| `texture`   | texture | none           | Image projected onto the scene; none draws the tint alone                                                |
| `tint`      | `vec4`  | `{1, 1, 1, 1}` | Colour multiplying the image (sRGB as authored); its alpha scales it                                     |
| `depthFade` | `float` | `0.2`          | Fraction of the box depth the decal fades over towards its front and back faces                          |
| `angleFade` | `float` | `0`            | Fade on the surfaces turned away from the projection axis (0 paints them, 1 fades them at a right angle) |

YAML key: `Decal`. The transform of the entity is the projection box (a unit cube centred on the entity, scaled by
it); the image goes along its -Z axis, upright when seen from +Z, onto what the depth of the 3D scene holds inside the
box: meshes and voxels alike, whatever draws them. A `RendererTag` places the decal on a mesh layer of the stack (the
first one when untagged); it is drawn after that layer's meshes, so particles and the layers after it cover it. Each
decal is one full-frame pass that discards the pixels outside its box: a few dozen are cheap, hundreds are not. In the
editor a click on a decal selects it. Lua: `entity.set_decal_enabled`, `entity.is_decal_enabled`,
`entity.set_decal_tint`.

#### Volume {#volume-component}

| Field            | Type    | Default | Description                                                                                    |
|------------------|---------|---------|------------------------------------------------------------------------------------------------|
| `enabled`        | `bool`  | `true`  | Off hides the volume; Lua `entity.set_volume_enabled`                                          |
| `shape`          | enum    | `Box`   | `Box` (the unit cube) or `Sphere` (diameter one) of the entity, scaled by its transform        |
| `source`         | enum    | `Noise` | `Noise`, `Texture` (a 3D texture as slices side by side) or `Grid` (smoke written at run time) |
| `density`        | `float` | `1`     | Density of the medium                                                                          |
| `extinction`     | `float` | `1`     | Light absorbed and scattered per unit of density and of length                                 |
| `albedo`         | `vec3`  | `0.9`   | Share of the light the medium scatters, per colour channel                                     |
| `anisotropy`     | `float` | `0.2`   | Forward (positive) or backward (negative) scattering of the phase function                     |
| `noiseScale`     | `float` | `4`     | Size of the features of the noise                                                              |
| `coverage`       | `float` | `0.5`   | Share of the shape the noise fills                                                             |
| `edgeFade`       | `float` | `0.2`   | Fraction of the shape the density fades over towards its boundary                              |
| `textureSlices`  | `uint`  | `16`    | Slices of a `Texture` source                                                                   |
| `windDrift`      | `float` | `1`     | Share of the wind the noise and the smoke drift with; 0 holds them still                       |
| `gridResolution` | `uint`  | `32`    | Cells of a `Grid` source along each axis                                                       |
| `dissipation`    | `float` | `60`    | Seconds for the smoke of a `Grid` source to fade by half; 0 keeps it                           |
| `castShadows`    | `bool`  | `false` | The volume darkens the sun on the meshes and the terrain under it                              |

YAML key: `Volume`. A box or a sphere of participating medium (fog, cloud, smoke, dust). A `RendererTag` places it on a
mesh layer of the stack (the first one when untagged); the volume pass ray marches it after the opaque world of that
layer, lit by the sun with its own shadow and by the ambient, depth tested, and blends it before the particles and the
blended meshes ([Volumes](renderer.md#renderer-volumes)). The smoke of a `Grid` source comes from `ParticleEmitter`
`smokeVolume` or from Lua `entity.volume_inject`, `entity.volume_clear` and `entity.get_volume_smoke`. In Owl Nest it is
in **Add Component > Rendering**, with every field in its inspector.

### Gameplay Components

#### Player

| Field           | Type    | Default | Description                |
|-----------------|---------|---------|----------------------------|
| `primary`       | `bool`  | `true`  | Active player              |
| `linearImpulse` | `float` | `0.1`   | Horizontal movement force  |
| `jumpImpulse`   | `float` | `0.2`   | Vertical jump force        |
| `canJump`       | `bool`  | `true`  | Whether jumping is allowed |

YAML key: `Player`. Input is read each frame from the `move` and `jump` actions via `parseInputs()`.

#### FirstPersonController {#firstpersoncontroller-component}

| Field              | Type    | Default  | Description                                                             |
|--------------------|---------|----------|-------------------------------------------------------------------------|
| `enabled`          | `bool`  | `true`   | Off leaves the entity to scripts; Lua `entity.set_first_person_enabled` |
| `walkSpeed`        | `float` | `2.2`    | Walking speed, in world units per second                                |
| `runSpeed`         | `float` | `4`      | Speed while `sprint` is held                                            |
| `lookSpeed`        | `float` | `1.8`    | Speed of the `look` action, in radians per second                       |
| `mouseSensitivity` | `float` | `0.0025` | Radians per pixel of mouse movement while the cursor is captured        |
| `captureCursor`    | `bool`  | `true`   | Clicking the view captures the cursor for mouse look                    |
| `eyeHeight`        | `float` | `1.6`    | Height of the eye above the feet                                        |
| `height`           | `float` | `1.75`   | Height of the body box                                                  |
| `radius`           | `float` | `0.25`   | Half width of the body box                                              |
| `stepHeight`       | `float` | `0.35`   | Highest step climbed without jumping                                    |
| `gravity`          | `float` | `9.81`   | Downward acceleration                                                   |
| `jumpSpeed`        | `float` | `3.5`    | Upward speed of a jump; 0 for none                                      |
| `reach`            | `float` | `2.2`    | Farthest an interaction trigger is used from, along the view            |

YAML key: `FirstPersonController`, system `owl.first_person` (`PrePhysics`). Walks the entity (the eye, usually under a `Camera`) on foot in 3D: the actions
`move`, `look`, `sprint` and `jump` drive it. The body box collides with the world boxes of the `MeshRenderer`
entities (`data::geometry::moveBoxAmong`: per-axis resolution, wall sliding, steps up to `stepHeight`); the body holds
still until every mesh of the scene is loaded. Without a `Player`, the `Trigger` components test the body box of
the first walker (`FirstPersonController` or `VoxelPlayer`) against their own box in 3D. An `Interaction` trigger
answers a first-person walker only when aimed at: the view ray hits the box of its meshes (its subtree, else its
transform) within `reach`, before any other mesh; while aimed at, the silhouette of its meshes is outlined
(`Scene::setOutline`, its box for a trigger without mesh), and `interact` uses it. The
aiming crosshair of the voxel player shows, and the view is read from the `Transform` each frame, so a script or Owl
Nest can turn the walker.


#### ShipController {#shipcontroller-component}

| Field              | Type    | Default | Description                                                                |
|--------------------|---------|---------|----------------------------------------------------------------------------|
| `enabled`          | `bool`  | `true`  | Off leaves the entity to scripts; Lua `entity.set_ship_enabled`            |
| `thrust`           | `float` | `12`    | Acceleration of the main engine along the nose, in units per second²       |
| `strafeThrust`     | `float` | `6`     | Acceleration of the side thrusters (`ship_strafe`)                         |
| `maxSpeed`         | `float` | `150`   | Top speed, in units per second; 0 for none                                 |
| `turnRate`         | `float` | `1.2`   | Pitch and yaw rate of the `look` action at full deflection, in rad/s       |
| `rollRate`         | `float` | `1.6`   | Roll rate of `ship_roll` at full deflection, in rad/s                      |
| `mouseSensitivity` | `float` | `0.002` | Radians of pitch and yaw per pixel while the cursor is captured            |
| `angularResponse`  | `float` | `6`     | How fast the rotation rate follows the controls, per second; 0 at once     |
| `assistDamping`    | `float` | `1.2`   | Strength of the flight assist dampers on the velocity no thruster pushes   |
| `flightAssist`     | `bool`  | `true`  | Whether the flight assist stabilises the ship; `ship_assist` toggles it    |
| `captureCursor`    | `bool`  | `true`  | Clicking the view captures the cursor (mouse steering or the game's aim)   |
| `mouseSteer`       | `bool`  | `true`  | The captured mouse pitches and yaws; off leaves the mouse to the game      |
| `invertPitch`      | `bool`  | `false` | Stick or mouse forward raises the nose (inverted pitch)                    |
| `levelRate`        | `float` | `0`     | With the assist, how fast the wings roll back level once the roll is freed |
| `maxPitch`         | `float` | `0`     | Arcade flight above 0: yaw about the world up, nose within this angle (rad) |
| `throttleRate`     | `float` | `0`     | Persistent throttle above 0: `ship_thrust` moves it at this rate per second |
| `minThrottle`      | `float` | `-1`    | Lowest persistent throttle: -1 full reverse, 0 none                         |

YAML key: `ShipController`, system `owl.ships` (`PrePhysics`). Flies the entity (its camera is the cockpit) with
inertia: `ship_thrust` pushes along the nose, `ship_strafe` slides sideways and up or down, `ship_roll` rolls, `look`
and the captured mouse pitch and yaw about the body axes, and `ship_assist` toggles the flight assist. With
`mouseSteer` off only `look` (keys, sticks) turns the ship and the captured mouse is left to the game, an aim on the
screen for instance (`scene.get_view_ray` gives the ray through a pixel). An `angularResponse` of 0 removes the
rotational inertia: the rate is the command, with or without the assist, and the turn stops when the controls are
released. The velocity is
kept from frame to frame; with the assist on, dampers remove the motion along every body axis no thruster pushes and the
rotation once the controls are released, so the ship flies where it points, and a `levelRate` rolls the wings back level
with the world up axis; with the assist off it drifts and spins on. A `maxPitch` above 0 flies like a first-person view: the yaw turns about the world up axis and the nose stays within that angle of the horizon, so turning never rolls the ship. A mouse step of more than 200 pixels in one frame (a
capture, a warp of the cursor) does not turn the ship. A `throttleRate` above 0 makes the throttle persistent:
`ship_thrust` (W / S, the triggers) moves it up or down at that rate, between `minThrottle` and 1, and the ship keeps it
once the controls are released; the main engine (at most `thrust`, and the assist dampers when on) then holds the speed
along the nose at the throttle times `maxSpeed` (with a `maxSpeed` of 0 the throttle pushes like a held key). A script
adds its own turn each frame with `entity.set_ship_turn(id, x, y)`, shares of the turn rate in screen directions (x
right, y down, never inverted) added to `look`: steering toward a cursor while a button is held, for instance. The rotation of the `Transform` is the attitude: a script or the
editor turning the entity turns the ship. A root entity with a [`WorldPosition`](#world-positions) moves in double
precision: its float translation is placed again from the double position each frame, never accumulated, so the floating
origin follows it without drift. Lua: `entity.get_ship_velocity`, `entity.set_ship_velocity` (a rebound, a knock),
`entity.get_ship_speed`, `entity.get_ship_throttle`, `entity.set_ship_throttle` (cut the throttle),
`entity.set_ship_turn`, `entity.set_ship_assist`, `entity.is_ship_assist_on` ([Lua API](lua-api.md)).

#### PhysicBody

`type` (`Static`, `Dynamic`, `Kinematic`), `fixedRotation`, `colliderSize`, `sensor`, `layer`, `mask`, `density`, `restitution`, `friction`.
YAML key: `PhysicBody`; fields, defaults and lifecycle in [Physics](physics.md#physicbody-component).

#### PhysicJoint

Links the entity's body to another body or to the world: `Fixed`, `Distance`, `Hinge`, `Slider` or `SixDof` (each
translation and rotation free, limited or locked, with a rest spring), with limits and a motor. YAML key:
`PhysicJoint`; see [Physics](physics.md#joints).

#### WheeledVehicle

Wheels and landing gear on the dynamic 3D body of the entity: a list of wheels (attachment point, radius, width,
suspension, `steerable`, `driven`, `braked`), `up`, `forward`, `engineTorque`, `brakeTorque` and `maxSteerAngle`.
YAML key: `WheeledVehicle`; see [Physics](physics.md#vehicles).

#### Frame

A reference frame with a double-precision origin: a star system. The `WorldPosition` of an entity names the frame it is
measured from. YAML key: `Frame`; see [Reference frames](scene.md#frames).

#### PhysicsRegion

Puts the body of the entity in an authored physics region (`region` 1 to 1023, 0 for the choice by distance): one
Jolt world and one origin per group of bodies far apart. YAML key: `PhysicsRegion`; see
[Physics](physics.md#regions).

#### Subspace

Puts the entity in a subspace, a part of the world with a simulation clock of its own (`id`, 0 for the base one; its
rate is set in *Scene Settings*), and names the player it travels with when that player moves to another subspace of a
network session (`player`, none by default). Its children without the component are in its subspace too. YAML key:
`Subspace`; see [Time-rate subspaces](networking.md#networking-subspaces).

#### Fluid

A volume of liquid: `shape` (`Box` of `size`, or `Sphere` of `radius`, 0 for the radius of the `GravitySource` of the
entity: the ocean of a planet), `density` and `enabled`. A `PhysicBody` with a `buoyancy` floats in it. YAML key:
`Fluid`; see [Physics](physics.md#fluids).

#### CharacterController

A character on the colliders of the world (Jolt `CharacterVirtual`): `radius`, `height`, `maxSlope` (degrees),
`stepHeight`, `walkSpeed`, `jumpSpeed`, `mass` and `gravityScale`; its up is opposite to the gravity at its position.
YAML key: `CharacterController`; see [Physics](physics.md#character-controller).

#### Trigger

| Field              | Type          | Default   | Description                                                                     |
|--------------------|---------------|-----------|---------------------------------------------------------------------------------|
| `type`             | `TriggerType` | `Victory` | `Victory`, `Death`, `Target`, `Teleport`, `Timer`, `Interaction`, `LuaCallback` |
| `levelName`        | `string`      | `""`      | Target scene (Teleport type)                                                    |
| `targetName`       | `string`      | `""`      | Target entity name (Teleport type)                                              |
| `timerDuration`    | `float`       | `1.0`     | Duration in seconds (Timer type)                                                |
| `timerRepeating`   | `bool`        | `false`   | Whether the timer repeats (Timer type)                                          |
| `interactionRange` | `float`       | `1.5`     | Range multiplier (Interaction type)                                             |
| `callbackName`     | `string`      | `""`      | Custom Lua callback name (empty = type default)                                 |

YAML key: `Trigger`. Overlap-based triggers detect player collision and fire Lua callbacks.
All overlap triggers also dispatch `on_trigger_enter` / `on_trigger_exit` edge events.
In a 3D scene, where no `Player` exists, the tested body is the box of the first `FirstPersonController` or `VoxelPlayer`.
See [Lua Scripting > Trigger System](scripting.md) for callback details and examples.

#### EntityLink

| Field              | Type     | Default | Description                                                      |
|--------------------|----------|---------|------------------------------------------------------------------|
| `linkedEntityId`   | `UUID`   | `0`     | UUID of the entity to follow (written only once bound)           |
| `linkedEntityName` | `string` | `""`    | Its name: display, and the binding of a link that has no UUID    |

YAML key: `EntityLink`. The linked entity's world position is copied to this entity
each frame, converting to local space when parented. The link binds by UUID, so renaming the target keeps it, and a
deleted target leaves it unbound: it never moves to another entity of the same name. Only a link without UUID (an old
file, a link a script names) binds to the first entity with that name and takes its UUID; loading a format 1 scene and
saving any scene bind those links. The inspector picks the target entity, by UUID. `duplicateSubtree()` and prefab instantiation point the links between members of the copy at the
copies; links to entities outside it are kept. A link whose target does not exist is ignored, with one warning,
until the target appears.

#### Persistent {#persistent-component}

| Field     | Type   | Default | Description                                    |
|-----------|--------|---------|------------------------------------------------|
| `enabled` | `bool` | `true`  | Whether the entity is carried to the next level |

YAML key: `Persistent`. When the game goes to another level (a teleport trigger, `scene.load_scene`), each enabled
persistent entity without a persistent ancestor is copied into the new level with its children, their UUIDs and their
components (`LevelTransition::carryPersistentEntities`): a carried player, a companion, an inventory. It becomes a
root of the new level at its world placement (the shift between the world origins of both levels included); an entity
of the new level with the same UUID is replaced by it, so a level that authors the entity does not get it twice.
Saves keep it like any entity of the level. Its runtime state starts again: velocities, script locals (its scripts get
`on_create` in the new level). Scripts mark an entity with `entity.set_persistent` ([Lua reference](lua-api-entities.md)).

#### NativeScript

Enables C++ scripting via `ScriptableEntity`. Use `bind<T>()` to associate a script
class that implements `onCreate()`, `onUpdate(timestep)`, and `onDestroy()`.

YAML key: `NativeScript` (not typically serialized in scenes).

### Behaviour Components

Authored behaviours that replace the scripts every game would copy. Each has an inspector, a Lua switch
(`entity.set_<x>_enabled`, `entity.is_<x>_enabled`) and a system that reads the scene time (`Scene::getRuntimeSeconds()`),
so the result depends on the fields and the time only.

#### LightFlicker

YAML key: `LightFlicker`, system `owl.light_flicker` (`PostPhysics`). It changes the intensity of the `Light` or
`Light2D` of the same entity around the values authored in the scene, which stay untouched (Play runs on a copy). The
colour shift tints the sprite of the entity when it has one, the colour of the light otherwise.

| Field            | Type    | Default     | Description                                                                             |
|------------------|---------|-------------|-----------------------------------------------------------------------------------------|
| `style`          | enum    | `Fire`      | `Fire` (layered noise), `Candle` (wavering from the seed), `Pulse` (two sines, a torch) |
| `enabled`        | `bool`  | `true`      | Off leaves the light as authored (Lua `entity.set_flicker_enabled`)                     |
| `amplitude`      | `float` | `0.28`      | Largest relative swing of the intensity (0.28: 72 % to 128 %)                           |
| `speed`          | `float` | `1`         | Time scale                                                                              |
| `seed`           | `float` | `0`         | Offset in the noise: lights with different seeds never flicker together                 |
| `colorShift`     | `vec3`  | `[0, 0, 0]` | Added to the colour at the brightest moment, taken off at the dimmest                   |
| `positionJitter` | `vec3`  | `[0, 0, 0]` | Largest displacement along each axis, in world units                                    |
| `dipRate`        | `float` | `0`         | Dips per second (a draught bends the flame); 0 for none                                 |
| `dipDepth`       | `float` | `0.5`       | Share of the intensity a full dip takes off                                             |
| `follow`         | UUID    | none        | Entity whose flicker this one follows (the flame cards of a fire)                       |
| `scaleResponse`  | `vec3`  | `[0, 0, 0]` | Relative scale change per unit of relative intensity change of the followed entity      |

```yaml
LightFlicker:
  style: Candle
  amplitude: 0.35
  seed: 48
  positionJitter: [0.004, 0, 0.004]
  dipRate: 0.55
```

#### ParticleEmitter and Trail

YAML keys: `ParticleEmitter`, `Trail`, system `owl.particles` (`Late`), drawn by a `RendererParticles` layer. Every field,
the presets, the trails, the emissive luminance, the Owl Nest preview and the Lua functions are on
[Particles and effects](particles.md).

```yaml
ParticleEmitter:
  maxParticles: 400
  rate: 120
  shape: Cone
  gravity: [0, 1, 0]
  colorOverLife: [[0, 1, 0.9, 0.5, 1], [1, 0.5, 0.1, 0.05, 0]]
  emissive: 80000
  blend: Additive
Trail:
  lifetime: 0.6
  width: 0.4
  color: [1, 0.6, 0.2, 1]
```

Besides, an `Alpha` emitter can be `lit` by the sun and the ambient and can `castShadows` into the sun cascades, a
`World` emitter drifts with the `Atmosphere` wind through `windResponse`, and `smokeVolume`, `smokeAmount` and
`smokeRadius` puff smoke into a `Grid` [Volume](#volume-component).

#### Planet, PlanetRiver and StreamingSource {#planet-component}

YAML keys: `Planet`, `PlanetRiver`, `StreamingSource`. A `Planet` is a cube-sphere terrain with an atmosphere, drawn by a
`RendererPlanet` layer; its centre is the world position of the entity. A `PlanetRiver` on a child of a planet with a
`Spline` carves a river bed or a canyon along it (`width`, `depth`, `falloff`, `fill`, `liquid`;
[Rivers](planets.md#planets-rivers)). A `StreamingSource` (`enabled`, `radiusScale`)
is a point the cells of the [world partition](world_partition.md) are streamed around, in Play. Every field is on
[Planets](planets.md) and [World partition](world_partition.md).

```yaml
Planet:
  graph: pcg/planet_heights.owlpcg
  seed: 42
  radius: 30000
  heightScale: 1800
  atmosphere: true
StreamingSource:
  enabled: true
  radiusScale: 1
```

#### DebrisField {#debris-field-component}

YAML key: `DebrisField`. Copies of a mesh laid in a volume around the eye: the blocks of a planet ring, the rocks of
an asteroid field, drawn by the first mesh layer (instanced, culled, shadowed like the surface objects of a planet). The
volume stands in the frame of the entity (its world position in double and its rotation): a `Ring` lies between
`innerRadius` and `outerRadius` from its Y axis, `thickness` across its XZ plane; a `Box` of `size` and a `Sphere` of
`outerRadius` (hollow inside `innerRadius`) are centred on it. The volume is cut into cells of `cellSize` metres, each
filled from the `seed` and its key alone (`component::fillDebrisCell`), so the objects stand at the same places on every
run; only the cells within `distance` of the eye are filled and drawn (`selectDebrisCells`), kept 120 frames after
their last draw. Each object has a random rotation and a scale drawn from a power law between `minScale` and
`maxScale` (`sizeExponent`: 0 even, higher for more small objects). The `density` (objects per cubic metre) of a ring is
multiplied across its width by `profile` (evenly spaced points, linear between them). With `orbit`, each row of cells of
a ring circles the axis at the Kepler speed of its radius (`getDebrisTurn`, the angle of `sqrt(μ / r³)` times the rails
clock, taken at the drawn instant between two ticks as the `Orbit` and `Spin` poses are), its objects turned with it;
`gravitationalParameter` sets μ, 0 takes the one of a `GravitySource` of the entity or of its parent. With `ownClock`
the rows turn on `time` (seconds, in double) instead of the rails clock: a script writes it on each tick
(`entity.set_field(id, "DebrisField", "time", t)`, a clock that runs ahead of the scene's), and the rows are drawn
between the values of the last two ticks (`component::DebrisClock`), so they move as smoothly as a `Spin`.

A ring with `wakeLength` (metres between two wakes, across them) clumps its objects in stripes leaning `wakeTilt`
degrees from the orbit, `wakeContrast` the share of the density they gather (0 even, 1 empty between them): the mean
density stays the same, and the shear of the rows bends the stripes as they turn. A ring with `liftEntity` (a moon) is
lifted out of its plane where the moon stands, by `liftHeight` metres at its place, falling to about a third at
`liftWidth` metres across the ring from the radius of the moon and `liftLength` metres along the orbit (`getDebrisLift`,
applied as the objects are drawn, so the lifted edges of its gap follow it).

In Owl Nest the component is in the World category of **Add Component**, every field in its inspector. The Engine Demo
far orbit has a field of rocks by the station and, round Cinder, a ring of rubble with wakes and a gap its shepherd moon
lifts.

```yaml
DebrisField:
  mesh: meshes/rock.glb
  shape: Ring
  innerRadius: 7.4e7
  outerRadius: 1.4e8
  thickness: 30
  profile: [0.2, 1, 0.4, 1]
  density: 1e-6
  cellSize: 200
  distance: 1500
  orbit: true
  wakeLength: 40
  wakeTilt: 22
  wakeContrast: 0.7
  liftEntity: 4100000000000000320
  liftHeight: 120
  liftWidth: 900
  liftLength: 6000
```

#### Oscillator

YAML key: `Oscillator`, system `owl.oscillators` (`PrePhysics`, `update` and `tick`). Moves the entity from its rest
position (the `Transform` of the scene) to the rest position plus `offset` and back. An entity with a `PhysicBody` is
moved through the physics step, its velocity set every tick towards the position of that tick, so a `Kinematic` body
carries the bodies standing on it; any other entity has its `Transform` written each frame.

| Field     | Type    | Default     | Description                                                          |
|-----------|---------|-------------|----------------------------------------------------------------------|
| `enabled` | `bool`  | `true`      | Lua `entity.set_oscillator_enabled`                                  |
| `offset`  | `vec3`  | `[4, 0, 0]` | Farthest displacement from the rest position (drawn in the viewport) |
| `period`  | `float` | `4`         | Seconds of a round trip                                              |
| `phase`   | `float` | `0`         | Share of the cycle done when Play starts                             |
| `easing`  | enum    | `Linear`    | `Linear` (constant speed) or `Smooth` (sinusoidal)                   |

A platform that went `speed` units per second over `distance` units has `offset` = `distance` and `period` =
`2 * distance / speed`.

#### Patrol

YAML key: `Patrol`, system `owl.patrols` (`PrePhysics`). Walks the `Transform` from waypoint to waypoint, waits at each,
and turns round at the last (`PingPong`) or goes back to the first (`Loop`); the entity starts at the first waypoint.
Without waypoints a `wanderRadius` above 0 picks a random point around the rest position each time it arrives, from
`seed` only. It does not avoid obstacles: a route round them is a navigation request (`path.*`).

| Field           | Type        | Default    | Description                                                     |
|-----------------|-------------|------------|-----------------------------------------------------------------|
| `enabled`       | `bool`      | `true`     | Lua `entity.set_patrol_enabled`                                 |
| `waypoints`     | `vec3` list | empty      | Positions in the space of the `Transform`; z stays the entity's |
| `mode`          | enum        | `PingPong` | `Loop` or `PingPong`                                            |
| `speed`         | `float`     | `1.2`      | World units per second                                          |
| `waitTime`      | `float`     | `1.5`      | Seconds at each waypoint                                        |
| `wanderRadius`  | `float`     | `0`        | Random wander radius when there are no waypoints                |
| `seed`          | `float`     | `0`        | Seed of the wander                                              |
| `faceDirection` | `bool`      | `false`    | Mirror the sprite (scale x) towards the direction               |
| `hopHeight`     | `float`     | `0`        | Hop while walking, in world units                               |
| `hopRate`       | `float`     | `9`        | Rate of the hop, in radians per second                          |

#### Spline {#spline-component}

YAML key: `Spline`. A path through control points, in the space of the entity: a road, a river, a rail, the track of a
camera. Every interpolation is drawn as one cubic Bezier segment per pair of points (`Linear`: straight; `CatmullRom`:
through every point, tangents from the neighbours; `Bezier`: shaped by the two handles of each point); a closed spline
joins its last point to the first. An arc-length table (`resolution` samples per segment) is rebuilt on each edit, so
sampling by distance is a binary search (`spline.sample`, a `SplineFollower`): about 70 ns per sample on a 64-point
loop (`test/bench/cases/SplineBench.cpp`). A lane is a path beside the curve, `offset` to the right of it (looking
along the curve with `up` above) and `height` along `up`.

| Field           | Type                           | Default      | Description                                                            |
|-----------------|--------------------------------|--------------|------------------------------------------------------------------------|
| `interpolation` | enum                           | `CatmullRom` | `Linear`, `CatmullRom` or `Bezier`                                     |
| `closed`        | `bool`                         | `false`      | Join the last point to the first                                       |
| `resolution`    | `uint`                         | `16`         | Arc-length samples per segment, 1 to 256                               |
| `up`            | `vec3`                         | `(0, 1, 0)`  | Up of the path: `(0, 0, 1)` for a 2D path in the XY plane              |
| `points`        | `vec3` list, or maps in Bezier | empty        | `{position, tangentIn, tangentOut}` in Bezier, handles as offsets      |
| `lanes`         | list                           | empty        | `{name, offset, height}`, named by followers and `spline.sample`       |

In Owl Nest the curve, its lanes and its points are drawn on the selected entity; see
[Splines in the viewport](editor_viewport.md#viewport-splines).

#### SplineFollower

YAML key: `SplineFollower`, system `owl.spline_followers` (`PrePhysics`). Moves the entity along the `Spline` of the
entity `spline` at `speed` units of the spline per second, in the lane `lane` plus `offset`; the entity is placed in
world space (a parent is taken into account). At the end of an open spline it stops (`Once`), starts again (`Loop`) or
turns round (`PingPong`); on a closed spline it loops, and `Once` stops after one lap. With `orient` the entity faces
the curve: its -Z axis in 3D (a camera on a rail looks ahead), its +X axis on a 2D path (`up` along Z). Each of its
`stops` holds it on a control point of the spline for some seconds each time it reaches that point (a bus stop, a table
to serve); a stop under the entity when Play starts waits for the next pass.

| Field           | Type     | Default | Description                                                   |
|-----------------|----------|---------|---------------------------------------------------------------|
| `enabled`       | `bool`   | `true`  | Lua `entity.set_spline_follower_enabled`                      |
| `spline`        | UUID     | `0`     | Entity holding the `Spline`                                   |
| `lane`          | `string` | empty   | Lane followed, empty for the curve                            |
| `offset`        | `float`  | `0`     | Extra lateral offset                                          |
| `speed`         | `float`  | `2`     | Units of the spline per second, negative backwards            |
| `startDistance` | `float`  | `0`     | Distance along the curve at the start of Play                 |
| `mode`          | enum     | `Loop`  | `Once`, `Loop` or `PingPong`                                  |
| `orient`        | `bool`   | `true`  | Face the direction of the curve                               |
| `stops`         | list     | empty   | `{point, seconds}`: control point index from 0, time waited   |

Lua reads and drives both: `spline.sample`, `spline.get_tangent`, `spline.get_nearest`, `spline.set_speed`,
`spline.set_lane`, `spline.set_distance`, `spline.is_waiting` ([reference](lua-api-data.md)).

#### WalkArea, WalkAgent and WalkBehind {#walk-area-components}

YAML keys: `WalkArea`, `WalkAgent`, `WalkBehind`, system `owl.walk_agents` (`PrePhysics`). A `WalkArea` is a 2D floor
of polygons with holes on the plane (x, y) of its entity; a `WalkAgent` walks on it along the shortest path, scaled and
sorted by its height on the plane; a `WalkBehind` mask is a part of the backdrop drawn over the agents behind its
baseline. Guide: [Walkable areas](pathfinding.md#pathfinding-walk-areas).

| `WalkArea` field | Type   | Default | Description                                                                   |
|------------------|--------|---------|-------------------------------------------------------------------------------|
| `polygons`       | list   | empty   | `{outline: [[x, y], ...], holes: [[[x, y], ...], ...]}`, entity space          |
| `depthScale`     | `bool` | `false` | Scale the agents by their height on the plane                                 |
| `nearY`          | float  | `0`     | Height of `nearScale`                                                         |
| `nearScale`      | float  | `1`     | Scale at `nearY`                                                              |
| `farY`           | float  | `10`    | Height of `farScale`                                                          |
| `farScale`       | float  | `0.5`   | Scale at `farY` (linear between and beyond, never below 0.01)                 |
| `depthSort`      | `bool` | `false` | Set the Z of the agents and masks: lower on the plane is nearer               |
| `depthPerUnit`   | float  | `0.1`   | Z gained per unit walked down the plane, 0 at `nearY`                         |

| `WalkAgent` field | Type     | Default | Description                                                                   |
|-------------------|----------|---------|-------------------------------------------------------------------------------|
| `area`            | UUID     | `0`     | Entity holding the `WalkArea`                                                 |
| `speed`           | float    | `2`     | World units per second at a scale of 1                                        |
| `scaleSpeed`      | `bool`   | `true`  | Slower far away, with the scale by depth                                      |
| `facing`          | enum     | `None`  | `None`, `MirrorX` (a sprite), `TurnY` (a mesh facing +Z when walking down)    |
| `speedParameter`  | `string` | `speed` | Float parameter of the `Animator` (own or first child's) set to the speed     |

| `WalkBehind` field | Type  | Default | Description                                                                  |
|--------------------|-------|---------|------------------------------------------------------------------------------|
| `area`             | UUID  | `0`     | Entity holding the `WalkArea` (its `depthSort` on)                           |
| `baseline`         | float | `0`     | Height of the line on the plane: agents above it are behind the mask         |

#### NavMeshVolume, NavAgent, NavObstacle and NavLink {#nav-components}

YAML keys: `NavMeshVolume`, `NavAgent`, `NavObstacle`, `NavLink`, system `owl.nav_agents` (`PrePhysics`, fixed tick). A
`NavMeshVolume` is a box of a 3D scene whose static floors are baked into a navigation mesh saved with the scene; a
`NavAgent` walks it around the walls, the other agents and the obstacles; a `NavObstacle` is a cylinder the agents steer
around; a `NavLink` joins two floors in a straight crossing. Guide: [Navigation meshes](pathfinding.md#pathfinding-navmesh).

| `NavMeshVolume` field | Type | Default              | Description                                                                                                     |
|-----------------------|------|----------------------|-----------------------------------------------------------------------------------------------------------------|
| `size`                | vec3 | `[20, 6, 20]`        | Full size of the box, centred on the entity, on the world axes                                                  |
| `settings`            | map  | see the guide        | `cellSize`, `cellHeight`, `agentHeight`, `agentRadius`, `maxClimb`, `maxSlope`, `minRegionArea`, `maxEdgeError` |
| `sources`             | enum | `CollidersAndMeshes` | `CollidersAndMeshes`, `Colliders` or `Meshes`                                                                   |
| `vertices`            | list | empty                | Baked corners, in world space                                                                                   |
| `indices`             | list | empty                | Baked triangles, three indices in `vertices` each                                                               |

| `NavAgent` field   | Type     | Default | Description                                                               |
|--------------------|----------|---------|---------------------------------------------------------------------------|
| `volume`           | UUID     | `0`     | Entity holding the `NavMeshVolume` (`0`: the first volume holding it)     |
| `speed`            | float    | `3.5`   | Highest speed, in world units per second                                  |
| `acceleration`     | float    | `10`    | Largest change of velocity per second                                     |
| `radius`           | float    | `0.4`   | Radius of the actor, for the avoidance                                    |
| `stoppingDistance` | float    | `0.1`   | Distance from the goal at which the agent stops                           |
| `avoidance`        | `bool`   | `true`  | Steer clear of the other agents and of the obstacles                      |
| `turn`             | `bool`   | `true`  | Turn the entity around Y the way it walks (front is +Z)                   |
| `speedParameter`   | `string` | `speed` | Float parameter of the `Animator` (own or first child's) set to the speed |

| `NavObstacle` field | Type  | Default | Description                     |
|---------------------|-------|---------|---------------------------------|
| `radius`            | float | `0.5`   | Radius of the vertical cylinder |
| `height`            | float | `1`     | Height of the cylinder          |

| `NavLink` field | Type   | Default     | Description                                             |
|-----------------|--------|-------------|---------------------------------------------------------|
| `end`           | vec3   | `[0, 0, 2]` | End point, relative to the entity origin, in world axes |
| `bidirectional` | `bool` | `true`      | Crossed both ways                                       |
| `costScale`     | float  | `1`         | Cost per unit of length, at least 1 (walking costs 1)   |

#### SteeringAgent and BehaviourTreeAgent {#ai-components}

YAML keys: `SteeringAgent` (system `owl.steering`, `PrePhysics`, fixed tick) and `BehaviourTreeAgent` (system
`owl.behaviour_trees`, `Scripts` phase after `owl.scripts`, fixed tick). A `SteeringAgent` moves its entity by weighted
steering behaviours (seek, flee, arrive, pursue, evade, wander, flocking, avoidance, formation) on the plane, the ground
or in open 3D space; a `BehaviourTreeAgent` runs a `.owlbt` behaviour tree that sets those behaviours, walks with the
`NavAgent` and calls Lua. Guide: [AI: steering and behaviour trees](ai.md).

| `SteeringAgent` field | Type   | Default      | Description                                                                       |
|-----------------------|--------|--------------|-----------------------------------------------------------------------------------|
| `enabled`             | `bool` | `true`       | Off leaves the entity where it is; Lua `entity.set_steering_enabled`              |
| `plane`               | enum   | `Ground`     | `Plane2D` (x, y), `Ground` (x, z) or `Space` (three axes)                         |
| `maxSpeed`            | float  | `4`          | Highest speed, in world units per second                                          |
| `maxAcceleration`     | float  | `12`         | Largest change of velocity per second                                             |
| `radius`              | float  | `0.5`        | Radius of the agent, kept clear of the others                                     |
| `turn`                | `bool` | `true`       | Turn the entity the way it moves (front: +x in 2D, +z on the ground and in space) |
| `target`              | UUID   | `0`          | Entity sought, fled, pursued or evaded (`0`: `targetPoint`)                       |
| `targetPoint`         | vec3   | `[0, 0, 0]`  | World point used when no `target` is set                                          |
| `weights`             | map    | see below    | Weight of each behaviour, `0` leaves it out                                       |
| `slowRadius`          | float  | `2`          | Distance from the target at which `arrive` starts to slow down                    |
| `panicDistance`       | float  | `8`          | Distance under which `flee` and `evade` run (`0`: always)                         |
| `prediction`          | float  | `1`          | Longest look ahead of `pursue` and `evade`, in seconds                            |
| `wander`              | map    | see below    | `radius` (`1`), `distance` (`2`), `jitter` (`2`, radians per second)              |
| `flock`               | string | empty        | Flock name: agents of the same flock flock together                               |
| `neighbourRadius`     | float  | `4`          | Distance under which the members of the flock are neighbours                      |
| `separationDistance`  | float  | `1`          | Gap between two members under which `separation` pushes them apart                |
| `lookAhead`           | float  | `1.5`        | Time ahead `avoidance` looks for a collision, in seconds                          |
| `leader`              | UUID   | `0`          | Entity leading the formation (`0`: none)                                          |
| `slot`                | vec3   | `[0, 0, -2]` | Slot in the frame of the leader (front: +z, +x in 2D)                             |

`weights` holds `seek`, `flee`, `arrive`, `pursue`, `evade`, `wander`, `separation`, `alignment`, `cohesion` and
`formation` (all `0`) and `avoidance` (`1`).

| `BehaviourTreeAgent` field | Type   | Default | Description                                                                   |
|----------------------------|--------|---------|-------------------------------------------------------------------------------|
| `enabled`                  | `bool` | `true`  | Off stops the tree and its walk; Lua `entity.set_behaviour_tree_enabled`      |
| `tree`                     | asset  | empty   | The `.owlbt` file                                                             |
| `overrides`                | list   | empty   | Start values of blackboard keys in place of the tree's: `{name, type, value}` |

```yaml
SteeringAgent:
  plane: Ground
  maxSpeed: 2.6
  radius: 0.15
  weights: {separation: 1, avoidance: 1}
BehaviourTreeAgent:
  tree: scripts/tavern/cellar_rat.owlbt
  overrides:
    - {name: home, type: Vector, value: "-1.5, 0, -1.2"}
```

#### SequencePlayer {#sequence-player-component}

YAML key: `SequencePlayer`, system `owl.sequences` (`PostPhysics`, after `follow_target`). Plays a `.owlseq` sequence:
the camera tracks drive the entity `camera` (0 = the entity itself) and the event keys call Lua functions. The keys are
in the space of the player entity (of its parent when it drives its own camera): moving the entity moves the cutscene.
While it plays, the driven camera is made primary; the cameras it replaced are primary again when it stops or ends,
then `onFinished` is called. An event key calls the function of that name in the script of the player entity, else in
the scene script.

| Field         | Type     | Default | Description                                                     |
|---------------|----------|---------|-----------------------------------------------------------------|
| `sequence`    | asset    | empty   | The `.owlseq` file                                              |
| `camera`      | UUID     | `0`     | Entity driven, 0 for this entity                                |
| `playOnStart` | `bool`   | `true`  | Play at the start of Play                                       |
| `loop`        | `bool`   | `false` | Start again at the end                                          |
| `speed`       | `float`  | `1`     | Playback speed, at least 0 (0 pauses)                           |
| `onFinished`  | `string` | empty   | Lua function called when the sequence ends or is stopped        |

Lua drives it with `sequence.play`, `stop`, `seek`, `is_playing`, `get_time`, `get_duration` and `set_speed`
([reference](lua-api-sequence.md)); see [Cutscene sequences](sequences.md).

#### Drift

YAML key: `Drift`, system `owl.drift` (`PostPhysics`). Places the entity at `cameraFollow` times the position of the
primary camera, plus its rest position, plus a drift that grows by `velocity` each second and jumps from `+range` to
`-range` on an axis whose `range` is above 0.

| Field          | Type    | Default       | Description                                                   |
|----------------|---------|---------------|---------------------------------------------------------------|
| `enabled`      | `bool`  | `true`        | Lua `entity.set_drift_enabled`                                |
| `velocity`     | `vec3`  | `[0.3, 0, 0]` | World units per second                                        |
| `range`        | `vec3`  | `[20, 0, 0]`  | Half extent of the drift per axis; 0 for no wrap              |
| `cameraFollow` | `float` | `0`           | Share of the camera movement followed: 0 pins it to the world |

#### FollowTarget

YAML key: `FollowTarget`, system `owl.follow_target`. Places the entity at the position of the `target` entity plus
`offset` (world axes), and turns it with the heading of the target when `followYaw` is on, from the yaw it had at the start.

| Field       | Type   | Default      | Description                            |
|-------------|--------|--------------|----------------------------------------|
| `enabled`   | `bool` | `true`       | Off leaves the entity where it is      |
| `target`    | UUID   | `0`          | Entity followed (0: none)              |
| `offset`    | `vec3` | `[0, 20, 0]` | Offset from the target, in world units |
| `followYaw` | `bool` | `true`       | Turn with the heading of the target    |

Lua switches it with `entity.set_follow_target_enabled(id, enabled)` and `entity.is_follow_target_enabled(id)`.

#### GravitySource {#gravity-source-component}

YAML key: `GravitySource`. A gravity field centred on the entity that pulls the dynamic bodies of the scene, summed with
the world gravity and scaled by each body's `gravityScale`; the fields and the time warp are described in
[Physics](physics.md#gravity).

| Field       | Type    | Default      | Description                                                                             |
|-------------|---------|--------------|-----------------------------------------------------------------------------------------|
| `type`      | enum    | `Spherical`  | `Uniform`, `Point`, `Spherical` or `Axial`                                              |
| `enabled`   | `bool`  | `true`       | Off leaves the bodies to the other fields; Lua `entity.set_gravity_source_enabled`      |
| `strength`  | `float` | `9.81`       | Pull in world units per second squared: everywhere for `Uniform`, at `radius` otherwise |
| `radius`    | `float` | `10`         | Distance where the pull is `strength` (a planet surface, a ring floor); at least 0.001  |
| `range`     | `float` | `0`          | Distance beyond which nothing is pulled; 0 reaches the whole scene                      |
| `direction` | `vec3`  | `[0, -1, 0]` | Direction of a `Uniform` pull, axis of an `Axial` one, world space                      |

An `Axial` source is the spin gravity of a turning habitat (the ring of a station, a world ship): it pulls away from the
axis along `direction` through the entity, `strength` at `radius` from it and in proportion to the distance, nothing on
the axis. Bodies, vehicles and characters follow it like any field (a `CharacterController` stands with its up toward
the axis); it is no central body, so nothing orbits it on rails.

A script reads and writes every field by its key with `entity.get_field(id, "GravitySource", key)` and
`entity.set_field(id, "GravitySource", key, value)` (`type` by its name, in any case).

#### Orbit {#orbit-component}

YAML key: `Orbit`, system `owl.orbits` (`PrePhysics` phase, on the fixed tick, before the physics). The entity moves
along a Keplerian orbit around `parent`, whose `GravitySource` gives the pull: each tick advances `meanAnomaly` by the
duration of the tick (warped durations included) and places the entity at the world position of the parent plus its
position on the orbit, in double (`WorldPosition`, added when missing). A parent with an `Orbit` moves first, so a moon
follows its planet around its star; the bodies on rails around a moving source are carried with it
([Physics](physics.md#orbits)). The angles are measured in the Y-up frame: the equatorial plane is XZ, an inclination of
0 turns counter-clockwise seen from +Y. The entity is a root and carries no dynamic body. Owl Nest draws the orbit of
the selected entity in the viewport.

| Field               | Type     | Default | Description                                                                 |
|---------------------|----------|---------|-----------------------------------------------------------------------------|
| `enabled`           | `bool`   | `true`  | Off leaves the entity where it is                                           |
| `parent`            | entity   | none    | Entity orbited, with a `GravitySource`                                      |
| `semiMajorAxis`     | `double` | `1000`  | Half the long axis, in world units; negative on a hyperbola                 |
| `eccentricity`      | `double` | `0`     | 0 for a circle, below 1 for an ellipse, above 1 for a hyperbola             |
| `inclination`       | `double` | `0`     | Tilt over the XZ plane, in degrees; above 90 the orbit is retrograde        |
| `ascendingNode`     | `double` | `0`     | Where the orbit rises through the XZ plane, from +X, in degrees             |
| `periapsisArgument` | `double` | `0`     | Where the closest point lies, from the ascending node, in degrees           |
| `meanAnomaly`       | `double` | `0`     | Where the entity is on its orbit, in degrees: 0 at the closest point        |

#### Spin {#spin-component}

YAML key: `Spin`, system `owl.orbits` (`PrePhysics` phase, on the fixed tick, before the physics, ahead of the orbits).
The entity turns on itself: each tick advances `angle` by the duration of the tick (warped durations included) and
writes the rotation of the entity, whose +Y axis (the pole) points along `axis` and which turns about it by `angle`. The
rotation is kept in double: the frame of a `Planet` (its terrain, its collision patches, its drawing) is read from the
`Spin`, not from the float Euler angles of the `Transform`. The bodies resting on a spinning planet turn with it, under
a time warp too, and its `Atmosphere` turns with it ([Physics](physics.md#planet-terrain)). Like the bodies, an entity
with a `Spin` or an `Orbit` is drawn blended between its last two ticks when the physics interpolates, and its exact
pose comes back before the next ticks. `getCarriedVelocity(scene, entity, point)` (Lua `scene.get_carried_velocity`)
gives the velocity of a point carried by an entity: its `Orbit` velocity plus the turn of its `Spin`. The entity is a
root. Lua reads and writes the fields with `entity.get_field(id, "Spin", key)` / `entity.set_field`: `angle` reads the
exact angle of the last tick, and a new `angle` turns the entity at once, the next tick going on from it; a game whose
clock runs apart from the scene sets the `period` each tick (the turn in seconds of the scene), or the `angle` itself.

| Field     | Type     | Default     | Description                                                             |
|-----------|----------|-------------|-------------------------------------------------------------------------|
| `enabled` | `bool`   | `true`      | Off leaves the rotation to the `Transform`, planet frame included       |
| `axis`    | `vec3`   | `[0, 1, 0]` | World direction of the pole, the axis the entity turns about            |
| `period`  | `double` | `21600`     | Time of one turn, in seconds (a sidereal day); negative turns backwards |
| `angle`   | `double` | `0`         | Angle turned about the axis, in degrees                                 |

#### Atmosphere {#atmosphere-component}

YAML key: `Atmosphere`. The air around a gravity source: its density falls exponentially from the `radius` of the
`GravitySource` of the same entity, and it slows the dynamic bodies that have a drag area (`PhysicBody` `dragArea`,
[Physics](physics.md#atmosphere-drag)). It turns with the `Spin` of its entity. It is not drawn: the `Planet` atmosphere
is its picture.

The air is the exponential of `surfaceDensity` and `scaleHeight`, at `temperature` and of `molarMass` everywhere, or a
measured `profile` by altitude (a hot or a cold atmosphere, a gas giant): the density is interpolated on a log scale
between its levels, the temperature and the molar mass linearly, and above the last level the density falls with
`scaleHeight`. With a profile the pressure is the ideal gas law of the three; `getSpeedOfSound` is
`sqrt(heatRatio R T / M)`. Lua `physics.get_atmosphere(x, y, z)` gives the density, the pressure, the altitude, the
temperature and the speed of sound (a Mach number for the drag and the heating of a game). Owl Nest edits the levels in
the inspector; Cinder of the far orbit has a cold carbon dioxide air.

| Field               | Type    | Default   | Description                                                          |
|---------------------|---------|-----------|----------------------------------------------------------------------|
| `enabled`           | `bool`  | `true`    | Off lets the bodies fly through without drag                         |
| `surfaceDensity`    | `float` | `1.225`   | Density at the surface, in kg/m³                                     |
| `scaleHeight`       | `float` | `5000`    | Altitude over which the density falls by a factor e, in metres       |
| `height`            | `float` | `70000`   | Altitude of the top of the air, in metres; above it the density is 0 |
| `wind`              | `vec3`  | `0`       | Wind at the surface, in metres per second along the world axes       |
| `windAloft`         | `vec3`  | `0`       | Wind at `windAloftAltitude` and above, in metres per second          |
| `windAloftAltitude` | `float` | `1000`    | Altitude where the wind reaches `windAloft`, changing linearly below |
| `gustStrength`      | `float` | `0`       | Largest speed the gusts add, in metres per second; 0 blows steadily  |
| `gustScale`         | `float` | `50`      | Size of a gust, in metres                                            |
| `temperature`       | `float` | `288.15`  | Temperature in kelvins without a profile                             |
| `molarMass`         | `float` | `0.02897` | Mean molar mass of the gas without a profile, in kg/mol              |
| `heatRatio`         | `float` | `1.4`     | Ratio of the specific heats, for the speed of sound                  |
| `profile`           | list    | empty     | Levels `altitude`, `density`, `temperature`, `molarMass`             |

The wind blows along the surface (over a `GravitySource` its vertical part is taken off). The drag works on the
velocity relative to it, Lua `physics.get_wind(x, y, z)` reads it, `World` particles with a `windResponse`, the volumes
and the cloud shells of a `Planet` follow it ([Physics](physics.md#atmosphere-drag)).

#### SimulationLod {#simulation-lod-component}

YAML key: `SimulationLod`, system `owl.simulation_lod` (`Scripts` phase, on the fixed tick, before `owl.scripts`). Beyond
`radius + hysteresis` of every enabled `StreamingSource` (else of the primary camera) the entity is demoted: its script
runs `on_coarse_tick(dt)` every `coarseInterval` ticks instead of `on_update` and `on_tick`, and its body sleeps; within
`radius` it is promoted back ([Physics](physics.md#simulation-lod)).

| Field            | Type    | Default | Description                                                                              |
|------------------|---------|---------|------------------------------------------------------------------------------------------|
| `enabled`        | `bool`  | `true`  | Off promotes the entity at the next tick; Lua `entity.set_simulation_lod_enabled`        |
| `radius`         | `float` | `200`   | Distance to the nearest focus within which the entity is fully simulated                 |
| `hysteresis`     | `float` | `20`    | Extra distance beyond `radius` before a demotion                                         |
| `coarseInterval` | `uint`  | `10`    | Ticks between two coarse ticks of a demoted entity, at most 3600                         |
| `model`          | enum    | `Rails` | `Hold`: the body stays put; `Rails`: it follows its conic arc around the strongest field |

The script hooks are `on_demoted()`, `on_promoted()` and `on_coarse_tick(dt)`; Lua `entity.is_demoted(id)` reads the state.

### Audio Components

See [Sound System](sound.md) for the full audio guide.

- **SoundSource** (YAML: `SoundSource`): audio playback on a mixer bus, with 3D spatial support, a filter and Doppler
- **SoundListener** (YAML: `SoundListener`): marks the entity as the audio "ear"
- **ReverbZone** (YAML: `ReverbZone`): a box or sphere giving its reverb and filter to the sounds heard inside it
- **AdaptiveMusic** (YAML: `AdaptiveMusic`): music layers switched by states, on the Music bus

### Scripting Components

See [Scripting](scripting.md) for the full Lua API reference.

#### LuaScript

| Field        | Type                     | YAML Key    | Description                                    |
|--------------|--------------------------|-------------|------------------------------------------------|
| `scriptPath` | `string`                 | `LuaScript` | Relative path to the `.lua` script file        |
| `properties` | `vector<ScriptProperty>` | —           | Typed property list declared in the Lua script |

One isolated `lua_State` per instance; callbacks, properties and lifecycle are in [Lua Scripting](scripting.md).

### Network Components

See [Networking](networking.md#networking-replication). Ignored outside a networked match.

#### Replicated

| Field         | Type             | YAML Key     | Description                                                                       |
|---------------|------------------|--------------|-----------------------------------------------------------------------------------|
| `authority`   | `Authority`      | `Replicated` | `Server` (the host decides) or `Owner` (its owner decides, the host passes it on) |
| `owner`       | `uint32`         | —            | Player owning the entity, 0 for the host                                          |
| `transform`   | `bool`           | —            | Whether the transform is sent                                                     |
| `components`  | `vector<string>` | —            | Keys of the other components sent when they change                                |
| `interpolate` | `bool`           | —            | Clients show the received transforms interpolated                                 |
| `predict`     | `bool`           | —            | The owner simulates the entity and is corrected above `correctionThreshold`       |
| `relevance`   | `float`          | —            | Distance within which a client receives the entity, 0 for everywhere              |
| `priority`    | `float`          | —            | Share of the snapshot budget                                                      |
| `hitRadius`   | `float`          | —            | Radius of the hit sphere the host rewinds for the lag compensation, 0 for none    |

### UI Components

UI elements are drawn by the **HUD pass**, the implicit last pass of the frame, in pixels over every render layer
(`RendererTag` does not route them). A HUD is a tree under a `Canvas` entity; each `UiRect` lives in its parent's
rectangle (nearest ancestor with a `UiRect`, or the screen), in Y-down pixels from the top left. `HudLayout`
(`Scene::getHudLayout`) lays it out once per frame and `UiInputSystem` hit-tests that same layout:

```mermaid
flowchart LR
    S["scene canvases"] --> L["HudLayout<br/>once per frame"]
    H[".owlhud of the scene<br/>HudLibrary, shared"] --> L
    L --> D["HudPass: draw<br/>scene canvases, then the HUD"]
    L --> I["UiInputSystem: hit-test<br/>the HUD first"]
```

Design: [HUD system](design/hud-system.md).

#### HUD asset (`.owlhud`) {#hud-asset}

A HUD can live in its own file instead of in each scene: `.owlhud` holds the same entities as a scene under a root
`Hud:` key with its own `FormatVersion`. A scene names it with `Hud: huds/gameplay.owlhud` (nothing: the project's
`DefaultHud`; an empty value: no HUD). `app::EngineContext::getHudLibrary()` loads each file once into a scene shared by
every scene asking for it, so its widget values survive a scene transition; `Scene::onStartRuntime` loads it before the
scripts start, so no `on_create` pays for its fonts against its time quota. The HUD is drawn after, and clicked before,
the scene's own canvases; Lua `ui.find(name)` searches it first and `scene.find_entity` falls back to it. Saves keep
its widget values. Design: [HUD system](design/hud-system.md).

#### HUD themes and widget boxes {#scene-hud-themes}

The box of a `UiPanel`, `UiButton`, `UiSlider`, `UiCheckbox`, `UiDropdown`, `UiProgressBar`, `UiList` (its rows) and
`UiWindow` is a `UiBox`, written under a `Box:` map of the widget only when it is not a flat rectangle:

| Field          | Type      | Description                                                                           |
|----------------|-----------|---------------------------------------------------------------------------------------|
| `cornerRadius` | `float`   | Radius of the rounded corners, in reference pixels (0: square)                        |
| `bottomTint`   | `vec4`    | Multiplied with the fill colour at the bottom edge: a vertical gradient (white: flat) |
| `borderWidth`  | `float`   | Border drawn inside the edge, in reference pixels (0: none)                           |
| `borderColor`  | `vec4`    | Colour of the border                                                                  |
| `shadowColor`  | `vec4`    | Soft shadow outside the box (alpha 0: none)                                           |
| `shadowOffset` | `vec2`    | Offset of the shadow, right and down                                                  |
| `shadowBlur`   | `float`   | Softness of the shadow edge                                                           |
| `texture`      | `texture` | Nine-slice background tinted by the fill colour                                       |
| `sliceInsets`  | `vec4`    | Borders of the texture kept unstretched, in texture pixels: left, top, right, bottom  |

A plain box is drawn as a flat quad; any of these fields draws it through the rounded-box shader
(`Renderer2D::drawBox`, `renderer2D/box.slang`). A fill (slider, bar) and a window title bar lie inside the border.

A HUD theme (`.owlhudtheme`, `scene::HudTheme`) holds named styles. Every widget above and `UiText` carry a `style`
(and `styleOverrides`, a list of property names); each frame the HUD pass writes the properties the style defines into
the widget (`scene::applyHudTheme`). **Precedence**: a property listed in `styleOverrides` keeps the widget's value;
else the style's value wins when the style defines it; else the widget's own value stays. A scene or a `.owlhud` names
its theme with a root `HudTheme:` key (nothing: the project's `DefaultHudTheme`; an empty value: none), read once by
`app::EngineContext::getHudThemeLibrary()`. Without a theme, or for a widget naming no style, nothing changes.

| Style key                         | Property       | Sets                                                                                        |
|-----------------------------------|----------------|---------------------------------------------------------------------------------------------|
| `background`                      | `Background`   | Panel background, button normal colour, slider track, bar background, list row, window body |
| `hover`, `pressed`, `disabled`    | same           | Button states; `hover` also the hovered list row                                            |
| `accent`                          | `Accent`       | Slider and bar fill, selected list row, window title bar                                    |
| `secondary`                       | `Secondary`    | Slider handle, alternate list row                                                           |
| `textColor`, `font`, `fontSize`   | same           | `UiText` (also list rows and window titles, but `font`)                                     |
| `outlineColor`, `outlineWidth`    | `Outline`      | Outline of a `UiText`                                                                       |
| `padding`                         | `Padding`      | `UiLayout` padding of a styled panel                                                        |
| `cornerRadius`, `bottomTint`, ... | box properties | The `UiBox` fields above (`CornerRadius`, `Gradient`, `Border`, `Shadow`, `NineSlice`)      |

```yaml
HudTheme: Engine Demo
FormatVersion: 1
Styles:
  - name: button
    background: [0.82, 0.56, 0.27, 1]
    hover: [0.98, 0.74, 0.38, 1]
    cornerRadius: 10
    texture: gid:9bb9af1accef8dc0:textures/ui/skin_button.png
    sliceInsets: [16, 16, 16, 16]
```

Lua `ui.set_style(id, name)` makes every widget of an entity follow a style. Lua `ui.set_color(id, r, g, b, [a])` sets
the main colour of every widget of an entity, with or without a theme (`UiText` colour, `UiPanel` background,
`UiProgressBar` fill, `UiImage` tint): the property joins the overrides of the widget, so a style keeps it. Owl Nest edits a theme in its own tab
([HUD editor > Themes](editor_hud.md#editor-hud-themes)). Design: [HUD system](design/hud-system.md#hud-themes).

#### Canvas

| Field                 | Type   | YAML Key              | Description                                                       |
|-----------------------|--------|-----------------------|-------------------------------------------------------------------|
| `space`               | `enum` | `space`               | `ScreenOverlay`                                                   |
| `sortOrder`           | `int`  | `sortOrder`           | Canvases draw in ascending order, the last one on top             |
| `referenceResolution` | `vec2` | `referenceResolution` | Resolution the widgets are authored at (1280×720 by default)      |
| `scaleMode`           | `enum` | `scaleMode`           | `ConstantPixels`, `ScaleWithHeight` (default), `MatchSmallerSide` |
| `wrapFocus`           | `bool` | `wrapFocus`           | Keyboard and gamepad focus wraps at the ends of the menu (off)    |

#### UiRect

| Field          | Type    | YAML Key    | Description                                                                       |
|----------------|---------|-------------|-----------------------------------------------------------------------------------|
| `anchorMin`    | `vec2`  | `anchorMin` | Anchor of the top-left corner in the parent, (0, 0) top-left, (1, 1) bottom-right |
| `anchorMax`    | `vec2`  | `anchorMax` | Anchor of the bottom-right corner; distinct from `anchorMin`, the rect stretches  |
| `pivot`        | `vec2`  | `pivot`     | Point of the rect placed at the anchors plus the offset, (0, 0) top-left          |
| `size`         | `vec2`  | `size`      | Reference pixels, added to the span of the anchors                                |
| `anchorOffset` | `vec2`  | `offset`    | Offset of the pivot from its anchor, positive Y down                              |
| `rotation`     | `float` | `rotation`  | Turn about the pivot in radians, counter-clockwise; written when not 0            |

A turned widget (`rotation`, Lua `ui.set_rotation`, **Rotation** in degrees in the inspector) draws its image, panel,
button, bar, text and sprite turned about its pivot, and its children turn with it about the same point: a compass
needle, a dial, a tilted label. A click reaches it where it shows. Windows, lists, scroll views, sliders, plots and
tables are drawn upright, and a clip rectangle stays upright. The layout itself does not change: the anchors and the
size of the children are those of the unturned widget.

The 9 presets (`UiRect::Anchor`, `setAnchor`, `getAnchor`) put both anchors on one point of the parent. Older files
migrate without moving a widget ([Format versions](#format-versions-and-migrations)).

##### Following a world entity or point {#uirect-follow}

In Play, a `UiRect` with a `follow` puts its pivot where the frame draws an entity of the world, or a world point, plus
a screen offset: a label over a craft, a window pinned to a part of a vessel. The point is projected in the HUD pass,
through the camera of the frame and the layer of the entity, from the poses the frame draws (interpolated physics,
the floating origin, a child composed in double from its root), so the widget never shakes against what it follows.
Its children move with it. The HUD editor shows the anchored place. The entity is looked up in the scene drawn under
the HUD, so a widget of an `.owlhud` follows an entity of the scene playing it (`ui.follow` sets it from a script).

| Field           | Type     | YAML Key        | Description                                                               |
|-----------------|----------|-----------------|---------------------------------------------------------------------------|
| `target`        | `enum`   | `target`        | `None`, `Entity` or `Point`                                               |
| `entity`        | `UUID`   | `entity`        | Entity followed (`Entity`)                                                |
| `offset`        | `vec3`   | `offset`        | Point in the frame of the entity (its rotation and scale apply), or world |
| `screenOffset`  | `vec2`   | `screenOffset`  | From the projected point to the pivot, in reference pixels, Y down        |
| `hideBehind`    | `bool`   | `hideBehind`    | Hide the widget while the point is behind the camera (on by default)      |
| `hideOffscreen` | `bool`   | `hideOffscreen` | Hide the widget while the point is outside the viewport                   |
| `clampToEdge`   | `bool`   | `clampToEdge`   | Keep the widget on the screen edge towards the point when out of view     |
| `edgeMargin`    | `float`  | `edgeMargin`    | Distance between a clamped widget and the border, in reference pixels     |

The `follow` map is written only when `target` is not `None`. The same projection is public:
`Scene::worldToViewport` (a point of the scene, an optional camera entity and an entity routing it to a layer) and
`Scene::entityToViewport` (a point in the frame of an entity) give viewport pixels, the depth along the view axis and
whether the point is ahead. Outside the frame they use the primary camera (or the one given) at its pose of now; a camera
with a `RenderTarget` projects into its target, relative to its eye when it is far from the floating origin. Lua:
`scene.world_to_viewport`, `scene.entity_to_viewport`, `scene.points_to_viewport` and `scene.entities_to_viewport`
(batches) take points in scene coordinates, relative to the floating origin; `scene.world_position_to_viewport` and
`scene.world_positions_to_viewport` (`Scene::worldPositionToViewport`) take world positions in double, as
`transform.get_world_position` gives them. A camera carried by a parent, on the ground of a turning planet, is composed
in double too: what it looks at does not shake. Also `ui.follow`, `ui.follow_point`, `ui.unfollow`.

```yaml
UiRect:
  pivot: [0.5, 1]
  size: [150, 28]
  follow:
    target: Entity
    entity: 4500000000000000060
    offset: [0, 0, 0]
    screenOffset: [0, -24]
    hideBehind: true
    hideOffscreen: false
    clampToEdge: false
    edgeMargin: 8
```

#### UiText

| Field                 | Type     | Description                                                         |
|-----------------------|----------|---------------------------------------------------------------------|
| `text`                | `string` | Display text (UTF-8)                                                |
| `font`                | `string` | Font name (default font when absent)                                |
| `fontSize`            | `float`  | Ascender-to-descender height, in pixels                             |
| `color`               | `vec4`   | Text colour (RGBA)                                                  |
| `horizontalAlignment` | `enum`   | `Left` (default), `Center`, `Right` in the `UiRect`                 |
| `verticalAlignment`   | `enum`   | `Top`, `Middle` (default), `Bottom`, `Baseline` (first one centred) |
| `wrap`                | `bool`   | Break the lines on spaces within the rectangle width                |
| `fit`                 | `enum`   | `Overflow` (default), `Clip` at the rectangle, `Shrink` the font    |
| `minFontSize`         | `float`  | Smallest size `Shrink` reaches (8 by default)                       |
| `kerning`             | `float`  | Extra advance between glyphs, in ems (0.08: 8 % of the size)        |
| `lineSpacing`         | `float`  | Extra space between lines, in ems (fractions of the size)           |
| `outlineWidth`        | `float`  | Outline reach in reference pixels; absent or `0`: none              |
| `outlineColor`        | `vec4`   | Outline colour (black by default), written with the width           |
| `backgroundColor`     | `vec4`   | Box behind the text block; absent or alpha `0`: none                |
| `backgroundPadding`   | `float`  | Margin of the box around the text block, in pixels (4 by default)   |
| `markup`              | `bool`   | Read the markup of the text: styles, icons, links (below)           |

With `markup`, tags in angle brackets style the text: `<b>…</b>` bold, `<i>…</i>` italic, `<color=#rrggbb>…</color>`
(also `#rrggbbaa` or `r,g,b[,a]` from 0 to 1, nested), `<icon=textures/coin.png>` an inline image about one em wide, and
`<link=key>…</link>` a link: a click on it calls `on_text_link(id, key)` in the text's script, the HUD script, the scene
script or a mod script. `<<` writes one `<`; an unknown tag stays as text.

Glyphs keep the font aspect; the rectangle drives wrap, alignment and fit. `fontSize` is the ascender-to-descender
height of the font (before format 3 it filled the ink height of the string, so older texts draw smaller).

#### UiImage

| Field                        | Type     | Description                                                                                                 |
|------------------------------|----------|-------------------------------------------------------------------------------------------------------------|
| `imageAsset`                 | `string` | Texture file path                                                                                           |
| `tint`                       | `vec4`   | Tint colour multiplier                                                                                      |
| `renderTarget`               | `string` | Name of a [`RenderTarget`](#rendertarget) of the scene shown in place of the texture; empty for the texture |
| `previewSource`              | `string` | Mesh (`.glb`, `.gltf`, `.obj`) or prefab (`.owlprefab`) shown as a thumbnail ([preview](#preview))          |
| `previewSize`                | `vec2`   | Size of the thumbnail, in pixels                                                                            |
| `previewPitch`, `previewYaw` | `float`  | Rotation of the object, in radians                                                                          |
| `columns`                    | `uint`   | Columns of the sprite sheet grid of the texture (1, the default, shows the whole texture)                   |
| `rows`                       | `uint`   | Rows of the sprite sheet grid                                                                               |
| `frame`                      | `uint`   | Frame of the grid shown, row-major from the top left (Lua `ui.set_image_frame`)                             |

##### Preview {#preview}

A `UiImage` that names a `previewSource` shows that mesh or prefab as a thumbnail (an item, a unit, a building). When the
scene starts to play, the engine builds a small rig far from the world (a pivot turning the object, a camera framing it
to fill the image, a light), whose camera carries a `RenderTarget` named `preview_<entity uuid>` that the image shows. The
scene needs the renderer layer that draws meshes. Its camera draws `OnRequest`: the picture is redrawn when the preview
turns, and each frame only when the source moves by itself (a prefab with an `Animator`, an `AnimatedSpriteRenderer`,
a `ParticleEmitter`, a script, a spin or a trail). The rigs sit side by side, each in the first free place.
`scene::renderPreview` does the same from C++ and `scene.render_preview` or `ui.set_image_preview` from Lua; calling them
again with the same source only turns the object.

#### UiPanel

| Field             | Type   | Description                                      |
|-------------------|--------|--------------------------------------------------|
| `backgroundColor` | `vec4` | Background colour                                |
| `clipChildren`    | `bool` | Cut the descendants at the panel edges (scissor) |
| `Box`             | `map`  | Corners, gradient, border, shadow, nine-slice    |
| `style`           | `str`  | Style of the HUD theme the panel follows         |

#### UiButton

| Field         | Type     | Description                                |
|---------------|----------|--------------------------------------------|
| `label`       | `string` | Button text                                |
| `normalColor` | `vec4`   | Default background colour                  |
| `hoverColor`  | `vec4`   | Colour when hovered                        |
| `pressColor`  | `vec4`   | Colour when pressed                        |
| `action`      | `string` | Lua callback on click                      |
| `clickSound`  | `string` | Sound or cue played on click (empty: none) |

#### UiSlider

| Field        | Type     | Description                                                                                 |
|--------------|----------|---------------------------------------------------------------------------------------------|
| `value`      | `float`  | Current value                                                                               |
| `minValue`   | `float`  | Minimum value                                                                               |
| `maxValue`   | `float`  | Maximum value                                                                               |
| `step`       | `float`  | Change per `ui_left` / `ui_right` press when focused (0: a twentieth of the range)          |
| `clickSound` | `string` | Sound or cue played at each step of the value (a drag: once per notch crossed; empty: none) |

#### UiCheckbox {#uicheckbox-component}

A box with a label, checked or unchecked by a click or by `ui_accept` while it is focused. With a `group` it is a radio
button: checking it unchecks the other check boxes of the same group in the scene, and clicking a checked radio button
leaves it checked. The callback runs when the player changes the state; `ui.set_checked` does not run it. A disabled box
takes no click and no focus ([HUD system](design/hud-system.md#focus-navigation)). Lua: `ui.set_text` sets the label,
`ui.set_checked(id, checked)` and `ui.is_checked(id)` read and write the state.

| Field              | Type         | Description                                                                       |
|--------------------|--------------|-----------------------------------------------------------------------------------|
| `label`            | `string`     | Text shown right of the box                                                       |
| `checked`          | `bool`       | Whether the box is checked                                                        |
| `enabled`          | `bool`       | Whether the box takes clicks and the focus                                        |
| `group`            | `string`     | Radio group name (empty: an independent check box)                                |
| `boxSize`          | `float`      | Side of the box, in reference pixels                                              |
| `spacing`          | `float`      | Gap between the box and the label, in reference pixels                            |
| `fontSize`         | `float`      | Font size of the label, in reference pixels                                       |
| `boxColor`         | `vec4`       | Colour of the box when unchecked                                                  |
| `hoverColor`       | `vec4`       | Colour of the unchecked box under the mouse                                       |
| `checkedColor`     | `vec4`       | Colour of the checked box                                                         |
| `markColor`        | `vec4`       | Colour of the mark inside a checked box                                           |
| `textColor`        | `vec4`       | Colour of the label                                                               |
| `disabledTint`     | `vec4`       | Multiplier of the box and label colours while disabled                            |
| `box`              | `UiBox`      | Look of the box (see [HUD themes and widget boxes](#scene-hud-themes))            |
| `style`            | `UiStyleRef` | Style of the HUD theme the widget follows                                         |
| `onChangeCallback` | `string`     | Lua function run when the state changes (`_checkbox_entity`, `_checkbox_checked`) |

#### UiDropdown {#uidropdown-component}

A box showing the selected option, or the placeholder, with a mark pointing down. A click or `ui_accept` on the focused
box opens its list under it, or above it when there is no room, with the selected option highlighted. Choosing a row
selects it and runs the callback; choosing the selected row runs nothing. A click outside the list or `ui_cancel` closes
it without a choice. The list is the popup shared with `ui.open_menu`
([HUD system](design/hud-system.md#focus-navigation)), as wide as its rows or the width of its menu row (see
[Scripting](scripting.md)). The selection is 0-based in the component and 1-based in Lua.
Lua: `ui.get_dropdown_index(id)` and `ui.set_dropdown_index(id, index)` (1-based, 0 for none; the callback does not
run), `ui.set_dropdown_options(id, options)` replaces the options and drops a selection past the end, and
`ui.is_dropdown_open([id])` tells whether a list is open (that drop-down's, or any drop-down's without an id).

| Field              | Type         | Description                                                                                     |
|--------------------|--------------|-------------------------------------------------------------------------------------------------|
| `options`          | `list`       | Texts of the options, in order                                                                  |
| `selectedIndex`    | `int`        | Selected option, 0-based (-1 for none)                                                          |
| `placeholder`      | `string`     | Text shown when no option is selected                                                           |
| `enabled`          | `bool`       | Whether the drop-down takes clicks and the focus                                                |
| `maxVisible`       | `int`        | Options shown at once; the list scrolls past them                                               |
| `fontSize`         | `float`      | Font size of the texts, in reference pixels                                                     |
| `backgroundColor`  | `vec4`       | Colour of the box                                                                               |
| `hoverColor`       | `vec4`       | Colour of the box under the mouse                                                               |
| `textColor`        | `vec4`       | Colour of the selected text and of the mark                                                     |
| `listColor`        | `vec4`       | Background of the list                                                                          |
| `listHoverColor`   | `vec4`       | Colour of the row under the mouse or the keyboard                                               |
| `disabledTint`     | `vec4`       | Multiplier of the box and text colours while disabled                                           |
| `box`              | `UiBox`      | Look of the box (see [HUD themes and widget boxes](#scene-hud-themes))                          |
| `style`            | `UiStyleRef` | Style of the HUD theme the widget follows                                                       |
| `onChangeCallback` | `string`     | Lua function run when a row is chosen (`_dropdown_entity`, `_dropdown_index`, `_dropdown_text`) |

#### UiProgressBar

| Field             | Type    | Description         |
|-------------------|---------|---------------------|
| `value`           | `float` | Current value (0–1) |
| `backgroundColor` | `vec4`  | Track colour        |
| `fillColor`       | `vec4`  | Fill bar colour     |
| `shape`           | `Bar`, `Radial` | A bar filled from a side, or an arc of the largest circle in the rectangle (no box) |
| `direction`       | `Right`, `Left`, `Up`, `Down` | The way a bar fills |
| `startAngle`      | `float` | Angle of an empty radial gauge, in degrees clockwise from the top |
| `endAngle`        | `float` | Angle of a full one; below `startAngle` it fills anticlockwise, 360 degrees apart make a ring |
| `innerRadius`     | `float` | Radius of the hole of a radial gauge, as a share of its radius (0: a pie) |

#### UiWindow

A panel with a title bar, drawn as a batch of its own over the windows before it. Its `UiRect` includes the bar; the
children are laid out in the area under it and clipped to it. A window stays inside the screen, blocks the mouse for
the widgets and the world under it, comes to the front when clicked (it becomes the last child of its parent), moves
with its title bar and hides itself with the close button (`Visibility`; `ui.set_visible` shows it again). A modal
window is a dialog: while it is shown, the focus stays in it and the mouse reaches nothing outside it, the other
windows included.

| Field                | Type        | Description                                                                                    |
|----------------------|-------------|------------------------------------------------------------------------------------------------|
| `title`              | `string`    | Text of the title bar                                                                          |
| `titleBarHeight`     | `float`     | Height of the bar, in reference pixels                                                         |
| `titleFontSize`      | `float`     | Font size of the title                                                                         |
| `bodyColor`          | `vec4`      | Colour of the body                                                                             |
| `titleColor`         | `vec4`      | Colour of the title bar                                                                        |
| `titleTextColor`     | `vec4`      | Colour of the title and of the close mark                                                      |
| `closeColor`         | `vec4`      | Colour behind the close mark; transparent for the mark alone                                   |
| `closeHoverColor`    | `vec4`      | Colour behind the close mark while the mouse is over it                                        |
| `closeIcon`          | `Texture2D` | Texture drawn on the close button in `titleTextColor`; empty for a cross                       |
| `foldColor`          | `vec4`      | Colour behind the fold mark; transparent for the mark alone                                    |
| `foldHoverColor`     | `vec4`      | Colour behind the fold mark while the mouse is over it                                         |
| `foldIcon`           | `Texture2D` | Texture drawn on the fold button of an open window in `titleTextColor`; empty for a minus sign |
| `unfoldIcon`         | `Texture2D` | Texture drawn on the fold button of a folded window in `titleTextColor`; empty for a plus sign |
| `draggable`          | `bool`      | The title bar drags the window                                                                 |
| `closable`           | `bool`      | Show the close button                                                                          |
| `resizable`          | `bool`      | A grip in the bottom-right corner resizes the window, its top-left corner in place             |
| `minSize`            | `vec2`      | Smallest size the grip gives, in reference pixels                                              |
| `collapsible`        | `bool`      | Show the button folding the window to its bar                                                  |
| `collapsed`          | `bool`      | Folded: only the bar shows (the editor shows the window open)                                  |
| `modal`              | `bool`      | While shown, keep the focus and the mouse in it                                                |
| `onCloseCallback`    | `string`    | Lua function called when the close button is hit                                               |
| `onMoveCallback`     | `string`    | Lua function called when a drag of the bar ends                                                |
| `onResizeCallback`   | `string`    | Lua function called when a drag of the grip ends                                               |
| `onCollapseCallback` | `string`    | Lua function called when the fold button is hit                                                |

The move, resize and collapse callbacks read `_window_entity`, `_window_x`, `_window_y`, `_window_width`,
`_window_height` (as `ui.set_offset` and `ui.set_size` take them, so a script saves them and puts the window back) and
`_window_collapsed`. `ui.set_window_collapsed` folds a window from a script.

#### UiLayout

Arranges the children that carry a `UiRect` in hierarchy order, inside the content area of the widget (under the
title bar for a `UiWindow`) minus `padding`. Each child keeps the `size` of its own `UiRect`; its anchors and offset
do not apply, and a hidden child takes no room.

| Field         | Type    | Description                                                              |
|---------------|---------|--------------------------------------------------------------------------|
| `arrangement` | `enum`  | `Row`, `Column` or `Grid`                                                |
| `crossAlign`  | `enum`  | `Start`, `Center` or `End` across the direction (in the cell for a grid) |
| `spacing`     | `float` | Space between two children, in reference pixels                          |
| `padding`     | `float` | Space between the content area and the children                          |
| `columns`     | `uint`  | Cells per line of a grid                                                 |
| `cellSize`    | `vec2`  | Size of a grid cell; 0 on an axis takes the largest child                |

#### UiTooltip

Shown near the mouse once the widget, or a descendant without a tooltip of its own, has been hovered for `delay`
seconds; hidden while the button is pressed. Sized to its text, kept inside the screen, drawn over every window.

| Field             | Type     | Description                            |
|-------------------|----------|----------------------------------------|
| `text`            | `string` | Text (line feeds allowed)              |
| `delay`           | `float`  | Hover time before it shows, in seconds |
| `fontSize`        | `float`  | Font size, in reference pixels         |
| `padding`         | `float`  | Space between the text and the border  |
| `offset`          | `vec2`   | Offset of the box from the mouse       |
| `backgroundColor` | `vec4`   | Colour of the box                      |
| `textColor`       | `vec4`   | Colour of the text                     |

#### UiToolCursor

A sprite following the mouse over the HUD while a construction tool is active, pairing with the tile highlight of the
isometric layer, or the object in hand of an adventure game. It needs no `UiRect`; the first active one is drawn last,
in play only. Lua `ui.set_tool_cursor`; `input.set_cursor_visible(false)` hides the system cursor under it
(`window::CursorMode::Hidden`, `Scene::wantsCursorHidden`), in Owl Nest only while the mouse is over the game viewport,
shown again when the play stops.

| Field     | Type      | Description                                                           |
|-----------|-----------|-----------------------------------------------------------------------|
| `texture` | `texture` | Sprite                                                                |
| `tint`    | `vec4`    | Colour multiplied with the texture                                    |
| `size`    | `vec2`    | Size in reference pixels                                              |
| `hotspot` | `vec2`    | Point of the sprite on the mouse ((0,0) top-left, (1,1) bottom-right) |
| `active`  | `bool`    | Whether it is drawn                                                   |

#### UiFocus

Optional: a `UiButton` (not disabled), a `UiSlider`, an enabled `UiCheckbox`, an enabled `UiDropdown` or a `UiList` (so
a `UiTable` or a `UiTree`) already takes part in the keyboard and gamepad navigation
([HUD system](design/hud-system.md#focus-navigation)); this component tunes it. A neighbour is the UUID of another
widget among the focusable widgets of the scene and its HUD (remapped to the copies when a subtree is duplicated or a
prefab instantiated).

| Field                | Type     | Description                                                             |
|----------------------|----------|-------------------------------------------------------------------------|
| `focusable`          | `bool`   | Whether the widget can take the focus                                   |
| `initial`            | `bool`   | Takes the focus, shown, as soon as the scene plays                      |
| `up`                 | `uuid`   | Widget `ui_up` goes to (0: the nearest one above)                       |
| `down`               | `uuid`   | Widget `ui_down` goes to (0: the nearest one below)                     |
| `left`               | `uuid`   | Widget `ui_left` goes to (0: the nearest one on the left)               |
| `right`              | `uuid`   | Widget `ui_right` goes to (0: the nearest one on the right)             |
| `onFocusCallback`    | `string` | Lua function called when the widget takes the focus (`_focused_entity`) |
| `highlightColor`     | `vec4`   | Colour of the frame drawn around the focused widget                     |
| `highlightThickness` | `float`  | Thickness of the frame, in reference pixels                             |

#### UiScrollView

Shows a window of a content larger than the widget: the children are laid out in the viewport (the rectangle minus the
bars), shifted by `scrollOffset` and clipped to it. The content is `contentSize`, or, on an axis at 0, the extent of the
children a `UiLayout` of the same widget places, else the viewport. The offset is kept inside the content when the HUD
is laid out. Wheel, bars, `ui_scroll` and the focus scroll it, Lua `ui.scroll_get` / `ui.scroll_set`
([HUD system](design/hud-system.md#scroll-views-and-virtualised-lists)).

| Field            | Type    | Description                                                                   |
|------------------|---------|-------------------------------------------------------------------------------|
| `vertical`       | `bool`  | Scrolls up and down                                                           |
| `horizontal`     | `bool`  | Scrolls left and right                                                        |
| `contentSize`    | `vec2`  | Size of the content in reference pixels; 0 on an axis takes the layout extent |
| `scrollOffset`   | `vec2`  | Distance scrolled, in reference pixels                                        |
| `wheelStep`      | `float` | Scroll distance of a wheel notch, in reference pixels                         |
| `showScrollBar`  | `bool`  | Draw the bars (they take room) when the content overflows                     |
| `scrollBarWidth` | `float` | Thickness of a bar, in reference pixels                                       |
| `trackColor`     | `vec4`  | Colour of the bar track                                                       |
| `thumbColor`     | `vec4`  | Colour of the bar thumb                                                       |

#### UiList

A virtualised vertical list: a model of `itemCount` rows of which only those in view are drawn and bound, whatever the
count. A script gives the count (`ui.list_set_count`) and fills the rows in view in `onBindCallback`
(`ui.list_set_row(list, _row_index, text, detail, icon, icon_frame, icon_color)`); a row not filled shows `Item N`. The
icons are cut from the sprite sheet grid of the list, `iconColumns` by `iconRows` (1 by 1 for the whole texture): the
frame of a row picks a cell (0-based, row-major from the top left) and its colour tints it. A click or `ui_up` /
`ui_down` on the focused list selects a row and runs `onSelectCallback`. Rows and indices are 1-based in Lua, 0-based
in the file.

| Field               | Type     | Description                                                                        |
|---------------------|----------|------------------------------------------------------------------------------------|
| `itemCount`         | `uint`   | Number of rows of the model                                                        |
| `rowHeight`         | `float`  | Height of a row, in reference pixels                                               |
| `rowSpacing`        | `float`  | Space between two rows                                                             |
| `selectedIndex`     | `int`    | Selected row (-1 for none)                                                         |
| `scrollOffset`      | `float`  | Distance scrolled, in reference pixels                                             |
| `wheelStep`         | `float`  | Scroll distance of a wheel notch                                                   |
| `fontSize`          | `float`  | Font size of the row texts                                                         |
| `rowColor`          | `vec4`   | Colour of the rows                                                                 |
| `rowAltColor`       | `vec4`   | Colour of every other row                                                          |
| `hoverColor`        | `vec4`   | Colour of the row under the mouse                                                  |
| `selectedColor`     | `vec4`   | Colour of the selected row                                                         |
| `textColor`         | `vec4`   | Colour of the texts                                                                |
| `iconColumns`       | `uint`   | Columns of the sprite sheet grid the row icons are cut from (1: the whole texture) |
| `iconRows`          | `uint`   | Rows of the sprite sheet grid the row icons are cut from (1: the whole texture)    |
| `showScrollBar`     | `bool`   | Draw the bar (it takes room) when the rows overflow                                |
| `scrollBarWidth`    | `float`  | Thickness of the bar, in reference pixels                                          |
| `trackColor`        | `vec4`   | Colour of the bar track                                                            |
| `thumbColor`        | `vec4`   | Colour of the bar thumb                                                            |
| `onSelectCallback`  | `string` | Lua function called when the selection changes (`_selected_index`)                 |
| `onBindCallback`    | `string` | Lua function called once for a row in view not filled (`_row_index`)               |
| `reorderable`       | `bool`   | A row dragged onto another row of the list moves there                             |
| `onReorderCallback` | `string` | Lua function called after a row moved (`_from_index`, `_to_index`)                 |

#### UiTable

A table over a `UiList` of the same entity (adding a `UiTable` adds the list, which carries the rows: height, spacing,
scrolling, colours, bar and selection). A header of columns sits above the rows; a click on a header sorts by its
column (ascending, then descending), a click on a row selects it. The table holds the cells: a script fills them
(`ui.table_set_rows`) and a scene may ship some. Numbers sort as numbers, any other text without regard to case. A
column is `{title, weight, alignment, sortable}`; its `weight` is its share of the width. Rows, columns and indices are
1-based in Lua, 0-based in the file.

| Field              | Type     | Description                                                                 |
|--------------------|----------|-----------------------------------------------------------------------------|
| `columns`          | `list`   | `{title, weight, alignment (Left, Center, Right), sortable}` of each column |
| `headerHeight`     | `float`  | Height of the header, in reference pixels                                   |
| `headerColor`      | `vec4`   | Colour of the header                                                        |
| `headerTextColor`  | `vec4`   | Colour of the header texts                                                  |
| `gridColor`        | `vec4`   | Colour of the lines between the columns                                     |
| `sortColumn`       | `int`    | Column the rows are sorted by (-1 keeps the order of the data)              |
| `sortAscending`    | `bool`   | Direction of the sort                                                       |
| `onSortCallback`   | `string` | Lua function run after a header click (`_sort_column`, `_sort_ascending`)   |
| `onSelectCallback` | `string` | Lua function run when the selection changes (`_selected_row`)               |
| `rows`             | `list`   | The cells, one list of texts per row, in the order of the data              |

#### UiTree {#uitree-component}

A tree drawn as a list. The entity holds a `UiList` next to the `UiTree` (added with it): the list draws the rows,
scrolls, selects and takes the focus. The nodes are flat, in display order; the parent of a node is the closest previous
node of lower depth. A node with children shows an arrow: a click on it folds or unfolds the node. Rows are the shown
nodes only, the descendants of a folded node are skipped. On the focused tree, `ui_right` unfolds a folded node or, when
it is unfolded, selects its first child; `ui_left` folds an unfolded node or, when it has no children to fold, selects
its parent ([HUD system](design/hud-system.md#focus-navigation)). A selection hidden by a fold moves to its nearest
shown ancestor. Each row shows the text of its node, an optional right-aligned `detail`, an optional `icon` at its left
and an optional `color` for its text (the list's text colour when none); `rebuild` writes them into the rows, so they
follow their node through a fold. The icon is a cell of the sprite sheet grid of the list (`iconFrame`, 0-based), tinted
by `iconColor` (white when none). Lua: `ui.set_tree(id, nodes)` takes `{text, depth, expanded, detail, icon, icon_frame, icon_color, color}`
tables (`color` is `{r, g, b[, a]}`) and keeps the selected node number (1-based index in the list given), or its
closest shown ancestor when that node is folded away; `ui.set_tree_node(id, node, fields)` changes the `text`,
`detail`, `icon`, `icon_frame`, `icon_color` or `color` of one node and only them, and its row in place; `ui.set_tree_expanded`,
`ui.is_tree_expanded`, `ui.get_tree_selected` and `ui.set_tree_selected` (1-based, 0 for none) complete it. The
callbacks do not run on a script change.

| Field              | Type     | Description                                                                                                                |
|--------------------|----------|----------------------------------------------------------------------------------------------------------------------------|
| `nodes`            | `list`   | The nodes in display order, each `{text, depth, expanded, detail, icon, iconFrame, iconColor, color}` (depth 0 for a root) |
| `indent`           | `float`  | Indentation of one level, in reference pixels                                                                              |
| `arrowColor`       | `vec4`   | Colour of the arrow of a node with children                                                                                |
| `onToggleCallback` | `string` | Lua function run when an arrow folds or unfolds a node (`_tree_entity`, `_tree_node`, `_tree_expanded`)                    |

#### UiDragDrop

Drag and drop between HUD elements: a widget the mouse picks up (`dragSource`), one that receives what is dropped on
it (`dropTarget`), or both. A press on a source followed by a move of a few pixels starts a drag, and the HUD draws the
`payload` at the mouse until the button goes up. Released over a target that `accepts` the payload, the target's
`onDropCallback` runs and reads `_drop_source`, `_drop_target`, `_drop_payload`, `_drag_row` (the row of the source list
picked up, 1-based, 0 without one) and `_drop_row` (the row of the target list under the mouse, 0 without one). A
`UiList` with `reorderable` set moves a row dragged onto another row of the same list (a `UiTable` moves its data when
it is not sorted) and runs `onReorderCallback` (`_list_entity`, `_from_index`, `_to_index`); the list may also be a
drag source, to drag its rows onto other widgets.

| Field            | Type     | Description                                                                      |
|------------------|----------|----------------------------------------------------------------------------------|
| `dragSource`     | `bool`   | The mouse can pick the widget up (the row under the mouse for a list)            |
| `dropTarget`     | `bool`   | Something dragged can be dropped on the widget                                   |
| `payload`        | `string` | Text a drag from the widget carries and draws at the mouse (its name when empty) |
| `accepts`        | `string` | Payload a target takes (empty takes every payload)                               |
| `onDropCallback` | `string` | Lua function called on a target after a drop (`_drop_*`, `_drag_row`)            |
| `ghostColor`     | `vec4`   | Colour of the box drawn at the mouse during a drag                               |

#### UiPlot

Line series over axes: a background, a grid and tick labels on both axes, the lines (clipped to the axes, so a fixed
range may cut them) and a legend. A script fills it (`ui.plot_add_series`, `ui.plot_set_points`, `ui.plot_add_point`),
a scene may ship some series. With `maxPoints` a value added each frame draws a scrolling curve. A degenerate or empty
range is widened so the axes always have a length.

| Field                    | Type     | Description                                                                          |
|--------------------------|----------|--------------------------------------------------------------------------------------|
| `series`                 | `list`   | `{name, color, width, points}` of each line, the points a flat list `x1, y1, x2, y2` |
| `autoRange`              | `bool`   | The axes follow the points; off, `xRange` and `yRange` frame the plot                |
| `xRange`, `yRange`       | `vec2`   | Range of each axis when `autoRange` is off                                           |
| `xTicks`, `yTicks`       | `uint`   | Labelled intervals of each axis                                                      |
| `xLabel`, `yLabel`       | `string` | Titles of the axes (empty for none)                                                  |
| `fontSize`               | `float`  | Font size of the labels, in reference pixels                                         |
| `showGrid`, `showLegend` | `bool`   | Draw the grid lines and the legend of the lines                                      |
| `maxPoints`              | `uint`   | Points kept per line, the oldest dropped first (0 keeps them all)                    |
| `backgroundColor`        | `vec4`   | Colour of the background                                                             |
| `axisColor`, `gridColor` | `vec4`   | Colour of the axes and of the grid lines                                             |
| `textColor`              | `vec4`   | Colour of the labels and of the legend                                               |

#### UiLine {#uiline}

A polyline drawn by the HUD pass: links and arrows between widgets, a leader line from a window to a part of a vessel.
Its points are in reference pixels from the top-left corner of its `UiRect` (fractions of its size with `normalized`),
so the line moves, scales and turns with its widget. A solid line has square caps; a dashed one runs its pattern on
across the corners. Either end may attach to another widget of the same HUD (a point of its laid out rectangle) or to
an entity of the world (a point of its frame, projected as a [UiRect follow](#uirect-follow)): it replaces the first or
the last point, or is added when the line has fewer than two, and follows its target every frame without a script. A
line whose attached end cannot be placed (a hidden widget, an entity behind the camera) is not drawn.

| Field                      | Type     | Description                                                                   |
|----------------------------|----------|-------------------------------------------------------------------------------|
| `points`                   | `list`   | Flat list `x1, y1, x2, y2, ...`                                               |
| `normalized`               | `bool`   | The points are fractions of the size of the rectangle                         |
| `width`                    | `float`  | Thickness, in reference pixels                                                |
| `color`                    | `vec4`   | Colour of the line and of its arrow heads (the accent of a HUD theme style)   |
| `closed`                   | `bool`   | The last point joins the first                                                |
| `dashLength`, `gapLength`  | `float`  | Dash and gap, in reference pixels; a dash of 0 draws a solid line             |
| `startArrow`, `endArrow`   | `bool`   | Arrow heads at the first and the last point                                   |
| `arrowSize`                | `float`  | Length of an arrow head, in reference pixels                                  |
| `start`, `end`             | `map`    | `attach` (`Widget`, `Entity`), `target` (UUID), `anchor` (widget) or `offset` |

Lua: `ui.set_points`, `ui.get_points`, `ui.line_attach`, `ui.line_detach`, `ui.get_line_path` (the drawn points),
`ui.set_color`.

```yaml
UiLine:
  points: []
  width: 2
  dashLength: 8
  gapLength: 5
  endArrow: true
  start: {attach: Widget, target: 4500000000000000022, anchor: [1, 0.5]}
  end: {attach: Entity, target: 4500000000000000060, offset: [0, 0, 0]}
```

#### HudMarker {#hudmarker}

An icon and a label drawn over a world entity by the HUD pass, with an arrow on the screen edge when the entity is out
of view (see [HUD system](design/hud-system.md#world-markers)). It goes on a world entity, not in a canvas.

| Field                | Type      | Description                                                         |
|----------------------|-----------|---------------------------------------------------------------------|
| `enabled`            | `bool`    | Whether the marker is drawn                                         |
| `icon`               | `texture` | Icon; a diamond of `color` when absent                              |
| `color`              | `vec4`    | Colour multiplied with the icon, also the colour of the edge arrow  |
| `size`               | `vec2`    | Size of the icon, in reference pixels                               |
| `offset`             | `vec3`    | Anchor relative to the entity origin, in world units                |
| `label`              | `string`  | Text under the icon                                                 |
| `labelColor`         | `vec4`    | Colour of the label                                                 |
| `fontSize`           | `float`   | Font size of the label, in reference pixels                         |
| `showDistance`       | `bool`    | Append the distance to the player (else the camera), e.g. `12m`    |
| `maxDistance`        | `float`   | Hide the marker farther than this distance; 0 never hides it        |
| `offscreenIndicator` | `bool`    | Keep the marker on the screen edge with an arrow when out of view   |
| `edgeMargin`         | `float`   | Distance between an edge marker and the border, in reference pixels |
| `arrow`              | `texture` | Edge arrow sprite pointing right; a chevron of `color` when absent  |

```yaml
HudMarker:
  enabled: false
  color: [1, 0.8, 0.2, 1]
  size: [24, 24]
  offset: [0, 0, 1]
  label: Exit
  showDistance: true
  offscreenIndicator: true
  edgeMargin: 32
```

### Prefab Components

#### PrefabLink

| Field                  | Type                   | YAML Key     | Description                                     |
|------------------------|------------------------|--------------|-------------------------------------------------|
| `prefabAssetPath`      | `string`               | `PrefabLink` | Relative path to the `.owlprefab` source file   |
| `syncedVersion`        | `uint32_t`             | —            | Prefab version when last synced                 |
| `uuidMapping`          | `vector<UuidMapEntry>` | —            | Instance UUID ↔ canonical UUID pairs            |
| `overriddenComponents` | `vector<string>`       | `overrides`  | Per-component override keys preserved on update |

On the root entity of a prefab instance only; children are tracked through `uuidMapping`
([Prefabs in Owl Nest](editor_scene.md#prefabs)).

An override key is `canonicalUUID:ComponentKey` (e.g. `5100000000000000003:AnimatedSpriteRenderer`).
A listed component keeps its instance state on update, whether it was modified, added or removed.

#### Updating an instance

`PrefabSerializer::applyToInstance()` updates the instance **in place**: entities are matched through
`uuidMapping` and rewritten with `SceneSerializer::applyEntityFromString()`, so handles, UUIDs and the
instance hierarchy survive.

| Element                            | On update                                             |
|------------------------------------|-------------------------------------------------------|
| Transform of the instance root     | Always kept: the placement is an implicit override    |
| Overridden component               | Kept as on the instance (modified, added or removed)  |
| Any other component (incl. `Tag`)  | Taken from the prefab, added or removed to match it   |
| Entity new in the prefab           | Created under its mapped parent, added to the mapping |
| Mapped entity gone from the prefab | Destroyed; its children move to the grandparent       |
| Entity added to the instance only  | Kept where it is                                      |

`revertInstance()` clears every override then updates: only the root placement and the entities added to
the instance only are kept. `revertComponent()` reverts a single component and clears its override.
`recordOverrides()` compares an entity with its state before an edit and marks the changed components;
`findInstanceRoot()` finds the instance an entity belongs to.

#### Prefabs written by the game {#user-prefabs}

A running game writes an entity subtree as a prefab of its own with `SaveManager::writePrefab` (Lua
`save.write_prefab(entity, name)`): a built contraption, a decorated room, a creature the player designed. The file goes
to `games/<game>/prefabs/<name>.owlprefab` of the [user directory](architecture.md#architecture-user-directory), next to
the saves, through `PrefabSerializer::serializeDetached`: its root has no parent and the world placement of the entity,
the prefab links of the subtree are left out, and the entity references between its members follow the copies when
it is spawned. The name is 1 to 64 letters, digits, `_` or `-`, so a file never leaves that folder. The prefab is
named `user://prefabs/<name>.owlprefab`, the path `scene.spawn_prefab` takes; `SaveManager::listPrefabs` and
`deletePrefab` (`save.list_prefabs`, `save.delete_prefab`) list and remove them. The export packs none of them.

## Transform Hierarchy

Entities support parent-child relationships via the `Hierarchy` component.

### World Transform

`Transform` is **local**; the world transform walks the parent chain:

```
worldTransform = parentWorldTransform * localTransform
```

- Roots (`parentId == 0`) have local = world. No depth limit; a chain longer than the entity count (a loop in
  corrupted data) is reported and falls back to the local transform.
- World matrices live in a dense per-entity cache with no write hook: an entry is reused while its local transform,
  its parent and the parent's world are unchanged (a few compares per level), else recomposed with its descendants.
  Direct `Transform` writes, reparenting and destruction are therefore always seen.
- Once per frame `Scene::prepareWorldTransforms()` checks every entity (parents first) and computes the inherited
  visibility in the same pass; `Renderer2D` uploads the result (`getWorldMatrices()`, indexed by `getWorldIndex()`)
  as `sceneWorlds[]` ([Renderer](renderer.md#renderer2d)).

### Visibility Inheritance

An entity with a hidden ancestor is hidden: `Scene::isEffectivelyVisible()` reads what the last
`prepareWorldTransforms()` computed for both modes (one walk in total), and walks the chain only when a visibility or
the hierarchy changed since. `Scene::setVisible(entity, visible, editorMode)` changes a flag in place and tells the
scene; adding, replacing or removing a `Visibility` or a `Hierarchy` tells it through the registry, and code that edits
either in place (the inspector, a parent link written by hand) calls `Scene::markVisibilityChanged()`.

### Hierarchy Operations

| Operation                | Behaviour                                                                        |
|--------------------------|----------------------------------------------------------------------------------|
| **Set parent**           | Cycle check at any depth, local transform recomputed to preserve world position  |
| **Unparent**             | Entity becomes root, world transform stored as new local                         |
| **Delete entity**        | Children reparented to grandparent in its sibling slot; world position preserved |
| **Delete with children** | Cascade delete of entire subtree                                                 |
| **Duplicate entity**     | Duplicate is a root entity with no children                                      |
| **Duplicate subtree**    | Recursive duplicate with new UUIDs and correct parent references                 |

### Reference frames {#frames}

A double steps by 2 m at 10<sup>16</sup> m (a star 1 light year away): a position measured from the origin of the
universe is too coarse for a bullet or a mooring. A **frame** is an entity with a `Frame` component (YAML key `Frame`,
`origin: [x, y, z]` in double, `radius`, `enabled`): a star system, with a double-precision origin of its own. The
`WorldPosition` of an entity carries the frame it is measured from (`frame: <entity uuid>`, 0 for the universe), so an
entity of a system keeps a double next to the origin of its system, and only the distance between two systems is a
big number.

The scene has one **active frame** (`ActiveFrame:` key, `Scene::setActiveFrame`, Lua `scene.set_active_frame(frame,
[x, y, z])`, command `scene.set_active_frame`, *Active Frame* in the *World Origin* section of *Scene Settings*): the
world origin, the floating origin and the physics are expressed in it. The roots with a `WorldPosition` are placed
again relative to it (`position + frame offset - world origin`, in double, then a float): an entity of the active frame
has the exact transform it always had, the entities of the other systems are placed by the distance of the frames,
far away. Switching never rewrites a stored position, so going from a system to another and back loses nothing. The
optional `x, y, z` is where the new world origin stands in the new frame (the player's position); without it the
origin stays at the same physical point. Entities without a `WorldPosition` keep their `Transform`.

The physics of the scene follows the frame: the world is built again from the bodies of the new frame, the dynamic
ones keeping their velocity; the bodies of the other frames are not simulated (they get no Jolt body, and lose their
velocity), so a ship that leaves its system is handed to the next one with `transform.set_frame`.
`Scene::convertPosition(position, from, to)` (Lua `scene.convert_position(x, y, z, from, to)`) expresses a position
of one frame in another, with the precision of a double at the distance of the frames; `transform.set_frame(id,
frame)` converts the stored position of an entity and changes its frame (an entity added with a `WorldPosition` joins
the active frame). `transform.get_frame` and `scene.get_active_frame` read them.

### World positions and floating origin {#world-positions}

A float translation steps by 8 mm at 100 km and by 1 m at 10 000 km. For far worlds, a root entity carries a
`WorldPosition` (YAML key `WorldPosition`, `position: [x, y, z]` in double): its position in the world. Its
`Transform` translation is then its position relative to the scene's world origin (`Scene::getWorldOrigin()`), the
one the renderer and the physics see ([Large worlds](design/large-worlds.md)).

| Change                                   | Effect                                                                 |
|------------------------------------------|------------------------------------------------------------------------|
| `WorldPosition` added                    | Takes the entity's place: origin + translation                         |
| `Transform` moved (gameplay, gizmo)      | `position` = origin + translation                                      |
| `position` edited (inspector, file)      | Translation = `position` − origin                                      |
| `Scene::shiftWorldOrigin(origin)`        | Roots with a `WorldPosition` placed again from it, other roots shifted |

`Scene::syncWorldPositions()` applies the first rows: in the editor every frame, in Play at start and in the
`owl.floating_origin` system. When the scene's floating origin is enabled (`FloatingOrigin:` key, Scene Settings),
that system moves the origin onto the primary camera once the camera is farther than `shiftRadius` (2000 by default)
from it; the origin itself is saved with the scene. A child keeps its local transform and follows its parent. A scene
without a camera keeps its origin: a body far from it loses the precision of its float position (a metre at
10 000 km), so a headless run gives the scene a camera that follows the body (`test/unit/scenarios/vehicle_*.owltest`).

The floating origin serves the primary camera. A camera with a `RenderTarget` more than 10 km from the origin (a map
camera by a far planet) draws relative to its own eye instead: the transforms of the entities it draws are rebuilt
from the double position of their root (`WorldPosition`, else the origin plus the translation) minus that eye, the
lights, planets, planet surface objects and world-space polylines are placed the same way, so a body a few metres
from that camera stays where it is, not on the float step of its distance. Particles and trails, simulated in the float space of the scene, are
drawn from the eye moved there.

A shift keeps the running simulation going where it was:

| What                                            | How it follows the shift                                                                     |
|-------------------------------------------------|----------------------------------------------------------------------------------------------|
| Physics bodies (`PhysicCommand::shiftOrigin`)   | Moved back with their two interpolated poses, in z too in space; velocities, contacts kept   |
| `Oscillator`, `Patrol`, `LightFlicker`, `Drift` | Rest positions and waypoints moved back; a drift keeps its camera parallax                   |
| Sound listener and sources                      | Placed each frame from the transforms, after the shift                                       |
| Navigation grids                                | Relative to their tilemap entity                                                             |
| `NavMeshVolume`, `NavAgent`, `NavObstacle`      | Baked corners, goal, path and last position moved back (any entity, child or root)           |
| `WalkAgent`, `SteeringAgent`                    | Path, `targetPoint` and the last target position moved back; the formation slot stays        |
| Behaviour trees                                 | Walk goals and the vector keys a node reads as a point (distance, move to, steer) moved back |

Scripts read and place an entity in the world in double with `transform.get_world_position` and
`transform.set_world_position`, and read the origin with `scene.get_world_origin` ([Lua API](lua-api.md)). The
Engine Demo far orbit (`far_orbit.owl`) shows a station one astronomical unit away, flown with a `ShipController`, and a
ruler of beads 20 cm apart by the debris.

### Physics and Hierarchy

Physics bodies (Jolt) operate in **world space** independently of the scene hierarchy.
See [Physics > Hierarchy Interaction](physics.md) for details.

## Scene Serialization

`SceneSerializer` handles YAML I/O:

| Method                              | Description                                  |
|-------------------------------------|----------------------------------------------|
| `serialize(path)`                   | Write scene to `.owl` file, atomically       |
| `deserialize(path)`                 | Read scene from file                         |
| `deserializeFromBuffer(data, name)` | Read from memory (pack file)                 |
| `parseBuffer(data, name)`           | Parse YAML only (worker thread)              |
| `applyParsed(parsed)`               | Create the entities of a parsed scene (main) |

### Asset references {#scene-asset-references}

An asset field (`mesh`, `material`, `parent`, `hdri`, `scriptPath`, `tilesetPath`, `tilemapPath`, `prefabAssetPath`,
`atlasPath`, `soundAsset`, `LevelName`, the scene `Hud`, the `VoxelWorld` tileset, texture maps) is written
`gid:<16 hex>:<path hint>`: a GUID the project knows resolves to the file's current path, an unknown one to the
hint. A plain path, `nam:` and `pat:` still load. The Lua functions taking an asset path (`set_mesh`, `set_material`,
`load_scene`, `sound.play`, `spawn_prefab`, `ui.set_image`) accept a `gid:` reference too. See
[Content pipeline](design/content-pipeline.md#content-pipeline-cook).

```mermaid
flowchart LR
    F[".owl file or pack entry"] --> P["parseBuffer<br/>worker thread"]
    P --> V["upgradeDocument<br/>FormatVersion, migrations"]
    V --> A["applyParsed<br/>main thread: entities, components"]
    A --> R["rebuildHierarchyChildren<br/>repairs: UUIDs, parents, cycles"]
    V -->|error| X["SceneLoadError,<br/>scene left as it was"]
    A -->|error| X
```

A level a teleport asks for (`Scene::teleportRequest`, `scene.load_scene`, `scene.transition_to`) loads through
`scene::LevelLoader`, in the runner and in the editor alike, and the loader goes through the `scene::ScenePreload` of
the engine context (`EngineContext::getScenePreload`); a level that cannot be read or loaded leaves the running one
playing. A request that applies the mods mounts them first.

`ScenePreload::start(level, scheduler)` (Lua `scene.preload(level)`) loads a level while the current one keeps
running, so the switch to it stalls no frame:

1. a worker reads the file (pack first, then the asset folders), migrates and parses it;
2. in the scheduler's frame (main thread, as any termination callback) the entities are created into a scene of their
   own, not started; their textures decode on the workers and are uploaded by the main thread (the async texture
   path);
3. the height map of each `Planet` is evaluated on a worker of its own (`component::buildPlanetSurface`, its PCG
   graph) and handed to the planet (`Planet::adoptSurface`, refused when the planet changed since), so its first
   frame finds its surface built; the mesh files of the `MeshRenderer` components and of the planet scatter are read
   on the workers too (`MeshCache::prepare`, `MeshCache::adopt`);
4. in a host that calls `ScenePreload::stepWarmUp` in its frames (`setWarmUp`, the game runner), the level is drawn off
   screen, HUD included (`Scene::warmUp`), until two draws in a row find everything made. With Vulkan its graphics
   pipelines are created on the workers meanwhile ([Pipelines on the workers](renderer.md#renderer-pipelines-on-workers)),
   and the images of the planet layers are decoded there; the warm-up waits for them, 30 seconds at most. The stage is
   `Warming`.

`getProgress()` (Lua `scene.get_load_progress()`) grows from 0 to 1 evenly and never goes back, 1 when `isReady()`. A level
loaded before is timed by the stages of its last complete load: each stage has the share of its time, and a running stage
counts the time spent over its last time, at most 0.95 of its share. A first load takes fixed shares, Reading 0.1, Building
0.6 (0.9 without warm-up) and Warming 0.3: Building weighs a planet 20, a mesh 4 and a texture 1, Warming gives 80 % to the
pipelines no longer pending against the most seen and 20 % to the draws. `LevelLoader::start` takes the preload of the level it
is asked for as it is (ready or still running) and `poll` returns it once ready, with the game state and the
`Persistent` entities of the running level; a load of another level replaces the preload. Only one level is preloaded
at a time. While the loader waits, the screen transition stays in its `Loading` phase
(`ScreenTransition::setLoadPending`): the next level is never revealed before it exists. In a scenario the workers are
finished before every frame, so a preload is ready one frame after it starts.

A transition may show a **loading screen**: a scene (`.owl`) or a HUD (`.owlhud`) drawn and updated while the next
level loads. `scene.transition_to(path, {loading = "huds/loading.owlhud"})` names one; without it the transition takes
the `LoadingScreen:` key of the scene starting it (Scene Settings, *Transition* section, command
`scene.set_loading_screen`). The host runs it through `scene::LoadingScreen`: read when the transition enters its
`Loading` phase, started (its scripts run, a HUD's `SceneScript` included, and read `scene.get_load_progress()`),
updated and drawn over the frame for as long as the phase lasts, then stopped; the transition draws no cover of its own
meanwhile. A HUD has no camera: the HUD pass draws its canvases. A screen that cannot be read is logged as an error
and the plain cover is drawn. The export packs the loading screen of every scene and any `.owlhud` a script names.

The loading calls return a `SceneLoadResult` (`owl::expected<void, SceneLoadError>`); `describe(error)` gives a
readable reason.

| `SceneLoadError`       | Cause                                                             |
|------------------------|-------------------------------------------------------------------|
| `FileUnreadable`       | The file does not exist or cannot be read                         |
| `InvalidYaml`          | The data is not YAML                                              |
| `NotAScene`            | No `Scene` key, or `Entities` is not a list                       |
| `InvalidEntity`        | An entity has no scalar `Entity` id, or a field of the wrong type |
| `InvalidFormatVersion` | `FormatVersion` is not a positive integer                         |
| `NewerFormatVersion`   | The file was created by a newer version of Owl Engine             |
| `MigrationFailed`      | A migration step could not convert the file to the current format |

A failed load removes the entities it had already created: the target scene is left as it was.
Recoverable corruption is repaired with a warning instead of failing the load:

- a duplicated (or null) entity UUID gets a fresh one, the first entity keeps the original;
- an entity whose parent does not exist moves to the root;
- a hierarchy cycle (including an entity parented to itself) is cut, one entity of the cycle
  becoming a root, so duplication and cascade deletion always terminate.

### YAML Format

```yaml
Scene: My Scene
FormatVersion: 1
Entities:
  - Entity: 12345678
    Tag:
      tag: Platform
    Transform:
      translation: [0, -2, 0]
      rotation: [0, 0, 0]
      scale: [10, 0.5, 1]
    SpriteRenderer:
      color: [0.5, 0.5, 0.5, 1]
      tilingFactor: 1
      texture: nam:platform_texture
    PhysicBody:
      type: Static
      fixedRotation: false
      colliderSize: [1, 1, 1]
      density: 1
      restitution: 0
      friction: 0.5
    Hierarchy:
      parentId: 0
```

A scene with a floating origin adds, before `Entities:`:

```yaml
FloatingOrigin:
  enabled: true
  shiftRadius: 2000
  origin: [149600000000, 0, 0]
```

A scene with its own mix (Mixer panel) adds `Mixer:` with the Doppler factor and the volume, mute and solo of each bus
([Mixer](sound.md#sound-mixer)).

A scene with a world partition adds, before `Entities:`, the cells streamed in Play by the `owl.world_streaming` system
([World partition](world_partition.md)):

```yaml
WorldPartition:
  enabled: true
  cellSize: 500
  loadRadius: 600
  unloadRadius: 900
  cells:
    - {coords: [0, 0, -1], scene: scenes/cells/debris_a.owl}
```

Components are written in the order of `EngineComponents`. `Hierarchy` stores only `parentId`; children are
rebuilt by `Scene::rebuildHierarchyChildren()`, which also performs the repairs above.

### Format versions and migrations

Every file the engine writes carries a root `FormatVersion` integer:

| File                                | Format descriptor                              |
|-------------------------------------|------------------------------------------------|
| `.owl` scene                        | `SceneSerializer::format()`                    |
| `.owlprefab` prefab                 | `PrefabSerializer::format()`                   |
| `.owl_save` save                    | `SaveManager::format()`                        |
| `.owltileset` tileset               | `Tileset::format()`                            |
| `.owltilemap` tilemap               | `TilemapAsset::format()`                       |
| `.owlanim` animation clip           | `AnimationClip::format()`                      |
| `.owlvoxstruct` structure           | `data::voxel::VoxelStructure::format()`        |
| `.owlflow` node graph               | `gui::widgets::NodeCanvasSerializer::format()` |
| `settings.yml`, `game_settings.yml` | `SettingsManager::format()`                    |
| `owl_project.yml` (Owl Nest)        | `nest::Project::format()`                      |

Scenes are at version 7, prefabs at version 6 (they share the first five steps):

| Step  | Migration                 | Effect                                                                                                                                                                                              |
|-------|---------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| 1 → 2 | `bindEntityLinksByName`   | A name-only `EntityLink` gets the UUID of the first entity with that tag                                                                                                                            |
| 2 → 3 | `centreLegacyUiText`      | A `UiText` without `horizontalAlignment` gets the centred layout it was drawn with                                                                                                                  |
| 3 → 4 | `convertLegacyHudLayout`  | A Y-up `UiRect` moves to the Y-down layout, an older `Canvas` to `ConstantPixels`                                                                                                                   |
| 4 → 5 | `dropUiRendererTag`       | `RendererTag: ui` leaves canvases and widgets, drawn by the HUD pass whatever their tag                                                                                                             |
| 5 → 6 | `convertToPhysicalLights` | Light and Environment factors become physical values that look the same at EV100 15: directional × π·1.2·2^15 lux, point × 4π²·1.2·2^15 lm, spot × π²·1.2·2^15 lm, Environment × 1.2·2^15 nits      |
| 6 → 7 | `moveCameraSceneScript`   | The script of the primary camera moves to the scene's `SceneScript` key when its source (found in the asset folders or next to the scene) never names `entity_id`; a script that is not found stays |

Tilemaps are at version 3 ([Tilemap storage](#tilemap-storage)). The prefab `Version` key is something else: it
counts the edits of one prefab (a save whose entities differ from the file's takes the next one,
`PrefabSerializer::nextVersion`) and feeds `PrefabLink::syncedVersion`; `PrefabSerializer::isOutdated` tells an
instance synced with an older version. A save embeds its scene with the scene's own
`FormatVersion`, and a `TilemapCells` list: the grid and the binary payload of each tilemap whose cells differ from
its `.owltilemap` file, put back by `SaveManager::restoreTilemapCells` once the tilemaps are resolved, before
`onStartRuntime()` builds their colliders.

On load, `core::upgradeDocument` (or `upgradeYamlDocument` inside the engine) reads the version:

```mermaid
flowchart LR
    A[FormatVersion] -->|absent| B[version 1]
    A -->|not a positive integer| E1[InvalidVersion]
    A -->|greater than current| E2[NewerVersion: created by a newer Owl Engine]
    A -->|lower than current| M[migrations v to v+1 ... current]
    B --> M
    M -->|a step fails or throws| E3[MigrationFailed]
    M --> OK[document at the current version]
```

A refused file is never partially loaded: the scene, prefab instance, project or settings stay as they were.

A `core::DocumentFormat` is a name plus an ordered list of `core::MigrationStep`:
`migrations[i]` upgrades version `i + 1` to `i + 2`, so the current version is always
`migrations.size() + 1` and adding a migration is what bumps the version. To change a format:

1. Write a step `auto migrateV1toV2(const core::Serializer& ioDocument) -> bool` in the format's
   `.cpp`. It edits the YAML root in place (`ioDocument.getImpl()->document`), logs and returns false
   when it cannot convert, and never touches `FormatVersion`.
2. Append it to the format's migration array (`g_sceneMigrations` in `SceneSerializer.cpp`, ...).
3. Change the writer to the new layout; it stamps the new version through `emitFormatVersion`.
4. Keep an old-version file as a test fixture and check it loads through the migration.

Every document is read and written with rapidyaml: `core::YamlDocument` parses a text (or a tree stored in binary)
and `core::YamlNode` reads it, `core::YamlRef` edits it in place (the migration steps), `core::YamlEmitter` writes
straight into a tree, turned into text only when a file is written. A scene or a prefab at the current version, or
at an older one without anything to convert, is read directly; any other is migrated in place in the parsed tree
(`upgradeYamlDocument`) and read from it. A new scene or prefab step must update that shortcut
(`canReadWithoutMigration`).

### Scene script

A scene owns one optional script, the root `SceneScript:` key (`scriptPath` and `properties`, written like a
`LuaScript`), read and written with `Scene::getSceneScript()`. At Play start it is loaded before the entity scripts
and gets `on_create`; each frame and tick it runs `on_update` / `on_tick` before the entity scripts of the
`Scripts` phase; `on_destroy` runs at the end. It has the hooks of an entity script, reaches the world through
`scene.*`, `entity.*`, `ui.*` and the other tables, and has no `entity_id`. The asset scanner packs it like any
script, and a changed `.lua` file reloads it with the entity scripts. Components read their value from `getImpl()->node` and write into `getImpl()->emitter`.

### Atomic writes

Every one of these files is written by `platform::writeFileAtomic(path, content)`: a temporary file in the same
folder, flushed (`fsync`, `_commit` on Windows), renamed over the target. Any failure removes the temporary file,
keeps the previous one, logs and returns a `platform::WriteError` (`false` from the serializers).

### Play copy

Play runs on `Scene::copy()` of the editor scene: components by value, `VoxelWorld` chunks deep-copied (Play edits
never reach the editor scene; chunks still generating are re-queued). The copy keeps the entity and component storage
order of its source, so Play simulates like the runner's loaded scene.

## Teleport System

Cross-scene teleportation goes through a `TeleportRequest` on the scene:

```mermaid
sequenceDiagram
    participant P as Player
    participant T as SceneTrigger (Teleport)
    participant H as Editor / runner
    participant N as Target scene
    P->>T: collides
    T->>T: onTriggered(): TeleportRequest (levelName, targetName, velocity)
    H->>N: load the target scene
    Note over H: the current level stops only once the target loaded,<br/>a missing level logs an error and play goes on
    H->>N: next frame: start runtime, player at the target entity with its velocity
```

`levelName` accepts `victory`, `victory.owl` or `scenes/victory.owl`: `.owl` is appended and the asset directories
are searched, `scenes/` included.

## Render Pipeline

`Scene::render()` iterates component groups in this order:

1. **BackgroundTexture** — first entity only
2. **SpriteRenderer** — `drawQuad()` with texture/colour/tiling
3. **AnimatedSpriteRenderer** — `drawQuad()` with computed UV coordinates
4. **CircleRenderer** — `drawCircle()` with thickness/fade
5. **Text** — `drawString()` with font/colour/kerning, em height from the Y scale

A `RendererVoxel` layer draws the `VoxelWorld` entities instead, a `RendererMesh` layer the `MeshRenderer` ones.

`renderWithStack` updates two spatial indexes (`getMeshSpatialIndex`: `MeshRenderer` entities; `getSpriteSpatialIndex`:
`SpriteRenderer` and `AnimatedSpriteRenderer` entities), loose octrees refiled only when the world matrix or the mesh
changes. The mesh pass and the 2D sprite loop skip the entities outside the frustum of the current renderer
view-projection, keeping the submission order; `getCullingStatistics()` reports the counts.

Every primitive carries its world z as sort key (depth first, then type, then submission order), so a circle under a
sprite (lower z) draws under it, whatever the group (`Renderer2D` draw order, see
[Renderer](renderer.md#renderer2d)).

`isEffectivelyVisible()` and `getWorldTransform()` hit the per-pass caches below, so the component groups do not
repeat the parent-chain walk.

### Per-pass Caches

Per-update-tick caches shared by the component-group scans of a frame:

| Cache                            | Key                      | Gated by                                                      | Cleared at                   |
|----------------------------------|--------------------------|---------------------------------------------------------------|------------------------------|
| Visibility in `m_worldNodes`     | entity index, both modes | no visibility nor hierarchy change since the last prepare     | At the next prepare          |
| `m_layerContentCacheFirst`       | layer name               | `m_inUpdatePass`                                              | After mutators               |
| `m_layerContentCacheNotFirst`    | layer name               | `m_inUpdatePass`                                              | After mutators               |
| World matrices in `m_worldNodes` | entity index             | checked per read, trusted while `m_worldTransformCacheActive` | Never (recomposed on change) |
| `m_tilemapAssetsDirty` flag      | scene-wide               | (own gate)                                                    | After resolve                |

`onUpdateRuntime` arms them only after the mutating phases (scripts, physics, entity links, triggers), so their
changes show in the same frame. `onComponentAdded<Tilemap | RaycastDoor | RaycastPushWall>` and the public
`Scene::invalidateTilemapAssets()` (inspector path edits) set the `resolveAllTilemapAssets` dirty flag.
