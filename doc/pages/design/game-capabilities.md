# Game capabilities {#page-design-game-capabilities}

[TOC]

What a game built on the SDK, in Lua and its own C++, needs from Owl Engine 1.0 and does not find yet. Each entry
may reshape the API it touches until 1.0.0 is released; from then on the [API freeze](../api_stability.md)
applies. Every authored object among them ships its editor support in the same change
([editor coverage](ongoing-quality.md)). Gameplay stays in the game: fuel, stages, aerodynamics per part, transfer
windows, autopilot, life support.

## Physics and simulation {#game-capabilities-physics}

- **Variable part mass**: `PhysicCommand::setPartMass` updates the mass, center of mass and inertia of the assembly
  and keeps its shapes; today they change on attach and detach only.
- **Rigid large assemblies**: the cost of a detach measured on a 200-part assembly, and an optional per-joint
  iteration count if the measure calls for it; today the solver iterations are set per scene.
- **Orbits off the scene**: a body-less orbit record (elements, epoch, reference body) propagated on rails and handed
  back to a body on load, `PhysicCommand::setRailsOrbit` / `getRailsOrbit`; `predictTrajectory` across spheres of
  influence.
- **Distant groups**: optional physics regions, one Jolt world and one origin per group of entities, an entity moved
  from one region to another; today one world and one origin per scene.
- **Fluids and buoyancy**: `PhysicCommand::getFluidAt` (density, surface height) and an optional buoyancy force.
- **Position servos**: a position mode (target, gain) as a new value of the joint motor.
- **Character controller**: a `CharacterController` component on Jolt `CharacterVirtual`, its up opposite to the
  local gravity.
- **Time-rate subspaces**: one clock per subspace in a network session, a player moved from one subspace to another.
- **Interstellar scale**: a `Frame` component, a double-precision origin per system, the scene switching between
  frames.
- **Moving a dynamic body from a script**: `transform.set_world_position` on the root of a dynamic body teleports
  its body too, and `lua-api-entities.md` says so; today the next step puts the entity back.
- **Releasing a group of parts**: `physics.detach(id, {subtree = true})` gives a part and the parts below it one body
  of their own, with their mass and inertia.

## Rendering {#game-capabilities-rendering}

- **Graphics quality**: `renderer::QualitySettings` (render scale, shadows, LOD bias, MSAA, budgets) with named
  presets, saved by `SettingsManager` and reachable from Lua.
- **Editable meshes**: `Renderer3D::updateMesh`, and `mesh.create` / `mesh.update` in Lua.
- **Several outlines**: `Scene::setOutlines` on a list of entities.
- **Isolated views**: a `RenderTarget` option rendering only its own layers, with its own post-processing.
- **Planet surroundings**: a shell pass on `Planet` (clouds, rings), oceans, night lights, eclipses and the
  instancing of surface objects; the number of planets drawn at once measured and documented.
- **Planet maps**: `RendererPlanet::bakeMap` writes the heights and the layer weights of a planet to a texture.
- **Decals and soft particles**: a decal projector component, a depth-fade option on `ParticleEmitter`.
- **Shadows at every scale**: `cascadeSplits` on the directional light.
- **Stable horizon**: MSAA on the world targets, geomorphing between planet levels of detail, aerial perspective
  fading distant terrain into the sky.
- **Sky and exposure from a script**: the `Environment` intensity and the camera exposure reachable from Lua, and a
  sky blend driven by the altitude in a `Planet` atmosphere.
- **One atmosphere from both sides**: the in-scattering and the transmittance integrated along the view ray, inside or
  outside the shell, applied to the ground and the meshes, so crossing the shell does not change the look.
- **Terrain layer surfaces**: an optional normal map and a roughness per terrain layer, blended with the layer
  weights, the sea smooth.
- **Filtered sky**: the `Environment` image sampled with filtering, stars and sun disc drawn at screen resolution.
- **Sun of the atmosphere**: a `sun` reference on the `Planet` atmosphere, and an ambient term from the sky by
  altitude.
- **Canvas order**: each canvas drawn whole in `sortOrder`, its texts and images included.
- **Turned widgets and upright views**: a render target shown by a `UiImage` the right way up, and
  `ui.set_rotation` turning a widget about its pivot.

