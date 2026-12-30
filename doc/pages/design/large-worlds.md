# Large worlds {#page-design-large-worlds}

[TOC]

Design of the capabilities that let a game span any scale and any time span, from a room to a star system. Each brick
also serves smaller games: splines carry isometric roads, data tables carry management games, the floating origin
carries open worlds. The articulated bodies are in [Physics API](physics-api.md), the sockets in
[Skeletal animation](skeletal-animation.md).

## Precision

A 32-bit float keeps 24 bits of mantissa: its step is about 8 mm at 100 km and 1 m at 10 000 km. A 64-bit double
keeps a step of 0.1 mm at 10<sup>12</sup> m. World positions are stored in doubles; everything the GPU and the
physics solver see is relative to a local origin, in floats.

```mermaid
flowchart LR
    W["World position<br/>(double, 64 bits)"] -->|minus origin| L["Local position<br/>(float, near the origin)"]
    O["Floating origin<br/>(moves with the player)"] --> L
    L --> P["Physics world<br/>(Jolt, per region)"]
    L --> C["Camera-relative<br/>model matrices"]
    C --> G["GPU<br/>(reversed-Z depth)"]
```

| Decision          | Choice                                                                                                 |
|-------------------|--------------------------------------------------------------------------------------------------------|
| Rendering         | Model matrices built relative to the camera on the CPU, in double, then cast to float                  |
| Depth             | Reversed-Z with a floating-point depth buffer and an infinite far plane, on Vulkan and OpenGL          |
| World coordinates | `WorldPosition` in double beside the float `Transform`; scenes without it use the float positions only |
| Floating origin   | Shifted when the focus leaves a radius; transforms, bodies, audio, particles and the AI points follow  |
| Owl Nest          | Gizmos, picking, snapping and the camera work in world coordinates; the inspector shows doubles        |
| Serialisation     | Scenes and saves store world positions in double                                                       |

## Gravity and time {#large-worlds-gravity}

