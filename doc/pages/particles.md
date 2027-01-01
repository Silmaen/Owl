# Particles and effects {#page-particles}

[TOC]

**Level:** Confirmed. **Read first:** [Scene and Components](scene.md).

Particle emitters, ribbon trails, emissive effects and lens flares, in 2D and in 3D.

## Set up the layer

Particles and trails are drawn by a `RendererParticles` layer of the render stack (Project Settings, or
`project.add_render_layer`). Put it after the world layers it decorates and before the HUD layers: it draws with the
scene camera, perspective or orthographic, depth tested against what the layers before it drew.

```yaml
RendererStack:
  - Type: RendererMesh
    Name: mesh_world
  - Type: RendererParticles
    Name: particles
  - Type: Renderer2D
    Name: ui
```

An emitter or a trail is drawn by the layer its `RendererTag` names; untagged, by the first particle layer of the stack.

Over a raycast layer, the scene camera is the top-down camera of the map: set `Projection: Raycast` on the particle layer,
with the `Fov` of the raycast layer, and the particles are drawn in its first-person view. The eye stands on the map
plane at the camera position and looks along the camera's local +Y; the world Z is the height above the eye, the floor
at -0.5 and the ceiling at 0.5, as for the raycast sprites and the HUD markers. The walls and the sprites hide the particles behind them.

```yaml
  - Type: RendererRaycast
    Name: raycast_world
    DefaultConfig: {Fov: 75}
  - Type: RendererParticles
    Name: raycast_fx
    DefaultConfig: {Projection: Raycast, Fov: 75}
```
When an edit leaves particles or trails in a scene whose project stack has no particle layer, Owl Nest appends one at
the end of the stack. In Edit mode the viewport draws a sparkle at every emitter, which selects it on a click.

## ParticleEmitter

The particles are simulated on the GPU by a compute shader, on OpenGL as on Vulkan; on the Null backend the same
simulation runs on the CPU, with the same random numbers (a hash of the seed, the spawn number and a channel). Colour
and size over life are read as 16 samples; the compute pass runs before the frame's render passes and never splits one,
and on Vulkan the particle buffers stay on the device.

An emitter keeps at most `maxParticles` particles: past it the oldest one is replaced. The CPU counts the emission
and hands the GPU a range of slots of a ring, with no atomics.

| Group    | Fields                                                                                                                    |
|----------|---------------------------------------------------------------------------------------------------------------------------|
| Emission | `maxParticles` (1 to 65536), `rate` per second, `burst` at each start, `duration` (0: forever), `loop`, `seed`            |
| Life     | `lifetimeMin`, `lifetimeMax` in seconds                                                                                   |
| Shape    | `shape` (`Point`, `Sphere`, `Box`, `Cone` along +Y, `Circle` in the XY plane for 2D), `shapeSize`, `coneAngle`            |
| Motion   | `speedMin`, `speedMax`, `velocity` (entity space), `gravity` (world), `drag`, `spinMin`, `spinMax`, `space`               |
| Look     | `sizeMin`, `sizeMax`, `sizeOverLife` (curve), `color`, `colorOverLife` (gradient), `emissive` (nits), `blend`, `texture`  |
| Trails   | `trailLength` (0 to 16 points), `trailInterval` in seconds, `trailWidth` relative to the particle                         |
| Play     | `playOnStart`: the emission starts with the scene in Play; off waits for a script                                         |
| Light    | `lit`, `castShadows` (alpha emitters)                                                                                     |
| Wind     | `windResponse` (`World` space)                                                                                            |
| Smoke    | `smokeVolume` (entity of a `Grid` volume), `smokeAmount`, `smokeRadius`                                                   |

- `space: World` leaves the particles where they were spawned when the entity moves; `Local` carries them along.
- `blend: Additive` adds the particles to the scene in any order (fire, sparks, magic); `Alpha` blends them over it,
  sorted far to near on the GPU (smoke, dust), at most 1024 particles. Emitters are not sorted between them.
- Without a texture a particle is a soft disc.
- `softDistance` (world units, 0: off) fades a particle out as it comes within that distance of the 3D geometry behind
  it (opaque meshes and voxels), so smoke has no hard edge where it cuts the ground. The frame then records one depth
  pass of the 3D scene for the particle layers; sprites and tilemaps are not part of that depth. Lua:
  `entity.set_particle_soft_distance`.
- `lit` (alpha emitters) lights the particles by the sun and the ambient, their colour as an albedo; `castShadows`
  draws them into the sun shadow cascades with their opacity as a dithered coverage. Lua
  `entity.set_particle_lighting(id, lit, cast_shadows)`.