## SDK and tools {#game-capabilities-sdk}

- **Host functions in Lua**: `registerHostFunction(path, function)`, applied to every new Lua state of a scene.
- **Game executable**: a C++ and Lua project in the SDK, a page on the game executable (entry point, mounting of the
  packages) and an export option shipping it in place of the runner.
- **Build image**: a public image pinned by digest, the minimum glibc and libstdc++ written down.
- **In-game editing**: `scene::EditHistory` bound in Lua, `scene::pickMesh(ray)`, snapping helpers in `math/`.
- **Editor-like HUD**: `scene::renderPreview` of a model, `UiTable`, `UiPlot`, drag and drop and reorderable lists.
- **Persistent worlds**: tables in `gamestate`, `save.register_migration(version, function)`, an autosave policy, the
  size and load time of a large save measured.
- **Storefront**: an optional `platform::Storefront` interface (achievements, cloud saves, presence) with an empty
  implementation; a store SDK stays a game module.
- **Patching mods**: a `patches:` list in the manifest (resource, row, field, operation), `maxVersion` and
  `conflicts:` on dependencies.
- **Owl Nest archive**: every entry under one top-level folder, `runners.json` and `web/` in the platform folder, the
  package test exporting a non-host target from the unpacked archive.
- **User folder**: the Owl Nest settings, layout, recovery copies and runner cache under the user data directory of
  the platform; next to the binary only for a portable install.
- **Command line**: `OwlNest --help` printing the usage, the options listed in the game export page.
- **No display**: `OwlRunner` ending on an error and an exit code when no window can be made.
- **Project hot reload**: the renderer stack and the input actions reloaded when `owl_project.yml` or
  `input_actions.yml` change.
- **Hierarchy from Lua**: `entity.get_children`, `entity.get_parent` and `entity.set_parent`; `on_entity_spawn` for
  every entity of a spawned prefab, in scene scripts too.
- **Packs in headless runs**: `OwlRunner --frame-bench` mounts the packs of the project, and the smoke test of an
  exported game runs on a fixed time step.
- **Verifiable downloads**: a SHA-256 published for every archive, readable by a tool, and the user agent a tool
  sends to the delivery server written down.
- **Physics queries from Lua**: the frame of every call written in the reference, the velocity of the assembly for a
  merged part, `on_joint_break` in scene and mod scripts, `entity.set_visible`.
- **Loading without a stop**: `scene.preload(path)` on a worker with a progress value, the planet height map and the
  graphics pipelines built on the workers, the first frames of the scene drawn off screen before the switch.
- **Scene transition look**: a loading scene or a `.owlhud` named by `transition_to`, drawn while the next scene
  loads.

## Modding {#game-capabilities-modding}

- **Messages between scripts**: `events.on`, `events.off` and `events.emit` shared by the scene, HUD and mod scripts
  of a scene, the payload copied between their states.
- **Components of an absent pack kept**: an unknown component read from a scene, a prefab or a save kept as opaque
  data, written back as it was, and listed by `scene.get_unknown_components()`.
- **Render layers from packs**: a `renderLayers` key in a pack manifest inserting layers of existing families into the
  renderer stack before or after a named layer, in load order.
- **Sandbox for shared mods**: the bindings a mod reaches audited, network and `user://` access granted per pack in
  its manifest, and the page stating what a mod can reach.