User reference: [Gravity](../physics.md#gravity), [Time Warp](../physics.md#time-warp),
[Simulation Level of Detail](../physics.md#simulation-lod).

- Gravity fields: `GravitySource` (uniform, point and spherical), several summed with the world gravity, per-body scale
  and opt-out, on the 2D and the 3D physics
- Trajectory prediction: `PhysicCommand::predictTrajectory`, Lua `physics.predict_trajectory`, drawn in the viewport
- Time warp: the scene clock scaled up to 100000; above `railsTimeScale`, bodies leave the solver for analytic
  propagation (`math::propagateKepler`, conic arcs around the dominant source) and come back when the warp drops
- Simulation level of detail: `SimulationLod`, entities far from the focus follow a coarse model supplied by the game,
  on a slower tick; promotion and demotion are events, deterministic on the simulation
- Spheres of influence (Laplace) and a patched gravity model: the solver can follow the conics of the time warp
- Atmospheres: an exponential density around a source, the drag of the bodies with a drag area, read from Lua
- Orbits of the sources themselves: `Orbit` moves a moon around its planet and a planet around its star, parents first
- Orbital elements both ways (`math/Orbit.h`), the orbit of a body and its path in C++ and Lua (`getOrbit`,
  `getOrbitPath`)

| Decision                                                                                                                                  | Why                                                                                         |
|-------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------|
| World gravity is a scene setting; fields add to it, scaled by the body's `gravityScale`; `gravityFields` off keeps the world gravity only | One gravity for ordinary games, fields for the others, a per-body opt-out                   |
| Fields are applied as a force before each step, read from the world position of the source                                                | The solver integrates them like gravity: contacts, sleeping and snapshots need nothing else |
| Types: `Uniform` (zones), `Point` (inverse square), `Spherical` (a solid ball inside its `radius`)                                        | A planet surface and a black hole come from the same component; no singularity inside       |
| Trajectory prediction integrates as the solver does, collisions ignored, sources where they stand                                         | The drawn path matches what the solver does until the first contact                         |
| Rails are closed-form Kepler orbits in universal variables, in double, with the deterministic maths                                       | One evaluation for any warp duration; the same bits on every target                         |
| Patched conics: each body follows the smallest sphere of influence holding it (Laplace's radius around the parent source); a uniform pull gives a parabola | No n-body integration on rails; the source changes where the orbit around it is the better one |
| A railed arc is kept in double from its epoch and evaluated for the whole time since                                                     | No rounding from step to step: a long warp far from the origin does not drift               |
| The time warp caps the ticks at `railsTimeScale` and lengthens each one by `getRailsFactor()`                                             | The tick count per frame stays bounded at any scale                                         |
| On rails the solver stops: sleeping bodies stay, a body reaching a source's `radius` stops on it, moving sources carry their orbiters     | A conic means nothing under the surface, and the stopped solver cannot catch a landing      |
| A demoted body sleeps held by the solver (`setSimulated`) instead of being removed                                                        | Snapshots, joints and contacts stay consistent; promotion needs no rebuild                  |
| The focus is every enabled `StreamingSource`, else the primary camera; `hysteresis` separates demotion from promotion                     | Same focus as the world partition; no switching on the edge                                 |
| `owl.simulation_lod` runs on the tick in the `Scripts` phase before `owl.scripts`, in a fixed entity order                                | Promotions and demotions fall on the same ticks in a replay                                 |
| An `Orbit` stores its advancing mean anomaly in the component, moved on the tick before the physics, parents first                       | Saves, copies and replays keep the sky as it is; the bodies see the sources where they stand |
| A demoted script gets `on_coarse_tick(dt)` instead of `on_update` and `on_tick`; the `Rails` model follows the arc, `Hold` stays          | The game supplies the coarse model; the engine only decides when it runs                    |

## Planetary terrain {#planetary-terrain}

A renderer-stack layer, like the voxel and isometric ones, composing with the 3D layer and the HUD. User guide:
[Planets](../planets.md).

- `RendererPlanet` layer and `Planet` component: cube-sphere quadtree LOD, chunks built in the background
- Horizon culling, skirts, ancestor chunks standing in while a chunk builds
- Heights from a PCG graph (`output.height`) and a triplanar detail noise
- Atmospheric scattering (single scattering, Rayleigh and Mie), seen from the ground and from orbit
- Scaled space: far planets drawn shrunk toward the camera by one factor per eye, level-0 chunks only
- Owl Nest: inspector, creation, picking, collider patch outlines; Lua `scene.get_planet_altitude`,
  `scene.get_planet_ground`
- Physics collision: static mesh patches streamed from the height function around the dynamic bodies, in the planet
  frame, deterministic; physics rays marched on the height function
- No height map read from an image file, no starfield behind the planet

## Star systems {#large-worlds-star-systems}

The lighting and the precision of a game whose bodies are spread over a star system or several. User reference:
[Star](../scene.md#star-component), [the sun of a planet](../planets.md#planets-sun),
[World positions](../scene.md#world-positions).

| Configuration        | Example                                                                                      | How it draws                                                                            |
|----------------------|----------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------|
| One star             | Planets and moons around a sun, every body lit from it                                       | A directional `Light` with a `Star` at the sun                                          |
| Bodies far apart     | A gas giant 30 million km from the home planet, both lit from the sun                        | Each planet takes the star from its centre, in scaled space too                         |
| Binary star          | Two stars of different colours on orbits around their barycentre, planets around one or both | Two `Star` lights; each planet takes the two brightest at its centre for its sky        |
| Hierarchical systems | Several star systems, each in a `Frame`, on orbits around a central black hole               | The stars are placed through their frames in double; a black hole is a `GravitySource` |
| Several views        | A flight camera and a map camera with a render target, far apart in the same frame           | A far render target draws relative to its own eye                                       |

### Light of the stars

| Decision                                                                                                         | Why                                                                                     |
|------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------|
| A `Star` is added next to a directional `Light`, not a light of its own                                          | The colour, shadows, flare and editor of the light serve as they are; no second sun type |
| `intensity` is the illuminance at `referenceDistance`, falling with the square of the distance                   | The designer sets the lux at the home planet; a far giant gets its share                |
| Light type 6 on the GPU: a position and the illuminance at the eye; the shader takes the direction per fragment | A mesh is lit from its own place in one light buffer for the frame                       |
| A planet in scaled space passes 1 over its drawn scale (`MeshDrawParams::starReceiver`)                          | Scaled space shrinks toward the eye: the drawn position over the scale is the true one   |
| The eclipses of the first three stars are passed per draw, those of a planet far from the eye from its centre    | A far planet is not dimmed because the eye stands on the night side of another           |
| A planet without `sun` takes the two brightest lights at its centre for its atmosphere, flat clouds and rings   | Two suns of two colours give two sunsets at the cost of a second scattering loop         |
| The first star casting shadows draws the cascades from its direction at the eye, the others shadow nothing       | The cascades follow the view; the far stars only light and eclipse                       |
| A scene without a `Star` draws as before                                                                         | The plain directional light keeps its meaning                                            |

Open: the volumetric clouds, the haze and the glint of the sea take the first sun only; a star past the threshold of
a receiver is not drawn as a point of the sky (the `Environment` image holds the far stars).

### Precision of every view

The float positions of the scene are relative to one floating origin, that of the primary camera, where the physics
needs it.

| Decision                                                                                                         | Why                                                                                   |
|------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------|
| A render target camera more than 10 km from the origin draws relative to its own eye                             | Below, a float keeps the millimetre; the primary view keeps its path unchanged         |
| A child is drawn from the double pose of its root (place and turn) with its float transform below the root       | A float turn of a far root times a lever of hundreds of km shakes it by centimetres    |
| The lights, planets, surface objects and world-space polylines take the same origin                              | Every position of the view is relative to one point                                    |
| The GPU world matrices of the scene are left out of a far view, each primitive gives its own transform           | The matrices of the scene are uploaded once per frame, in the space of the scene       |
| The spatial indices are culled with the view-projection moved back to the space of the scene                     | The boxes stay where they are; one float offset suffices for culling                  |
| Particles and trails are drawn from the eye moved to the space of the scene                                      | They are simulated there; they keep the precision of that space                        |

The cost is a walk up the hierarchy per drawn child, and per drawn root of a far view. `Scene::getEntityWorldPosition`
composes a child the same way, so scripts and the physics read the place that is drawn.

```mermaid
flowchart LR
    W["WorldPosition<br/>(double, in its Frame)"] --> E1["Primary eye<br/>(floating origin)"]
    W --> E2["Far render target<br/>(double minus its eye)"]
    E1 --> G1["Float matrices<br/>of the flight view"]
    E2 --> G2["Float matrices<br/>of the map view"]
    S["Star lights<br/>(position, illuminance at the eye)"] --> R["Direction per fragment,<br/>suns per planet centre"]
    R --> G1
    R --> G2
```

## World partition {#world-partition}

Streaming cells on world coordinates (double), additive scenes merged into the running one, loaded and unloaded around
the focus in the background through the task system, without a loading screen. User guide:
[World partition](../world_partition.md).

- `WorldPartition:` scene settings: cubic cells, load and unload radii, one scene per cell
- `owl.world_streaming`: cells read and parsed on the task scheduler, merged two per frame
- `StreamingSource` component, the primary camera when a scene has none
- The pack export follows the cell scenes and the planet graphs
- Owl Nest: cell table, drop to add, multi-select, move, viewport outlines; `scene.*_world_*` commands; no streaming in
  the editor viewport
- Lua `scene.is_world_cell_loaded`, `get_loaded_world_cells`, `set_world_streaming`

## Splines {#large-worlds-splines}

User reference: [Spline](../scene.md#spline-component), [viewport](../editor_viewport.md#viewport-splines).

| Decision                                                                                                      | Why                                                                                   |
|---------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------|
| The curve math is `math::SplineCurve`, the component `scene::component::Spline` holds one plus lanes and `up` | The math is reusable (camera tracks, roads of a tilemap) without the ECS              |
| Every interpolation is one cubic Bezier per segment (linear and Catmull-Rom converted to Bezier controls)     | One evaluator, one derivative, one exact split for every mode                         |
| Uniform Catmull-Rom, handles a sixth of the neighbour vector                                                  | Switching a curve to Bezier keeps its shape: the inspector copies those handles       |
| Arc-length table rebuilt by every setter, queries `const`                                                     | Sampling is a binary search, two systems may read one curve at once                   |
| Points in the space of the entity                                                                             | Moving, turning or scaling the entity moves the whole path; prefabs carry their paths |
| A lane is a name, a lateral offset and a height along `up`                                                    | Road lanes, rail tracks and formations without a second curve                         |
| `SplineFollower` (`owl.spline_followers`, `PrePhysics`) places the entity in world space, parent included     | Rails for cameras and carts; scripts drive speed, lane and distance                   |
| Orientation: -Z along the curve in 3D, +X on a 2D path (`up` along Z)                                         | A camera looks ahead; a 2D sprite faces its way                                       |
| Viewport gestures run `spline.*` commands, the inspector `component.set`                                      | Every edit is undoable and reachable from the console, macros and MCP                 |
| A point insert splits the Bezier exactly (De Casteljau)                                                       | Refining a path never moves it                                                        |

## Data tables {#large-worlds-data-tables}

User reference: [Data tables](../data_tables.md).

| Decision                                                                                                    | Why                                                                               |
|-------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------|
| A `.owltable` YAML asset (format 1): columns, then one map per row keyed by column name                     | Diff-friendly, a reordered column does not move the values                        |
| Seven column types: Integer, Float, Bool, Text, Enum, Asset, Reference                                      | What the sample games need (prices, flags, choices, icons, links between tables)  |
| Rows have a unique `key`; a Reference cell holds the key of a row of another table (or its own)             | Keys survive reordering; scripts read rows by name                                |
| A row rename does not rewrite the referencing tables; the grid shows an unknown key in red                  | No hidden edit of other files; the broken link is visible                         |
| Asset cells and the table of a Reference column are stored by GUID                                          | Rename and move in the Content Browser keep them valid, like the other references |
| Cells always have the type of their column; a type change converts them                                     | Lua never meets a string where it expects a number                                |
| `DataTableLibrary` in `app::EngineContext` caches each table once, cleared when Owl Nest saves a table      | No static state; the game and the editor see the saved values                     |
| The export follows quoted `.owltable` paths in scripts, Reference tables and Asset cells                    | A table and what it names ship with the game                                      |
| The grid document runs `table.*` commands on its own undo history, typing previewed then committed on leave | Same pattern as the sound cue and localisation documents                          |
| Lua `datatable.*` (not `table`, the Lua library)                                                            | No clash with the standard `table` functions                                      |

## Sequences {#large-worlds-sequences}

User reference: [Cutscene sequences](../sequences.md), [SequencePlayer](../scene.md#sequence-player-component).

| Decision                                                                                                                      | Why                                                                   |
|-------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------|
| A `.owlseq` YAML asset (format 1): a duration, camera tracks and event tracks of keys sorted by time                          | Diff-friendly; one file per cutscene                                  |
| A camera track is a shot, live from its first to its last key; the last unmuted shot spanning a time drives the camera        | Cuts and overlaps without a separate edit list                        |
| In a gap the shot that ended last holds its last key; before any shot the earliest holds its first                            | The camera is never left without a pose                               |
| Easing per key: Smooth (Catmull-Rom through the neighbours, flat at the ends of a track), Linear, Step (cut)                  | Smooth moves and hard cuts in one track; rotations take the short way |
| Rotations and fields of view stored in radians, shown in degrees in Owl Nest                                                  | Same units as the transform components                                |
| Event keys call a Lua function by name in the script of the player entity, else the scene script; a seek calls none           | Cutscenes drive the story from scripts; scrubbing has no side effect  |
| `SequencePlayer` keys are in the space of the player entity (of its parent when it drives its own camera)                     | Moving the entity moves the cutscene; prefabs carry theirs            |
| The driven camera becomes primary while playing; the cameras it replaced are primary again at the end, then `onFinished` runs | The game camera comes back without script help                        |
| `owl.sequences` runs in `PostPhysics`, after `follow_target`                                                                  | The cutscene pose wins over the camera followers                      |
| `SequenceLibrary` in `app::EngineContext` caches each file, cleared when Owl Nest saves a sequence                            | No static state; the game and the editor see the saved keys           |
| The export packs the `.owlseq` of every `SequencePlayer`                                                                      | A cutscene ships with the game                                        |
| The Sequencer runs `sequence.*` commands on its own undo history; **Key from view** is a `sequence.set_key` or `add_key`      | Every edit is undoable and reachable from the console, macros and MCP |
| The Sequencer docks under the scene and previews on one of its `SequencePlayer`s; the scene keeps the viewport and Hierarchy  | Keys are placed in 3D, in the space they play in                      |