- `windResponse` (`World` space) is how fast the particles take the wind of the [`Atmosphere`](scene.md#atmosphere-component),
  per second: 0 ignores it, 1 reaches most of it within a second.
- While it emits, an emitter with a `smokeVolume` puffs `smokeAmount` of smoke per second, in puffs of `smokeRadius`,
  into the `Grid` [Volume](scene.md#volume-component) of that entity.
- An emitter that does not emit, has no burst asked and whose particles all died is idle: neither simulated nor drawn.
  A burst (`entity.particles_emit`) wakes it, even one that never played, and spawns where the emitter is then.
- Particles and trails follow a shift of the floating origin.
- Particles do not collide with the geometry; there are no vector fields nor sub-emitters.

Presets: `Fire`, `Smoke`, `Sparks`, `Magic`, `Snow` (`renderer::makeParticlePreset`, Owl Nest **Create > Effects**).
A preset is a `ParticlePreset` value; an emitter has no asset of its own, it is an entity saved like any other.

## Trail

A ribbon behind the entity, facing the camera: a point is recorded each time the entity moved `minDistance`, and lives
`lifetime` seconds (`maxPoints` at most, up to 128). `width` with `widthOverLength`, and `color` with `colorOverLength`
from the entity (0) to the tail (1); the defaults taper and fade it. `emissive` and `blend` as for the particles. A
trail on a child entity follows its parent.

## Emissive effects

`emissive` is a luminance in nits, pre-exposed like the lights by the exposure of the camera (EV100): the particles and
trails then go above 1 in the HDR scene colour and the bloom of the camera makes them glow. Expect a few hundred nits
in a candle-lit room (EV100 4), tens of thousands under the sun (EV100 15).

## Lens flares

A camera with **Lens flares** (post process) shows the flares of the lights whose **Lens Flare** strength (`flare`) is
above 0, the sun included: a glow with streaks at the light, a halo around the centre of the image and ghosts along the
line from the light through the centre. A light flares with the pre-exposed illuminance it gives at the camera, times
its strength, the brightest 8 at once. The disc of each light (the sun, a disc, sphere or rectangle light; a few pixels
for a point or a spot) is tested, with 16 depth samples around it, against the depth of the meshes and voxel worlds:
hidden it does not flare, half hidden it flares half. In Play the change is eased over about a tenth of a second, so a
craft that crosses the sun dims its glare without a blink. A directional light also flares with the share of its disc
the planets with `eclipses` leave to the eye, as it lights the scene: behind a moon, the sun does not flare. Lua sets
the `flare` of a light and these camera fields with `entity.set_field(id, "Light", "flare", value)` and
`entity.set_field(id, "Camera", "lensFlareIntensity", value)` ([reference](lua-api-entities.md)), so a game shrinks the
flare of a sun seen from far away.

| Camera field         | Default | Meaning                                                                 |
|----------------------|---------|-------------------------------------------------------------------------|
| `lensFlare`          | `false` | Show the lens flares                                                    |
| `lensFlareIntensity` | `1`     | Strength of every flare                                                 |
| `lensFlareGhosts`    | `4`     | Ghosts per light, 0 to 8                                                |
| `lensFlareSpacing`   | `0.45`  | Distance between two ghosts, a fraction of the line centre to light     |
| `lensFlareHalo`      | `0.6`   | Radius of the halo, a fraction of the image height                      |
| `lensFlareSize`      | `0.12`  | Size of the glow at a light, a fraction of the image height             |

## In Owl Nest

- **Create > Effects** adds an emitter from a preset (`entity.create_particle_emitter`).
- In Edit mode every emitter plays in the viewport; the inspector's **Preview** row pauses, restarts, stops or bursts
  it (`particles.preview`, also in Play), without changing the scene.
- The inspector edits every field, the colour over life in a gradient editor (double-click to add a stop, right-click
  to remove it) and the size over life in a curve editor; every edit is undoable.
- Particles are picked in the viewport: a click selects their emitter.

## In Lua

```lua
entity.particles_play(id)        -- start or resume
entity.particles_pause(id)       -- freeze
entity.particles_stop(id)        -- stop emitting, the living particles finish
entity.particles_restart(id)     -- clear and start again
entity.particles_emit(id, 30)    -- a burst now
entity.particles_is_emitting(id)
entity.set_trail_enabled(id, false)
```

Reference: [Lua API, entities](lua-api-entities.md).
