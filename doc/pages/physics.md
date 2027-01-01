# Physics {#page-physics}

[TOC]

**Level:** Confirmed. **Read first:** [Scene and Components](scene.md).

This page describes the Owl Engine physics system: rigid bodies, the scene lifecycle and gameplay code.

## Overview

Owl Engine provides 2D and 3D rigid-body physics with [Jolt Physics](https://github.com/jrouwe/JoltPhysics) (MIT),
through the `PhysicCommand` static facade and the `PhysicBody` component. Jolt is the only engine: it is cross-platform
deterministic, builds with MinGW, Android and WASM, and offers mutable compound shapes, constraints and state save. 2D
bodies are Jolt bodies locked to the XY plane, so they collide with 3D bodies in the same world. Jolt runs in single
precision (no double-precision build): large worlds go through the floating origin. Each scene owns its Jolt world, so
several scenes simulate side by side. The Lua `physics` table serves 2D and 3D alike: the dimension follows the vector
type. The simulation works in **world space**, independent of the hierarchy ([Physics and Hierarchy](#hierarchy)), and
only in **Play mode**.

## Architecture

The module follows the facade + pimpl pattern of the sound and renderer modules ([Architecture](architecture.md)):

```mermaid
flowchart LR
    Lua["Lua physics.*"] --> PC[PhysicCommand]
    Scene --> PC
    Scene -- owns --> World[PhysicsWorld]
    PC --> World
    World --> JW[JoltWorld]
    PB[PhysicBody Component] --> SB[SceneBody]
    SB --> World
```

| Class                   | Role                                                                               |
|-------------------------|------------------------------------------------------------------------------------|
| `PhysicCommand`         | Static facade: `init` / `destroy` / `frame` / `impulse` / `velocity` / `transform` |
| `PhysicsWorld`          | Private class of one scene: the `JoltWorld`, its body map and solver pool          |
| `SceneBody`             | Data class holding physics properties (type, density, friction, ...)               |
| `component::PhysicBody` | ECS component wrapping a single `SceneBody` instance                               |

`PhysicCommand` holds no state: `init(scene)` creates the `PhysicsWorld` the scene keeps (`Scene::getPhysicsWorld()`)
until `destroy(scene)`, `onEndRuntime()` or its destructor, so nothing dangles. Scene-level calls (`frame`,
`takeCollisionEvents`, `getSettings`...) take the scene, body calls (`impulse`, `getVelocity`...) an entity.

## PhysicBody Component

`PhysicBody` wraps a `SceneBody` (YAML key `PhysicBody`):

| Field         | Type        | Default     | Description                                                     |
|---------------|-------------|-------------|-----------------------------------------------------------------|
| type          | `BodyType`  | `Dynamic`   | How Jolt treats the body (see table below)                      |
| dimension     | `Dimension` | `Plane`     | `Plane`: 2D, locked to the XY plane; `Space`: 3D, free in space |
| shape         | `Shape`     | `Box`       | `Box`, `Sphere`, `Capsule`, `Cylinder`, `ConvexHull`, `Mesh`    |
| fixedRotation | `bool`      | `false`     | Lock rotation so the body cannot spin                           |
| colliderSize  | `vec3f`     | `{1, 1, 1}` | Size of the collider, times the entity scale (see below)        |
| sensor        | `bool`      | `false`     | Detects bodies entering it without stopping them (see below)    |
| layer         | `uint8_t`   | `0`         | Collision layer, 0 to 7                                         |
| mask          | `uint8_t`   | `255`       | Layers the body collides with, one bit per layer                |
| density       | `float`     | `1.0`       | Material density, affects mass                                  |
| restitution   | `float`     | `0.0`       | Bounciness coefficient (0 = no bounce, 1 = full)                |
| friction      | `float`     | `0.5`       | Surface friction coefficient                                    |
| gravityScale  | `float`     | `1.0`       | Share of the gravity felt, 0 for none (see [Gravity](#gravity)) |
| gravityFields | `bool`      | `true`      | Feels the `GravitySource` fields; off leaves the world gravity  |
| dragArea      | `float`     | `0`         | Drag coefficient times area, m², slowing it in an `Atmosphere`  |
| anchor        | UUID        | `0`         | Entity a static or kinematic body rides on, 0 for none          |
| freezeAtRest  | `bool`      | `false`     | Leaves the solver at rest on a moving ground ([Rest](#rest))    |
| bodyId        | `uint64_t`  | `0`         | Runtime-only internal id (not serialized)                       |

`bodyId` is assigned by `PhysicCommand::init()` and maps to the Jolt body of the body table.

### BodyType

| Value       | Description                                                        |
|-------------|--------------------------------------------------------------------|
| `Static`    | Immovable body, participates in collision but never moves          |
| `Dynamic`   | Fully simulated body, affected by forces, impulses, and gravity    |
| `Kinematic` | Moved programmatically, not affected by forces but can push others |

### Dimension and Shape

A `Plane` body and a `Space` body live in the same Jolt world and collide with each other: a 3D ball bounces on a 2D
ground. `dimension` and `shape` are written only when they differ from `Plane` and `Box`.

| Shape      | Collider                                                                 | In 2D         |
|------------|--------------------------------------------------------------------------|---------------|
| `Box`      | Box of `colliderSize` (full size)                                        | One unit deep |
| `Sphere`   | Sphere of diameter `colliderSize.x`                                      | A disc        |
| `Capsule`  | Capsule along Y, diameter `colliderSize.x`, full height `colliderSize.y` | A stadium     |
| `Cylinder` | Cylinder along Y, diameter `colliderSize.x`, height `colliderSize.y`     | A rectangle   |

A 2D body weighs `density` times its area, a 3D one `density` times its volume. A 3D body reads and writes the whole
transform: translation and Euler angles (X, then Y, then Z, as `math::Transform` composes them).
A save (`PhysicsSnapshot`) keeps the 3D state of a body: linear and angular velocity (a save writes `vz`, `avx` and
`avy` for a 3D body).

`ConvexHull` and `Mesh` are 3D shapes built from the mesh of the entity's `MeshRenderer`, scaled like the entity:
`ConvexHull` is the hull of the mesh, `Mesh` its triangles, for a static or kinematic body (a dynamic body gets the
hull). Without a mesh the body gets a box and a warning is logged.

### Layers and Sensors {#layers-sensors}

Two bodies collide when each one's `mask` holds the other's `layer`; the inspector shows `mask` as *Collides With*
checkboxes. A `sensor` stops nothing: the bodies entering and leaving it call Lua `on_trigger_enter(other)` and
`on_trigger_exit(other)` on both entities, and queries go through it. A solid body on layer 0 colliding with every
layer (the defaults) writes no YAML key for `sensor`, `layer` or `mask`.

## Physics Lifecycle

```mermaid
stateDiagram-v2
    [*] --> NoWorld
    NoWorld --> Running : init(scene) from onStartRuntime
    Running --> Running : step() per tick, transforms per frame
    Running --> NoWorld : destroy() from onEndRuntime
    state Running {
        [*] --> Body : at init, or at the next step for a PhysicBody added while running
        Body --> [*] : component or entity removed
    }
```

### init(scene)

Called from `Scene::onStartRuntime()`: reads the scene's [physics settings](#fixed-step), creates the Jolt world
(gravity from the [settings](#gravity), its jobs run on the [dedicated executor](#multi-threaded-solver) when several threads are
used), then for each entity with a `PhysicBody` and a `Transform`:

1. a Jolt body at the **world** transform (`Scene::getWorldTransform()`), with its type, locked to the XY plane
   (Jolt's Plane2D degrees of freedom, translation only with `fixedRotation`);
2. a box collider of unit depth scaled by `colliderSize * worldScale` (mass = `density` x area), with `friction`
   and `restitution`; dynamic bodies use linear-cast continuous collision and enhanced internal edge removal, with
   linear and angular damping at 0;
3. the maps `bodyId` → Jolt body and Jolt body → entity UUID.

Collidable tilemaps (one static compound body, the collidable cells merged into rectangles, so a body slides along
a wall without meeting the edge between two cells), raycast doors and pushwalls (kinematic
boxes) get bodies the same way, owned by their entity. Then bodies follow
their components: a `PhysicBody` added while running gets its body at the next `step()`, a copied one never shares
the source's body, and removing the component (or a `Tilemap`, door, pushwall) or its entity destroys the body; a
door or pushwall added while running gets none.

### step() and writeFrameTransforms() {#step}

The `owl.physics` system (phase `Physics`, see [Systems and phases](scene.md#systems)) calls `step(scene)` once per
fixed tick of the scene's simulation clock, and writes the transforms once per frame:

1. **Fixed step** -- one Jolt update of the tick duration (`solverSubSteps` collision steps) (see
   [Fixed Step](#fixed-step)).
2. **Contact events** -- after the step, reads the contact added / removed events of Jolt and
   records the collisions that began (see [Collision Events](#collision-events)); they are dispatched to the
   scripts right after the step.
3. **Capture** -- keeps the body poses of the last two steps.
4. **Sync transforms** -- for each entity with a `PhysicBody`, writes the body position and rotation to the entity's
   `Transform` component: the simulated pose after a tick that is not the frame's last one, the drawn pose (blended
   between the last two steps when interpolation is on, `writeFrameTransforms`) after the last one or, in a frame
   without a tick, in the `Physics` update. If the entity has a parent in the hierarchy, the world position is
   converted back to **local space** using the inverse of the parent's world transform.

`frame(scene, timestep)` does the same outside the systems (benchmarks, tests): advance the clock, step, write.

### destroy()

Called from `Scene::onEndRuntime()`: destroys the world and the body map; `isInitialized()` is then `false`.

## Fixed Step {#fixed-step}

The world advances one step per tick of the scene's **simulation clock** (`Scene::getSimulationClock()`,
`scene::SimulationClock`), whatever the frame rate: the result of a simulation depends only on the number of ticks,
not on how frames are cut. The tick rate is a project setting (`simulation:` in `owl_project.yml`, see
[Fixed simulation tick](scene.md#fixed-tick)); at the default 60 Hz a frame of 40 ms runs two steps and keeps
6.7 ms, a frame of 4 ms runs none and only moves the interpolated transforms.

| Setting          | Default     | Range    | Meaning                                                                 |
|------------------|-------------|----------|-------------------------------------------------------------------------|
| `solverSubSteps` | `2`         | 1 to 16  | Jolt collision steps inside one step                                    |
| `interpolate`    | `true`      |          | Draw the transforms blended between the last two steps                  |
| `workerCount`    | `0`         | 0 to 32  | Solver threads: 0 automatic, 1 single-threaded (see below)              |
| `gravity`        | `0 -9.81 0` | max 1000 | World gravity of every dynamic body, per axis ([Gravity](#gravity))     |
| `railsTimeScale` | `8`         | 1 to 64  | Time scale above which the bodies go on rails ([Time Warp](#time-warp)) |
| `velocitySteps`  | `10`        | 1 to 64  | Velocity iterations of the solver: more keep long chains of joints stiff |
| `positionSteps`  | `2`         | 1 to 64  | Position iterations of the solver, against the drift of the joints      |

The settings belong to the scene (`Scene::getPhysicsSettings()`, `physics::PhysicsSettings`) and are saved in the
scene file only when they differ from the defaults:

```yaml
Scene: untitled
Physics:
  solverSubSteps: 3
  interpolate: true
  workerCount: 0
  gravity: [0, -9.81, 0]
  railsTimeScale: 8
  velocitySteps: 10
  positionSteps: 2
Entities: ...
```

The `tickRate` and `maxStepsPerFrame` keys a scene may still carry are ignored with a warning: the project's
tick rate and tick bound replace them. In Owl Nest the settings are edited in the **Physics** section of the *Scene
Settings* panel (undoable, through the `scene.set_physics_settings` command; `solverSubSteps` is labelled *Collision Steps*, `railsTimeScale` *Rails Time Scale*, `velocitySteps` and `positionSteps` *Velocity* and *Position Iterations*), the tick rate in *Project Settings*; they are read when Play starts.

- **Step bound.** A long frame (synchronous load, window drag) runs `maxTicksPerFrame` ticks and drops the rest:
  the game slows down for that frame instead of stalling under an ever larger backlog (spiral of death), and no
  single step grows large enough to tunnel or explode contacts.
- **Interpolation.** With `interpolate` on, `Transform` shows the pose between the last two steps, by the
  fraction of a tick left in the clock (`SimulationClock::getAlpha()`, `PhysicCommand::getInterpolationAlpha(scene)`):
  motion is smooth at any frame rate, at the cost of up to one step of display latency. Jolt stays the authority:
  velocities, impulses and `getVelocity` act on the simulated state. `setTransform` (teleport) moves both poses by the
  same offset, so a teleport is never blended across. Before the scripts, the `owl.physics_poses` system writes the
  simulated poses back into the transforms: gameplay code reads the simulation and only the drawing sees the blend.
  A script places what follows a moving body (a camera, a plume, a rig) in `on_late_update(dt)`, run after the
  physics with the transforms holding the drawn poses (`owl.scripts_late`), so it does not shake against the blend;
  Lua `physics.get_interpolation_alpha()` gives the blend.
  `SaveManager::save` calls `PhysicCommand::syncSimulatedTransforms(scene)` first, so a save stores the simulated
  positions that match its velocity snapshots.
- **Input.** `on_update` and `Player::parseInputs` run once per frame, before the frame's ticks: an impulse applied
  there lands before the frame's first step. Code that must run with the simulation, once per step, goes in
  `on_tick` (Lua) or a system's `tick` function.

```mermaid
sequenceDiagram
    participant S as Scene::onUpdateRuntime
    participant C as SimulationClock
    participant P as PhysicCommand
    participant B as Jolt
    S->>C: advance(dt)
    C-->>S: n ticks (at most maxTicksPerFrame), alpha = leftover / tick
    loop n ticks
        S->>P: step(scene)
        P->>B: update(1 / tickRate, solverSubSteps)
        P->>B: contact events
        S->>S: dispatchCollisionEvents
    end
    P-->>S: Transform = blend(previous, current, alpha)
```

## Multi-threaded Solver {#multi-threaded-solver}

Jolt runs its collision and solver jobs on a Taskflow executor (`SolverTaskPool`, private to the engine).

- **Worker count.** `workerCount = 1` keeps the single-threaded path (no task pool). `0` (automatic) uses
  half the hardware threads, at most 4, but only for worlds of at least 250 dynamic bodies counted at `init()`:
  below that, dispatching the tasks costs as much as it saves. `PhysicCommand::getWorkerCount(scene)` reports the
  count in use.
- **Shared executor.** A world of a scene with a task scheduler (`Scene::getTaskScheduler`, the application's) runs
  on the scheduler's Taskflow workers: one thread pool for the engine. A scene without one (a test, a tool) owns its
  pool. A long scheduler job holding every worker never stalls a step: the stepping thread runs the Jolt jobs of its
  barriers itself, and the ranges of the pose copies no worker took; a world destroyed while its tasks still wait
  for a worker releases them instead of waiting.
- **Reproducibility.** The result does not depend on the worker count: Jolt is built cross-platform deterministic
  (no FMA, `-ffp-contract=off`), so a scene gives the same bits on x86_64 and arm64, on every run and for every
  `workerCount`. Contact events are sorted by body, so their order is the same too. A test freezes the world hash of a
  Jolt scene, the same on x86_64 and arm64.
- **CPU level.** On x86_64 Jolt is built with SSE4.2 and POPCNT, one fixed level with no runtime dispatch (only the
  files that include Jolt are compiled with `-msse4.2 -mpopcnt`); arm64 uses NEON, the Web SIMD128. On an x86_64 CPU
  without them, `PhysicCommand::init` logs a warning (`Physics: Jolt is built with SSE4.2, which this CPU lacks; physics
  disabled.`) and leaves the world uninitialised, so the game runs without physics.

- **Cost.** One step of 1 000 falling 2D boxes costs 1.27 ms on one thread (`owl_bench`, one P-core of an
  i9-13950HX), 0.61 ms with 4 workers; 5 000 boxes 3.5 ms and 2.1 ms. Jolt itself takes 96 % of it (narrow phase
  39 %, velocity solver 32 %, position solver 14 %), the copies of the poses 3 %. One collision step
  (`solverSubSteps: 1`) takes a third off (0.81 ms for 1 000 boxes, 1.31 ms for 5 000 with 4 workers) but changes the
  simulation: worth it for a dense 2D scene that does not need two contact passes per tick.
- **Pose copy.** Above 1 024 bodies, a multi-threaded world also spreads the per-frame copy of the poses to the
  entities over the executor; children of a hierarchy are written afterwards, on the calling thread, since they
  read their parent's world transform.

## Physics API

`PhysicCommand` exposes the following static methods for gameplay code:

| Method                                       | Description                                                                                       |
|----------------------------------------------|---------------------------------------------------------------------------------------------------|
| `init(scene)`                                | Create the Jolt world and bodies from scene                                                       |
| `destroy()`                                  | Destroy the Jolt world and clear all bodies                                                       |
| `isInitialized()`                            | Check if the physics world is active                                                              |
| `step()`                                     | Run one fixed step of the scene's clock                                                           |
| `writeFrameTransforms()`                     | Write the drawn (blended) poses                                                                   |
| `frame(timestep)`                            | Advance the clock, step and sync transforms                                                       |
| `getSettings()`                              | Settings of the running world                                                                     |
| `getLastFrameStepCount()`                    | Steps run before the last transform write                                                         |
| `getWorkerCount()`                           | Solver threads in use (1 = single-threaded)                                                       |
| `getInterpolationAlpha()`                    | Blend factor of the last transform write                                                          |
| `syncSimulatedTransforms()`                  | Write the last step's poses, not blended ones                                                     |
| `shiftOrigin(scene, shift)`                  | Move every body back by a shift of the world origin ([World positions](scene.md#world-positions)) |
| `takeCollisionEvents()`                      | Hand over and clear the collision events (begun and ended)                                        |
| `raycast`, `shapeCast`, `overlap`            | Queries of the world (see [Queries](#queries))                                                    |
| `saveState(scene)`                           | Bytes of the whole simulation, for rewind (see below)                                             |
| `restoreState(scene, bytes)`                 | Put back a saved simulation; refused if the bodies changed                                        |
| `destroyBody(entity)`                        | Remove the entity's bodies (the bodies resting on it wake up)                                     |
| `impulse(entity, vec2f)`                     | Apply a linear impulse to the entity's centre                                                     |
| `getVelocity(entity) -> vec2f`               | Read the entity's current linear velocity                                                         |
| `setVelocity(entity, vec2f)`                 | Override the entity's linear velocity                                                             |
| `setTransform(entity, position, rotation)`   | Teleport the body to a new position and angle                                                     |
| `impulse3D(entity, vec3f)`                   | Impulse in space; a 2D body takes X and Y                                                         |
| `getVelocity3D(entity) -> vec3f`             | Velocity in space (Z is 0 for a 2D body)                                                          |
| `setVelocity3D(entity, vec3f)`               | Velocity in space; a 2D body takes X and Y                                                        |
| `setTransform3D(entity, position, rotation)` | Teleport in space, rotation as Euler angles; a 2D body takes X, Y and Z rotation                  |

Every method returns silently without a world or a `PhysicBody`; `impulse`, `getVelocity` and `setVelocity` skip
static bodies.

`saveState()` holds every body (pose, velocities, sleep), Jolt's contact cache and the touching pairs of the collision
events; after `restoreState()`, the same steps give the same world, bit for bit, and the same `on_collision` calls. It
is the physics part of a rewind or rollback snapshot: the scene's simulation clock and the other components are saved
apart. The bytes belong to the running process (no format version), and a world that gained or lost a body since the
save refuses them.

### Example: applying an impulse from a NativeScript

```c++
#include <physics/PhysicCommand.h>

void MyScript::onUpdate(const owl::core::Timestep& iTimeStep) {
    // `input`: the owl::input::Input instance of the engine context (EngineContext::getInput)
    if (input.isKeyPressed(owl::input::key::Right)) {
        owl::physics::PhysicCommand::impulse(entity, {0.5f, 0.0f});
    }
    if (input.isKeyPressed(owl::input::key::Up)) {
        const auto vel = owl::physics::PhysicCommand::getVelocity(entity);
        if (std::abs(vel.y()) < 0.001f) {
            owl::physics::PhysicCommand::impulse(entity, {0.0f, 1.0f});
        }
    }
}
```

## Coordinates of the calls {#physics-frames}

A position crosses the physics API in one of two frames:

- **Scene coordinates**: the float space of the `Transform` of a root entity and of the solver, relative to the world
  origin (`scene.get_world_origin`, moved by the floating origin, see [World positions](scene.md#world-positions)). A
  body in a [physics region](#regions) is measured from the origin of its region by `getCenterOfMass` and
  `addForceAtPoint`.
- **World coordinates**: doubles, as `transform.get_world_position` gives them: the world origin plus the scene
  coordinates, in the active frame.

| Frame             | Lua calls                                                                                                                                                                                                                           |
|-------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Scene coordinates | `set_transform`, `get_gravity`, `predict_trajectory`, `raycast`, `raycast_3d`, `circle_cast`, `box_cast`, `sphere_cast`, `overlap_circle`, `overlap_box`, `overlap_sphere`, `add_force_at`, `add_force_at_3d`, `get_center_of_mass` |
| World coordinates | `get_world_center_of_mass`, `add_force_at_world`, `get_atmosphere`, `get_fluid`, `get_orbit_path`, `get_rails_orbit` (`position`), `transform.get_world_position`, `scene.spawn_prefab`                                             |
| Entity frame      | The anchor of `add_joint`                                                                                                                                                                                                           |

Velocities (`get_velocity`, `get_angular_velocity`, `get_character_velocity`) are along the world axes, the same in
both frames. A script converts a point from one frame to the other with the world origin: a world position is
`scene.get_world_origin()` plus the scene position. `physics.get_world_center_of_mass(id)` and
`physics.add_force_at_world(id, fx, fy, fz, px, py, pz)` (`PhysicCommand::getWorldCenterOfMass`,
`addForceAtWorldPoint`) are the world-coordinate forms of `get_center_of_mass` and `add_force_at_3d`: in double, and
right in a physics region too.

## Collision Events {#collision-events}

A `CollisionEvent` carries `entityA`, `entityB`, `ended` (the pair stopped touching) and `sensor` (one side is a
sensor). A pair begins once and ends when its last contact ends; a pair that ends and begins again within one frame
reports nothing, a destroyed body ends its pairs, and a body falling asleep does not end its contacts (they are
tracked per sub-shape pair and stay dormant until the body wakes elsewhere). Lua receives `on_collision(other)` at the
begin, `on_collision_exit(other)` at the end, and `on_trigger_enter` / `on_trigger_exit` when one side is a sensor.

The contacts themselves, per collider, come from `PhysicCommand::getContacts(scene, entity)` (Lua
`physics.get_contacts(id)`): every contact the entity began during the steps of the last frame, sensors aside, with
the `part` that touched (the entity, or the part of its assembly whose collider it was: a landing leg, a wing tip),
the `other` (a part of another assembly included), the first point of the contact, the normal from the part toward the
other, the closing `speed` along the normal and the `impulse` that stops it for the two masses (rotation aside): damage
per part, a leg that touched down, how hard. A resting contact begins once; `isTouching` tells it still lasts. The
root of an assembly lists the contacts of all its parts.

`step()` turns Jolt contact events into entity-level collisions. Each contact-added event, sorted by body, is resolved to the two
owning entities; Owl Engine counts the touching shape pairs of every entity pair and records a `CollisionEvent`
(`entityA`, `entityB` UUIDs) only when the count goes from 0 to 1. The events gathered since the last
`takeCollisionEvents()` record a pair at most once (with `frame()`, once per frame even if it touches, separates and
touches again within that frame's steps). Contact-removed events decrement the count, so a body
resting on the ground, or a player crossing a tilemap (one body for all its cells), yields one collision,
not one per frame or per cell. `destroyBody()` forgets every pair of the destroyed entity.

The `owl.physics` system calls `Scene::dispatchCollisionEvents()` right after each `step()`: it takes
`PhysicCommand::takeCollisionEvents(scene)` and calls Lua `on_collision(other_id)` on both entities (see
[Lua Scripting](scripting.md)). Entities that are hidden or queued for destruction (`Scene::isPendingDestructionInTree()`)
are skipped, and the check is redone before each call. The events are read from a vector owned by the caller, not
from an EnTT view, and destruction from a callback is deferred to the end of the frame, so a callback cannot
invalidate the dispatch.

```mermaid
sequenceDiagram
    participant S as Scene::onUpdateRuntime
    participant P as PhysicCommand
    participant B as Jolt
    participant L as Lua scripts
    S->>P: frame(scene, dt)
    loop each fixed step of the frame
        P->>B: update
        P->>B: contact events
        P-->>P: pair counts, begun collisions
    end
    S->>P: takeCollisionEvents()
    S->>L: on_collision(other_id) on A, then on B
    S->>S: triggers, render
    S->>S: flushPendingDestructions()
```

## Queries {#queries}

`PhysicCommand::raycast`, `shapeCast` (a `QueryShape` swept along a direction) and `overlap` return the first solid
body met, as a `QueryHit`, or the entities inside a shape. Sensors are ignored. A 2D query runs in the plane z = 0 and
meets 2D bodies and the 3D ones crossing it. Overlaps return entity ids in a fixed order.

| Lua function                                                              | Returns              |
|---------------------------------------------------------------------------|----------------------|
| `physics.raycast`, `physics.raycast_3d`                                   | A hit table or `nil` |
| `physics.circle_cast`, `physics.box_cast`, `physics.sphere_cast`          | A hit table or `nil` |
| `physics.overlap_circle`, `physics.overlap_box`, `physics.overlap_sphere` | A list of entity ids |

The hit is `{entity, x, y, [z], nx, ny, [nz], distance}` (`z` and `nz` in 3D). Each function takes an optional `mask`
of layers to test.

## Planet Terrain {#planet-terrain}

The ground of a `Planet` ([Planets](planets.md#planets-collision)) collides on layer 0 while its `collision` is on. It
has no body of its own: around every dynamic body within reach of the ground (the radius of its bounds plus twice its
motion over a step), the physics builds kinematic triangle-mesh **patches** from the height function, before the solver
step. A patch is a cell of a fixed grid on each cube face, about `collisionPatchSize` metres on a side and
`collisionPatchResolution` quads across, computed in double precision around its middle; a patch nobody asks for goes
after 30 steps. The patches depend on the bodies only, never on the camera nor on the drawn level of detail, and are
built in the order of the planet UUIDs and of the patch keys, so every run gets the same bodies.

- A patch also holds the convex hulls of the surface objects of the colliding `scatter` rules standing in it
  ([Surface objects](planets.md#planets-scatter)), static parts of its body.
- The patches are owned by the planet entity: a body landing gets `on_collision(planet_id)` once, whichever patches it
  touches, and `PhysicCommand::isTouching` sees the pair; a patch going away ends only its own contacts.
- They stand in the frame of the planet entity (its world position and rotation, in double through its
  [`Spin`](scene.md#spin-component)). A planet moved by its `Orbit` or its `Spin` moves them over each step, so the
  ground has the velocity of the planet surface and carries what rests on it by friction; a new patch starts where the
  ground was at the previous step. A planet whose pose changes at two steps in a row by anything else (a script that
  moves a moon on its own clock) moves them the same way, at the speed of its move: a craft sets down on it as on a
  still ground; when it stops, its ground stops at the next step. A single change of pose (a teleport, the editor), and
  every planet during a time warp, places them at once. A move of the world origin shifts them with the other bodies.
- On rails a body lands on the relief, not on the sphere of the `GravitySource`: the step looks along the arc for the
  first time the body meets the ground of the turning planet (coarse samples down to the top of the relief, then a
  march finer than the relief), so a fall that would cross the planet in one warped step stops on its ground. An arc
  whose periapsis stays over the relief, or a step that stays over it at both ends without passing the periapsis, is
  not searched. A body
  resting on the ground when the warp starts stays where it is. A landed body is fixed in the frame of its planet,
  turned with it, and leaves the warp with the velocity of the ground under it. The poses of the bodies are not
  blended between two warped ticks.
- A sleeping body keeps its patches.
- `PhysicCommand::raycast` (Lua `physics.raycast_3d`) with layer 0 in its mask also meets the ground where no patch
  stands: the ray is marched through the shell of the relief in steps of a patch cell, then refined; the hit names the
  planet entity. Shape casts and overlaps meet the patches only.
- `PhysicCommand::getPlanetPatches(scene, planet)` lists the live patches; `physics/PlanetCollision.h` holds the pure
  functions (`selectPlanetPatches`, `buildPlanetPatch`, `castRayOnPlanet`).
- A state saved by `saveState` restores onto the same patches only (`restoreState` needs the same bodies).

## Joints {#joints}

The `PhysicJoint` component (YAML key `PhysicJoint`, inspector *Physics Joint*) links its entity to another body or to
the world:

| Field                     | Used by          | Description                                                                              |
|---------------------------|------------------|------------------------------------------------------------------------------------------|
| Type                      | All              | `Fixed`, `Distance`, `Hinge`, `Slider` or `SixDof`                                       |
| Connected entity          | All              | The other body; none = the world                                                         |
| Anchor                    | All              | Joint point, in the frame of the entity                                                  |
| Connected Anchor          | `Distance`       | Joint point on the connected body                                                        |
| Spring frequency, damping | Distance, SixDof | A spring instead of a rod; the rest-pose spring of a SixDof                              |
| Move X/Y/Z, Turn X/Y/Z    | `SixDof`         | `Free`, `Limited` (lower, upper) or `Locked`, per axis                                   |
| Axis                      | Hinge, Slider    | A 2D hinge turns around Z, a 2D slider stays in the plane                                |
| Limited, lower, upper     | Hinge, Slider    | Angle or position limits                                                                 |
| Motor, speed, force       | Hinge, Slider    | Drives the joint to the speed, up to the force                                           |
| Motor mode, target, gain  | Hinge, Slider    | `Position`: a servo holds the joint at the target (a spring of gain Hz), up to the force |
| Break force, break torque | All              | Load beyond which the joint breaks; 0 never breaks                                       |

The motor has two modes: `Velocity` (the default) runs the joint at the motor speed, `Position` holds it at
`motorTarget`, an angle in radians or a position, with a spring of `motorGain` Hz (critically damped) limited by the
motor force: a servo for a landing leg, a gimbal or a robot arm. Lua `physics.set_joint_target(id, target, [gain])` and
`PhysicCommand::setJointTarget` switch the motor to the position mode and move the target.

A `PhysicJoint` on an entity without a `PhysicBody` joins the body of its nearest ancestor that has one, its anchor in
the frame of its own entity: a body holds as many joints as it has such joint children (a ring docked at three ports,
a four-bar linkage, a hub with several rotors), each authored, selected and edited in Owl Nest as an entity of its own.
Lua `physics.create_joint(id, other_id, kind, x, y, z, [break_force], [break_torque])` adds one in Play: a new child
of the entity holds it, and its id is the handle of the joint for `remove_joint` (which takes the holder away too),
`set_joint_motor`, `get_joint_load` and the other joint calls.

A joint is built once both bodies exist; one whose connected entity has no body is not built and a warning is logged. A jointed group moves
as one with `PhysicCommand::setIslandTransform(entity, position, rotation, velocity)` (Lua
`physics.set_island_transform(id, x, y, z, rx, ry, rz, [vx, vy, vz])`): the bodies joined to the entity through its
joints and theirs (joint holders and assembly parts included) keep their poses relative to it, the joints and servos
their states, and they all take the velocity: a robotic craft placed back from the rails, a station after a rebase of
the frame.
Lua `physics.set_joint_motor(id, speed, [enabled])` drives the motor and `physics.get_joint_position(id)` reads the
hinge angle from the start pose or the slider position, measured on the joint's own entity relative to the connected
body. `physics.add_joint(id, other_id, kind, x, y, z, [break_force], [break_torque])` joins two bodies in Play (kind
`fixed`, `distance`, `hinge` or `slider`, anchored at a point of the entity's frame, `other_id` nil for the world): it
replaces the entity's joint and is built at the next step; `physics.remove_joint(id)` takes it away, the bodies move
apart at the next step (undocking). `physics.get_joint_load(id)` reads the force and the torque
the joint held in the last step, the values its break thresholds are compared with (`PhysicCommand::getJointLoad`). Joints are part of `saveState` / `restoreState`. Owl Nest draws the selected joint in the viewport: anchor
cross, line to the connected body, axis.

A joint with a break force or a break torque breaks when the load it held in a step goes beyond it (the joints are
checked in order, so it is deterministic): the force and the torque the solver applied in the last collision step, the
motor left out. The joint is removed, its `jointId` goes back to 0 and both entities get `on_joint_break(other_id)`
(`other_id` is 0 for the world), then the scene, HUD and mod scripts get `on_joint_break(a, b)` (the entity of the
joint, then the other one); in C++, `PhysicCommand::takeJointBreaks(scene)` lists the breaks with the load they held. A
broken joint is built again only when Play starts again. A long chain of joints sags under its own weight at the default
solver iterations: raise `velocitySteps` (and `solverSubSteps`) in the scene settings.

### Bodies that leave the finite numbers {#physics-invalid-bodies}

After every step, a body whose pose is not finite (NaN or infinite, a force or a script gone wrong) is put back at its
last finite pose with no velocity, logged once, and its entity's script, then the scene, HUD and mod scripts, get
`on_physics_invalid(id)`; in C++, `PhysicCommand::takeInvalidBodies(scene)` lists them. The check reads the poses the
step copies anyway, so it adds no work while every body is finite.

### Six-degree-of-freedom joint {#sixdof}

A `SixDof` joint (Jolt `SixDOFConstraint`) lets each of the three translations and three rotations of the frame of its
entity be `Free`, `Limited` between a lower and an upper value (radians for a rotation, from the pose the joint is
built in) or `Locked`. With a spring frequency above 0 the limited axes are sprung back to that pose with the damping
ratio given: a suspension arm, a swaying antenna, a landing leg. It breaks like the other joints (the spring included in
its load). Lua `physics.add_joint(..., "sixdof", ...)` makes one with every axis locked, `physics.set_joint_axis(id,
axis, mode, [lower], [upper])` (`x`, `y`, `z`, `rx`, `ry`, `rz`; `free`, `limited` or `locked` in any case, a bound
left out keeping the axis's own) and `physics.set_joint_spring(id, frequency, damping)`
shape it (the joint is built again at the next step), and `physics.get_joint_pose(id)` reads its three translations and
three angles. A scene saved before this type reads as it did: the new keys (`linearMode`, `angularMode`, the limits) are
optional and written for a `SixDof` only.

## Wheeled Vehicles {#vehicles}

The `WheeledVehicle` component (YAML key `WheeledVehicle`, inspector *Wheeled Vehicle*) puts wheels on the dynamic 3D
`PhysicBody` of its entity: a list of wheels, each with an attachment point, a radius and width, a suspension (length,
travel, spring frequency and damping) and the flags `steerable`, `driven` and `braked`, plus the vehicle's `up` and
`forward` in its own frame, `engineTorque`, `brakeTorque` and `maxSteerAngle`. Landing gear is the same component with
wheels that are not driven.

The wheels are built on Jolt's `VehicleConstraint` with its wheeled controller (a ray per wheel along the down of the
vehicle, a spring and damper, tyre friction with longitudinal and lateral slip, an engine, an automatic gearbox and
a differential per pair of driven wheels). The choice over wheels made of bodies and sprung six-degree-of-freedom
joints is that a ray, a tyre model and a gearbox keep a vehicle stable and cheap (one body, no wheel bodies to jitter),
which a body per wheel does not; the sprung joint stays for what has no tyre: arms, legs, antennas. The engine, the
clutch and the wheels weigh the same share of the vehicle whatever its mass, so a toy car and a truck drive alike
with a torque in proportion.

The gravity of a vehicle is the world gravity plus the `GravitySource` fields at its position, times the gravity
scale of its body, given to Jolt each step (`OverrideGravity`): the vehicle's world up is the opposite of it, not -Y,
so a car rests on its suspension on a planet whose ground curves away. The body is not pulled twice (its Jolt gravity
factor is 0 while the vehicle exists, `PhysicBody::gravityScale` applies to the vehicle's gravity).

The controls are `throttle` (-1 reverse to 1), `steering` (-1 left to 1 right) and `brake` (0 to 1), set by the
component or by Lua `physics.set_vehicle_input(id, throttle, steering, [brake])`. Each step the runtime state comes
back: `m_speed` along `forward` (`physics.get_vehicle_speed(id)`) and per wheel the contact, suspension length, steering
angle, spin angle and spin speed (`physics.get_wheel(id, index)`, `physics.get_wheel_count(id)`). Owl Nest draws the
wheels of the selected vehicle in the viewport (attachment point, suspension, wheel circle). A vehicle needs a dynamic
3D body: without one it is not built and a warning is logged. The positions and sizes of the wheels are in world units
(the scale of the entity does not apply to them), and the vehicle is not simulated during a time warp on rails.

Each wheel carries `enabled` (off: retracted or lost with its part, the vehicle built on the others), `friction` (grip
of its tyre), `brakeShare` (its share of the brake torque, 0 to 1) and `steerShare` (its share of the steering angle,
-1 to 1): differential braking, a nose wheel steered alone, landing gear that retracts. Lua
`physics.set_wheel(id, index, {brake, steer, enabled, drive, friction})` changes one: the shares act at the next step,
the others build the vehicle again. The toy car of the tavern brakes its inner side while it steers.

A script gives an entity its wheels with `physics.set_vehicle_wheels(id, wheels, [vehicle])`: a list of wheel tables
with the YAML keys (`attachment = {x, y, z}`, `radius`, `driven`...) and an optional table of the vehicle keys. It adds
or replaces the `WheeledVehicle`, and the vehicle is built again on the next step; a prefab instance keeps the
`WheeledVehicle` of its file, built when its subtree starts.

## Character Controller {#character-controller}

The `CharacterController` component (YAML key `CharacterController`, inspector *Character Controller*) walks its
entity on the colliders of the world as a character, on Jolt's `CharacterVirtual`: a capsule of `radius` and `height`
(the entity position is its centre) that stands on the floor, climbs steps up to `stepHeight`, slides down slopes
steeper than `maxSlope` and jumps at `jumpSpeed`. It needs no `PhysicBody`; it collides with every layer and pushes
the dynamic bodies it stands on with its `mass`.

Its **up is the opposite of the gravity at its position** (the world gravity plus the `GravitySource` fields, times
`gravityScale`, as `PhysicCommand::getGravityAt` reads it): the capsule turns to stay upright on a planet whose ground
curves away, and `m_up` (Lua `physics.get_character_up`) holds it. Without gravity the up stays where it was.

The inputs are runtime fields set by scripts or the game: `m_moveInput` (right, forward, -1 to 1) walks at `walkSpeed`
along the facing of the entity (its X axis and the one orthogonal to it and to the up, so -Z for an entity that is not
turned), flattened on the ground; `m_jump` jumps when the character stands on the ground. Lua
`physics.set_character_input(id, right, forward, [jump])` sets both; `physics.is_character_grounded(id)` and
`physics.get_character_velocity(id)` read the state. In the air the character keeps its horizontal velocity. The
character runs after the solver step, on the fixed tick; the entity is placed there (a child through its parent's
transform), and a shift of the floating origin carries the character along. The walk does not turn the entity, a game
turns it with its `Transform`.

A character with `freeFloat` (*Free Float*, Lua `physics.set_character_free_float(id, on)`) floats instead of walking,
for an EVA: its velocity carries on, changed by the gravity, by the acceleration of a jetpack
(`physics.set_character_thrust(id, ax, ay, az)`) and by impulses (`physics.add_character_impulse(id, dvx, dvy, dvz)`);
its up stays as it is and it still collides. `physics.set_character_velocity(id, vx, vy, vz)` sets the velocity of any
character at the next step. `physics.character_grab(id, target, [x, y, z])` holds it on to a point of an entity (a
ladder, a hull, a moving station: the point in the frame of the target): it stays there and moves at the velocity of
that point (the body of the target, or its `Orbit` and `Spin`), which it keeps when `physics.character_release(id)`
lets go. In the planet walk an astronaut holds on to the turning carousel.

## Forces and Torques {#forces}

`PhysicCommand::addForce(entity, force)` pushes a body over the next step at its centre of mass,
`addForceAtPoint(entity, force, point)` at a point in scene coordinates (off the centre, the body also turns;
`addForceAtWorldPoint` takes it in world coordinates, see [Coordinates](#physics-frames)) and
`addTorque(entity, torque)` turns it; a 2D body keeps X and Y of a force and Z of a torque, a static body is left alone.
Lua: `physics.add_force(id, fx, fy, [fz])`, `physics.add_force_at(id, fx, fy, px, py)`,
`physics.add_force_at_3d(id, fx, fy, fz, px, py, pz)`, `physics.add_force_at_world(id, fx, fy, fz, px, py, pz)`,
`physics.add_torque(id, t)`,
`physics.add_torque_3d(id, tx, ty, tz)`. `physics.get_angular_velocity(id)` and
`physics.set_angular_velocity(id, wx, wy, wz)` read and set the turn rate around the world axes (only `wz` for a 2D
body; `PhysicCommand::getAngularVelocity3D`, `setAngularVelocity3D`): a craft that turns at the rate of its stick and
stops when it is released. A force lasts one step: a steady thrust is applied in `on_tick` (or a system's
`tick`), once per step, so it does not depend on the frame rate.

## Assemblies {#assemblies}

An articulated body made of several entities is one rigid **assembly**: a child entity whose `PhysicBody` has `part`
set (inspector *Part of Parent Body*) has no body of its own, its collider merges into the body of its nearest ancestor
with a `PhysicBody` of the same dimension. The assembly weighs its parts (each by its density), its centre of mass and
its inertia add them up, and the parts follow the root through the hierarchy.

| Call                                                               | Effect                                                                                                                                          |
|--------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------|
| `attach(entity)`, Lua `physics.attach(id)`                         | Merge the entity into its ancestor's body; false without one (it keeps its own body)                                                            |
| `detach(entity)`, Lua `physics.detach(id)`                         | Break the part off: it gets a body of its own, moving at the speed its point had                                                                |
| `detach(entity, {.subtree = true})`, `detach(id, {subtree=true})`  | Break the part off with the parts below it in the hierarchy: one body weighing them all, moving at its speed                                    |
| `detach(requests)`, Lua `physics.detach({a, {b, subtree=true}})`   | Break several parts off in one call, each with its options: every assembly left behind is rebuilt once                                          |
| `getAssemblyRoot(entity)`, `get_assembly(id)`                      | The entity whose body carries the part (0, nil when not a part)                                                                                 |
| `getMass`, `getCenterOfMass`, `get_mass`, `get_center_of_mass`     | Mass and centre of mass (scene coordinates) of the body the entity moves, its assembly for a part                                               |
| `getWorldCenterOfMass`, Lua `physics.get_world_center_of_mass(id)` | Centre of mass in world coordinates, in double                                                                                                  |
| `setPartMass(entity, mass)`, Lua `physics.set_part_mass(id, mass)` | Set the mass of one part (a tank emptying): its density is scaled, the assembly's mass, centre of mass and inertia follow, its velocity is kept |

`setPartMass` takes the mass of the collider alone, in kilograms, above zero; it works on the root as well. The
colliders are not built again: the mass, centre of mass and inertia of the body are computed from the shapes it has,
each scaled to its mass, and come out as a rebuild would give them; the shapes, the joints and the velocity of the body
stay. A kinematic or static body takes the new mass at a rebuild instead. The mass is kept while the entity lives, a
part that detaches keeps it. A `subtree` detach (a rocket stage released with its tank and engine) takes the parts of
the same assembly below the part; they stay parts, of the part detached now.

A list of detach requests (`std::span<const DetachRequest>`, each a part and its `DetachOptions`; in Lua a table of
entities or of `{entity, subtree = true}`, the second argument giving the options of the plain entities) releases
several groups in the same frame: each part leaves at the speed its point had before the release, and each assembly
left behind is rebuilt once, after the last one. A request may name a part of a group released before it in the same
list: it leaves that new body.

A force, an impulse or a velocity set on a part acts on its assembly; `addForce` on a part pushes at the part, so a
thruster turns the assembly it pushes. The velocity read on a part (`getVelocity3D`, Lua `physics.get_velocity`) is the
velocity of the assembly at the place of the part, its turn included, and its angular velocity is the assembly's. A joint on a part, or connected to one, holds the assembly, and moves to the
part's own body when it is detached. Removing the `PhysicBody` of a part rebuilds its assembly without it; removing the
root's gives each part a body of its own. The type, sensor flag, layers, friction and restitution of a part are the
root's, and collisions of a part are reported on the root entity.

### Every part in one call {#assembly-batch}

A script that works on each part of an assembly (lift and drag of each wing, heating of each panel) reads and pushes
all of them in one call rather than one call per part and per value:

| Call                                                                         | Effect                                                                                                                     |
|------------------------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------|
| `getAssemblyParts(entity)`, Lua `physics.get_parts(id)`                      | The root, then the parts, in a stable order (the body alone without parts)                                                 |
| `readAssembly(entity, air, states)`, Lua `physics.read_parts(id, out, air)`  | World position (double), world orientation and velocity at each part; with `air`, the air density and the wind there       |
| `addAssemblyForces(entity, forces, torques)`, `physics.add_part_forces(...)` | A force at each part and a torque of each part, summed into one force and one torque on the body of the assembly           |

`read_parts` returns flat arrays indexed like `get_parts`: `count`, `part`, `x` `y` `z`, `qx` `qy` `qz` `qw`, `vx` `vy`
`vz`, and with `air` also `density`, `wind_x` `wind_y` `wind_z`; the values are those of `transform.get_world_position`,
`physics.get_velocity`, `physics.get_atmosphere` and `physics.get_wind` at each part. Passing back the table of the last
call as `out` refills its arrays in place, so a script reading every frame allocates nothing. The velocity of the root,
the first entry of `vx` `vy` `vz`, is that of the centre of mass; `root_vx` `root_vy` `root_vz` give the velocity at the
place of the root (`PartState::placeVelocity` in C++, for every part). `add_part_forces` takes
arrays `fx` `fy` `fz` (and `tx` `ty` `tz`) in the same order, a missing entry being zero: the assembly moves exactly as
with `physics.add_force` on each part.

```lua
local state, fx, fy, fz = nil, {}, {}, {}
function on_tick(dt)
    state = physics.read_parts(entity_id, state, true)
    for i = 1, state.count do
        local ax, ay, az = state.vx[i] - state.wind_x[i], state.vy[i] - state.wind_y[i], state.vz[i] - state.wind_z[i]
        local drag = -0.5 * state.density[i] * 0.8 * math.sqrt(ax * ax + ay * ay + az * az)
        fx[i], fy[i], fz[i] = drag * ax, drag * ay, drag * az
    end
    physics.add_part_forces(entity_id, fx, fy, fz)
end
```

The orbit and sight queries follow the same shape, one call for a list: `physics.read_rails_orbits(ids, out, time)` gives
the world position and velocity of each rails orbit of a list at a rails time (`valid` 1 for a known id), the place of
the reference being the present one; `physics.read_rails_path(id, times, out)` gives one orbit at many times, relative to
its reference; `physics.read_lines_of_sight(ax, ay, az, bx, by, bz, bodies, out)` tests many segments at once against the
spheres of the `bodies` (the radius of a planet, or of a central point or ball `GravitySource`) and returns per segment
`clear` and the handle of the `blocker`. `transform.read_world(ids, out, rotations)` and `scene.read_planet_ground(...)`
read the world pose and the planet ground of a list the same way.

### Loads through the links {#assembly-loads}

An assembly is one rigid body: its parts never move apart. `PhysicCommand::readLoads(entity, loads)` (Lua
`physics.read_part_loads(id, out)`) gives what its links carry: for each part, in the order of `getAssemblyParts`, the
force and the torque the part it hangs from (`parent`: its nearest ancestor in the assembly) applies on it, in world
axes, the torque taken at the place of the part. A script compares them with what a link can stand and calls `detach`.

```lua
loads = physics.read_part_loads(entity_id, loads)
for i = 2, loads.count do
    if loads.force[i] > strength then physics.detach(parts[i]) end
end
```

The loads are those of the last step. The first call only asks for them (`measured` is false until the next step); they
are then measured while something reads them, and for 120 steps after the last read. An assembly nobody asks about costs
nothing. The measure walks the tree of the parts once, from the leaves to the root: a link gives its branch what it
lacks, from the forces on its parts, to follow the acceleration and the rotation of the body. An `AssemblyDrawing` with
a `flexibility` ([Scene](scene.md#assembly-drawing)) reads them at each frame to bend its drawing; the body stays rigid.

| Source                                                                    | In the loads                                      |
|---------------------------------------------------------------------------|---------------------------------------------------|
| `addForce`, `addForceAtPoint`, `addTorque`, `addAssemblyForces` on a part | On that part                                      |
| `AeroSurface`                                                             | On its part                                       |
| Gravity, `dragArea`, buoyancy                                             | On every part by its mass: no load by themselves  |
| Contacts, wheels on the ground, joints                                    | On the part they touch, their sum shared as below |
| Rotation of the body                                                      | The pull toward the axis                          |
| Impulses, velocities set by a call, characters                            | Left out                                          |

The solver does not say what each contact gives. Their sum is exact, from the change of velocity over the step; it is
shared by the smallest forces that give that sum and its torque, the joints included, without regard to friction nor to
the fact that a contact only pushes. A contact counts for the part whose collider is nearest to it, a wheel for the
root. A landing gear with its feet on even ground is well measured; a craft wedged between two walls is not. An impact
counts over one step, so its load depends on the length of the step. The loads are not part of
`PhysicCommand::saveState`.

### Large assemblies {#large-assemblies}

Measured on a 200-part assembly (`AssemblyScale_test.cpp`, a 3D box of 1 x 0.5 x 0.5 m per part, release build, one
core):

| Measure                                                                    | Result                                        |
|----------------------------------------------------------------------------|-----------------------------------------------|
| Build of the assembly (`init`, 199 parts joined)                           | about 1 ms                                    |
| One `detach`: the compound shape, mass, centre of mass and inertia rebuilt | 0.09 ms on average, 0.11 ms at most           |
| 50 parts released in one `detach` call, then a step (`owl_bench`)          | 0.92 ms, against 5.8 ms for 50 calls          |
| `setPartMass` on a 24-part assembly (`owl_bench`), colliders kept          | 1.4 us, against 13 us for a rebuild           |
| Lua over 500 parts: pose, velocity, a force each (`owl_bench`)              | 0.16 ms in one call each, 0.26 ms per part    |
| The same with the air density and wind at each part                         | 0.39 ms in one call each, 0.63 ms per part    |
| Step of the assembly welded once to a static anchor                        | 0.004 ms, no sag under its own weight         |
| The same beam as 200 bodies welded one to the next, 10 + 2 iterations      | 0.67 ms a step, the tip sags 123 m over 200 m |
| The same 200 welded bodies, 64 + 64 iterations                             | 7.1 ms a step, the tip sags 119 m             |

A detach is cheap enough to break an assembly apart part by part in one frame, and an assembly stays rigid at any
size: it is one body. A chain of welded bodies does not: its joints give under the load of the bodies behind them, and
ten times more solver iterations (`velocitySteps`, `positionSteps`, *Scene Settings*) buy 3 % less sag for ten times
the step. A per-joint iteration count would therefore not stiffen such a structure, and there is none: build what must
stay rigid as an assembly, and weld a few assemblies together, not many bodies.

## Gravity {#gravity}

A dynamic body feels the **world gravity** of the scene (`PhysicsSettings::gravity`, a `vec3`, `(0, -9.81, 0)` by
default; edited as *Gravity* in the *Physics* section of *Scene Settings*) plus the pull of every enabled
`GravitySource` that reaches it, the sum scaled by the body's `gravityScale`. A 2D body takes the X and Y of the
result. The fields are read at every fixed step as a force applied before the solver step, so the solver integrates
them like gravity.

A `GravitySource` ([Scene](scene.md#gravity-source-component)) is centred on its entity; `type` picks how the pull varies:

| Type        | Pull                                                                                  |
|-------------|---------------------------------------------------------------------------------------|
| `Uniform`   | `strength` along `direction` everywhere within `range`: a gravity zone                |
| `Point`     | Toward the entity, `strength` at `radius` and falling with the square of the distance |
| `Spherical` | As `Point` outside `radius`; inside, a solid ball pulling less toward its centre      |

Several sources add up. `range` bounds the reach of a source (0: the whole scene). With the scene's **gravity model**
(`PhysicsSettings::gravityModel`, *Gravity Model* in *Scene Settings*) set to `Patched` instead of `Sum`, a body feels
the uniform fields and only the source whose sphere of influence holds it ([Time warp](#time-warp)): the solver and the
predictions then follow the same conics as the time warp, and an orbit does not jump when the warp starts or ends. A
body opts out of the fields with `gravityFields` off (it keeps the world gravity), and out of every gravity with `gravityScale` 0.

```c++
const auto g = physics::PhysicCommand::getGravityAt(scene, {0.f, 120.f, 0.f}); // acceleration at a point
const auto path = physics::PhysicCommand::predictTrajectory(entity, 600);      // one position per fixed step
```

`getGravityAt` reads the components, with or without a running world, for a body of gravity scale 1. `predictTrajectory`
integrates the position and velocity of a dynamic body step by step as the solver does, collisions ignored, and returns
at most `PhysicCommand::maxPredictionSteps` positions; the sources are taken where they stand. Lua `physics.get_gravity(x, y[, z])` and
`physics.predict_trajectory(id, steps)` ([reference](lua-api-physics.md)) read the same values, and
`entity.set_gravity_source_enabled` / `entity.is_gravity_source_enabled` switch a field; `entity.set_field(id,
"GravitySource", "strength", value)` changes its strength, its radius or any other field.

Owl Nest draws the fields and the predicted path of the selection ([Viewport](editor_viewport.md#viewport-gravity)).

## Time Warp {#time-warp}

The scene clock runs up to `Scene::maxTimeScale` (100000; Lua `time.set_scale`). Up to `railsTimeScale` the ticks simply
come faster. Above it the time **warps**: the ticks run at `railsTimeScale` at most, each one lasting
`Scene::getRailsFactor()` times its normal duration (the scale over `railsTimeScale`), and the physics goes **on rails**
(`PhysicCommand::isOnRails`, Lua `physics.is_on_rails`):

- the solver stops stepping: no contact begins or ends;
- every awake dynamic body follows its conic arc around the `Point` or `Spherical` source whose sphere of influence
  holds it, or the parabola of the uniform pull when that pull is stronger, its rotation held;
- a sleeping body stays where it rests;
- the 3D bodies joined by [joints](#joints) move as one: their mass centre follows the arc and each keeps its place
  around it, so motors and servos keep their pose, their targets and their speed, and are given back to the solver without
  a pull. A group joined to the world or to a body out of the solver (static, kinematic, held, asleep, frozen) keeps its
  place from it. A body with a `GravitySource` and a 2D body still follow an arc of their own;
- a body [frozen at rest](#rest) turns with its ground;
- a body reaching the surface (`radius`) of its source stops on it, with the bodies it is joined to;
- a source that moves (an orbiting moon) carries its orbiters along.

The arcs are closed-form Kepler orbits (`math::propagateKepler`, `math::propagateUniform` in `math/Orbit.h`), so any
warp duration costs one evaluation. An arc is kept in double from the step it begins: each step evaluates it for the
whole time since, so a long warp far from the origin rounds nothing from step to step. It begins again when the body
changes source, is moved by a script, or its pull changes.

The **sphere of influence** of a source is where its orbit is the better approximation. The heaviest `Point` or
`Spherical` source reaches everywhere; each lighter one orbits the heavier source with the smallest sphere of influence
around it, and reaches Laplace's radius `d (m / M)^0.4` around it (`math::sphereOfInfluence`, `d` the distance between
them); a `range` bounds it. A body follows the smallest sphere of influence that holds it: a moon a hundredth of its
planet's mass keeps its orbiters out to 16 % of its distance to the planet, where the planet already pulls harder. When the scale drops back to `railsTimeScale` or below, the bodies are in the solver
again with the velocity of their arc.

## Orbits {#orbits}

`PhysicCommand::getOrbit(entity)` gives the orbit an entity follows: a dynamic body around the source whose sphere of
influence holds it (its exact arc during a time warp), an entity with an [`Orbit`](scene.md#orbit-component) around its
parent. `OrbitInfo` holds the source, the elements (`math::OrbitElements`: semi-major axis, eccentricity, inclination,
ascending node, argument of periapsis, mean anomaly; periapsis, apoapsis, period and true anomaly from them), the
gravitational parameter, the sphere of influence of the source and the state relative to it, in double.
`PhysicCommand::getOrbitPath(entity, points)` samples it from where the entity is: the whole ellipse, or the arc up to
where it leaves the sphere of influence (an entity moved by its `Orbit` never leaves). `math/Orbit.h` converts states and elements both ways (`toOrbitElements`,
`toOrbitState`, `advanceOrbit`).

Lua `physics.get_orbit(id)` returns the elements as a table, angles in degrees, and `physics.get_orbit_path(id, points)`
the points `{x, y, z}` in world coordinates ([reference](lua-api-physics.md)).

An entity with an `Orbit` moves on the fixed tick before the physics: a planet around its star, a moon around its
planet. `PhysicCommand::setOrbit(entity, record)` puts a root entity on an `Orbit` from a `scene::RailsOrbit` (the
elements at an `epoch` of the rails clock, carried to the present time) and places it at once, so that a game keeping
one clock across scenes finds its moons where that clock puts them; Lua `physics.set_orbit(id, reference_id,
semi_major_axis, eccentricity, [inclination, ascending_node, periapsis_argument, mean_anomaly (degrees)], [epoch])`. A body orbiting it, in the solver or on rails, follows the moving source; on rails its arc is taken relative to
where the source stood at the start of the tick.

### Orbits on rails without a body {#rails-orbits}

Lua: `physics.set_rails_orbit(id, reference_id, semi_major_axis, eccentricity, [inclination, ascending_node,
periapsis_argument, mean_anomaly (degrees)], [epoch])`, `physics.get_rails_orbit(id)` (a table with the elements at
the present time and the world `position` and `velocity`), `physics.remove_rails_orbit(id)`,
`physics.save_to_rails(entity_id, id)` and `physics.spawn_from_rails(entity_id, id)`.

A craft far from the player does not need a body: `PhysicCommand::setRailsOrbit(scene, id, record)` keeps a
`scene::RailsOrbit` (reference entity with a central `GravitySource`, the `math::OrbitElements` at an `epoch`) under an
id chosen by the caller. The record is propagated in closed form by the rails clock of the scene
(`Scene::getRailsTime()`, advanced by the `owl.orbits` system with the warped duration of each tick): after any time
warp the state is exactly the Kepler arc, with no drift. `getRailsOrbit(scene, id)` returns the elements at the present
time, the state relative to the reference and the world position and velocity in double (the reference's own velocity
added, a moon around a moving planet included); `removeRailsOrbit` forgets it. The records and the rails clock are
saved with the scene (`RailsOrbits:` in the scene file) and copied with it.

`saveToRails(entity, id)` keeps the orbit a body follows (`getOrbit`); the caller then destroys or holds the body.
`spawnFromRails(entity, id)` hands the record back: the root entity is placed where the orbit is, a running body takes
the position and velocity, and the record is forgotten.

`predictTrajectory` integrates with the same gravity model as the solver: with the scene's gravity model set to
`Patched` the source whose sphere of influence holds the body changes along the path, so a prediction leaving the
sphere of influence of a moon goes on around its planet.

### Thrust on rails {#rails-thrust}

`PhysicCommand::setRailsThrust` (Lua `physics.set_rails_thrust(id, prograde, [normal, radial], [stop])`) burns an engine
on a rails orbit, during the time warps too: a constant acceleration along the velocity, the normal of the orbit and
away from the centre, until a time of the rails clock. The orbit is integrated by steps of about a sixtieth of a
revolution that depend on the record alone, so the result is the same whatever the warp and the frame rate. The burn is
saved with the orbit. It knows neither the ground nor the spheres of influence: the game watches the spheres through the
[events](#rails-events), and the ground with a predicted trajectory for example.

### Resources and events on rails {#rails-events}

A rails orbit carries resources, an alarm and watches, so that a game keeping hundreds of far craft polls none of them:

- `PhysicCommand::setRailsResource` (Lua `physics.set_rails_resource(id, name, amount, capacity, [rate], [time])`) gives
  it a named amount changing at a constant rate per second of the rails clock. The amount at any time is the one at its
  epoch plus the rate times the elapsed time, kept between 0 and the capacity: nothing adds up from tick to tick.
  `setRailsResourceRate` changes the rate from a time on, `readRailsResources` reads one resource of many craft.
- `setRailsAlarm` (`physics.set_rails_alarm(id, [time])`) asks for an event at a date.
- `watchRailsShadow` (`physics.watch_rails_shadow(id, body, [sun])`) watches the craft enter and leave the place where the
  body hides the centre of the sun, a `Star` or a light along one direction.
- `watchRailsInfluence` (`physics.watch_rails_influence(id, true)`) watches it enter and leave the spheres of influence:
  the one of its reference, and those of the bodies around the reference.

`PhysicCommand::takeRailsEvent` (Lua `physics.take_rails_event()`) gives the events due at the present rails time one by
one, in the order of their dates over all the craft, each once and with its exact date. The next event is worked out
after the answer to the one before, so a script that answers at the date of the event gets the same story in one step of
an hour as in an hour of steps:

```lua
function on_update(dt)
    local event = physics.take_rails_event()
    while event ~= nil do
        if event.type == "enter_shadow" then
            physics.set_rails_resource_rate(event.id, "charge", -0.2, event.time)
        elseif event.type == "leave_shadow" then
            physics.set_rails_resource_rate(event.id, "charge", 0.5, event.time)
        elseif event.type == "empty" then
            log.info("Craft " .. event.id .. " ran out of " .. event.resource .. " at " .. event.time)
        end
        event = physics.take_rails_event()
    end
end
```

One place of the game takes them: an event is given to the first that asks. An orbit set again with the date of an
event as its `epoch` (a craft handed to the moon it enters) has its events from that date on. A change made at a later
time drops the events of what it changes that were not taken before it: take the events first.

**Cost.** The next date of each craft is kept in one ordered list. A time with nothing due reads its first entry,
whatever the number of craft; an event, or a change of a resource, an alarm or an orbit, works out the next date of its
own craft only. A resource and an alarm cost a division. A shadow or a sphere is searched along the orbit, by steps that
never go farther than the nearest edge can be: a few tens of places of the orbit, at most 256, then the exact date by
halving. A search that finds nothing stops there, a few revolutions ahead for a low orbit, and starts again when the
clock gets there. A passage shorter than about a six-thousandth of a revolution may be missed.

**Bounds.** At most 256 events are given and 64 searches made for one time of the rails clock; the rest waits for its
next advance with its dates unchanged. Watching the shadow of many craft on low orbits under a strong warp asks for more
than that: the events then come late, never lost nor out of order. A craft giving 64 events at one date (an alarm set
again at its own date) waits for the next advance too, and the others pass before it.

The bodies, the sun and the spheres follow their `Orbit`; one moved otherwise is taken where it stands at the search, and
a change of its `Orbit` is seen at the next one. The resources, the alarm, the watches and the place they have reached
are saved with the record and copied with the scene; an event not taken yet is given after the load. `getNextRailsEvent`
(`physics.get_next_rails_event(id)`) reads the next event of a craft for a display. A record without any of these costs
nothing.

### Trajectories with forces {#trajectories}

`PhysicCommand::requestTrajectory(entity, settings)` predicts a path on a worker, under the gravity of the sources moving
along their `Orbit`, burns and the drag of the `Atmosphere`s; `takeTrajectory` gives it once ready. In Lua:
`physics.request_trajectory`, `physics.poll_trajectory` and `physics.cancel_trajectory`.

- A burn goes from a `start` to an `end` of the rails clock (`Scene::getRailsTime()`, Lua `physics.get_rails_time()`), its
  direction in the axes of the orbit or of the world, as an acceleration or as a force with the mass it burns.
- The drag area is the one of the body, a constant, or a table by Mach number.
- The path comes back as `samples` at regular times, in world coordinates or relative to a source, with its **events**:
  periapsis, apoapsis, spheres of influence and air entered and left, and the ground, where it ends.

The requests go with the scene. The frame a path is ready at depends on the machine: draw it, never simulate from it.

### Transfers {#transfers}

Lua `physics.solve_lambert` gives the velocities joining two positions in a given time (`math::solveLambert`),
`physics.find_closest_approach` the closest approach of two orbits and `physics.find_sphere_crossing` the time an orbit
enters or leaves the sphere of influence of another body. `physics.solve_transfer_grid`
(`PhysicCommand::solveTransferGrid`) solves every departure time and duration between two rails orbits on the workers:
the changes of speed of a transfer map, whose cheapest cell is the launch window.

## Fluids and buoyancy {#fluids}

The `Fluid` component (YAML key `Fluid`, inspector *Fluid*, Physics category of the Add Component menu) is a volume of
liquid: a `Box` of `size` along the axes of its entity (its scale and rotation apply, its surface is the top face), or
a `Sphere` of `radius` around it, the ocean of a planet (a radius of 0 takes the `radius` of the `GravitySource` of the
entity, else the radius of its `Planet`: the sea level of the planet), with a `density` in kilograms per cubic metre
(1000 for fresh water; on a `Planet` entity, the density of the liquid of its sea,
[Liquids](planets.md#planets-liquids)).

`PhysicCommand::getFluidAt(scene, point)` (Lua `physics.get_fluid(x, y, z)`) returns the first fluid, in UUID order,
that holds a world point: its `density`, the `depth` of the point under the surface and the `surfaceHeight` (the world
Y of the top face of a box, the radius of the sea of a sphere); none outside every fluid. It reads the components, with
or without a running world.

A body takes part when its `buoyancy` (inspector *Buoyancy*, Lua `physics.set_buoyancy(id, scale)`) is above 0. In a
fluid it is pushed up, against the gravity at its position (the world one plus the fields, so up is radial on a
planet), by the weight of the fluid it displaces times its buoyancy: `density x g x V x submerged`, with `V` the volume
of the body (its mass over its density) and `submerged` the share under the surface, from 0 to 1, estimated from the
depth of its centre and its size (half under when the centre is at the surface). Its drag area also slows it with the
density of the fluid, as in the air. A body lighter than the fluid floats with its centre at the surface when the
buoyancy is 1; a body without a buoyancy is not pushed. The fluids are not applied during a time warp on rails.

## Physics regions {#regions}

One Jolt world holds floats: a body 2 000 km from its origin moves in steps of a quarter of a metre. The floating
origin of the scene keeps the focus precise, but not a second group of bodies far from it. With a **region radius**
(`PhysicsSettings::regionRadius`, *Region Radius* in the *Physics* section of *Scene Settings*, YAML `regionRadius`,
command `scene.set_physics_settings region_radius`; 0, the default, keeps the single world) the bodies far apart live in
**physics regions**: a region is a Jolt world of its own with an origin of its own, fixed at the position of the first
body that opened it, so its bodies keep the precision of a float next to that origin however far the region is from the
scene origin.

- The main world keeps the floating origin of the scene. A body goes to the region of the bodies near it (within the
  radius of the region origin), else to the main world when it is within the radius of the scene origin, else it opens a
  new region (ids from 1024).
- The `PhysicsRegion` component (YAML key `PhysicsRegion`, inspector *Physics Region*) chooses the region of a body by
  hand: bodies with the same `region` from 1 to 1023 share one world whatever their distance, 0 lets the distance
  decide. Changing the value moves the body at the next step.
- A free body (dynamic or kinematic, with no joint, vehicle or character, not a part) that leaves the radius of its
  region moves to the right one at the next step with its velocity: its world is chosen again from its exact position
  (half the radius from an origin to join it, so a body on the edge does not switch back and forth). A region left
  without a body closes.
- The bodies of a region write their exact position to the `WorldPosition` of their entity (added when missing) in
  double; the float `Transform` follows from it as for any entity of a floating origin scene. Read far positions with
  `Scene::getEntityWorldPosition` or `transform.get_world_position`.
- `PhysicCommand::getRegion(entity)` (Lua `physics.get_region(id)`) names the region of a body, 0 for the main world,
  `getRegionCount(scene)` counts the others and `getRegionOrigin(scene, region)` gives an origin; Lua
  `physics.set_region(id, region)` adds or sets the `PhysicsRegion` of a body.
- Vehicles and characters go to the region of their place (or of their `PhysicsRegion`, or of their subspace) like any
  body, and stay in it: a rover and its walking crew far from the vessel keep their precision. A character in a region
  writes the exact `WorldPosition` of its entity. Planet terrain patches are streamed in every world around its own
  dynamic bodies, and the anchored bodies (`SceneBody::anchor`) follow their entity in every world.
- `PhysicCommand::raycastInRegion(scene, region, origin, direction, distance, mask)` casts a ray from a world point in
  double in one world, its bodies and the ground of the planets it follows, and returns the hit in world coordinates;
  `getRegionAt(scene, point)` names the world whose origin is nearest a point. Lua `physics.raycast_world(x, y, z, dx,
  dy, dz, distance, mask, region)` does both.
- A body with a `Subspace` component of id above 0 lives in the region of that subspace, whatever its distance: the
  region steps with the clock of the subspace (`PhysicCommand::stepSubspace`, [Time-rate subspaces](networking.md#networking-subspaces)),
  and the base `step` leaves it alone.
- Limits: bodies of different regions do not collide and cannot be joined; a part follows the region of its root and its
  placement comes from the float transforms of the hierarchy; a vehicle or a character does not move to another region
  when it leaves the radius of its own; tilemaps, doors and the trigger sensors stay in the main world; the queries other
  than `raycastInRegion` (2D rays, shape casts, overlaps), `saveState` and the orbit calls read the main world only;
  positions given to `setTransform3D` are relative to the scene origin.

## Atmosphere and drag {#atmosphere-drag}

A dynamic body with a **drag area** (`PhysicBody` `dragArea`, *Drag Area* in the inspector: the drag coefficient times
the area facing the flow, in m²) inside an [`Atmosphere`](scene.md#atmosphere-component) is pushed at every fixed step
by `-0.5 ρ |v| v dragArea`: `ρ` the density at its altitude, `v` its velocity relative to the air, which moves with the
entity of the atmosphere (its `Orbit` velocity) and turns with its `Spin`. The force never exceeds what stops the body in one step. A body in several
atmospheres feels the one of lowest altitude. The drag is not applied on rails: a time warp in the air keeps the conic.

`PhysicCommand::getAtmosphereAt(scene, point)` reads the air at a world point (source, altitude, density, pressure of an
isothermal air: `ρ g H`). Lua `physics.get_atmosphere(x, y, z)` returns the density, the pressure and the altitude, nil
outside every atmosphere, and `physics.set_drag_area(id, area)` changes the drag area in Play (a parachute opening).

The `Atmosphere` can blow: `wind` at the surface, `windAloft` from `windAloftAltitude` up, and gusts (`gustStrength`,
`gustScale`) drawn from a noise carried by the wind. The drag acts on the velocity of the body relative to the air
plus the wind. `PhysicCommand::getWindAt(scene, point)` and Lua `physics.get_wind(x, y, z)` read the wind at a world
point (zero outside the air). Particles, volumes and planet clouds follow it ([Particles](particles.md),
[Scene](scene.md#volume-component), [Planets](planets.md#planets-shells)).

## Exposed areas {#exposed-areas}

`PhysicCommand::readExposedAreas` (`physics.read_exposed_areas(id, dx, dy, dz, out)`) measures the area each part of an
assembly shows along a direction: the way the wind blows, or the light of the sun goes. `area` leaves out what another
part hides (0 behind a shield), `silhouette` is the whole outline of the part, both in square metres and in the order of
`get_parts`.

The parts are drawn on the processor in an orthographic raster of 128 x 128 pixels fitted to the assembly, so it works
on a server too; a part is measured to about one 128th of the size of the assembly. A part has the shape of its mesh,
else of its collider. The areas are kept until the assembly changes or the direction, rounded to a grid of about 3
degrees in the frame of the root, turns.

## Forces of the air by part {#aero-surfaces}

An `AeroSurface` on a part (or a lone body) in an `Atmosphere` makes the engine compute its drag and its lift in the
physics step. With `q` the dynamic pressure at the part, from the velocity of the assembly at its `centre`:

- drag: `q` x exposed area x `drag` x `dragByAngle` x `dragByMach`, against the motion;
- lift: `q` x `liftArea` x share of the part that is not hidden x `lift` x `liftByAngle` x `liftByMach`, across the
  motion, towards `normal`.

The angle of attack goes from -90 to 90 degrees, positive when the air comes from below `normal`. An empty curve is 1,
an empty `liftByAngle` the flat plate `sin(2 angle)`. Fins behind the centre of mass keep a craft into the wind. The
forces add to the `dragArea` of the body and to `physics.add_part_forces`; they never do more in a step than stop or
turn the motion. Nothing pushes a body on rails.

## Heat {#heat}

A `ThermalPart` gives a part a temperature. The parts of an assembly form a graph: each conducts heat to its nearest
parent with the component (`conductance`) and to the part `link` names (`linkConductance`). Each part also:

- receives `power` watts, written by a script (`physics.set_heat_powers`);
- exchanges heat with the air flowing against its exposed area (`airTransfer`), up to the temperature of the air stopped
  against it: a fast flight heats a shield and not what it hides;
- radiates to its surroundings, space or the air around (`emissivity`, `radiatingArea`).

The temperatures are integrated implicitly: a step is stable at any length, and the long steps of a time warp go to the
equilibrium. On rails the air flow is left out. `physics.read_temperatures` and `physics.set_temperatures` read and write
the parts at once, in the order of `get_parts`. To heat panels by the sun, multiply the areas of
`physics.read_exposed_areas` along its light by its flux. The temperatures are not part of `PhysicCommand::saveState`.

### Glow, soot and frost {#part-looks}

A `PartLook` ([Scene](scene.md#part-look-component)) shows the heat and the wear of a part. With `heatGlow` the part
glows by its temperature, from `glowStart` to `glowFull`, without a script. `PhysicCommand::setPartLooks`, Lua
`physics.set_part_looks(id, glow, soot, frost)`, writes the parts at once from arrays of values from 0 to 1, in the
order of `get_parts`; nil (an empty list in C++) leaves a value of every part alone, and a part without the component
gets it with its first value above 0.

```lua
local heat, frost = nil, {}
function on_tick(dt)
    heat = physics.read_temperatures(entity_id, heat)
    for i = 1, heat.count do
        frost[i] = heat.temperature[i] > 0 and math.max(0, 1 - heat.temperature[i] / 200) or 0
    end
    physics.set_part_looks(entity_id, nil, nil, frost)
end
```

In the merge of an `AssemblyDrawing` the looks are one small buffer by assembly, written when a value changed: heating
two hundred parts neither merges the assembly again nor adds a draw, where a tint does both.

The air itself glows around a craft with a `PlasmaGlow` ([Scene](scene.md#plasma-glow-component)) on its root.

## Simulation Level of Detail {#simulation-lod}

An entity with a `SimulationLod` ([Scene](scene.md#simulation-lod-component)) leaves the full simulation when it is far
from the **focus**: every enabled `StreamingSource`, else the primary camera. Beyond `radius + hysteresis` of all the
foci it is **demoted**; within `radius` it is **promoted** back. The system `owl.simulation_lod` runs on the fixed tick in
the `Scripts` phase, before `owl.scripts`, in a fixed order, so a replay meets promotions and demotions at the same ticks.

While demoted:

- its script gets `on_demoted()` once, then `on_coarse_tick(dt)` every `coarseInterval` ticks (`dt` spans the skipped
  ticks) instead of `on_update` and `on_tick`; `on_promoted()` follows the promotion;
- its physics body is held asleep by the solver (`PhysicCommand::setSimulated(entity, false, velocity)`), still in the
  world so snapshots and contacts stay consistent; with the `Rails` model it moves along its conic arc around the
  strongest source on every coarse tick (`PhysicCommand::followRails`), with `Hold` it stays put;
- on promotion the body wakes with its velocity (`isSimulated` tells which state it is in).

Lua `entity.is_demoted(id)` reads the state, `entity.set_simulation_lod_enabled` / `is_simulation_lod_enabled` switch the
component.

## Player Integration

Each frame the primary `Player` entity runs `ScenePlayer::parseInputs()`: the `move` (horizontal) and `jump`
actions of the [action map](event_input.md#actions) become `PhysicCommand` impulses, whose strength and jump switch are
the fields of the [Player component](scene.md#player-component).

## Trigger Collision

Triggers react when the primary player overlaps them, read after the physics step (`owl.triggers`, phase
`PostPhysics`). When the player has a `PhysicBody`, every `Trigger` without a body of its own (and not a timer) is a
kinematic Jolt sensor of its box, in the dimension of the player's body, which follows its entity: the trigger is
touched while Jolt reports a contact between the sensor and the player (`PhysicCommand::isTouching`). Its contacts are
no collision event, the trigger calls `on_trigger_enter` / `on_trigger_exit` itself. A player without a Jolt body (a
first-person or voxel walker), or a build without the physics module, keeps the test of the axis-aligned boxes of the
trigger and of the player.

| Trigger Type | Effect                                                    |
|--------------|-----------------------------------------------------------|
| `Victory`    | Ends Play with the outcome `victory`, displays win screen |
| `Death`      | Ends Play with the outcome `death`, displays loss screen  |
| `Teleport`   | Queues a level load (optionally cross-level) to a target  |
| `Target`     | Passive position marker, no action on collision           |

A teleport keeps the player's velocity ([Teleport System](scene.md#teleport-system)); the other types and the Lua
callbacks are in [Lua Scripting](scripting.md).

## Bodies at rest {#rest}

On a still ground, static colliders or a planet that does not turn, a body at rest for half a second sleeps: the solver
skips it until something touches, pushes or moves it. On a ground that moves it never sleeps: it moves as fast as the
ground, and the moving terrain patches keep it awake.

With `freezeAtRest` (*Freeze at Rest* in the inspector of a dynamic 3D body), a body that keeps its place for one second
in the frame of its ground (3 cm and about 2 degrees), a turning or orbiting planet or an
[anchored body](#hierarchy), leaves the solver. It rides on that ground exactly, at the velocity of its place, and keeps its
mass and its contacts: no collision event is reported. It costs one pose a step, never slides, and a time warp leaves it
where it stands. The bodies joined to it freeze with it, once all of them are at rest.
`PhysicCommand::isFrozen(entity)` (Lua `physics.is_frozen(id)`) tells whether it rests, asleep on a still ground too.

It goes back to the solver at the velocity of its ground, with the frozen bodies it touches or is joined to, when:

- another body of the solver starts touching it (not a sensor). The first step of a hit meets a body that does not move;
- a force, a torque or an impulse that is not zero, a velocity, a pose, a gravity scale or a mass is given to it;
- a part joins or leaves it, or one of its joints is built, broken or given another motor order;
- its ground goes away, or the field is switched off.

The air, the fluids and the gravity do not wake it, nor do a character or a kinematic body against it. A body with a
`WheeledVehicle`, or joined to a body that cannot freeze or to the world, stays in the solver. The frozen bodies are part
of `PhysicCommand::saveState`.

## Physics and Hierarchy {#hierarchy}

Bodies live in **world space**, independent of the hierarchy:

| Parent      | Child       | Behaviour                                                                                                 |
|-------------|-------------|-----------------------------------------------------------------------------------------------------------|
| Non-physics | Physics     | Moving the parent does **not** move the physics child -- the child stays in its physics position          |
| Physics     | Physics     | Both bodies move **independently** -- Jolt simulates each body on its own regardless of parent-child link |
| Physics     | Non-physics | The non-physics child **follows** the parent via the normal hierarchy transform chain                     |

Written back, a world pose is converted to local space through the parent's inverse world transform, so `Transform`
stays consistent while Jolt keeps the authority. Hierarchy rules: [Scene System](scene.md#transform-hierarchy).

A static or kinematic body is not moved by its parent. One that rides on a moving entity (a pad, a building or a base
module on a turning planet, a dock on a station) names it as its `anchor` (*Anchor* in the inspector): each step it
moves with the frame of that entity (the `Spin` of a planet kept in double), keeping the place it had in it at the
first step, as the terrain patches of a planet do; a kinematic one moves at the velocity of its point, so the bodies
resting on it are carried along, a static one is placed. Under a time warp on rails both are placed.