- **Time per mod**: the script time of each pack per frame, readable from Lua for a mod screen.
- **Native plugins**: a pack carries native plugins over the versioned C interface
  ([Engine extension](engine-extension.md#engine-extension-plugins)), loaded by the runner and by a game executable,
  adding render layers, components, Lua functions and physics steps; off unless the game allows them.

## Sound control {#game-capabilities-sound}

- **Pitch, position and filter from Lua**: `sound.set_pitch(handle, pitch)`, `sound.set_position(handle, x, y, z)` (the
  sound becomes spatial, its Doppler from the motion between two calls) and `sound.set_filter(handle, gain, gain_low,
  gain_high)` on the handles of `sound.play` and `entity.sound_play`.
- **Entity sources from Lua**: `entity.sound_play(id)` starts the `SoundSource` of an entity and returns its handle,
  `entity.sound_stop(id)` stops it.
- **Click sounds**: a `clickSound` cue on `UiButton` and `UiSlider`, played on the click and on each change of the value,
  edited in the inspector.

Shown in the Engine Demo: the engine of the far orbit follows the throttle and is muffled on the map, its beacon is heard
from the debris, and the menu buttons click.

## Planet worlds {#game-capabilities-worlds}

- **Liquids**: named liquid profiles on a `Planet` (water, lava, methane, acid, mercury, oil, plasma): colour, emission,
  roughness, reflectivity, iridescence, a second matter (crust, veins, swirls), density and flow speed; the `Fluid` of the planet takes its density from the profile.
- **Scenery in the liquids**: the bed and the sunken objects show through a clear liquid, the surface mirrors the relief
  and the craft of the frame, a glowing liquid lights its banks; each set by the graphics quality.
- **Waves and shores**: animated waves on the liquid surface, foam along the shores, emissive liquids glowing on the
  dark side; off by default, enabled per planet.
- **Below the surface**: the sea floor keeps its relief, the camera under a liquid sees the fog and the colour of its
  profile and the surface from below; off by default, enabled per planet.
- **Continents that differ all round**: a height map per side of a planet instead of one repeated on its six sides; off
  by default, enabled per planet.
- **Rivers and channels**: splines on a planet carving a bed into the relief, filled with a liquid profile (a river,
  a lava flow) or left dry (a canyon), flowing along their bends, or a level lake with its own liquid; edited in Owl
  Nest like the other splines.
- **Free materials and biomes**: any number of named ground layers, each with its altitude, slope, latitude and
  regional noise rules; biome presets (temperate, desert, tundra, volcanic, airless); scatter rules targeting layers
  by name, so rocks and plants follow the kind of planet.
- **Free-form bodies**: a small body whose base shape comes from a signed distance function or a mesh instead of a
  sphere, with the same levels of detail, collisions and a gravity centred on its mass.

## Assemblies, terrain and settings {#game-capabilities-assemblies}

- **Part mass without a rebuild**: `setPartMass` scales the mass of the part's collider and updates the mass, centre
  of mass and inertia of the body, keeping its shapes and velocity; benchmarked in `test/bench/`.
- **Several releases in one call**: `PhysicCommand::detach` and `physics.detach` take a list of parts, subtrees
  included, and rebuild each assembly left once.
- **Steady terrain under a moving eye**: each morphing vertex carries its parent's normal and height value, blended
  with the position; a split keeps the parent until its four children are built, a merge keeps the cached children
  until the parent is built, a stand-in morphs like a leaf, and the ancestors of every drawn chunk stay cached.
- **Planets under MSAA**: a planet layer drawn after another multisampled 3D layer keeps its planets and sky, proven
  by a render test at 1 and 4 samples.
- **Planet detail in the quality settings**: `QualitySettings::lodBias` scales the split distance and the deepest
  level of the planet quadtree.
- **Frame rate from the settings**: `vsync` and `frame_rate_limit` built-in settings applied by `settings.apply()`
  when the game owns its window.
- **Widget colours from Lua**: `ui.set_color(id, r, g, b, [a])` on the main colour of a widget, with or without a HUD
  theme.
- **Terrain detail finer than the height map**: `detailOctaves`, `detailLacunarity`, `detailGain` and `detailMask` on
  the detail noise, and a draw-only micro relief (`microAmplitude`, `microWavelength`) leaving the collision alone.
- **Text typed from Lua**: `input.get_typed_text()` gives the characters of the tick or frame in UTF-8, the layout, the
  dead keys and the input method applied, recorded in replays.
- **Lines at map distances**: polylines draw at any distance a reversed-Z depth holds, proven by a render test with
  rings 1e11 and 1e12 m away.
- **Blended layers at a render scale**: a layer of blended meshes drawn at a reduced scale lands over the scene behind
  it, proven by a render test.
- **An `Orbit` placed from Lua**: `physics.set_orbit` sets the elements at an epoch of the rails clock and places the
  entity at once; `physics.get_orbit` reads them back, and the rails take the moving source.
- **Planets in order in scaled space**: one scale per camera keeps a far moon behind a nearer planet.
- **Sunlight on planets far apart**: a `Star` next to a directional light lights each mesh and each planet from where
  it stands, scaled space included; a planet takes the two brightest stars for its sky, so binary stars of two colours
  draw ([Large worlds](large-worlds.md#large-worlds-star-systems)).
- **A camera far from the floating origin**: a render target camera far from the origin draws relative to its own eye
  in double, proven by a render test 45 million km away.
- **Landing on a body the game moves**: a planet moved from a script at every step moves its ground at the speed of
  the move, so a craft sets down on a moon that carries no `Orbit` ([Physics](../physics.md)).
- **Undocking from Lua**: `physics.remove_joint` takes the joint of an entity away; `physics.set_joint_axis` takes its
  mode in any case and keeps the bounds left out.
- **Planets from data**: `entity.set_field` and `get_field` reach the fields of `Planet` and `GravitySource`, and a
  planet spawned from a prefab or given a new graph builds its height map on the workers.
- **Craters and baked heights**: a `points.craters` PCG node (bowl, rim, ejecta, power-law radii), and the height maps
  of the planets evaluated at export into the pack and the cook cache, loaded when they match.
- **No flare from an eclipsed star**: the flare of a directional light takes the share of its disc the planets with
  `eclipses` leave to the eye.
- **Large moons sharp from orbit**: a relief map of up to 2048 texels a face on a large body and height maps of up
  to 4096 cells in 16 bits, the memory of each stated in the planet page.
- **Summits out of the air**: the shell of a continuous atmosphere leaves the ground that rises above the sea sphere
  to the air the ground draws, so a volcano out of the atmosphere shows no seam from orbit.
- **Terrain culled by the view**: the planet chunks outside the frustum of the camera or of a shadow cascade are
  left out, so a ground view draws the terrain in front of it.
- **Landforms on free shapes**: a crater or a ridge on a lump costs what it costs on a sphere, for the drawing and
  the ground queries alike.
- **Surface objects on small bodies**: the scatter cells of a free shape follow its base radius and a rule out of reach
  of the ground costs nothing, the cells placed on the workers, so pebbles stay cheap on a moonlet or a lump.
- **Ground covered with small objects**: tens of thousands of rocks and plants around the eye, on the plains as on
  the highest ground, drawn in a few instanced draws with levels of detail and a shadow distance a rule; the solid ones
  asked for at every frame by a script.
- **Dry bodies below their plains**: a `Planet` without a sea (`sea: false`) keeps the relief, the layers and the
  surface objects of its canyons and basins below the sea level instead of drawing them as a flat sea.
- **Ring rows on the game clock**: a `DebrisField` with `ownClock` turns its Kepler rows on a `time` a script writes
  each tick, blended between ticks like a `Spin`, so a clock that runs ahead of the scene keeps the shear of a ring.
- **Lines at every quality**: the polylines of a reduced or multisampled layer are drawn after its composite, at the
  frame size, proven by render tests over a planet layer.

## Weather and volumes {#game-capabilities-weather}

- **Shadows and light of particles**: `ParticleEmitterSettings::lit` lights the alpha particles by the sun and the
  ambient (`Renderer3D::getMediumLight`); `castShadows` draws them into the sun shadow cascades with their opacity as a
  dithered coverage. Lua `entity.set_particle_lighting(id, lit, cast_shadows)`.
- **Wind**: the `Atmosphere` carries `wind`, `windAloft` at `windAloftAltitude`, `gustStrength` and `gustScale`;
  `physics.get_wind(x, y, z)` reads it and the drag works on the velocity relative to it. `World`-space particles drift
  with it through `windResponse`, the volumes through `Volume::windDrift` and the cloud shells of a `Planet` turn with
  it.
- **Volumes**: a `Volume` component, a box or a sphere of participating medium (source `Noise`, `Texture` as a 3D
  texture in slices, or `Grid`; extinction, albedo, anisotropy, coverage, edge fade), ray marched by `VolumePass` after
  the opaque world of a mesh layer, lit by the sun with self-shadowing and by the ambient, depth tested and blended
  before the particles and the blended meshes. `QualitySettings::volumeSteps` sets the march (16, 32, 48 and 96 in the
  presets `low` to `ultra`).
- **Smoke written at run time**: `ParticleEmitter` `smokeVolume`, `smokeAmount` and `smokeRadius` puff into a `Grid`
  volume; Lua `entity.volume_inject`, `volume_clear`, `get_volume_smoke` and `set_volume_enabled`. The grid is carried
  by the wind and halves every `dissipation` seconds.
- **Shadows of volumes**: `Volume::castShadows` draws the volume into the sun cascades, a stochastic coverage drawn
  from its optical depth, so the terrain and the meshes receive its shadow.
- **Volumetric planet clouds**: a `Clouds` shell of a `Planet` with `volumetric` is a ray marched layer between two
  spheres (`height`, `thickness`, `coverage`, `cloudType` from stratus 0 to cumulus 1, `extinction`, `noiseScale`), its
  texture the weather map, lit by the sun and the ambient and faded into the haze; the steps come from `volumeSteps`.
  The layer is marched against the depth of the planet layer, so the relief hides the clouds behind it, into a target
  at `QualitySettings::cloudScale` of the frame (a quarter in `low`, a half in `medium` and `high`, the whole in
  `ultra`) filtered up with the depth as a guide. Beyond `volumetricRange` over the top of the layer (from orbit) the
  textured sphere draws instead.

Each of them is authored in Owl Nest like its neighbours and shown in the Engine Demo.

## Frame budget {#game-capabilities-budget}

A game of large worlds is playable on modest hardware and a handheld only when every frame stays in budget.

- **Steady far children**: a child of a turning root is drawn and placed from the root's pose in double, so a site
  600 km from the centre of its planet holds to the millimetre ([Large worlds](large-worlds.md)).
- **Every part in one call**: `physics.read_parts` reads the world pose, the velocity and the air of every part of an
  assembly into flat arrays and `physics.add_part_forces` pushes them all, in place of one call per part and value
  ([Physics](../physics.md#assembly-batch)).
- **One draw per material**: `AssemblyDrawing` merges the static parts of an assembly into one mesh per material, built
  again on the workers when a part changes, each part still picked and outlined on its own
  ([Scene](../scene.md#assembly-drawing)).
- **Heat and wear by part**: `PartLook` makes a part glow, darken with soot or whiten with frost, from its temperature
  or from `physics.set_part_looks`, through one small buffer by assembly that leaves the merge alone
  ([Scene](../scene.md#part-look-component)).
- **Bending drawn only**: `AssemblyDrawing::flexibility` bends the drawing of a rigid assembly under the loads through
  its links, the body and its colliders staying straight ([Scene](../scene.md#assembly-drawing)).
- **Far assemblies as cards**: `AssemblyDrawing::impostor` draws an assembly smaller on screen than
  `QualitySettings::impostorScreenSize` as a card of an atlas captured from 24 directions, shared by identical
  assemblies and drawn in one call ([Renderer](../renderer.md#renderer-meshes)).

- **Frame budget guards**: the `budget/frame/*` benchmarks play reference views of large worlds (a cockpit by a
  station, the eye by a small free-shaped body, a planet ground), rendering included, in the `bench` job.
- **Depth read once**: the depth attachment of a frame sampled by the post process, the outline and the composite of a
  reduced layer, and copied for the effects, in place of the depth passes that drew the scene again; the occluders of
  the occlusion culling, the multisampled layers and the cloud depth keep a pass of their own
  ([Frame graph](../renderer.md#renderer-frame-graph)).
- **Temporal image**: temporal anti-aliasing from the depth reprojection and a jittered projection, sharp on the craft
  the camera follows at orbital speed too, the upscaler of a lower render scale
  ([Temporal anti-aliasing](../renderer.md#renderer-temporal-aa)).
- **Dynamic resolution**: the render scale held to a GPU frame time by the GPU timers, in steps of 0.05, the 3D layers
  that follow each other drawn in one reduced target
  ([Dynamic resolution](../renderer.md#renderer-dynamic-resolution)).
- **Kept shadow maps**: the far cascades and the maps of still local lights kept for `shadowCacheFrames` frames while
  their light, their fit and the casters they cover stay (8 on `low`, 4 on `medium`), counted by
  `scene.get_shadow_stats()` ([Renderer](../renderer.md#renderer-lights)).
- **Memory of far bodies**: a planet small on every view gives back its relief map, its finer chunks, its layer atlases
  and its scattered objects (`farBodyPixels`), a budget caps what the planets hold (`bodyMemoryMb`), and they come back
  on the workers with the far maps as a stand-in ([Planets](../planets.md#planets-residency)).

## Modest hardware and runtime safety {#game-capabilities-runtime}
A game looks right and stays playable on a small GPU or a handheld, and a runaway frame does not end it.
- **Vectors written as lists**: `entity.set_field` reads a vector or a colour by its keys or as a list in order, and
  returns false when nothing was written.
- **A camera switched off**: `Camera::enabled` and `entity.set_camera_enabled`; a disabled main camera draws the HUD
  alone, without its world, light or shadow passes, under a full-screen map.
- **A clock within a call**: `time.now()` (monotonic, high resolution, seconds) times a job spread over frames.
- **Quiet in the background**: `background_frame_rate_limit` paces an unfocused window; a minimized one draws nothing
  and keeps its sound.
- **Pipelines built once**: the Vulkan pipeline cache written to the cache directory and read back at start, its
  header checked against the device and driver.
- **Present mode**: `present_mode` (`fifo`, `mailbox`, `immediate`) beside `vsync`, with a fallback towards FIFO.
- **Anisotropic filtering**: `QualitySettings::anisotropy` (off, 2, 4, 8, 16) in the presets and the settings.
- **Brightness and gamma**: `brightness` and `gamma` settings applied in the colour encoding of the main view.
- **Faster scripts**: Luau native code for the scripts marked `--!native`, and the garbage collector goal and step
  size in the project settings.
- **A voice budget**: at most `sound_max_voices` real sources, the least audible sounds virtual and resumed in place.
- **Screenshots**: a built-in `screenshot` action (F12) in the runner and in Owl Nest Play, a PNG in the user
  directory of the game.
- **A world that survives a bad body**: a body with a pose that is not finite frozen at its last finite pose, logged
  once and reported by `on_physics_invalid`.
- **Saves that survive a bad write**: the previous save kept as the backup of its slot, loaded when the slot is
  corrupt.

## HUD over a moving world {#game-capabilities-hud}

Windows, labels and gauges of a vehicle game read the world as the frame draws it and stay where the player put them.

- **Widgets pinned to the world**: a `UiRect` `follow` places a widget on an entity or a world point as the frame
  draws it (interpolated poses, floating origin, far render targets), hidden behind the camera or clamped to the
  screen edge; `scene.world_to_viewport`, `scene.entity_to_viewport` and their batches project from Lua
  ([UiRect follow](../hud-components.md#uirect-follow)).
- **Lines and leader lines**: `UiLine` draws a polyline, dashed or closed, with arrow heads, each end attached to a
  widget or to a world entity, so a line from a part window to its part needs no script ([UiLine](../hud-components.md#uiline)).
- **Windows the player arranges**: a `UiWindow` resized by a grip, folded to its title bar, telling a script where it
  was left so its place is saved and restored ([UiWindow](../hud-components.md#uiwindow)).
- **Gauges**: `UiProgressBar` fills any way, or along an arc round a dial ([UiProgressBar](../hud-components.md#uiprogressbar)).

## Freeze of the experimental sets {#game-capabilities-freeze}

*Celestial bodies*, *Vehicles*, *Planets* and *Low-level drawing*, with everything the entries above add, are part of
the stable API: the *Experimental API* group of [API stability](../api_stability.md) is empty in 1.0.0.

## Left to the game {#game-capabilities-game}

Open backends are planned after 1.0 ([Engine extension](engine-extension.md)). The notice of the
third-party licenses of a sold game, n-body gravity (an integrator on `getGravityAt`), and every
rule of play.
