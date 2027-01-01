# Changelog {#page-changelog}

[TOC]

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Why shadow maps are drawn again: `ShadowCacheStats::reasons`, `reasons` of Lua `scene.get_shadow_stats` and the Stats panel count the maps of the last frame by reason ([Renderer](renderer.md#renderer-lights)).
- Scenario steps: `input: {wheel: [x, y]}` holds a mouse wheel offset on every frame of the step, and `capture: <file.png>` writes the picture of the current frame when the run asks for a renderer (`OwlRunner --scenario <file> --backend vulkan|opengl`) ([Scripted headless runs](editor_internals.md#scripted-headless-runs)).
- `RenderTarget` `update`: an image drawn on request only, then kept, edited in Owl Nest, with Lua `entity.refresh_render_target`; the mesh and prefab previews of `UiImage` use it, so a catalogue of still thumbnails costs nothing once drawn ([RenderTarget](scene.md)).
- Menus as wide as their rows: a submenu of `ui.open_menu` and a menu without a `width` fit their longest text, and a row takes the `width` of its submenu ([Scripting](scripting.md)).
- `UiList` and `UiTree` icons cut from a sprite sheet: a grid on the list (`iconColumns`, `iconRows`, Lua `ui.list_set_icon_grid`), a frame and a colour on each row or node, edited in Owl Nest ([UiTree](hud-components.md#uitree-component)).
- `UiWindow` close and fold buttons take their own colours (`closeColor`, `closeHoverColor`, `foldColor`, `foldHoverColor`) and icon textures (`closeIcon`, `foldIcon`, `unfoldIcon`), with a cross, a minus and a plus by default ([UiWindow](hud-components.md#uiwindow)).
- `Polyline` dashes: `dashLength` and `gapLength` draw the line dashed in its width unit, a closed line holding a whole number of dashes ([Polyline](scene.md#polyline-component)).
- Planet maps baked on the workers into named runtime textures: `RendererPlanet::requestMap` and `isMapReady`, Lua `planetmap.request` and `planetmap.is_ready` ([Planets](renderer.md#renderer-planets)).
- Planet `referenceResolution`: the sizes of the height graph read against a side of its own, so a finer `heightResolution` only adds detail and keeps the relief, the sites and the rivers in place, edited in Owl Nest; Pebble of the far orbit uses it ([Heights](planets.md#planets-heights-from-a-pcg-graph)).
- `scene.preload` covers the first frames of the next scene: its meshes are read and its Vulkan pipelines created on the workers while the runner draws it off screen, so the switch holds no frame ([Scene](scene.md)).
- `UiCheckbox` HUD widget: a check box with a label, a radio button with a `group`, mouse, keyboard and gamepad, theme style, HUD editor palette and inspector; Lua `ui.set_checked` and `ui.is_checked` ([UiCheckbox](hud-components.md#uicheckbox-component)).
- `UiDropdown` HUD widget and `ui.open_menu` script menu on one shared popup, with the drop-down selection read and written from Lua ([UiDropdown](hud-components.md#uidropdown-component)).
- `UiTree` HUD widget: nodes folding and unfolding in a `UiList`, walked with `ui_left` / `ui_right`, with Lua `ui.set_tree` and `ui.set_tree_expanded` ([UiTree](hud-components.md#uitree-component)).
- Lua `scene.world_position_to_viewport` and `scene.world_positions_to_viewport` (`Scene::worldPositionToViewport`): world positions projected in double precision, however far from the zero of the world.
- Planet `distinctSides`: each of the six sides has a relief of its own instead of one repeated as in a mirror, edited in Owl Nest; Cinder of the far orbit uses it ([Heights](planets.md#planets-heights-from-a-pcg-graph)).
- Changing, undoing or playing a planet no longer evaluates its height graph again: the evaluated maps are kept by graph, seed and resolution, within 64 MiB.
- `Texture2D::isReady`: whether a texture holds its own pixels, not the placeholder of a load still running.
- Planet surface objects by the tens of thousands: cells kept with the surface and shared by the drawing, the collision and the scripts, one instanced draw a level of detail, cells out of a pass skipped, objects shrinking at the edge of their distance, `castShadows` and `shadowDistance` a rule, up to 16 rules and 8192 objects a cell, edited in Owl Nest ([Surface objects](planets.md#planets-scatter)).
- Lua `scene.get_planet_objects` takes a filter (`solid`, `rules`) and keeps its cells between calls, cheap enough for every frame ([Surface objects](planets.md#planets-scatter)).
- `RendererMesh::drawSubmeshCopies`: many copies of a submesh queued in one instanced draw.
- `budget/frame/*` benchmarks: Play frames of reference large-world views (a cockpit, the eye by a small free-shaped body, a planet ground), rendering included, compared once calibrated on the bench runner (`test/bench/README.md`).
- `AssemblyDrawing` `impostor` and `QualitySettings::impostorScreenSize` (setting `quality_impostor_size`, Lua `impostor_size`): a far merged assembly drawn as a card captured from 24 directions into an atlas shared by identical assemblies, one draw per atlas, edited in Owl Nest ([Renderer](renderer.md#renderer-meshes)).
- `AssemblyDrawing` `merge`: the static parts of an assembly drawn as one merged mesh per material and tint, built on the workers when the assembly changes, picking and outlines kept per part, edited in Owl Nest ([Scene](scene.md#assembly-drawing)).
- Lua `physics.get_parts`, `physics.read_parts` and `physics.add_part_forces` (`PhysicCommand::getAssemblyParts`, `readAssembly`, `addAssemblyForces`): every part of an assembly read (world pose, velocity, air) into flat arrays and pushed in one call, in place of one call per part and value ([Physics](physics.md#assembly-batch)).
- Lua batch reads `transform.read_world`, `physics.read_rails_orbits`, `physics.read_rails_path`, `physics.read_lines_of_sight` and `scene.read_planet_ground` (`PhysicCommand::readRailsOrbits`, `readRailsPath`, `scene::component::getPlanetGrounds`, `math::segmentHitsSphere`): many values in flat arrays in one call, in place of one Lua call per value ([Scripting](scripting.md#scripting-batch-reads)).
- `UiLine` HUD widget: a polyline in the units of its `UiRect`, width, colour, closed, dashed, arrow heads, each end attached to another widget or to a world entity, in the HUD editor palette and inspector; Lua `ui.set_points`, `ui.line_attach`, `ui.get_line_path`; the HUD widgets scene draws a leader line from the bin to the beacon ([UiLine](hud-components.md#uiline)).
- HUD windows the player resizes by a grip (`UiWindow` `resizable`, `minSize`) and folds to their title bar (`collapsible`, `collapsed`, Lua `ui.set_window_collapsed`, `ui.is_window_collapsed`), with `onMoveCallback`, `onResizeCallback` and `onCollapseCallback` giving a script the place to restore ([UiWindow](hud-components.md#uiwindow)).
- Gauges that fill any way: `UiProgressBar` `direction` (right, left, up, down) and a `Radial` `shape` (start and end angles, inner radius), drawn as an arc of a circle (`CircleData` `arcStart`, `arcSweep`) ([UiProgressBar](hud-components.md#uiprogressbar)).
- HUD widgets pinned to the world: a `UiRect` `follow` puts its pivot where the frame draws an entity or a world point (interpolated poses, floating origin, far render targets), hidden behind the camera or clamped to the screen edge, edited in Owl Nest; Lua `scene.world_to_viewport`, `scene.entity_to_viewport` and their batches, `ui.follow`; the HUD widgets scene pins a label to a beacon ([UiRect follow](hud-components.md#uirect-follow)).
- Dynamic resolution (`QualitySettings::dynamicResolution`, `targetFrameMs`, settings `quality_dynamic_resolution` and `quality_target_frame_ms`): the render scale of the main view in Play steps by 0.05 between 0.5 and 1 to hold the GPU frame time ([Dynamic resolution](renderer.md#renderer-dynamic-resolution)).
- Temporal anti-aliasing of the main view in Play (`QualitySettings::temporalAntiAliasing`, setting `quality_temporal`, Lua `temporal`): a jittered projection, a resolve reprojected by the depth with a clipped Catmull-Rom history, the upscaler of a render scale below 1, and a second reprojection for the craft the camera follows at any speed; the far orbit of the Engine Demo switches it with H ([Temporal anti-aliasing](renderer.md#renderer-temporal-aa)).
- Kept shadow maps: with `shadowCacheFrames` above 1 (`quality_shadow_cache_frames`, 8 on `low`, 4 on `medium`) the far cascades and the maps of still spot and point lights are drawn again only when old, when their light or fit moves or when the casters they cover drifted by half a texel (a spinning or orbiting planet, a voxel world and slow moves included), the far cascades riding the planet or the craft that carries the camera, counted by `scene.get_shadow_stats()` and the Owl Nest Stats panel; K toggles it in the far orbit ([Lights and shadows](renderer.md#renderer-lights)).
- Far planets give their memory back: with `farBodyPixels` (`quality_far_body_pixels`, 64 on `low`, 32 on `medium`) a planet small on every view keeps a 64-texel relief map and its level-0 chunks and comes back on the workers, `bodyMemoryMb` caps what the planets hold, counted by `scene.get_residency()` and the Owl Nest Stats panel; B toggles it in the far orbit ([Far bodies](planets.md#planets-residency)).
- `OwlRunner --frame-bench` with `--user-dir` follows the settings of the game in that folder, so a graphics quality key can be compared ([Building](building.md)).
- Sharper large bodies from afar: the relief map side follows the size of the body up to 2048 texels a face, and `heightResolution` goes up to 4096, a map wider than 2048 cells held in 16 bits a cell (`PlanetHeightMap::packed`, 32 MB at 4096) ([Terrain](planets.md#planets-terrain)).
- Planet chunks out of the view of a pass are not drawn: each chunk carries its bounding sphere (`PlanetChunkMesh::extent`), tested against the frustum of the camera and of each shadow cascade (`isPlanetChunkInView`, `RendererPlanet::Stats::culledChunks`); a ground view draws 451 of 1048 chunks (bench `planet/cull/ground_view`) ([Terrain](planets.md#planets-terrain)).
- Planet surface objects are placed on the task workers, at most 64 cells a frame, and a rule out of reach of the highest ground selects no cell; a free shape takes each cell at its own base radius, so a small body costs no more than a sphere (`selectScatterCells` of a `PlanetSurface`, bench `planet/scatter/select_free_shape`) ([Surface objects](planets.md#planets-scatter)).
- Planet `sea` (`PlanetSettings::hasSea`): a body without a sea (`sea: false`, or no ocean and no sea liquid) keeps its relief, its layers and its surface objects below the sea level, edited in Owl Nest ([Terrain](planets.md#planets-planet-component)).
- `DebrisField` `ownClock` and `time`: the rows of a ring turn on a clock a script writes on each tick (`entity.set_field`), drawn between its last two values, edited in Owl Nest ([DebrisField](scene.md#debris-field-component)).
- A body whose pose leaves the finite numbers after a step is frozen at its last finite pose, logged once and reported to Lua by `on_physics_invalid(id)` ([Physics](physics.md#physics-invalid-bodies)).
- Sound voice budget: at most `sound_max_voices` real OpenAL sources (32 by default), the other sounds virtual by priority and distance and given a source back where they reached ([Voice budget](sound.md#sound-voices)).
- Luau native code generation for the scripts that start with `--!native` (x64, arm64; off under the script debugger), and the garbage collector goal and step size in the project settings (`scripting:`), edited in Owl Nest ([Scripting](scripting.md)).
- Built-in `screenshot` input action (F12, rebindable): the runner and Owl Nest Play write the frame as a PNG in `games/<game>/screenshots/` of the user directory ([Input](event_input.md#actions)).
- Vulkan pipeline cache kept in the cache directory (`vulkan_pipelines.bin`) and loaded at start when the device and driver match, so a second run builds its pipelines faster ([Renderer](renderer.md)).
- Save slots keep the previous save as a backup (`save_<slot>.owl_save.bak`), loaded when the slot file is corrupt ([Saves](scripting.md)).
- `brightness` and `gamma` built-in settings, applied to the world of the main view by the colour encoding, the HUD kept as it is ([Settings](scripting.md)).
- Anisotropic filtering as a graphics quality value (`anisotropy`, `quality_anisotropy`: off, 2, 4, 8, 16), the samplers made again on a change ([Graphics quality](renderer.md#renderer-quality)).
- `present_mode` built-in setting (`auto`, `fifo`, `mailbox`, `immediate`) beside `vsync`, falling back towards FIFO when the display lacks the mode ([Settings](scripting.md)).
- `background_frame_rate_limit` built-in setting caps the loop of an unfocused game window; a minimized window draws nothing and paces its loop, the sound going on ([Settings](scripting.md)).
- Lua `time.now()`: a monotonic high-resolution clock in seconds, read within a call, to spread a long job over frames by its time ([Scripting](scripting.md)).
- `Camera` `enabled`, edited in Owl Nest, and Lua `entity.set_camera_enabled` / `is_camera_enabled`: a disabled main camera draws only the HUD, no world or shadow pass ([Camera](scene.md)).
- `entity.set_field` takes a vector or a colour as a list `{a, b, c}` and returns false when nothing was written ([Scripting](scripting.md)).
- Physics regions hold vehicles, characters and planet terrain patches, and `PhysicCommand::raycastInRegion` / Lua `physics.raycast_world` cast exact rays from a far world point: a rover and its crew stay loaded far from the vessel ([Physics regions](physics.md#regions)).
- Subspaces warp on rails (`net.set_subspace_rails`, up to 100000, one closed-form tick per tick), count their own time (`net.get_subspace_time`), merge into another (`net.merge_subspace`) and hold the children of their entities; the subspaces scene warps its fast rock ([Time-rate subspaces](networking.md#networking-subspaces)).
- `DebrisField` wakes (`wakeLength`, `wakeTilt`, `wakeContrast`) clump a ring in tilted stripes and a lift (`liftEntity`, `liftHeight`, `liftWidth`, `liftLength`) raises it about a moon, edited in Owl Nest; Cinder of the far orbit has a ring with wakes and a shepherd moon ([DebrisField](scene.md#debris-field-component)).
- `UiText` `markup`: bold, italic, colours, inline icons and links in a HUD text, a click on a link calling `on_text_link(id, key)`, edited in Owl Nest; the HUD widgets scene has a rich note ([UiText](scene.md)).
- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `entity.get_field` / `set_field` read and write the `Planet` and `GravitySource` fields by their scene key; a new planet graph, seed or resolution, and a planet spawned by `scene.spawn_prefab`, build the height map on the workers (`Planet::requestSurface`).
- Lua `entity.get_field` and `entity.set_field` reach the fields of an `Environment`, its `sunDisc` and `stars` among them.
- Lua `entity.get_field` and `entity.set_field` reach the fields of a `Light` (its `flare` among them) and the post process of a `Camera` (`lensFlareIntensity`, `bloom`...).
- Lua `entity.get_field` and `entity.set_field` reach the fields of a `Spin`: its exact `angle`, its `period`, its `axis`, its `enabled` ([Spin](scene.md#spin-component)).
- `DebrisField` component: instanced copies of a mesh laid in cells around the eye inside a ring (with a density profile and Kepler orbits per row), a box or a sphere, the same on every run, with a power law of sizes; edited in Owl Nest, a field of rocks in the far orbit ([DebrisField](scene.md#debris-field-component)).
- Planet surface objects collide: `collide` and `collideScale` of a `scatter` rule put the convex hull of each object in the collision patch that holds it, and Lua `scene.get_planet_objects` lists the objects near a point; the rocks of Pebble collide ([Surface objects](planets.md#planets-scatter)).
- Surface objects take their turn in the planet frame, so they keep it as the planet moves.
- Planet `landforms`: caps and bands of relief at a place of the planet (a lower hemisphere, an equatorial ridge, a basin) over the triplanar height map, edited in Owl Nest; Pebble of the far orbit has a basin ([Landforms](planets.md#planets-landforms)).
- Planet terrain layers take a facing band (`facingAxis`, `minFacing`, `maxFacing`, `facingBlend`): a layer covers one hemisphere or a leading face, edited in Owl Nest; Pebble of the far orbit has a dark leading face.
- Planets shade their relief far from the eye from a relief map of ground normals baked on the workers, so slopes seen from high up keep smooth edges (`renderer/PlanetRelief.h`).
- PCG `Craters` node (`points.craters`): a bowl, a raised rim and ejecta at each point, radii from a power law, costing only the cells each crater covers; Pebble of the far orbit is cratered.
- The export bakes the height map of every planet into the pack (`baked/planet_heights/`, kept in the cook cache); a planet loads the map of its graph, seed and resolution, and evaluates its graph when none matches.
- Lua `physics.remove_joint` removes the joint of an entity in Play; `physics.set_joint_axis` takes its mode in any case and keeps the bounds left out.
- Voxel `Cutout` block render kind: a holed block (leaves) drawn in the depth-tested pass with its clear texels discarded, `render: cutout` of `voxel.set_block_type`.
- Lua `sound.set_pitch`, `sound.set_position` (spatial, with its Doppler) and `sound.set_filter` on the handle of a playback.
- Lua `entity.sound_play` and `entity.sound_stop` start and stop the `SoundSource` of an entity.
- `clickSound` on `UiButton` and `UiSlider`: a sound or cue played on click and on value change, edited in Owl Nest.
- Engine Demo: the far orbit engine follows the throttle, is muffled on the map and a beacon sounds from the debris; the menu buttons click.
- Weather and volumes: a `Volume` component (noise, 3D texture or run-time smoke grid) ray marched and lit by the sun, `Atmosphere` wind and gusts read by `physics.get_wind`, lit and shadow-casting alpha particles, emitters writing smoke into a volume, volumes casting sun shadows, volumetric planet clouds, `QualitySettings::volumeSteps`; all authored in Owl Nest and shown in the Engine Demo.
- Volumetric planet clouds are marched against the depth of the planet layer, so the relief hides the clouds behind it, at `QualitySettings::cloudScale` of the frame (Lua `cloud_scale`, setting `quality_cloud_scale`) and filtered up along the depth.
- Lua `input.get_typed_text()`: the characters typed since the previous tick or frame, in UTF-8, with the keyboard layout, the dead keys and the input method applied; recorded in replays, typed by `text:` in scenarios (`InputState::text`, `Input::addText`, `core::utils::appendUtf8`, `KeyTypedEvent::getCodePoint`).
- Engine Demo: the queue of the HUD widgets scene takes a job typed on the keyboard, Enter adds it (scenario `hud_widgets_type`).
- `PhysicCommand::setOrbit` and Lua `physics.set_orbit`: an `Orbit` set from elements at an epoch of the rails clock, its entity placed at once.
- Engine Demo: O swings the satellite of the far orbit to the far side of its orbit from Lua (scenario `far_orbit_controls`).
- `Star` component: a directional `Light` standing at a place, each mesh and each planet (terrain in scaled space included) lit from where the star is for it, its illuminance falling with the square of the distance, its colour from a temperature; edited in Owl Nest ([Star](scene.md#star-component)).
- A planet without `sun` takes the two brightest stars at its centre for its atmosphere, clouds and rings: a binary star of two colours gives two-coloured skies (`RendererPlanet::setSecondSun`).
- A render target camera more than 10 km from the floating origin draws relative to its own eye in double: the bodies near a far map camera keep their precision ([World positions](scene.md#world-positions)).
- Engine Demo: the far orbit sun is a `Star` with a red dwarf companion, and V shows the relay camera, 400 000 km from the floating origin, on the HUD.
- `gpu::BlendMode::Premultiplied` blends a colour premultiplied by its alpha, the same on OpenGL, Vulkan and WebGPU.
- Native plugins: a pack names shared libraries (`plugins:` of its manifest) that add Lua functions, components, render layer families and physics steps over a versioned C interface, loaded by Owl Nest, the runner and a game executable when the game allows them ([Mods](mods.md#mods-native)).
- Permission `nativePlugins` and project option `AllowNativePlugins` (off by default) gate native code; the Extensions panel of Owl Nest shows each plugin, its load state and what it registered.
- `scene::PhysicsSteps`: steps a game or a plugin runs after the Jolt update at every fixed tick (`owl.physics_steps`).
- Engine Demo pack `demo.native` (fireflies flown, lit and pulsed by a native plugin), SDK example `examples/native_plugin/`, and an SDK package test building a plugin against the SDK.
- `PhysicCommand::detach` and Lua `physics.detach` release a list of parts in one call, each assembly left rebuilt once.
- Built-in `vsync` and `frame_rate_limit` settings, applied by `settings.apply()` to the window of the game.
- Lua `ui.set_color` sets the main colour of a widget (text, panel, bar fill, image tint) without a HUD theme.
- Planet detail noise: octaves, lacunarity, gain and a height mask, and a draw-only micro relief, edited in Owl Nest.
- Engine Demo settings menu: graphics quality, VSync and frame rate limit buttons (scenario `settings_display`).
- Engine Demo: the platformer health bar turns from green to red, the far orbit tug drops its booster and panel in one call, Cinder gets a detail mask and a micro relief.
- Owl Nest: `vs.*` commands build and refactor a visual script without the canvas (nodes, links, values, variables, functions, custom nodes, groups); every edit gesture of the editor runs them.
- Owl Nest: `tileset.create`, `tilemap.create` and `prefab.create` write a new tileset, tilemap or prefab from a command; **Create Prefab...** runs `prefab.create`.
- Owl Nest: `scene.new`, `scene.open` and `hud.create` let the console and MCP start, open and edit another scene or HUD.
- Owl Nest: `voxel.fill` fills or empties a box of a voxel world, `voxel.set_block_type` adds or edits a block of its palette.
- Owl Nest: `OwlNest --mcp <project>` serves a project to an agent through MCP, without a window.
- Owl Nest: `project.add_render_layer` takes the `config` of the new layer; the headless session saves it in the project file.
- Owl Nest: `asset.copy_in` creates its destination folder, removed again by the undo.
- Owl Nest: `OwlNest --mcp` edits sequences, visual scripts and tilemaps, each change written to its file.
- Owl Nest: the headless session gives the assets it writes their sidecar, as the editor does.
- Renderer: `Projection: Raycast` on a mesh layer draws 3D meshes in the raycast view, hidden behind its walls and sprites (Engine Demo `raycast_demo`, scenario `raycast_mesh`).
- Renderer: `Projection: Perspective` on a mesh layer draws 3D meshes in depth around an orthographic 2D camera, the plane Z = 0 framed as it is, as a backdrop or a foreground; it leaves the untagged entities to the next layer.
- Engine Demo: barrels and logs in front of the platformer house slide past in perspective, faster than the level (scenario `platformer_camera`).
- Owl Nest: `project.move_render_layer`, `project.remove_render_layer` and `project.set_render_layer_config` edit the project render stack.
- Renderer: `PipelineState::colorWrite` turns the colour writes off for a draw that only writes depth.
- Wolfenstein mini: the pick-ups are spinning 3D models in the raycast view.
- Wolfenstein mini: between two floors, the elevator cabin climbs its shaft in a full 3D cutscene.
- Wolfenstein mini: a castle courtyard walked in full 3D between floors 2 and 3, its crates and barrels on Jolt.
- Wolfenstein mini: a 2D briefing shows the map of the next floor, its start and its exit, before floors 2 and 3.
- The Sunken Shrine: the quest starts on an isometric map, from the village up the path to the gate of the shrine.
- The Sunken Shrine: every room floats over drowned 3D ruins seen in perspective, the dark crypt over tombs lit by braziers.
- The Sunken Shrine: the guardian is a 3D stone golem above the 2D floor of its den, between braziers with point lights.
- Sample game Diamond Isle: a voxel isle explored on foot, a hotbar, crafting, lanterns, days and nights, three diamonds for the altar.
- Voxel blocks can resist the player (`breakable`), and an empty hotbar slot places nothing (`placeBlock` 0).
- `VoxelPlayer::canFly` keeps a voxel game on foot, edited in Owl Nest.
- Sample game Owlbear Depths: a turn-based roguelike over five floors drawn from PCG graphs and a seed, a fog of war, items, a boss and a saved run ([Owlbear Depths](sample_owlbear_depths.md)).
- PCG nodes `Rooms` (rooms joined by corridors, their centres as points) and `Largest Region` (the largest connected part of a mask).
- Owl Nest: `pcg.create`, `pcg.add_node`, `pcg.remove_nodes`, `pcg.move_nodes`, `pcg.link`, `pcg.unlink`, `pcg.set_value` and `pcg.set_link_waypoints` carry every gesture of the PCG graph editor and **New PCG Graph**.
- PCG graphs are assets with a sidecar and a GUID: the tilemap generator and the Asset cells of a data table reference them by GUID and follow a rename.
- Owl Nest: `OwlNest --mcp` edits data tables (`table.*`) and PCG graphs (`pcg.*`) in their files and registers each file a command writes, sidecar and GUID included.
- Owl Nest: `project.create` makes a project from an engine template and opens it, `project.set_first_scene` picks the scene it starts on.
- Owl Nest: `script.create`, `script.set_text` and `script.edit` write Lua scripts from a command, an open code tab reloading.
- Owl Nest: `actions.set` and `actions.remove` edit the action map of the project from a command.
- Owl Nest: `OwlNest --mcp` edits tilesets too (names, filters, textures), each change written to its file.
- CI: a pipeline run by hand with `BENCH_ONLY` = `true` runs the benchmarks alone, `BENCH_FILTER` a part of them ([Continuous integration](continuous_integration.md)).
- CI: a release tag `X.Y.Z` runs the quick nightly jobs on its commit and publishes the release.
- CI: `BENCH_ONLY`, `BENCH_CALIBRATE` and `NIGHTLY` are picked from a list in the *Run pipeline* form ([Continuous integration](continuous_integration.md)).
- CI: a nightly run by hand with `NIGHTLY_SCOPE` = `quick` builds the packages, smoke tests and assembled Owl Nest only.
- Design page *Engine extension*: what a game extends today, the closed points of the engine, open backends, native plugins and the library split.
- ImGui on the Web: the GUI module draws through the WebGPU and GLFW backends of ImGui in the canvas, so an exported game keeps its ImGui overlay in the browser and the Web SDK has `Owl::Gui`.
- CI: the nightly `smoke-windows-host` and `smoke-arm64-host` jobs export a template for every target from the Owl Nest of Windows and of arm64 (under qemu-user) and check what each export wrote (`SmokeExport --host --check=files`); the Owl Nest packages and the sample catalog wait for them.
- `SdkCheck` runs the consumer programs of the Web SDK under Node instead of only building them.
- Release protocols of the hardening phase: export from each host to each target, editor tour, sample games, upgrade from the previous version, documentation, and the release checklist ([Release protocols](design/release-protocols.md)).
- Linux, Windows, Android and the Web exported from every Owl Nest host pass their smoke tests, and the release protocols are passed.
- Five tutorials, one per rendering style beyond the first game: a game made with a visual script only, a lit 3D scene with physics, a raycast maze, a voxel world and an isometric map ([Tutorial: A Game Without Code](tutorial-visual-script.md)).
- CodeStyle `ui-labels`: every button, menu or field the help names in bold is a label of Owl Nest, so a renamed control cannot leave the help describing a screen that is gone.
- Node reference of the four graph editors (visual scripts, material graphs, PCG graphs, behaviour trees), generated from their node catalogues and checked by a test like the Lua API reference ([Visual script nodes](nodes-visual-scripts.md)).
- Crash reporter: a crash of Owl Nest or a game leaves a local report folder (details, reason, stack, log), and Owl Nest offers it at the next start with **Open Folder** and a pre-filled GitHub issue; nothing is sent ([Projects](editor_projects.md#editor-projects-crash-reports)).
- Fuzz targets for every file format the engine parses itself (33 new: scenes, prefabs, entities, save files, tilemaps, tilesets, assets, input maps, replays, graphs, manifests, materials, YAML text and binary...), with seed corpora of real files ([Fuzzing](continuous_integration.md#ci-fuzzing)).
- Engine SDK self-contained on every target: the `OwlEngine` archive carries EnTT, imgui and the third-party runtime, so `find_package(OwlEngine)` needs neither Conan nor any other package ([Packaging](building.md#packaging)).
- Engine SDK for Android (stripped, about 21 MB of engine instead of 530) and the Web (static engine with its dependency archives and Emscripten options), published at night.
- CI: each package job checks its SDK archive as a third party does (`SdkCheck`), and the nightly `conan-package` job creates the Conan package and runs its `test_package` (`ConanPackage`).
- CI: informative `abi-report` job, nightly and on request, listing the ABI changes of `libOwlEngine` against `main` without the experimental API.
- [API Stability](api_stability.md): what the 1.x versions keep compatible (C++ headers, Lua bindings, editor commands, formats), the deprecation rules and the experimental sets (celestial bodies, vehicles, planets, low-level drawing), grouped as *Experimental API* in the reference.
- Lua bindings declare `experimental` and `deprecated` in the registry: the reference shows them, and a script calling a deprecated binding logs a warning once when it loads.
- Project upgrade assistant: a project of another Owl version is scanned at opening, and **Back Up and Upgrade** copies it aside then rewrites every document of an earlier format; `project.upgrade` command and `OwlNest --upgrade` ([Upgrading a project](editor_projects.md#editor-projects-upgrade)).
- `owl_project.yml` records the engine version that created or last upgraded the project (`engineVersion`).
- `format()` accessor on `MaterialAsset`, `pcg::Graph`, `ai::BehaviourTree`, `visual::VisualScript`, `AssetMeta` and `ExtensionManifest`, like the other versioned documents.
- `SceneJoint::Type::SixDof`: a sprung six-degree-of-freedom joint on Jolt, each translation and rotation free, limited or locked, with a rest spring, breakable; Lua `physics.set_joint_axis`, `set_joint_spring`, `get_joint_pose` and the `sixdof` kind of `physics.add_joint` ([Joints](physics.md#sixdof)).
- `WheeledVehicle` component: wheels and landing gear on a dynamic 3D body (Jolt wheeled vehicle, sprung suspension, tyres, engine, steering, brakes) under the gravity of the body, a planet included; Lua `physics.set_vehicle_input`, `get_vehicle_speed`, `get_wheel_count` and `get_wheel`; its wheels are drawn in the Owl Nest viewport ([Wheeled Vehicles](physics.md#vehicles)).
- Engine Demo tavern: a toy car on the floor, driven with I, K, J, L and B (scenario `tavern_toy_car`).
- Textured planet terrain: `Planet` `layered` colours the ground per pixel from sand, grass, rock and snow layers (colour, tiling albedo texture) weighted by altitude, slope, latitude and a regional noise, sampled triplanar in planet-local coordinates and faded to plain colours from afar; Cinder in the Engine Demo uses it ([Planets](planets.md#planets-terrain-layers)).
- Owl Nest **Terrain Layers** group in the Planet inspector: every layer field, dropped textures, the thresholds and the fade distances.
- `MeshDrawParams::program` and `programValues` draw a mesh with an engine surface block compiled into the `mesh3d` shader.
- Scene hierarchy multi-selection (Ctrl and Shift click): delete, move, copy (Ctrl+C) and paste (Ctrl+V) a group of entities as one undo step, through `entity.delete_many`, `entity.reparent_many`, `entity.copy` and `entity.paste`.
- Commands `prefab.update`, `prefab.revert`, `prefab.revert_component`, `entity.set_layer` and `voxel.set_blocks`: the prefab menu, the layer drop and the voxel brush are journaled and replayable.
- `asset.copy_in`: a content browser import or drop and the scene import are undoable, and ask before replacing a file of the same name.
- Owl Nest **Online Sample Games** dialog: browses the sample catalog of the runner server, downloads a sample's sources as a new project and opens it, or a built game for a platform, each checked by size and SHA-256 ([Sample catalog](design/sample-catalog.md)).
- The File screen reaches it from the **Online sample games** entry, the **Browse the online sample games...** button and the command palette action `file.onlineSamples`.
- `PackageSamples` and `PublishSamples` CI actions: every sample as a source archive and as a game exported by the Linux Owl Nest for each target, a `catalog.json` and its bundle, pushed to the delivery server ([Continuous integration](continuous_integration.md)).
- Nightly job `sample-catalog` and its chain from merge requests (a rehearsal off `main`, nothing published).
- `PackageSamples` and `PublishSamples` refuse a catalog the delivery site would refuse (names, images, bundle limits), before any upload.
- The delivery site serves the sample catalog (OwlDelivery 0.5.2): [Sample catalog](design/sample-catalog.md) lists its rules on names, levels, images and deletion.
- `PublishStatus` and the `github-*` jobs publish the GitLab pipeline state on the GitHub mirror (`GITHUB_STATUS_TOKEN`).
- `NightlyTriage` and the `nightly-triage` job list each night's failures to fix apart from the jobs marked unstable (`allow_failure`).
- `Task` priorities (`High`, `Normal`, `Low`), a failure callback, and `Scheduler::cancelTask` with a `std::stop_token` for the actions that watch it.
- Scene gravity model `Patched` (`PhysicsSettings::gravityModel`, *Gravity Model* in *Scene Settings*, `gravity_model` of `scene.set_physics_settings`): a body feels only the source whose sphere of influence holds it, as on rails ([Gravity](physics.md#gravity)).
- `Atmosphere` component and `PhysicBody` `dragArea`: an exponential air around a gravity source slows the bodies with a drag area; `PhysicCommand::getAtmosphereAt`, Lua `physics.get_atmosphere` and `physics.set_drag_area` ([Atmosphere and drag](physics.md#atmosphere-drag)).
- `Spin` component: an entity turns on itself about a pole at a steady period, in double; a `Planet` with one turns its terrain, its drawing, its collision and its air with it ([Spin](scene.md#spin-component)).
- `getCarriedVelocity` and Lua `scene.get_carried_velocity`: the velocity of a point carried by an entity, its `Orbit` velocity plus the turn of its `Spin`.
- Engine Demo far orbit: a satellite circles Cinder on an `Orbit`, and M opens a map high over Cinder with the markers and the satellite's orbit (scenario `far_orbit_controls`).
- Acceptance scenarios of a vehicle of two hundred parts built in game, at the scale of a planet of 600 km: take-off from the turning ground into orbit, landing on the relief of an orbiting moon, save and reload in orbit, written as a prefab and flown again (`vehicle_*.owltest`).
- Benchmarks of a vehicle of two hundred parts: the step of its compound body and a stage of fifty parts leaving it.
- Engine Demo far orbit: Cinder turns every five minutes on a tilted axis and holds air; the dropped probes rest on its turning ground, under the time warp too (scenario `far_orbit_landing`).
- `Orbit` component and `owl.orbits` system: an entity follows a Keplerian orbit around a parent with a `GravitySource`, parents first, its orbit drawn in the Owl Nest viewport ([Orbit](scene.md#orbit-component)).
- `PhysicCommand::getOrbit` and `getOrbitPath`, Lua `physics.get_orbit` and `physics.get_orbit_path`: the orbit of a body around the source whose sphere of influence holds it, and its path ([Orbits](physics.md#orbits)).
- Orbital elements in `math/Orbit.h`: `toOrbitElements`, `toOrbitState`, `advanceOrbit`, the periapsis, apoapsis, period, mean motion and true anomaly of an orbit, and `sphereOfInfluence`.
- `net.remote(name, ...)` declares the functions of a script that a remote call may run; a call of any other function is dropped ([Networking](networking.md#networking-rpc)).
- `save.write_prefab(entity, name)` writes an entity subtree of the running game as a prefab in the user directory, which `scene.spawn_prefab` spawns back from `user://prefabs/<name>.owlprefab`; `save.list_prefabs` and `save.delete_prefab` list and remove them ([Scene](scene.md#user-prefabs)).
- `Persistent` component, edited in the inspector and set by `entity.set_persistent`: the entity and its children go with the game to the next level and stay in its saves ([Scene](scene.md#persistent-component)).
- `Polyline` component: a line through double-precision world points, drawn by the 3D layer camera-relative (it holds its shape far from the world origin) with a world or screen width, one pixel wide on a 2D layer; its inspector edits, moves and deletes points and makes rings ([Scene](scene.md#polyline-component)).
- `polyline` Lua table: `set_points`, `set_point`, `get_point`, `get_count`, `set_count`, `set_color`, `set_width` and `set_closed`, rewriting a line each frame without allocating ([Lua reference](lua-api-data.md)).
- Engine Demo: the cellar firefly is persistent and follows the player to the tavern; P keeps a copy of it as a prefab of the game.
- Engine Demo: the far orbit draws the path of a moonlet as a closed 360-point polyline rewritten each frame.
- Planet terrain collision: static mesh patches built from the height function around the dynamic bodies near the ground, in the planet frame and the same on every run, so bodies land and rest on the relief and get `on_collision` with the planet (`Planet` `collision`, `collisionPatchSize`, `collisionPatchResolution`, [Physics](physics.md#planet-terrain)).
- `PhysicCommand::raycast` meets the ground of the planets with collision anywhere, marched on the height function, and `PhysicCommand::getPlanetPatches` lists the live terrain patches.
- Lua `scene.get_planet_ground` (and its visual script node): the ground point, normal and height of a planet under a world position.
- Owl Nest: a **Collision** group in the Planet inspector and the collider patches outlined in the viewport when the planet is selected.
- Engine Demo far orbit: L flies to a landing site of Cinder where three probes drop and rest on the relief (scenario `far_orbit_landing`).
- Post-process anti-aliasing (FXAA) per camera, `antiAliasing` in the post-process settings and the Camera inspector, for the world before the overlays and the HUD ([Renderer](renderer.md#renderer-post-process)).
- `RenderTarget.isolatedLayers` draws only its own layers, kept out of the main view and the other images, for instruments and map views.
- `Scene::setOutlines` and Lua `scene.set_outlines` outline several entities, each with its own pass.
- `Light.cascadeSplits` and `cascadeSplitBlend` set the shadow cascade distances by hand, from the inspector, YAML and Lua `entity.set_light_cascade_splits`.
- `Renderer3D::updateMesh` re-uploads the geometry of a mesh on OpenGL and Vulkan, and Lua `mesh.create` / `mesh.update` build runtime meshes that entities show.
- `ParticleEmitter.softDistance` fades particles against the 3D geometry behind them, from the inspector, YAML and Lua `entity.set_particle_soft_distance`.
- `renderer::QualitySettings` with the presets low, medium, high and ultra (render scale, texture scale, shadow scale, cascade cap, LOD bias, particle budget), saved by `SettingsManager` and set from Lua `settings.set_quality_preset` / `set_quality`.
- `Decal` component projects an image through a box onto the 3D scene (tint, depth and angle fade, layer by `RendererTag`), with inspector, YAML and Lua.
- `renderer::bakePlanetMap`, `RendererPlanet::bakeMap` and Lua `planetmap.bake` write the heights, layers or colours of a planet to an equirectangular texture for a `UiImage`.
- `PlanetSettings::shells` draw clouds and rings around a planet (texture, opacity, rotation and spin), edited in the Planet inspector.
- `PhysicCommand::setPartMass` and Lua `physics.set_part_mass` change the mass of one part of an assembly while keeping its shapes and velocity.
- `scene::RailsOrbit` records keep orbits without a body on rails, saved with the scene, through `PhysicCommand::setRailsOrbit` / `getRailsOrbit` / `saveToRails` / `spawnFromRails` and their Lua bindings (experimental).
- `predictTrajectory` documented and tested across spheres of influence with the `Patched` gravity model.
- `CharacterController` component on Jolt `CharacterVirtual`, its up opposite to the local gravity, with slope and step limits, jump, an inspector, YAML and Lua `physics.set_character_input` (experimental).
- `SceneJoint::MotorMode::Position`, `motorTarget` and `motorGain`, with `PhysicCommand::setJointTarget` and Lua `physics.set_joint_target`, hold a hinge or slider at a position as a servo.
- `Fluid` component, `PhysicCommand::getFluidAt`, Lua `physics.get_fluid` and `SceneBody::buoyancy` give boxes of liquid and planet oceans that push up and slow the bodies inside them (experimental).
- Physics regions (`PhysicsSettings::regionRadius`, `PhysicsRegion`, Lua `physics.get_region` / `set_region`) give each group of far bodies its own Jolt world and origin, bodies moving between regions as they travel (experimental).
- Reference frames (`Frame`, `WorldPosition::frame`, `Scene::setActiveFrame`, the `scene.set_active_frame` command, Lua `scene.convert_position`) keep a double-precision origin per star system (experimental).
- A 200-part assembly measure documents the cost of a detach and the stiffness of an assembly against welded bodies ([Physics](physics.md)).
- `ScriptEngine::registerHostFunction` gives a game's C++ functions to its Lua scripts, dotted paths creating nested tables.
- `gamestate.set` and `gamestate.get` store nested tables and arrays, kept across levels and written in saves.
- `save.register_migration(version, fn)` runs a game's data migrations when an older save is loaded.
- Autosave policy (interval, on scene change, slot) in the Saves tab of Project Settings or by Lua `save.set_autosave`, applied by the runner and by Play in Owl Nest.
- Extension manifests accept `patches:` on `.owltable` rows, `maxVersion` on dependencies and `conflicts:`, editable in the Extension panel and by `extension.set`.
- `math::snapToGrid`, `snapAngle`, `snapToSurface`, `scene::pickMesh` and `scene::EditHistory`, with the Lua `edit` table, give a game its own editing tools.
- Engine Demo: the planet walk and the persistent world, reached from the hub through doors (scenarios `planet_walk`, `persistent_world`, `hub_planet_walk`, `hub_persistent_world`).

- `UiTable` HUD widget: weighted columns, a header that sorts on click, selectable rows, sort and select events; Lua `ui.table_*` and the HUD editor drive it.
- Time-rate subspaces: the `Subspace` component and `Scene::setSubspaceRate` give parts of the world their own clock and physics region, `PhysicCommand::stepSubspace` steps one.
- Lockstep sessions keep inputs, tick limit and hash comparison per subspace; `GameSession::requestSubspace` moves a player at host-chosen ticks, its orbits advanced on rails.
- Lua `net.get_subspace`, `request_subspace`, `set_subspace_rate`, `get_subspace_rate`, `get_subspace_tick` and the `on_subspace_change` hook; Owl Nest edits subspaces in the inspector and Scene Settings.

- Desktop exports ship a game's own C++ executable in place of the runner (`gameExecutables` in `owl_project.yml`, Project Settings, `OwlNest --export --game-executable`); a [game executable](game_executable.md) page covers its entry point and packages.
- The SDK carries an example game executable with its own C++, Lua and a host function, built and played by `SdkCheck` against every packaged SDK.
- The build prerequisites of a game on the SDK (CMake 4.4, Clang 22 or GCC 15, glibc 2.43, `GLIBCXX_3.4.34`) are written in [Building](building.md), with the address of the public build image.
- `platform::Storefront`, an optional store interface (achievements, stats, cloud files, presence, overlay) set by `EngineContext::setStorefront`, and the Lua `store` table, doing nothing without a store.

- Engine Demo: a subspaces scene, behind a new door of the hub, runs two subspaces at rates 1 and 8 (`subspaces.owltest`, `hub_subspaces.owltest`).
- Lua `entity.set_environment_intensity`, `entity.set_camera_exposure` and their getters set the sky and the exposure from a script; the planet walk of the Engine Demo uses them.
- `Planet` atmospheres fade the sky of the `Environment` in with the camera altitude (`skyFadeStart`, `skyFadeEnd`, `Scene::setSkyBlend`), edited in the inspector.

- `UiDragDrop` and `UiList::reorderable`: a HUD widget or a list row dragged onto another, with `onDropCallback` and `onReorderCallback`, `ui.is_dragging` and `ui.drag_cancel`.
- `UiPlot` HUD widget: line series over axes with grid, labels and legend, a fixed or automatic range and a point cap, filled by `ui.plot_*`.
- `scene::renderPreview` and the `UiImage` `previewSource`: a mesh or prefab drawn as a thumbnail through a render target, set from Lua by `scene.render_preview` and `ui.set_image_preview`.
- Engine Demo: a HUD widgets scene, behind a new door of the hub, shows the table, a reorderable queue and a bin, a plot and previews (`hud_widgets_*.owltest`, `hub_hud_widgets.owltest`).

- `OwlNest --help` prints the usage and the options of `--export`, `--upgrade` and `--project`.
- Owl Nest reloads `owl_project.yml` (renderer stack, project settings) and `input_actions.yml` when they change on disk, without reopening the project.
- `platform::UserDirectoryPolicy`, `setUserDirectoryPolicy`, `getPlatformDataDirectory`, `resolvePlatformUserDirectory` and `isPortableInstall` pick the user folder of a program.

- `renderer::QualitySettings::msaaSamples` is applied: above 1 the 3D layers are drawn multisampled and resolved on OpenGL and Vulkan; N toggles it in the far orbit of the Engine Demo.
- `PlanetSettings::geomorphRange` blends the vertices of planet chunks toward their parent level before a switch, so the horizon does not pop.
- `PlanetSettings::aerialDistance` fades distant planet terrain into the colour of its atmosphere's sky.
- `Planet::eclipses` and `renderer::computeSunVisibility` dim the sunlight by the share of the sun disc a planet hides.
- `PlanetSettings::nightLights` and `nightIntensity` light the night side of a planet with an emissive image.
- [Planets](planets.md) gives the measured cost of the planets drawn at once.

- `PlanetSettings::ocean`, `oceanShallowColor` and `oceanDepth` draw the sea of a planet as water: a colour by depth, the sun glint and the sky reflected at grazing angles.
- `PlanetSettings::scatter` rules place instanced meshes on the ground of a planet around the camera, the same on every run, filtered by altitude, slope and layer (`renderer/PlanetScatter.h`).

- `physics.detach(id, {subtree = true})` and `PhysicCommand::detach(entity, {.subtree = true})` release a part with the parts below it as one body, its mass, centre of mass and inertia from them.
- `entity.get_children`, `entity.get_parent` and `entity.set_parent` read and change the hierarchy from Lua, `set_parent` keeping the world place of the entity.
- `OwlRunner --frame-bench` mounts the extension packs the project enables, `--mods <dir>` mounts more; the smoke test of a game takes `--timestep-ms <T>`, a fixed time step.
- `PublishPackage` pushes every Owl Nest, Engine SDK and runner archive with its SHA-256 and lists them in a `sha256sums.txt`; [Building](building.md) gives the user agent a build tool sends and how to check a download.

- Each planet terrain layer has its own roughness (`sandRoughness`, …) and the ocean its `seaRoughness`, blended with the layer weights.
- Planet terrain layers take an optional normal map (`sandNormal`, …), sampled triplanar and faded with the textures, so the ground gets light and shade finer than a quad.
- `Environment` can filter its sky image (`filterSky`) and draw a sun disc and stars at screen resolution (`sunDisc`, `stars`).
- `PlanetSettings::atmosphereContinuous` integrates the air along the view ray from either side of the shell, so crossing the top of an atmosphere does not change the look.
- `Planet::sun` names the light of a planet atmosphere.

- `scene.preload(path)` / `ScenePreload` loads a scene on the task workers (file, textures, planet height maps) while the current one runs, with `scene.get_load_progress()`.
- `scene.transition_to` takes an options table whose `loading` names a scene or `.owlhud` drawn while the next scene loads, else the scene's `LoadingScreen` set in Scene Settings (`scene.set_loading_screen`).
- Engine Demo: the hub preloads the planet walk and shows a loading HUD with a progress bar at every door (`hub_preload.owltest`, `hub_loading_screen.owltest`).

- `physics.get_world_center_of_mass` and `physics.add_force_at_world` (`PhysicCommand::getWorldCenterOfMass`, `addForceAtWorldPoint`) read and push a body in world coordinates, in double, inside physics regions too.
- `on_joint_break(a, b)` reaches the scene, HUD and mod scripts, so the script that joined two bodies learns that the joint broke.
- `entity.set_visible` and `entity.is_visible` show, hide and read an entity in game; `entity.destroy(id, {keep_children = true})` destroys it alone, its children moving to its parent where they stand.
- Planets have named liquid profiles (water, lava, methane, acid presets) with colours, emission, roughness, density, flow and underwater fog; the sea takes one, and a spherical `Fluid` on the planet takes its density.
- Liquids can have animated waves and foamy shores, off by default per planet, and emissive liquids glow on the night side.
- Liquids mix two matters (`pattern`: crust, veins, swirls, with their own colour, roughness and glow), reflect like water or metal and take a rainbow sheen; mercury, oil and plasma join the presets, and lava gets a dark crust over glowing cracks.
- Near liquids are transparent (`clarity`), mirror the scenery on screen, and glowing ones light their banks and the objects near them; `liquidDetail` of the graphics quality sets their cost ([Liquids](planets.md#planets-liquid-scene)).
- The waves and the pattern of a river flow along its bends, faster in the middle than at the banks.
- `PlanetRiver` `lake` makes a level lake with its own liquid and level, and `shoreNoise` an irregular shore (**Planet Lake** in the Scene Hierarchy, `lake` of `entity.create_planet_river`).
- With `seabed` on, a planet keeps the relief of its sea floor for drawing and physics, draws the sea surface over it, and a camera under the sea sees the liquid's fog and the surface from below.
- A `PlanetRiver` on a spline child of a planet carves a river bed or a dry canyon into the relief used by both rendering and collision, filled with a liquid of the planet, and is created from the Scene Hierarchy (`entity.create_planet_river`).
- The Engine Demo has a liquid lakes scene (door of the hub): water, lava, acid, mercury, oil and plasma side by side at dusk.
- The Engine Demo far orbit shows Cinder's waves and a lava river beside the landing site.
- Planets take up to eight named ground layers, each placed by altitude, slope, latitude and regional-noise bands, in place of the four fixed ones; older scenes load onto the temperate set.
- Biome presets (temperate, desert, tundra, volcanic, airless) give a planet a ready-made set of ground layers from the Owl Nest inspector.
- Surface object rules target ground layers by name, so rocks and plants follow the kind of planet.
- A planet's base shape can be an ellipsoid, a smooth union of spheres or the outer surface of a mesh, with radial bumps, keeping the same levels of detail, collisions and a gravity centred on its mass.
- The far orbit of the Engine Demo layers Cinder by name and adds Pebble, a small body of three joined spheres where P drops the probes.
- An extension pack inserts layers of the engine's families into the renderer stack of the game with `renderLayers:`, before or after a named layer, in load order, removed when it is unmounted.
- Scenarios check the renderer stack with `expect: {render_layer: <name>, exists, after}`.
- The Extensions panel of Owl Nest edits the render layers and the permissions of a pack and shows the stack in use.
- The scripts of an extension pack get a Lua error from the network, user-folder, store and host-function bindings unless its manifest asks for the permission (`permissions:`).
- A game refuses mod permissions with `RefusedModPermissions`, edited in the Mods tab of Project Settings.
- The Lua reference marks each binding that needs a mod permission.
- The Engine Demo pack `demo.sparks` adds a particle layer to the game.
- Scripts of a scene (scene, HUD, entity and mod scripts) exchange messages with `events.on`, `events.off` and `events.emit`, the payload copied from one Lua state to the other, nested emits queued.
- Components of an extension pack that is not mounted are kept as read from scenes, prefabs and saves, written back unchanged, listed by `scene.get_unknown_components()` and shown read-only in the Owl Nest inspector.
- The script time of each mounted pack is measured per frame and read from Lua with `mods.get(i).time_ms` and `mods.get_times()`, and the mod screen shows it.
- `ui.set_rotation` and the `UiRect` `rotation` field turn a HUD widget and its children about its pivot, clicks included, and the Engine Demo voxel minimap gains a north needle.
- A render test checks that a camera render target shown by a `UiImage` is upright on OpenGL and Vulkan.
- `ui.open_menu` rows take a check mark (`checked`), a submenu (`items`), a title (`header`), a name (`id`) and `keep_open`, and its options the colours of the menu; `ui.is_dropdown_open` tells whether the list of a `UiDropdown` is open ([Scripting](scripting.md)).
- `UiTree` nodes hold a `detail`, an `icon` and a `color` that follow them through the folds, edited in Owl Nest, with Lua `ui.set_tree_node` to change one node in place ([UiTree](hud-components.md#uitree-component)).

### Changed

- Documentation: the HUD widgets have their own page with a default for every field ([HUD Components](hud-components.md)), and the design pages of finished work are folded into the user pages.
- The scene load progress (`ScenePreload::getProgress`) grows evenly and never goes back: a level loaded before is timed by its last load, a first load takes fixed shares per stage ([Scene](scene.md)).
- `PackWriter` compresses the entries of a pack on the workers and the animators of a crowd are posed on them, with the same pack and the same poses.
- Planet surface objects cost less: their cells are brought up to date once a frame instead of once a pass, a rule without shadows is skipped by the shadow passes, and the matrices of a dense rule are computed on the workers, in the same order (bench `planet/scatter/matrices`).
- CI: the runners share their compiled objects and GitLab caches through two optional servers ([CI Cache Servers](ci_cache_servers.md)), a Conan package built by a job being taken back from the Conan cache so its path is the same everywhere.
- CI: the style gate runs its Python tools and clang-format batches at once, the fuzzers run one per processor, and the image tests keep their Mesa shader cache between jobs (`OWL_TEST_SHADER_CACHE`).
- Build: the editor and the tests working on scenes get a precompiled header with the scene and its components, and compile up to twice as fast.
- Editor: the documents share one window frame (title, dock, focus, tab menu, Ctrl+S) and the commands one set of helpers; clicking into a node graph, a visual script or an animation makes it the active document, as for the others.
- Engine: the full-screen passes, the local shadow passes, the graph files, the speed curves and the ray-triangle test are written once; a build without Lua lists every script hook.
- Sample generators: the sounds, the scene writing and the visual script tails they repeated come from the shared modules of `tools/samples/`, the files they write unchanged.
- `docker_run.sh` bounds the build container to 8 cores at low priority; `OWL_DOCKER_CPUS` chooses others.
- The rivers of a planet are sampled again only when their component, curve or transform changes, and a ground query no longer compares their points.
- Consecutive 3D layers at a render scale below 1 share one reduced target and one composite, in place of a scene copy and a composite each: surfaces of different layers meet and blend as at full scale, for less GPU time ([Graphics quality](renderer.md#renderer-quality)).
- A long river is sampled by runs of its path, so the ground, the surface objects and the collision near one are built much faster.
- The depth attachment of a frame is sampled (`RenderGraph::getDepth`, Vulkan in its depth read-only layout, OpenGL, WebGPU through an `R32Float` copy): the depth of field, the motion blur, the lens flares, the outline and the composite of a layer at a render scale read it, and the effects read copies of it, instead of passes drawing the scene again ([Frame graph](renderer.md#renderer-frame-graph)).
- The liquid of a river ends per pixel at its shore, where the depth interpolated toward the dry ring crosses zero: a smooth shore from orbit instead of the quads of the chunk ([Rivers](planets.md#planets-rivers)).
- The height map of a planet is sampled bicubic (Catmull-Rom) instead of bilinear: the relief and its normals show no facet at the size of a cell, from the ground or from orbit.
- The ground of a planet moved from a script at every step moves with the speed of the move: a craft lands on a moon the game moves itself.
- Renderer: the raycast walls and sprites hide the particles of a raycast projection behind them.
- CI: a push the delivery site refuses because the version is a release is skipped, not failed.
- CI: on a released version the Owl Nest assembly and the sample catalog take the runners from the package jobs, not from the site.
- CI: the nightly Clang Debug and sanitizer jobs leave the sample games to the slow suite, which plays them in release.
- CI: the ccache of each runner grows to 100 GiB: at 20 GiB the presets evicted each other and rebuilt half their objects.
- CI: `bench` runs on every push to `main`, so a drift of `main` against the baseline shows there and no longer turns the next merge request red.
- A ready merge request that changes the C++ runs `include-check`, `web-release` and `conan-package`, the nightly checks that broke `main` after a merge.
- The Lua reference and [Physics](physics.md) state the frame of every physics call: scene coordinates, world coordinates or the frame of the entity.
- Every scene load goes through the preload of the engine context; the screen transition stays covered until the next scene is built (`ScreenTransition::setLoadPending`).
- A planet atmosphere without a `sun` takes the brightest directional light, not the first one found, so a fill light does not darken the sky.
- `on_entity_spawn(id, root_id)` runs for every entity of a subtree spawned at run time, root first, in the scene and HUD scripts as well as the mod entry scripts.
- The Celestial bodies, Vehicles, Planets and Low-level drawing sets, with frames, physics regions, fluids, subspaces and the character controller, join the stable API: the Experimental API group is empty in 1.0.0.
- The SDK and Owl Nest CPack archives each hold one top-level folder named after the archive (`OwlEngine-<version>-<hash>-<platform>/`), written by `cmake/CPackTopFolder.cmake`.
- Every entry of an Owl Nest archive sits under one top-level folder, `runners.json` and `web/` next to the binary; `SmokeExport --bundled` exports to the Web from the assembled package.
- Owl Nest keeps its settings, layout, recovery copies and runner cache in the user data directory (`$XDG_DATA_HOME/OwlNest`, `%APPDATA%\OwlNest`), `user/` beside the binary only for a portable install; an old `user/` folder is imported at the first start.
- A visual-script custom node cannot be named `store`, now an engine table.
- The six tutorials explain the why of each section, give one action per step, and gain diagrams, notes and screenshots of the templates.
- Owl Nest help: GitHub alerts (`> [!NOTE]`, `[!TIP]`, `[!IMPORTANT]`, `[!WARNING]`, `[!CAUTION]`) draw as coloured boxes and the steps of a numbered list as accent discs.
- Owl Nest: the Add Component menu of the inspector sorts the components in folded categories, gives each one an icon, also drawn on its inspector header, and has a search field (`Enter` adds the first match).
- Owl Nest: `Ctrl+S` saves without a progress dialog nor a success message; only a failure shows one.
- Android writes its crash log through the crash reporter: the report folder, and the reason and the stack at the end of the log as before.
- The nightly static analyzer reuses its verdicts from any runner (fingerprints without the Conan and checkout paths, cache shared through the job artifacts), skips the tests left to clang-tidy and stops starting units at its time budget, the next night taking the rest.
- Bench: `physics/compound/set_part_mass` and `stage_separation_one_call` take the medians measured on the bench runner instead of estimates.
- Bench: the Linux baseline is recalibrated on the bench agent (5 rounds, 2026-12-16), with wider thresholds for the cases whose timing moves with their placement in the engine library.
- `OwlNest --upgrade` replaces `--upgrade-assets`: it migrates the documents after a backup, then gives the assets their sidecars and GUID references.
- The terrain patches of a planet moved by its `Orbit` or its `Spin` are kinematic bodies moved over each step: the ground has the velocity of the planet surface and carries what rests on it ([Planet Terrain](physics.md#planet-terrain)).
- On rails a body lands on the relief of a planet, found along its arc in the turning frame, instead of the sphere of its `GravitySource`, stays fixed on the ground as the planet turns, and leaves the warp with the ground velocity.
- An entity with an `Orbit` or a `Spin` is drawn blended between its last two ticks like the physics bodies; the bodies are no longer blended between two warped ticks.
- The drag of an `Atmosphere` is taken against air turning with the `Spin` of its entity.
- The tileset, tilemap layer, font range and node graph link gestures run named commands (`tileset.*`, `tilemap.*`, `font.*`, `nodegraph.*`), journaled, macro-able and reachable from the console and MCP ([Console](editor_console.md)).
- The tileset, tilemap, font range and node graph link gestures run named commands (`tileset.*`, `tilemap.*`, `font.*`, `nodegraph.*`), paint strokes, terraforming and atlas composition included, journaled, macro-able and reachable from the console and MCP ([Console](editor_console.md)).
- Undo commands of an entity edit keep only the components that changed (`EntityDelta`), not the whole entity.
- `CommandRegistry.cpp` is split per concern (`EntityRegistration.cpp`, `ComponentRegistration.cpp`, `CreationRegistration.cpp`, `SceneRegistration.cpp`, `ProjectRegistration.cpp`, `GroupRegistration.cpp`, `PrefabRegistration.cpp`).
- `VisualScriptDocument`, `VisualScriptCanvas` and `PluginHost` are split per concern (view, panels, functions, refactoring, node style, drawing, script API, host commands) with their shared helpers in a private support header.
- `gui::widgets::CanvasView` holds the pan and zoom (screen and canvas points, wheel zoom, pan, fit) that `NodeCanvas` and the visual script canvas each computed on their own.
- The visual script graph draws on `gui::widgets::NodeCanvas`, which gains groups, anchored pins, inline fields, drawing hooks for nodes, links and tooltips, and move, resize and link drop callbacks.
- The twelve documents that edit a whole-document snapshot share one `SnapshotCommand<T>` undo command instead of one `Modify<X>Command` each.
- `FileDocument` and `HistoryDocument<T>` carry the path, the atomic `save` / `saveAs`, the dirty flag and the undo / redo of the file documents; the code editor and `Macro` now write through `platform::writeFileAtomic` too.
- On rails a body follows the source whose sphere of influence holds it, not the one that pulls hardest ([Time warp](physics.md#time-warp)).
- The gravity sources are read at their world position in double, and a body on rails keeps its arc in double from the step it begins: a long warp far from the origin no longer drifts.
- Vulkan synchronises through `vkCmdPipelineBarrier2` scoped to the stages and accesses of each transfer, submission and storage write instead of `ALL_COMMANDS` barriers (the device needs `synchronization2`), and the Vulkan image tests fail on a synchronisation hazard.
- `Scene::isEffectivelyVisible` reads the visibility of the last world pass outside an update too, until a visibility or the hierarchy changes (`Scene::setVisible`, `Scene::markVisibilityChanged`); picking and the navigation bake no longer walk the parent chains.
- Neutral cameras: every projection keeps NDC Y up, the Vulkan flip happens at the GPU upload (`renderer::toDeviceClipSpace`), so `gpu::getProcessApi()` and the editor's gizmo and picking flips are gone.
- The `Bench` action fails before measuring when a CI runner's CPU governor is not `performance`, instead of reporting a false threefold regression of the multithreaded benchmarks.
- The APK, the App Bundle and the Windows zip store the compressed formats as they are (pack, mod, PNG, JPEG, Ogg, MP3...) and deflate the rest at level 6 instead of 9: the game's pack is no longer deflated a second time.
- The packaging writers of Owl Nest share one set of little-endian helpers and one file reader and writer (`packaging/Bytes.h`).
- Windows binaries copy the DLLs of their link graph (`$<TARGET_RUNTIME_DLLS>`) instead of Conan's runtime deployer and hand copies; the Slang recipe lists the DLLs Slang loads itself.
- The frame passes of a scene (shadows, probes, environment, occlusion, world layers, pixel art, depth effects, post-process, outline, overlays) move to the private `scene::render::SceneRenderer`: `Scene.cpp` drops from 5 000 to about 1 500 lines, `Scene.h` from 3 200 to about 2 800, with the same images and scenario results.
- `Scene::Status` is `Editing`, `Playing` or `Ended`: `Scene::endPlay(PlayOutcome)` ends a session with an outcome the game or the runner interprets (`getPlayOutcome`), the `Victory` and `Death` triggers end it with `victory` and `death` and the scene files are unchanged.
- The `entt::registry` of a scene is private: `Scene::view<...>()`, `Scene::isValid()` and `Entity` reach the entities from the editor and the games, the engine internals through the private `scene::RegistryAccess`.
- `core/Core.h` and `core/Assert.h` no longer include the logger (79 500 to 55 700 preprocessed lines): an assertion reports through `core::reportAssertion`, and `Scene.h` drops the shadow, probe, render-graph and lens-flare headers.
- The Lua bindings, the component inspector, the viewport and the editor layer are split into one source file per theme, with no behaviour change.
- The Owl Nest packages no longer ship `samples/`: the samples are downloaded from the online catalog, and a source-tree Owl Nest still lists them on the File screen.
- Compiler warnings stop the build in CI only: `OWL_WARNINGS_AS_ERRORS` is ON when the `CI` environment variable is set, OFF in a local build, `-Weverything` kept everywhere.
- The `chrome` profiler no longer flushes its file at every scope, only at the end of the session.
- An audit of the 115 `shared<>` members of the engine headers keeps them shared (assets, GPU resources, objects of background tasks) and drops the unused camera of `BaseDrawPanel`; the C++ style states `uniq<>` by default.
- Widget boxes, particle looks, HUD themes, animation clips and list icons read from a file keep their texture reference, resolved at draw time by the drawing renderer (`Renderer::getTexture`) instead of the application's.
- The memory tracker shards its live chunks by address with atomic figures instead of one global mutex, checks `malloc`, and returns snapshots; `TrackerAPI::totals()` reads the figures without a lock.
- The `chrome` profiler keeps each thread's scopes in a buffer of its own, formatted and written when the session ends, instead of a global lock and a `std::stringstream` per scope.
- A mermaid diagram the help renderer cannot draw shows an error image in the help instead of failing the configure; the new CodeStyle `mermaid` check names its page and line.
- The clang-tidy cognitive-complexity threshold drops from 75 to 40, the 88 functions above it split into helpers.
- Destructors and defaulted or deleted special members carry no comment in the headers: the Doxygen filter writes their brief, 657 filler comments removed.
- The Lua reference describes an `entity` as the handle it is, not as a UUID.
- The design pages describe the code as it is: shipped plans dropped, the PCG page merged into the user guide, the 0.1.1 changelog flattened to one line per change.
- Dependencies updated: fast_float 8.4.0, imgui 1.93.1, Luau 0.749, magic_enum 0.10.0, OpenSSL 4.1.1, Slang 2026.23.1, Tracy 0.15.0, ufbx 0.23.2, zstd 1.6.0 ([Dependencies](design/dependencies.md)).
- Build tools of the Conan profiles: CMake 4.5.1, pkgconf 3.0.7, Meson 1.12.1.
- TinyGLTF 3.1.0 and its C API: `MeshLoader` reads the glTF images and external buffers itself (pack reader or disk), the parser bounds-checks every index and byte range.
- Python tools: Conan 2.35, ruff 0.17, mypy 2.4.1, gcovr 8.9, pytest 9.2, Pillow 13, Rich 15 and their dependencies.
- One YAML library: rapidyaml reads and writes every document, through the public `core::YamlNode`, `core::YamlRef` (in-place edits, the format migrations) and `core::YamlEmitter` (writes straight into a tree), so the undo snapshot, the save and the prefab merge no longer pay the yaml-cpp writer.
- A save writes the scene and the HUD state straight into the save document, and a migrated scene or prefab is converted in its parsed tree, without writing text and parsing it again.
- `computeWorldHash` hashes the binary values of the components through their serializers instead of their YAML text: the reference hashes of the replays and of the golden test change once.
- Pack format 2: every `.owlpack` entry carries the XXH3-64 of its stored bytes, and `PackReader::readEntry` refuses a corrupted entry instead of reading it as valid; a pack of format 1 is packed again.
- A prefab file takes the next `Version` when a save changes its entities, so `PrefabLink::syncedVersion` tells an outdated instance (`PrefabSerializer::isOutdated`, *Update from Prefab (changed)* in the hierarchy).
- An `EntityLink` whose target was deleted stays unbound instead of moving to the first entity of the same name; only a link without UUID (old files, scripts) binds by name, and the inspector picks the target entity.
- One asynchronous level load, `scene::LevelLoader`: the runner and the editor's `SceneDocument` both read and parse a teleport's level on a worker, the editor no longer stalls a frame on it.
- The component traits (`scene::component::ComponentTraits`) and one list, `EngineComponents`, declare every engine component: the registry, the copy, the serialization and the optional components read it, in place of four hand-kept lists.
- A reference to another entity is declared by its component (`entityRefs()`) and remapped by `ComponentRegistry` (`remapEntityRefs`): a duplicated subtree or a prefab instance points at its own copies.
- `data::assets::AssetCache<T, Loader>` is the one cache of the sequence, data table, dialogue, behaviour tree and HUD theme libraries.
- The render passes (`RenderPass`) and the ImGui renderer backend (`ImGuiBackend`) are private: `UiLayer` no longer sees the graphics API.
- The voxel meshing configuration (`RendererVoxel::setMeshingConfig`) belongs to each voxel mesh cache instead of a global.
- The renderer, the input and the sound system are instances owned by `app::EngineContext` and passed explicitly: the GPU factories take the `gpu::RenderDevice` first, the layer hooks (`onBeginFrame`, `onRender`, `onEndFrame`) and `RenderStack` take the `Renderer`, the camera controllers take the `Input`.
- A `Trigger` without a body is a Jolt sensor when the player has a `PhysicBody`: its overlap comes from the contacts (`PhysicCommand::isTouching`, `hasTriggerSensor`), the box test stays for walkers without a body.
- The collidable cells of a tilemap are merged into rectangles (`physics::mergeCells`): fewer boxes, no edge between two cells.
- The physics solver runs on the workers of the scene's task scheduler, one thread pool for the engine; a scheduler job holding every worker no longer stalls a step nor the end of a world.
- Steering agents flock and avoid with their 16 nearest neighbours, those of their own plane only, found ring after ring of flock-radius cells: 1 000 agents step in 2.3 ms instead of 9.0 ms.
- A Lua state creates an engine table at its first use: an empty script costs 64 KiB instead of 146 KiB.
- The `Coverage` action logs the raw line coverage (`gcovr-raw.cfg`: the engine with its backends, the backends, Owl Nest) next to the gate figure, and fails in GitLab CI without `OWL_GITLAB_API_TOKEN`.
- Code Style measures the coverage of the CI code (`ci/`, 72 % of the lines) with pytest-cov 7.1, new in the Poetry dev group.
- `gcovr.cfg` leaves out `FileDialog` only, no longer the dialogue module.
- Tests of `core::utils::findEntry`, the gradient editor widget, `OutlinePass`, `NetworkHook`, `NavDebugDraw` and `BehaviourTreeLibrary`.
- The game session is split into its session, lobby, lockstep and replication sources, its wire decoders tested directly and against a hostile client.
- The Windows export writes its `.zip` from any host with the zip writer of the Android packages, instead of PowerShell on a Windows Owl Nest only.
- Vulkan barriers are per resource: each dispatch and buffer copy orders only the buffers it touches, each image transfer its own image, and no global barrier opens a submission.
- The layer atlases and the relief map of a planet are built on the workers and only uploaded by the main thread, planets with the same layers share their atlases, and the warm-up of a preloaded scene waits for them: the arrival in a scene no longer freezes ([Planets](planets.md)).

### Removed

- The generators of The Sunken Shrine and Wolfenstein mini: Owl Nest is the only author of the two games.
- `RenderCommand` (now `gpu::RenderDevice`), `SoundCommand` (merged into `sound::SoundSystem`) and the static `Renderer`, `Renderer2D`, `Renderer3D`, `Input` and `SoundSystem` APIs: the only process-wide value left is `gpu::getProcessApi()`.
- yaml-cpp and its local Conan recipe.
- `extractPack` and `PackExtractor.h` leave the public API: nothing in a game extracts a pack.
- The repository audit (`doc/audit/`, `AUDIT.md`): its open findings are the technical-debt page and the first lines of the v1.0.0 roadmap, its bench protocol is in `test/bench/README.md`.

### Fixed

- A mesh preview made after another was removed no longer lands on an existing one and shows in its picture.
- Owl Nest: the wheel scrolls the HUD of a game played in the viewport, as in an exported game, and zooms the isometric view.
- Lua `entity.get_field` / `set_field` read and write the fields held in double precision (`Spin` `angle` and `period`, `Planet` `radius`) without rounding them to a `float`, and give nil for the `Spin` of an entity without one ([Scripting](scripting.md)).
- `physics.get_orbit_path` (`PhysicCommand::getOrbitPath`) gives the whole ellipse of an entity moved by its `Orbit` even beyond the reach of its parent, instead of the same point repeated ([Physics](physics.md)).
- OpenGL: a blended draw after an additive one and an opaque one blends again instead of adding up, so the HUD keeps its colours over a lens flare or particles.
- `ui.set_image` and the `texture` field of a `UiImage` take a runtime texture (`runtime://<name>`, from `texture.create` or `planetmap.request`), kept when another field changes.
- `entity.set_field` on a styled field of a HUD widget (the `color` of a `UiLine`...) stays over the theme instead of being painted over at the next frame ([Scripting](scripting.md)).
- `entity.set_field` takes any vector or colour by its keys (`{x = 320, y = 640}`), such as the `contentSize` of a `UiScrollView` ([Scripting](scripting.md)).
- The `serialize/save/*` benchmarks write to memory, so the disk of the bench runner no longer fails them.
- CI: the thread sanitizer build gives scripts twelve times their time quota, so the far orbit scenarios no longer lose their script.
- A camera carried by a turning planet is composed in double as the meshes around it, so the buildings and roads it looks at no longer shake.
- The Lua reference says that `scene.world_to_viewport`, `scene.points_to_viewport`, `scene.get_view_ray` and `ui.follow_point` take or give scene coordinates.
- A scenario run ends on Windows without detaching its DLLs, which could hang after the verdict until the CTest timeout.
- A planet no longer glows white, nor a mesh with an emissive map, while its night lights, overlay or emissive texture is still loading.
- Lua `transform.get_world_position` of a child follows its parents in double precision instead of giving the `WorldPosition` it was saved with.
- The flare of a light fades as something crosses its disc (the sun, a disc, sphere or rectangle light) and eases over about a tenth of a second, instead of going out in a frame.
- Ground at the very level of the sea is drawn as sea: a body all sea and without relief no longer shows a grain from orbit.
- The bloom of a bright edge of the screen no longer shows on the opposite edge.
- At a render scale below 1 the 2D behind a mesh or voxel layer stays sharp on OpenGL, and a material reading the scene behind sees the layers before its own.
- A machine with a Vulkan driver and no usable device starts with OpenGL instead of crashing in the fallback.
- The engine builds and passes its tests with every optional module off (`linux-clang-minimal`), the split Lua bindings left out.
- The thumbnails of `UiImage` `previewSource`, `ui.set_image_preview` and `scene::renderPreview` were black in a scene whose first layer is 2D, dim under the default exposure, and ignored their first pitch and yaw.
- Surface objects are drawn on ground higher than their distance, and the cells of a small free shape are all found by the collision and the scripts.
- A child far from a turning root (a site on a planet) is drawn and placed from the root's pose in double: buildings 600 km from the centre of their planet stay steady ([Large worlds](design/large-worlds.md)).
- The shell of a continuous planet atmosphere tests the depth of the far end of its ray, so ground rising above the sea sphere keeps the air its own block draws, without a bright band of limb haze across the slope ([Atmosphere](planets.md#planets-atmosphere)).
- A planet whose landforms, stamps or layer axes are not unit vectors keeps its surface from frame to frame instead of building it again at each call: a crater on a free-form body no longer costs seconds a frame, nor `scene.get_planet_ground` milliseconds a call (bench `planet/landform/ground_free_shape`).
- The rows of a `DebrisField` with `orbit` turn at the blended time between two ticks, as `Orbit` and `Spin` poses do: the blocks stay steady around a craft drawn between ticks.
- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- The UI and renderer references give `kerning` and `lineSpacing` in ems, the unit the text layout uses.
- The Lua reference of `scene.spawn_prefab` says its position is in scene coordinates, relative to `scene.get_world_origin`.
- Polylines show at a render scale below 1 and with multisampling: they are drawn after the composite of their layer, at the frame size, over a planet layer before them.
- A directional light hidden by a planet with `eclipses` no longer flares: its flare takes the share of the sun disc the eye sees, as its light does.
- Every planet with `eclipses` hides the sun, beyond the sixteen first ones of the scene: a craft on the night side of any body is unlit.
- A texture `siz:` reference whose size is not a number is refused instead of aborting the tileset or scene load (fuzz).
- The image tests run in 12 CTest entries with twice the test timeout, and the cloud test planet has a coarser terrain (ultra case twice as fast on llvmpipe): the nightly no longer times out.
- Sunken Shrine: the approach is a 2D village of the Kenney Tiny Town sheet seen from above, in the style of the rooms, closed by forests, where the hero slides along the houses and the trees.
- Sunken Shrine: the rooms are 2D only, without the 3D ruins under them, and the guardian is a sprite again, in the style of the dungeon.
- Wolfenstein mini: the treasures, food, keys and weapons to pick up are raycast sprites standing upright instead of 3D models on their side.
- Wolfenstein mini: every floor opens with its briefing, floor 1 included, whose map hides the secrets; floor 2 leads to the briefing of floor 3 without the 3D courtyard.
- Diamond Isle: the leaves are cutout blocks, so a tree no longer shows its far side over its near one.
- Diamond Isle: the mouse wheel moves the hotbar one slot per `wheel_delay`, and the window contents sit below their title bars.
- A voxel player stands still and gives the cursor back while the scene is paused or a window shows.
- A project made from a template no longer keeps the sidecar of the template preview.
- `asset.copy_in` over an existing folder keeps the sidecars, hence the GUIDs, of the files it replaces.
- A scene names a HUD or asset not registered yet by its path in the asset folder, never by an absolute path of the machine.
- MCP: an empty file argument (`scene.set_hud` without HUD) is no longer refused as outside the project.
- Owl Nest: `hud.add_widget` with `texture` gives the image its texture.
- Owl Nest: `table.create` creates the folders of its path.
- Polylines farther than about 1e10 m from the camera are drawn: the side of a corner no longer overflows a float.
- Blended meshes of a 3D layer at a render scale below 1 land where they are in front, over the scene behind them.
- Planets in scaled space share one scale per camera (`renderer::getScaledSpaceScale`): a far moon is no longer drawn over a nearer planet.
- Renderer: a background no longer covers the meshes of a first mesh layer of the stack; it draws behind them.
- Owl Nest: `asset.copy_in` registers what it copies, so the headless session writes their sidecars; its undo removes them.
- Owl Nest: `material.assign` on every slot loads a mesh no frame drew yet instead of refusing it (headless session).
- Asset references: a `gid:` reference copied from another project takes the GUID of its path, written by `--upgrade` and `asset.upgrade_references`.
- Engine: a first-person walker or a voxel player starting sunk less than a step into a floor stands on it instead of falling through it.
- Owl Nest: the headless session (MCP, scripts) opens a `.owlhud` file, read as a HUD rather than as a scene.
- CI: a second nightly on the same commit no longer replaces its runners on the site, which broke the downloads of the Owl Nest packages already published (checksum mismatch).
- `setPartMass` keeps the colliders of the assembly and updates its mass properties only, about ten times faster.
- A planet layer drawn after another multisampled 3D layer keeps its planets and sky under MSAA.
- Under MSAA a 3D layer of blended meshes is hidden by the ground of the layers before it and shows over their meshes, not over the sky only.
- Below a render scale of 1 the sky and the atmosphere of a planet layer are drawn, not a black sky.
- Planet terrain no longer flickers while the eye moves: shading geomorphed, stand-ins kept until their chunks are built, ancestors kept cached.
- The quality `lodBias` lowers or raises the detail of planet terrain.
- Keyboard and gamepad focus moves to the widgets of its row or column first, never to one almost straight below or above when moving sideways.
- YAML: an alias to an anchor named `*` inside that anchor is refused instead of recursing until the stack overflows.
- `physics.get_velocity` and `physics.get_angular_velocity` on a part merged into an assembly return the velocity of the assembly at the part instead of zero.
- Each HUD `Canvas` is drawn whole in `sortOrder`, so a canvas of a higher order covers the texts and images of the lower ones too.
- The export packs the cloud and ring textures, the night lights and the scatter meshes of a planet.
- `OwlRunner` and Owl Nest end with an error and exit code 1 when no window can be made, instead of a segmentation fault.
- `transform.set_world_position` on the root of a dynamic physics body teleports the body too, so the next step does not put it back.
- A tileset of 65536x65536 tiles is refused on the Web too: its size is counted in 64 bits, where the 32-bit `size_t` of WebAssembly wrapped it to zero.
- The Web engine builds again: the crash reporter helpers the browser does not use are left out of it, so the nightly `web-release` job packages and checks the Web SDK.
- The help names the current labels of Owl Nest: the **Light** menu with its rectangle, disc, sphere and reflection probe entries, **ImGui Overlay**, **Camera: Selected Camera Viewpoint**, **Fly Speed**.
- A YAML text holding a NUL character is refused instead of crashing the parser, found by the voxel block fuzzer.
- An animation clip, a tileset, a tilemap payload size, a node canvas or a pack asset index with a value of the wrong type is refused instead of throwing out of the loader, and a tileset of more than a million tiles is refused.
- A YAML tag or anchor ending a line before a tab-led line is refused instead of crashing the parser (local rapidyaml patch).
- A replay announcing billions of frames is refused instead of exhausting the memory (limit of 2 million frames).
- The Web build compiles `physics.set_joint_axis` again (an `std::array` iterator is no pointer in libc++) and links the editor commands without the GUI module (the node graph commands refuse there).
- The ThreadSanitizer build no longer fails on the lock order of Jolt (bodies then broadphase in the step, broadphase then body in a query, both on the main thread).
- `Bench` fails on a family shift (3 cases of one family) at the threshold, and on a lone case only 10 points beyond it: the lone slowdowns of the bench agent no longer turn merge requests red.
- Lua `scene.get_planet_altitude` reads the relief in the frame of the planet: a turned planet gave the height of another place.
- A scenario that does not exit 15 s after its verdict (times `OWL_SCRIPT_TIME_SCALE`) ends with that verdict and the last message logged, instead of running into the CTest timeout on Windows, where the scaled 120 s limit exceeded it.
- A YAML text with three tags or anchors on one node is refused instead of corrupting the parser: the local rapidyaml recipe checks the bound of its annotation array, found by the tilemap fuzzer.
- The nightly static analyzer has three hours, the time a full scope takes on the slower runner.
- A dynamic body is no longer capped at 500 m/s (the Jolt default) but at 100 km/s, above the speed of an orbit.
- The exception of a failed `Task` travels as the value of its future, moved to the main thread: the worker no longer frees it while the failure callback reads it (ThreadSanitizer report of the nightly).
- An export fails on a file it cannot read or write instead of reporting success: `PackWriter::addFile` returns whether it read the file (`ExportError::FileRead`), the APK and AAB writers return `Read`, and the APK, AAB, zip, keystore and signed `.exe` are written atomically and checked once on the device.
- The GPU raycaster draws its wall stripes indirectly, one instance per hit listed by the DDA pass, instead of `numRays * kMaxHitsPerColumn` instances ([Raycaster](raycaster_method.md)).
- A Vulkan swapchain recreation hands the previous swapchain to the new one (`oldSwapchain`), and OpenGL 4.5 draws the count variant of `drawIndexedIndirect` through `GL_ARB_indirect_parameters` instead of skipping it.
- Voxel chunk meshes upload 28-byte vertices (`VoxelMeshVertex`, `Renderer3D::createVoxelMesh`) instead of 56-byte `Mesh3DVertex` ones ([Voxel](voxel.md)).
- A voxel chunk stores a palette and a byte per cell, none for a uniform chunk, instead of 16 KiB each; the mesher reads one padded grid instead of a `std::function` per neighbour and meshes a uniform chunk on its border only ([Voxel](voxel.md)).
- OpenAL sources come from a pool instead of one `alGenSources` per play, and a sound over 4 MiB decoded streams through queued buffers instead of being decoded whole ([Sound](sound.md)).
- An OpenAL `SoundData` can no longer be copied, which deleted its buffer twice.
- The APK, the App Bundle and the Windows `.zip` are streamed file by file to the disk (`packaging::ZipWriter`) with zip64 where needed, instead of holding the game three to four times in memory; an APK over 4 GiB or 65 535 files fails with `ApkError::TooLarge` instead of being written corrupt.
- The AppImage SquashFS writes extended inodes, so a file over 4 GiB, data past 4 GiB or a folder listing over 64 KiB is written instead of corrupt or refused.
- `writeTarGz` fails when zlib cannot finish the archive (`gzclose`), and `PackWriter::write` when the pack cannot be flushed.
- `AssetScanner` places a file in an assets folder by its path components: `assets_extra/` is no longer taken for `assets/`.
- A cooked scene, HUD or prefab is cooked again when its format version changes: the cook cache key holds the format versions.
- `extractTarGz` reads an entry as it comes, so a size the archive does not hold fails without allocating it, and skips a malformed PAX record instead of throwing.
- `extractTarGz` refuses an entry rooted at `/`, which leaves the destination for the root of its drive on Windows.
- `extractSquashFs` refuses a symbolic link that points outside the destination, a directory listed twice and an image of more than a million entries.
- The coverage jobs leave the image tests out (`render`): they measure the backends the gate excludes, and the merge request debug job loses 5 to 6 minutes.
- Every CI image and the `docker_run.sh` image are pinned by digest, checked by `ci/tests/test_image_pins.py`; a new image comes with a commit, so `Reuse` never mixes two images.
- `Reuse` no longer takes a GitLab compare that timed out or overflowed, which lists no diff, for the same tree.
- A task whose action throws no longer runs its termination as a success; `waitRunning` and `waitEmptyQueue` block instead of spinning.
- The host of a game session checks every client message against the session state: lockstep inputs and hashes in a tick window, lobby updates in the lobby, names cut to 32 bytes, lobby broadcasts gathered.
- ENet takes a datagram from another address as the peer its header names, never as any peer of the same port.
- The WebSocket client gives up a connection after 5 s and joins the reader of a finished connection at the next update.
- Bench: every case warms up for at least 50 ms (`--warmup-ms`), so a short case no longer lands on a core still ramping up its frequency.
- Owl Nest refuses to save a scene in Play or Pause, which wrote the running copy over the scene file.
- A scene is marked saved only once its file is written, up to the state written: a cancelled Save As or a failed write keeps it dirty.
- The Python check of `CodeStyle` fails when ruff, mypy or pytest exit in error without a finding, and reads the current ruff format output.
- Network reconnection tokens come from the system entropy source, no longer predictable from a 32-bit seed.
- A plugin panel with a section or a property grid no longer trips ImGui's ID stack check (*Mismatching PushID/PopID*).
- glTF accessors check their 64-bit offsets before indexing, so the Web build (32-bit `size_t`) compiles and rejects a buffer overflow.
- A YAML alias without anchor (`*`) raises a `YamlError` instead of aborting: the reference resolver reports through the rapidyaml global callbacks.
- The GPU raycast compiles for WebGPU again (atomic instance count in WGSL), and a test compiles every engine shader for every target.
- The SDK consumer project links on Windows (no `std::println`, which the MinGW libc++ cannot link) and the Conan package exports the help sources and the shader compiler and ships imgui, so the nightly Windows package and `conan-package` jobs pass again.
- A texture, mesh, material, environment map or level path the system cannot query (too long, invalid) counts as missing instead of throwing.
- CodeStyle refuses `std::print` in the engine, Owl Nest, the runner and the SDK consumer project, where the MinGW libc++ cannot link it.
- A Windows scenario run exits as soon as its verdict is out, so a hang while the DLLs unload no longer times the test out.
- A YAML alias inside the node of its own anchor raises a `YamlError` instead of overflowing the stack while the references resolve.
- A pack layer anchored on a layer the scene disables keeps its place in the project stack instead of leading it, where it took the entities of the first layer and blanked the frame.
- A radio button (`UiCheckbox` with a `group`) draws the border and the shadow of its `Box`, and takes its place among the shapes of its canvas as the square box does.
- The shadow edges stay steady on a planet that turns: the texel grid of the cascades goes through its ground (`ShadowCascadeSettings::snapOrigin`).

### Security

- stb_image is built without its GIF reader (unfixed CVE-2026-5185 and CVE-2026-5313); no asset uses GIF.

## [0.8.0] - 2026-12-04

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Engine Demo: the players of the pigeon loft play the hub as one match and see each other walk (`net_avatars.lua`, a replicated avatar per player); played between a phone and a desktop.
- Android: the log of each run is copied to `Download/Owl/Owl_<date>_<time>.log` (and the previous run, with the `FATAL: signal` and the call stack of a native crash, to `OwlPrevious_...log`), readable in the Files application without adb; the log level is Debug there ([Building](building.md#android-build)).
- Touch screen: ten fingers in `InputState::touches` (Android fills them, `Input::injectTouch` drives them anywhere), `input::evaluateGesture` for the pinch and the two-finger pan, Lua `input.get_touch_count` / `get_touch` / `is_touch_active` / `is_touch_just_pressed` / `get_pinch` / `get_pan` ([Windowing and input](design/windowing-input.md#input-touch)).
- Two fingers zoom and move `CameraEditor` and `CameraOrthoController`; the Engine Demo isometric town zooms by pinching (`iso_town_pinch.owltest`).
- The HUD under a finger has no hover without a finger down and reaches a widget within 48 pixels of its bounds.
- Action bindings `touch_drag` (virtual stick) and `touch_hold` (finger down); Lunar Lander tilts by dragging.
- Raw joysticks: `InputState::joysticks` (8 slots, 16 axes, 32 buttons), bindings `joystick_axis` and `joystick_button`, Lua `input.get_joystick_axis` / `is_joystick_button_pressed` / `is_joystick_connected`, scenario `joystick:` ([Events and Input](event_input.md)).
- `Input::rumble` and Lua `input.rumble`: a haptic pulse on Android, recorded on every back-end for tests.
- Rebinding by the player: `ActionMap::rebind`, `EngineContext::beginRebind` saving the player's bindings file, Lua `input.start_rebind` / `get_binding_label` / `reset_bindings`, and a controls row in the Engine Demo settings menu ([Events and Input](event_input.md#actions)).
- A desktop Linux game export writes a portable `<game>.tar.gz` beside the folder, a deterministic POSIX `ustar` built in C++ (zlib) from any host, shipped by both Pack Game and `OwlNest --export` (`nest::packaging::writeTarGz`) ([Game export](design/game-export.md#game-export-targets)).
- A Linux export also writes `<game>-<arch>.AppImage`: a type 2 AppImage on the FUSE-free `OwlAppImageRuntime` of Owl (shipped in every Linux runner archive) followed by a zstd SquashFS image written in C++ and read back by 7-Zip, started from any desktop, any architecture ([Projects](editor_projects.md#editor-projects-distributables)).
- Android App Bundle for Google Play: **Also write the App Bundle (.aab)** in Pack Game and `OwlNest --export --aab`, written in C++ without a JDK (manifest and resources in the aapt2 protocol buffer form, JAR signature) and accepted by bundletool ([Projects](editor_projects.md#editor-projects-distributables)).
- `SmokeExport` CI action and the nightly jobs `smoke-web` and `smoke-android`: the Web game exported by the Owl Nest of the Linux package is played in the headless Chrome, the Android APK and App Bundle are checked by `apksigner`, `aapt2` and `bundletool` ([Continuous integration](continuous_integration.md)).
- `GameExportEndToEnd` plays the AppImage of the smallest template, with its real runner and libraries, beside the exported folder.
- `OwlNest --export --no-archives` writes the game folder alone, without the `.tar.gz` and the AppImage ([Projects](editor_projects.md#editor-projects-distributables)).
- Content tests (`test/unit/content_tests.txt`): the export and scenario cases that cover no engine line of their own run in a merge request only when its diff changes their game, and every night (`tools/coverage/per_test_coverage.py`) ([Continuous integration](continuous_integration.md)).
- Nightly job `linux-cross-arm64`: the arm64 tests under qemu-user, beside the arm64 package instead of before it.
- Signing at export: a Windows game is signed with Authenticode (SHA-256, RSA) from a `.pfx` or a custom command, an Android APK with a release keystore; the three are **Settings** entries and the password is asked in Pack Game, never stored ([Projects](editor_projects.md#editor-projects-signing)).
- Export report: `GameExporter` returns and writes `export_report.yml` (size by category, shaders baked and their targets, unused project assets, warnings), shown in Owl Nest after a Pack Game and summed up by `OwlNest --export` ([Projects](editor_projects.md#editor-projects-export-report)).
- `android::writeApk`: Owl Nest writes the signed APK of an Android export on any desktop, without the Android SDK nor a JDK (binary manifest, icon, schemes v2 and v3, debug key made at the first export) ([Projects](editor_projects.md)).
- **Android Package** in the project settings (`androidPackage`), the identity of the game on Android.
- Owl Nest plugins: an extension pack with an `editorScript` adds commands, panels, inspector drawers, document types and importers to the editor from Lua (`session::PluginHost`, `nest.*` and `ui.*`); the `demo.notes` pack of the Engine Demo adds one of each ([Mods and extension packs](mods.md#mods-nest-plugins)).
- Plugins read the scene (`nest.entities`, `nest.components`, `nest.fields`, `nest.field`), and the drawer of a built-in component receives its field values; every write stays an `editor.*` command ([Mods and extension packs](mods.md#mods-nest-plugins)).
- A headless session loads the Owl Nest plugins of the mounted packs (`HeadlessSession::loadPlugins`), so their commands are MCP tools ([Mods and extension packs](mods.md#mods-nest-plugins)).
- Pack Game leaves the editor side of a pack out of the exported `.owlmod`: the `editorScript` and the `editor/` folder ([Projects](editor_projects.md)).
- Commands `component.set_field`, `asset.import`, `plugin.list`, `plugin.reload`, `plugin.show_panel` and `plugin.document_set`; `extension.script editor=true` writes the script of an Owl Nest plugin ([Console](editor_console.md#editor-console)).
- An entity id reaches the Lua editor scripts as its decimal digits, so `editor.entity.rename{entity = created.entity}` finds the entity whatever its id ([Console](editor_console.md#editor-lua)).
- `ExportTarget::LinuxX64`, `LinuxArm64` and `WindowsX64`: Owl Nest exports a desktop game for any desktop, from the runner of that target ([Projects](editor_projects.md)).
- An exported Windows game carries its project icon in its executable, patched in C++ from any host (`setExecutableIcon`) ([Projects](editor_projects.md)).
- `RunnerStore`: the Pack Game dialog and `OwlNest --export` download the runner of another platform from the runner server (setting **Runner Server**) or import it by hand, checked against the `runners.json` of the Nest package ([Projects](editor_projects.md)).
- Release pipeline: each runner target writes its game runner archive (`PackageRunner`), published on its own; `AssembleNest` adds `runners.json` and the Web runner to each Owl Nest package ([Continuous integration](continuous_integration.md)).
- Every nightly job waits for its ▶ in the merge request pipeline, beside the builds.
- The CI no longer has a `linux-clang-minimal` job; the preset stays for a local check.
- The nightly pipeline builds the Web runner (`web-release`) and runs its tests under Node.
- Network transport: `network::Transport` with an ENet reliable UDP backend and an in-process `LoopbackTransport`, four ordered channels, reliable and unreliable messages, link statistics ([Networking](networking.md)).
- Network sessions: `NetServer` and `NetClient` with a game and version handshake, an authoritative server, kick, timeouts and reconnection within a grace time keeping the `ClientId` ([Networking](networking.md#networking-sessions)).
- `ConditionedTransport` wraps any transport to simulate latency, jitter, loss and duplication from a seed ([Networking](networking.md#networking-conditions)).
- `net_session` fuzz target: arbitrary messages sent to a `NetServer` and a `NetClient`, with a seed corpus.
- `OWL_MODULE_NETWORK` (Conan option `network`) builds the ENet backend; without it only the loopback transport remains.
- Game session: `network::GameSession`, one per game in `app::EngineContext::getNetworkSession()` and kept across levels, with a lobby (host, join, names, ready flag, input type, hardware profile) and `startMatch` loading the scene on every machine ([Networking](networking.md#networking-game-session)).
- Remote calls: Lua `net.rpc_server`, `rpc_client` and `rpc_all` with `_unreliable` variants, `net.get_sender()`, offline calls run locally ([Networking](networking.md#networking-rpc)).
- Lockstep model: action map inputs sampled per tick and played `inputDelay` ticks later, the clock held until every input is known, world hash compared every `hashInterval` ticks, `net.is_held` / `is_pressed` / `get_value` / `get_vector` ([Networking](networking.md#networking-lockstep)).
- Authoritative model: the `Replicated` component (authority, owner, transform, components, interpolation, prediction with correction, relevance, priority, hit radius), snapshots at `snapshotRate` shown `interpolationDelay` in the past, run-time spawns and despawns replicated ([Networking](networking.md#networking-replication)).
- Interest management: relevance radius around the viewpoints (owned entities, `net.set_viewpoint`) and priorities within `snapshotBudget` ([Networking](networking.md#networking-interest)).
- Lag compensation: `net.rewind_raycast` rewinds the hit spheres by the shooter's latency within `lagCompensationWindow` ([Networking](networking.md#networking-fair-play)).
- Fair play checks: input type and crossplay refused by the host, a minimum hardware profile checked at match start, full and started matches refuse joiners.
- `net` Lua table and the hooks `on_player_join`, `on_player_leave`, `on_lobby_changed`, `on_match_start`, `on_desync` and `on_disconnected` ([Lua API: Multiplayer](lua-api-network.md)).
- `SimulationClock::setTickLimit` holds the ticks at a total count, and `scene::NetworkHook` is how a scene reports to the network session.
- Match rules: the `network:` block of `owl_project.yml` and `Network:` of `runner.yml`, edited in the Project Settings *Network* tab ([Networking](networking.md#networking-rules)).
- Owl Nest *Network* panel (host, join, simulated latency, jitter, loss and duplication, figures, players) and a viewport network chip during a networked Play; Stop closes the session ([Networking](networking.md#networking-debugging)).
- Engine Demo: a pigeon loft in the hub opens a network session and flaps on every machine, a replicated pigeon flying over it, played by `hub_pigeon_loft.owltest`.
- Extension packs: one `extension.yml` manifest (id, name, version, kind, load order, dependencies) and one loader, `ExtensionPack` and `ExtensionRegistry`, for game mods and project plugins, packed as `.owlmod` or read from their folder ([Mods and extension packs](mods.md)).
- Mod loading: the runner mounts the packs of `ModsDirectory` (`mods` beside the game) in dependency and load order, and every asset lookup reads a pack entry over the game pack and the asset folders, so a mod overrides or adds textures, scripts and scenes.
- Owl Nest *Extensions* panel and `extension.list` / `create` / `set` / `export` commands: list the packs of a project, edit their manifest with undo and export them as `.owlmod`.
- Scenarios: the `mods:` key mounts extension packs and `expect: {asset: ..., provider: ...}` checks which pack serves an asset.
- Pack Game embeds the enabled extension packs of the project as `mods/<id>.owlmod` of the exported game (`ExportSettings::extensionSources`); `extension.enable` and the panel check box keep `disabledExtensions` in `owl_project.yml`.
- Owl Nest mounts the enabled extension packs of the project as plugins while editing and in Play, and mounts them again when they change, reloading the textures already loaded (`Application::setExtensionSources`, `Texture2D::reloadFromAssets`).
- Engine Demo: the `demo.recolour` mod recolours the first-aid kit of the raycast level, played by `mod_recolour.owltest`.
- A replay played while recording is recorded again with the world hashes of the current build, to refresh a replay after a simulation change ([Simulation](design/simulation-networking.md#simulation-replay)).
- Mod entry scripts: the `script:` field of a Script pack runs in its own Lua state during Play, with the game events `on_scene_load`, `on_entity_spawn` and `on_entity_destroy` ([Mods](mods.md#mods-script)).
- Lua components: the `components` table of an entry script registers `<packid>.Name` components saved with scenes, copied by prefabs, drawn by the inspector and read with `entity.get_field` / `set_field` ([Mods](mods.md#mods-components)).
- `ModManager`: the player's order and disabled mods saved in `mods.yml`, applied by `Application::applyMods`, conflicts listed by `ExtensionRegistry::getConflicts` ([Mods](mods.md#mods-manager)).
- Lua `mods` table (`get`, `set_enabled`, `move`, `apply`, `conflicts`, `open_screen`...) and the default mod screen of the engine, replaceable by the project setting **Mod Screen**.
- Engine Demo: a **Mods** button in the main menu, the `demo.bounty` Script mod (a Bounty component paying gold) and the `demo.nodes` plugin, played by `mod_bounty.owltest` and `mod_screen.owltest`.
- Plugins: the Visual Script palette lists the annotated Lua modules and graphs of the mounted packs, the material editor their custom nodes (`material.import_node`), the hierarchy their prefabs (`prefab.instantiate`) ([Mods](mods.md#mods-plugins)).
- Owl Nest Extensions panel: entry script field and section (`extension.script`, game events, components) and a **Conflicts** section; `extension.set` takes `script`.
- Shader targets `VulkanAndroid` (SPIR-V 1.3) and `WebGpu` (WGSL) for `renderer::utils::compileShader`, baked with `OwlShaderBake --targets=`.
- `OwlGameRunner`, the runner an export copies, built without shader compiler nor Slang.
- Android arm64 build (`android-arm64` preset, API 33): the game runner as the native activity library, Vulkan on the system loader, an Android window and touch input, logcat logs ([Building](building.md#android-build)).
- `OwlGameRunnerApk`: an APK of the runner and a game exported for Android, signed with the debug key, its assets extracted at the first launch ([Building](building.md#android-build)).
- `OwlNest --export --target android` (`ExportTarget::Android`): a game folder with SPIR-V 1.3 shaders and no executable, the assets of the APK.
- Nightly `android-arm64` job: the Android runner built every night, not yet tested on a device.
- `docker_run.sh --adb`: adb from the Android image against the adb server that owns the device ([Building](building.md#android-build)).
- WebGPU backend of the Owl RHI (`RenderAPI::Type::WebGpu`): the canvas of the page as its surface, GLFW 3.4 through Emscripten's port, buffers, textures, baked WGSL, pipelines and framebuffers: an exported 2D game plays in the browser ([Building](building.md#web-build)).
- Texture tables of the WebGPU target: the shaders' `Sampler2D gTextures[N]` become sixteen bindings indexed the same way, the SPIR-V of the other targets unchanged.
- WebGPU compute shaders, indexed indirect draws and cube textures: the culling, raycast, particle and sort passes and the 3D renderer run in the browser ([Building](building.md#web-build)).
- 3D and lit isometric drawing on WebGPU within sixteen textures per stage: shadow maps and probes in texture arrays, the environment as mips, half-size isometric batches ([Building](building.md#web-build)).
- `Transport::Type::WebSocket`: a WebSocket server on desktop (cpp-httplib) and the WebSocket client of a page, the network module of the Web build ([Networking](networking.md#networking-transports)).
- `MixedTransport` (`Transport::Type::Mixed`): a desktop `GameSession` hosts ENet and WebSocket clients on one port, so desktop and Web players share a match ([Networking](networking.md#networking-transports)).
- The **Pack Game** dialog of Owl Nest chooses the target platform (this computer, Android, Web) and plays a Web export in the browser from a local server ([Projects](editor_projects.md)).
- `OwlNest --export --target web` (`ExportTarget::Web`): WGSL shaders in the pack, the runner page as `index.html` and the `files.json` it fetches, a folder to serve as it is ([Building](building.md#web-build)).
- Web build: `web-release` and `web-minimal` presets on the emsdk of the Web build image, the engine and its tests in WebAssembly under Node, `OwlGameRunner.html` run in a browser, `tools/web/browser_run.py` to play it in headless Chrome ([Building](building.md#web-build)).
- `VoxelPlayer` breaks and places blocks without a captured cursor: a gamepad player and a headless scenario edit, only the click that captures the cursor does not ([Voxel](voxel.md)).
- Lua `voxel` table (`get_block`, `set_block`, `get_block_name`, `find_block`, `get_target`, `get_place_block`, `set_place_block`) and the `on_block_broken` / `on_block_placed` hooks of the `VoxelPlayer` edits ([Lua API: Voxel worlds](lua-api-voxel.md)).
- A procedural `VoxelWorld` keeps its edited chunks: written with the scene and the saves, read back instead of generated, never streamed out ([Voxel](voxel.md#procedural-terrain)).
- Lua `tilemap.set_asset` / `get_asset` and `Scene::setTilemapAsset`: an entity shows another `.owltilemap`, colliders and navigation graph rebuilt, so one scene plays every level ([Lua API](lua-api-isometric.md)).
- Lua `tilemap` table (`get_cell`, `set_cell`, `get_size`) and `entity.set_sprite_frame` / `get_sprite_frame`: the tile and sprite-frame bindings under the names of what they work on.
- Lua `isometric.set_zoom` / `get_zoom`: a script zooms the isometric layer of the running level ([Lua API](lua-api-isometric.md)).
- Lua `entity.set_camera_size` / `set_camera_fov`: a script sets the orthographic size or the field of view of a camera ([Lua API](lua-api-entities.md)).
- Lua `tilemap.generate`: a script runs a PCG graph on the tilemap of an entity from a seed, the same seed giving the same tiles, colliders rebuilt; `scene::pcg::loadGraphAsset` reads a graph for the editor and Lua alike, and the pack keeps the graphs and tilemaps a script quotes ([PCG graphs](pcg_graphs.md#running-a-graph-from-lua)).
- Engine Demo: generated caves (`pcg_caves.owl`, a door of the hub) drawn from a seed on Space (`pcg_caves.owltest`, `hub_caves.owltest`).
- A save keeps a slid `RaycastPushWall` and a `RaycastDoor` that is not closed ([Raycaster](raycaster_method.md)).
- Engine Demo: blocks broken and placed on the voxel terrain with a hotbar and a save (`voxel_build.owltest`), a zoom of the isometric town (`iso_town_zoom.owltest`), secret walls kept by the quick save of the raycast level (`raycast_save_walls.owltest`).

### Changed

- Engine Demo on a touch screen: a finger dragged walks (`touch_drag`), a second finger interacts (`touch_hold`), played by `hub_pigeon_loft_touch.owltest`.
- The Engine Demo pigeon loft joins the host named by its `address` property instead of hosting, so two machines (a phone and a desktop) share one session.
- `BindingCapture`, the "press an input" capture of the action map editor, moves to the engine (`input::BindingCapture`) and also reads raw joysticks.
- The Lua time budget counts the processor time of the script's thread, a call blocked in the engine being cut after four budgets: a loaded machine no longer interrupts a script that waited for a processor ([Scripting](scripting.md)).
- The package jobs no longer run the tests the build jobs already run on the same preset.
- clang-tidy and the static analyzer skip a translation unit whose preprocessed text, command and checks passed before, so a night analyses what changed instead of about 1100 units ([Continuous integration](continuous_integration.md)).
- The `.tar.gz` of an export is compressed at zlib level 6, four times faster than level 9 for an archive 0.5 % bigger.
- The image tests capture after 10 warmup frames, 60 for the scenes still moving then.
- The CI jobs sit in the same stages in the nightly pipeline and in a merge request, `build`, `analysis`, `validation`, `package`, `smoke` and `release`, chained by `needs`. In a merge request one ▶ on `smoke-web`, `smoke-android` or `assemble-nest` starts the whole chain they need in a child pipeline, restoring the archives of the jobs that already ran on the commit (`OWL_CI_RESTORE`) instead of building them again; a package job writes its archives off `main` too (`OWL_CI_PACKAGE`), and `assemble-nest` is a rehearsal there that publishes nothing ([Continuous integration](continuous_integration.md)).
- The `CodeStyle` `owl-api` check no longer warns on an `inline` free function: it is header-defined, compiled into each unit, never exported from the DLL.
- The nightly no longer uploads the runner archives as GitLab artifacts: `AssembleNest` downloads them from the delivery server.
- The package jobs keep only the Owl Nest archive as an artifact, not the documentation nor the coverage (published from the job), so the upload stays under the size limit.
- `web-release` and `android-arm64` keep their runner archive (a few MB) as an artifact, which the smoke test of their target reads.
- `assemble-nest` no longer keeps the assembled Nest packages as an artifact: they are published to the delivery server and no job consumes them, so the upload stays under the size limit.
- `importSharedLibs` resolves the shared libraries to bundle statically from the ELF `DT_NEEDED` (readelf), without executing the binary, so it no longer fails under a loaded runner nor needs qemu for a foreign architecture; `ldd` is only a last-resort check.
- `importSharedLibs` retries `ldd` a few times before failing: on a loaded runner the loader exec can fail transiently though every library is present.
- `importSharedLibs` prints the full `ldd` output and every `DT_NEEDED` library (via `readelf`) when `ldd` fails, flagging those absent from the binary dir and the package roots, instead of an opaque error.
- `Package` logs the size of each archive CPack produces, so a `413` artifact-upload rejection shows what was too large.
- A CI job drops its per-slot Conan cache when `conan cache check-integrity` fails, self-healing a slot a previous interrupted job left with a half-written library.
- Conan picks its build profile from the build machine, not the target: an Android tree builds its tools with `linux-clang`.
- Dependencies: Slang 2026.22, Jolt 5.7.0, Luau 0.747, Tracy 0.14.1, freetype 2.15.0, msdfgen 1.13.1, md4c 0.6.0, cpp-httplib 0.65.0, imgui-color-text-edit 1.93.0, stb cci.20261021, zlib 1.4, libpng 1.6.59, wayland-protocols 1.50; EnTT from ConanCenter.
- freetype is built without brotli and bzip2, and tinygltf without `stb_image_write`: two packages and an override less.
- OBJ meshes are read by ufbx, which already reads FBX: polygons are triangulated, `.mtl` files and textures are found as before.
- Jolt 5.7.0 changes the simulation: the frozen world hashes, the Engine Demo tour replay and the dice scenario are recorded again.
- Bench: the Linux baseline takes the empty physics frame at 174 µs (60 Hz) and 116 µs (144 Hz) measured with Jolt 5.7.0.
- Slang leaves `libOwlEngine` for the `OwlShaderCompiler` library, linked by Owl Nest, `OwlRunner`, the tools and the tests.
- An exported game no longer bundles Slang and fails with a clear error on a shader that is not baked.
- Sokoban plays its ten levels in one scene: `scenes/level.owl` shows the tilemap of the level to play (`tilemap.set_asset`) and sizes its camera, and the level table lists tilemaps instead of scenes ([Sokoban](sample_sokoban.md)).
- The pack keeps the tilemaps of a data table and the tilemaps and graphs a script or a script property quotes, tilesets included.

### Deprecated

- Lua `isometric.get_cell`, `set_cell`, `get_size`, `set_sprite_frame` and `get_sprite_frame`: use `tilemap.*` and `entity.set_sprite_frame` / `get_sprite_frame`.

### Removed

- tinyobjloader and its local recipe.
- CI: the `ready-watch` schedule and its `ReadyPipelines` action: its pipelines on `main` hid the status of the real ones; a draft marked ready is started with *Run pipeline*.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- An ENet client joins a host on two interfaces of one network, which answers from another address than the one called.
- The pigeon loft says when no loft answers its address, instead of staying on "Flying to the loft".
- A game hosted in Owl Nest announces the version its export carries (the engine's when the project sets none), so its exported clients are no longer refused as another game.
- A scenario finger held over consecutive `input` steps keeps where it went down, so a drag reaches `touch_drag` bindings.
- Android games no longer abort at their first Basis texture with mipmaps: libktx copies its level index through the whole allocation, where FORTIFY bounded the copy by the one entry the member declares.
- The Android crash log writes the whole stack of the faulting thread, then lets the system write its tombstone.
- An Owl Nest built from the sources exports for Android and the other downloaded targets: **Import Runner...** installs a runner archive of its version, built locally or nightly, without `runners.json`.
- A baked shader of a game is accepted by a runner built with another standard library: the `.hash` beside it is FNV-1a 64 instead of `std::hash`, which differs between libstdc++ and libc++ (an Android game found none of its baked shaders and drew nothing, as the runner has no shader compiler).
- An Android game draws upright in the orientation of its window: the swapchain has an identity pre-transform and the logical extent, and the window size follows the configuration, so the picture is no longer stretched and the touches hit the widgets.
- The Android crash log lets the system end the process after writing the signal; it looped on the fault before.
- The Network, Extensions, Script Debug and Project Settings panels no longer unbalance the ImGui id stack (`PushID` / `PopID` mismatch reported by ImGui); a test per panel watches the ImGui error callback.
- The Linux Owl Nest package carries its third-party shared libraries again: `importSharedLibs` reads them from the `RPATH` of the binary instead of the configuration's prefix paths, and its `ldd` check fails on a library still loaded from the package cache, so a package that would not start elsewhere no longer builds.
- `PackageRunner` finds the runner again after `Package`: the CPack step restores the working directory (it left it in the build tree), so the game-runner archive of every target is written on the default branch.
- The isometric-zoom script test links on Windows GCC: it compares against copies of `IsometricCamera::minZoomLevel` / `maxZoomLevel`, since MinGW does not export the `static constexpr` members of an `OWL_API` class.
- A macro saved from the journal replays a command that runs other commands (`macro.run`, a plugin command) once, not with its sub-commands too ([Console](editor_console.md#editor-console)).
- A first-person walker and a voxel player move at most a tenth of a second per frame: a long frame no longer drops them through the floor.
- `DependencyReport` no longer takes a bare-number tag (Luau's `696`) for a newer version than a dotted one.
- yaml-cpp writes the doubles beyond 32 bits of mantissa right on 32-bit targets (local recipe with a patch); sizes read from packs and replays checked before they narrow to `size_t` there.
- The minimal build (`OWL_MODULE_SCRIPT` off) no longer compiles `LuaNetBindings` nor misses `ScriptEngine::extractComponentsFromBuffer`; a static engine keeps its self-registered types (whole archive).
- `linux-clang-minimal` links again: the no-physics `PhysicCommand` has the 3D angular velocity and joint load stubs, and the one physics-only scene test is skipped there.
- The Web (wasm) build compiles `ExecutableIcon` again: the section address is cast through `size_t` before narrowing, instead of narrowing `imageEnd` implicitly on a 32-bit target.

## [0.7.0] - 2026-11-15

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Benchmarks and budgets of the 0.7 hot paths in `owl_bench`: behaviour trees, a steering flock, replay record, playback and rewind, rollback snapshots, gravity fields and prediction, time warp, hinged chains and compound bodies.
- Steering behaviours: the `SteeringAgent` component and the `owl.steering` system (seek, flee, arrive, pursue, evade, wander, flocking, avoidance of agents and `NavObstacle`s, formations) in 2D, on the ground and in open 3D space, Lua `steer.*` ([AI](ai.md#ai-steering)).
- Behaviour trees: the `.owlbt` asset, the `BehaviourTreeAgent` component and the `owl.behaviour_trees` system with a blackboard, composites, decorators, conditions, actions and Lua leaves, Lua `bt.*` ([AI](ai.md#ai-trees)).
- Owl Nest edits `.owlbt` trees in a node graph tab (palette, Blackboard and Node panels, `bt.*` commands) with the status of each node and the blackboard live in Play ([AI](ai.md#ai-editor)).
- Engine Demo: rats on behaviour trees, ratlings in formation and flocking bats in the tavern cellar, checked by `cellar_creatures.owltest` ([AI](ai.md#ai-demo)).
- Fair play: `SceneCamera::setMaxAspectRatio` (*Max Aspect Ratio* on the camera) bounds the width of the view, so a wider screen sees no more of the game.
- Fair play: `Visibility::gameplay` (*Gameplay*) tags an entity that no quality setting may cut; gameplay lights keep their shadows first on every backend.
- Breakable joints: `breakForce` and `breakTorque` on `PhysicJoint`, the `on_joint_break(other_id)` hook and its visual script event.
- `ShipController::invertPitch` (*Invert Pitch* in the inspector) and Lua `entity.set_ship_invert_pitch`: stick or mouse forward raises the nose.
- `ShipController::levelRate` (*Level Rate* in the inspector): with the flight assist, the wings roll back level once the roll is released.
- `ShipController::maxPitch` (*Max Pitch*): arcade flight, the yaw turns about the world up and the nose stays within a pitch bound.
- `ShipController::mouseSteer` (*Mouse Steer*): off, the captured mouse no longer turns the ship and is left to the game, an aim; an `angularResponse` of 0 turns without rotational inertia.
- Lua `scene.get_view_ray` (the camera ray through a viewport pixel) and `ui.set_offset` (move a widget), for a sight following the mouse.
- Asteroid Field: the keys and sticks turn the fighter at once, the mouse moves an aim circle the gimballed lasers fire toward, the middle button and the wheel lock and cycle the enemies, and an X leads the locked one.
- Lua `entity.set_ship_velocity`: set the velocity of a `ShipController`, for a rebound or a knock.
- Asteroid Field: the fighter bounces off the rocks and the other ships, hits flash the ship hit and throw sparks, the camera shakes when the fighter is hit (not with the reduced motion), and the aim circle replaces the system cursor in flight.
- `ShipController::throttleRate` and `minThrottle` (*Throttle Rate*, *Min Throttle*), Lua `entity.set_ship_throttle`: a persistent throttle the ship holds as a speed once the keys are released.
- Lua `entity.set_ship_turn`: a script turns a `ShipController` in screen directions on top of the `look` action, to steer toward a cursor.
- Asteroid Field: the right button turns the fighter toward the aim circle, W / S set a persistent throttle shown on the HUD (Backspace cuts it), and kills, hits and damage show richer effects (shockwave flash, debris, smoke, red screen edges).
- A prefab spawned in Play starts its `playOnStart` sounds, so a spawned ship or shot carries its spatial, Doppler-shifted sound.
- Physics assemblies: a `PhysicBody` marked `part` merges into its ancestor's body, mass and centre of mass recomputed; Lua `physics.attach`, `detach`, `get_assembly`, `get_mass`, `get_center_of_mass`.
- Forces and torques at a point: `PhysicCommand::addForce`, `addForceAtPoint`, `addTorque`; Lua `physics.add_force`, `add_force_at`, `add_force_at_3d`, `add_torque`, `add_torque_3d`.
- Solver iterations per scene (`velocitySteps`, `positionSteps`) in *Scene Settings* and `scene.set_physics_settings`, for long chains of joints.
- Engine Demo: a salvage tug in the far orbit, an assembly whose booster snaps its mooring then breaks off, checked by `far_orbit_tug.owltest`.
- `math::RandomStream` and `Scene::getRandomStream`: seeded random streams per system, the same values on every target.
- Scene random seed (`Simulation: seed:`), edited in Owl Nest's *Scene Settings* and by the `scene.set_random_seed` command.
- `scene::computeWorldHash`: a hash of the simulated state of a scene, to compare two runs of the same inputs.
- `math/elementaryFunctions.h`: `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `exp`, `log` and `pow` giving the same bits on every target.
- Lua `table.sorted_keys(t)`: the keys of a table in a fixed order, whatever the order they were added in.
- Engine Demo: dice crates at the start of the platformer, thrown on the fixed tick from the scene seed, the same throws and total on every Play.
- Lua `math.pow`, and `math.sin` to `math.log` bound to the engine maths, so a script computes the same values on every target.
- `scene::Replay` and the `.owlreplay` file: a Play session recorded and replayed frame-exact, with world hash checkpoints reporting where a run diverges.
- `OwlRunner --record <file>` and `--replay <file>`, and the scenario key `replay:` with the expectations `replay: synced` / `finished` and `world_hash:`.
- Owl Nest: a Record button and `scene.record` (`Shift+F5`) write a `.owlreplay`, and a double-click in the Content Browser plays it.
- Engine Demo: a recorded tour of the platformer house, checked by `replay_platformer_house.owltest`.
- Engine Demo: 15 short gameplay scripts are visual scripts, and a test compiles every demo graph.
- Engine Demo: 21 more scripts are visual scripts (hub, platformer, raycast, tavern, plaza walkers, main menu), and every demo graph must load.
- Visual script loop nodes `While Loop`, `For Each Pair`, `Break` and `Continue`, and a `Step` on `For Loop`.
- Visual script `Widget Values` node: the slider value, list row, selection and button a widget handler receives.
- Visual script debug build (Play in Owl Nest): the right side of `And`, `Or`, `Or Default` and the branches of `Select` are evaluated only when Lua needs them, as in the game build.
- Scenario key `debug_scripts`: the visual scripts built with probes, as Play in Owl Nest builds them; every sample game has such a scenario.
- Wolfenstein mini: food heals (+10 %, dog food +4 %), left on the floor at full health.
- Rail shooter: the wingmen fire at the nearest fighter ahead.
- `NavMeshVolume` sources `WalkAreas`: a navigation mesh baked from the walk areas of a 2D room, searched and drawn in their plane.
- Point-and-click: the hero walks the corners of paths on a navigation mesh of each room, baked from its walk area.
- Tower defence: water, ground and snow tiles on material graphs (flowing ripples, shade changes, glints).
- Tests compile every material graph of the sample games.
- Tower defence: the enemies walk their lanes on steering agents, apart from each other and around each other.
- Rail shooter: two wingmen in steering formation beside the ship, and fighter squadrons in the formation of their leader, scattering when it falls.
- Wolfenstein mini: guards on behaviour trees who patrol, hear the shots, see the player, chase and fire, with CC0 art of OpenGameArt (`guard.owlbt`, `guard.owlvs`).
- Wolfenstein mini: knife, pistol, machine gun and chain gun, ammo, first aid kits and dropped clips, the weapon in hand, health and ammo on the HUD (`arsenal.owlvs`).
- Wolfenstein mini: at zero health the floor starts again from its autosave, and the tally gives the kills in percent.
- Wolfenstein mini: the status bar of Wolfenstein 3D along the bottom (floor, score, face, health, ammo, keys, weapon), its boxes filling the screen width at any aspect ratio, the face bloodier as the health drops.
- Wolfenstein mini: a hit flashes the view red, lights the edge on the side of the shot, makes the face wince and shakes the view (not with reduced motion).
- Wolfenstein mini: below 25 % health the edges of the view turn red and pulse; scenarios `wolf_hit_feedback`, `wolf_debug_hit`, `wolf_low_health`.
- Every script of the six earlier sample games is a visual script, the closures, the undo stack and the fog of war left in Custom Lua nodes, the rule modules called as Lua Function nodes.
- Visual script compiler: a branch side linked to nothing ends its path, so the other side no longer runs the code after the branch.
- Tests compile, load and type-check every visual script of the sample games.
- Visual script internal variables (`exposed: false`): state of the script kept out of the inspector, a list holding any table.
- Visual script variable bounds `min`, `max` and `step`, written to the script property and edited in Owl Nest.
- Visual script exported functions: a global function the engine calls and reads the results of, such as a dialogue condition.
- Visual script math nodes `Square`, `Exponential`, `Logarithm` (natural, base 10, any base), `Tangent`, the inverse trigonometry, `Sign`, `Fraction`, `Distance` and the degree conversions.
- Visual script `Transform` and `Matrix` pin types: get, set, make and break a transform, build, multiply, invert and apply 4×4 matrices as the engine composes them.
- Visual script `Make List` and `Break List` nodes with 1 to 16 items, lists edited item by item in Owl Nest, and table wire values shown as a grid while debugging.
- Visual script groups: titled frames gathering nodes, moved and resized with them in Owl Nest (**Ctrl+G**).
- Visual script **Set as Function**: the selected nodes become a function, their outside values its parameters and results.
- Visual script pure functions, called where their results are read, and function categories shown as folders.
- Visual script **Move to Library**: a function and its body move to a library graph every graph can call.
- Visual script vector nodes: add, subtract, scale, dot, length and normalize of 2D and 3D vectors, and the cross product.
- Visual script `Reroute` node: one value in, any number of wires out, inserted from the menu of a value link.
- Owl Nest visual script **Straighten Links** (**Q**): the selected nodes move so that their wires run straight.
- Owl Nest visual script **Check**: the generated Lua type-checked against the engine API, each problem on its node, and a test checks every demo graph.
- Owl Nest visual script **Group by Events**: each event and function framed with the nodes it runs, used on 33 Engine Demo graphs.
- Owl Nest visual script events stand out with a red halo, and variable reads are compact named pills.
- Owl Nest visual script nodes and palette categories have an icon of their own (operators, comparisons, text, tables, matrices, events, every binding table), and a palette search keeps its results under their categories.
- Visual script `Nil` constant: clears a variable or a field.
- Visual script maths nodes: `Square Root`, `Ceil`, `Round`, `Power`, `Clamp`, `Lerp`, `Sine`, `Cosine`, `Atan2`, `Pi`, `Random` and `Random Integer`.
- Visual script text nodes: `Join Text`, `Format` (`string.format`, up to four values), `Text Length`, `Split`, `To Number`, `To Text`, `Contains Text`, `Substring`, `Upper Case` and `Lower Case`.
- Visual script table nodes: a `Table` constant typed as `a, b, key = c`, `Get Field` (written `t.key`), `Has Key`, `Get Item`, `List Length`, `Contains`, `Make List`, `Set Field`, `Add Item`, `Remove Item`, and the `For Each` loop over a list.
- Visual script logic nodes `Select` (a Luau `if` expression), `Or Default` and `Is Set`.
- Visual script variables of type `numbers` and `strings`, their default typed as a list, and every unlinked table input typed on its node.
- Engine Demo: `teleporter`, `barrel_kick`, `pickup`, `voxel_explorer`, `dice_cup`, `heart`, `hub_wanderer` and `iso_camera` are visual scripts.
- Jolt Physics 5.6.0 as a dependency, built cross-platform deterministic with SSE4.2 on x86_64, and a frozen world-hash test of a Jolt scene.
- 3D bodies on the same `PhysicBody`: dimension `Space`, box, sphere, capsule and cylinder shapes for 2D and 3D, colliding with 2D bodies, with a Z component in the Lua `physics` functions and stacked barrels to shove in the tavern of the Engine Demo.
- `PhysicCommand::saveState` and `restoreState`: the whole simulation of a scene in bytes, replayed bit for bit with the same collision events, for rewind and rollback.
- `PhysicBody` `sensor`, `layer` and `mask`: sensors call `on_trigger_enter` / `on_trigger_exit`, two bodies collide when each one's mask holds the other's layer.
- `ConvexHull` and `Mesh` shapes built from the `MeshRenderer` mesh.
- `on_collision_exit(other)` and the `ended` and `sensor` flags of `PhysicCommand::CollisionEvent`.
- Physics queries `PhysicCommand::raycast`, `shapeCast` and `overlap`, and Lua `physics.raycast`, `raycast_3d`, `circle_cast`, `box_cast`, `sphere_cast`, `overlap_circle`, `overlap_box`, `overlap_sphere`.
- `PhysicJoint` component (fixed, distance, hinge, slider, limits, motors), Lua `physics.set_joint_motor` and `physics.get_joint_position`, drawn in the Owl Nest viewport.
- Engine Demo: in the tavern, a `BarrelLine` sensor counting barrels, a hanging bucket on a distance joint, a mesh collider on the table and a line-of-sight raycast for the kick.
- Owl Nest rewind in Play: a timeline slider and `scene.rewind` (`F9`) seek any frame of the session, simulated again bit for bit from the recorded inputs, and Play goes on from there.
- `Scene::takeOverReplay` and `getRecordedReplay`: a replay stopped at the frame it reached goes on as a live recording.
- `GravitySource` component (uniform, point or spherical field) pulling the dynamic bodies, summed with the world gravity.
- `PhysicBody` `gravityScale` and `gravityFields`: the share of the gravity a body feels and its opt-out of the fields.
- Scene world gravity (`Physics: gravity:`) and `railsTimeScale`, edited in Owl Nest's *Scene Settings*.
- `PhysicCommand::getGravityAt` and `predictTrajectory`, Lua `physics.get_gravity` and `physics.predict_trajectory`, and the predicted path of a selected body in the Owl Nest viewport.
- Time warp: above `railsTimeScale` the awake bodies follow their conic arcs (`math::propagateKepler`, `propagateUniform`) instead of the solver, read by `PhysicCommand::isOnRails` and Lua `physics.is_on_rails`.
- `SimulationLod` component: far entities are demoted to a coarse tick (`on_demoted`, `on_promoted`, `on_coarse_tick(dt)`) with their body held or on rails, and promoted back near the focus.
- Lua `entity.set_gravity_source_enabled`, `is_gravity_source_enabled`, `set_simulation_lod_enabled`, `is_simulation_lod_enabled` and `is_demoted`.
- Owl Nest inspectors for `GravitySource` and `SimulationLod`, a viewport overlay of their radii and ranges, and the `scene.set_physics_settings` command.
- Engine Demo: in the far orbit the moon pulls three moonlets, `.` and `,` warp the time up to 1000 and the relay demotes them, checked by `far_orbit_warp.owltest`.
- `NavMeshVolume`: a 3D box whose static colliders and meshes are baked into a navigation mesh (voxels, erosion by the agent radius, triangles) saved in the scene, with a `nav.bake` command and a Bake button.
- `NavAgent`: walks the navigation mesh on the fixed tick along an A* and funnel path, avoiding the other agents with ORCA, turning and feeding its `Animator`.
- `NavObstacle`: a cylinder the agents steer around without cutting the mesh.
- `NavLink`: a jump or a ladder between two floors, attached to the meshes without a new bake.
- Lua `nav`: `go_to`, `stop`, `is_moving`, `get_target`, `set_speed`, `find_path`, `get_closest_point` and `bake`.
- Owl Nest navigation support: inspectors of the four components, pickable viewport markers and the mesh drawn by Show > Navigation graph and routes.
- Engine Demo: two regulars stroll on the baked navigation mesh of the tavern, round the server, the barrels and the player, and hop onto the second table (`tavern_regular.lua`).
- Custom nodes in visual scripts (`CustomNode`, nodes `custom.call` / `custom.pure`): a title, typed pins and a Lua body, edited in the **Custom** tab of Owl Nest.
- Annotated functions of a Lua module (`---@param`, `---@return`, `---@pure`, `visual::parseLuaFunctions`) show in the visual script palette as `lua.call` / `lua.pure` nodes.
- Owl Nest material graphs: **Convert to Graph** and **New Material Graph**, a node canvas with a searchable palette, links coloured by pin type, multi-select, copy / paste and a node inspector, all undoable.
- Owl Nest material graph tabs: Parameters (texture defaults dropped from the Content Browser), Custom (typed pins and a Slang body) and Functions (a body edited on the canvas).
- Owl Nest material graph previews: the lit preview draws the compiled graph, each node shows its output unlit on a small sphere, and the compiler diagnostics frame their node in red and fill a list.
- Owl Nest material instances of a graph override its parameters (`graphValues`) under **Graph Parameters**.
- `material.*` editor commands for every graph edit (nodes, links, values, parameters, custom nodes, functions, instance values, parent and values), and `material.create graph=true`.
- `NodeCanvas` nodes take a red error frame (`faulty`), a `tooltip` and a footer drawn by `setNodeFooterRenderer`.

- Material graphs: a `graph` section in a `.owlmat` (`MaterialGraph`) compiled to Slang by `compileMaterialGraph`, drawn by a variant of `mesh3d` / `skinned3d` built on first use.
- Material graph nodes: inputs, maths, vectors and uv, texture sample, triplanar and parallax, value, gradient, fractal and Voronoi noise, fresnel, height and detail blends, normal blending, the parameter surface and the surface output with its clearcoat, sheen, anisotropy and world position offset.
- Material graph parameters (8 numbers, 6 textures) a child `.owlmat` overrides in `graphValues` without a recompile, custom Slang nodes and material functions.
- The export bakes the `mesh3d` / `skinned3d` variants of every material graph of the pack and packs the textures of its parameters, so the game compiles none.
- `Renderer3D::setTime`, the seconds the material graphs read, from the scene clock in Play and the real time in the editor.
- Engine Demo: the embers of the tavern fire pulse with a fractal noise and its flame flickers with a vertex offset, both material graphs.

- `script::ScriptTypeChecker` and `getScriptDefinitions`: Luau type checking of a script against declarations generated from the binding registry, with the engine globals, the script properties and the required modules.
- Owl Nest code editor: Lua scripts are type-checked as you type, errors and lint warnings marked on their line and listed under the editor.

- Lua `physics.get_angular_velocity` and `physics.set_angular_velocity`: the turn rate of a body around the world axes (`PhysicCommand::getAngularVelocity3D`, `setAngularVelocity3D`).
- Lua `physics.add_joint` joins two bodies in Play and `physics.get_joint_load` reads the force and torque a joint holds (`PhysicCommand::getJointLoad`).
- Lunar Lander sample game (`samples/lunar_lander/`): five landings on a moon with a gravity field, from a hover to a descent from orbit, the predicted path drawn, legs on breakable joints, touchdown on the foot pads, a camera the player turns and zooms, its rules and menus in visual scripts.
- A test compiles and loads every visual script of the sample games, with the Lua modules of each project.
- The Sunken Shrine sample game (`samples/sunken_shrine/`), a Zelda-like of six tilemap rooms: a key, a sword, a dark crypt lit brazier by brazier, a block puzzle, a guardian in three phases, creatures on behaviour trees, an old man's dialogue, saves with Continue, a sword swing, its rules in visual scripts.
- Asteroid Field sample game (`samples/asteroid_field/`): a convoy escorted through an asteroid field in a 6DoF fighter with two wingmen in formation, enemy waves on 3D steering and behaviour trees, Doppler engines and lasers, a briefing and an objective line, its rules in visual scripts.
- Bridge Builder sample game (`samples/bridge_builder/`): six gaps spanned within a budget in a side view of 2D bodies, parts hinged in Play by breakable joints, loads drawn on the parts, stars and saved designs, a replay of the run, a view that zooms and pans a little, a grid shown on demand, icons on the tools, its rules in visual scripts.
- Rail shooter: the wingmen fire green bolts of their own at any enemy ahead and trail their engines, and every enemy burns engine flames.
- Rail shooter: 22 denser waves with timid scouts and reckless raiders; `accuracy` and `pursuit` columns of the enemy table set each kind's temper, shown by its tint, flames and marker.
- The Sunken Shrine: the hero shows its back, front or side the way it faces in sharp pixel art, and a hit pushes it back, flashes it, shakes the room and leaves it blinking through its grace.
- The Sunken Shrine: larger hearts with a light rim on a dark plate.

### Changed

- Physics: the automatic solver thread count goes multi-threaded from 250 dynamic bodies instead of 2 000, which halves the step of 500 to 1 000 2D bodies on 4 workers; the 2D step is profiled and its targets revised ([Physics](physics.md#multi-threaded-solver)).
- CI: the ccache of each runner grows to 20 GiB, so the presets it serves no longer evict each other and rebuild from scratch.
- CI: on-demand jobs (▶, never blocking) for the presets no job builds: MinGW GCC Release and Debug, `linux-gcc-release`, `linux-clang-minimal`.
- CI: a draft marked ready gets its full pipeline from the `ready-watch` schedule, every job reuses an earlier success on the same tree, and clang-tidy and the benchmarks skip merge requests that change no C++.
- Export tests: one CTest entry per shipped project, which CTest balances over its jobs instead of fixed pairs of projects.
- Caches go to `platform::getCacheDirectory()`, which `OWL_CACHE_DIR` moves out of the user directory; the scenario tests share their font atlases, written atomically.
- Scenes share their environment: a level change takes the sky another scene built or is building, a build nobody waits for stops, and the Null backend skips the GGX prefiltering (scenario and export tests several times faster).
- Asteroid Field: the fighter has far less translation inertia (stronger flight assist dampers and thrust), it stops and reaches its top speed in about a second.
- Fair play: the `Player` impulses run on the fixed tick, and the first person, voxel and ship controllers move by the mean speed of each frame, so jumps and burns no longer depend on the frame rate.
- The visual script compiler joins the two paths of a branch where they meet, so the Lua of a graph follows the shape of hand-written Lua.
- The mesh shaders read the surface from the material block of `common/mesh_surface.slangh` (`evaluateSurface`, `evaluateVertexOffset`), the parameter materials drawing exactly as before.
- Every Play in Owl Nest records its inputs in memory for the rewind; the Record button decides whether Stop writes them to a `.owlreplay`.
- Entities created in Play take their UUIDs from the scene seed, so a replay creates the same entities under the same ids.
- Every Owl target builds with `-ffp-contract=off -fno-fast-math`, and the scene systems use the engine maths instead of the libm: the simulation gives the same bits on every target.
- Lua `math.random` and `math.randomseed` draw from the `lua` stream of the scene, and Lua tables iterate in the same order on every run.
- `scene::PhysicsSnapshot` keeps the 3D velocity and angular velocity of a body.
- 2D physics runs on Jolt instead of Box2D: bit-exact on every target and for every worker count, same `PhysicCommand` and Lua API.
- CI moved from TeamCity to GitLab CI (`.gitlab-ci.yml`, `ci/gitlab/`), with the new `BuildAndTest` and `NightlyGate` actions.
- Findings of Code Style, clang-tidy and the static analyzer show on the merge request as Code Quality reports.
- Test results and line coverage show on the merge request; the coverage gate compares with the last successful job on `main`.
- The nightly pipeline is skipped when `main` did not move since the last successful one.
- A pipeline run by hand with `NIGHTLY=true` runs the nightly jobs on any branch, publishing only from `main`.
- The benchmark baseline (`test/bench/baseline/linux-bench.json`) is measured on the GitLab bench runner.
- Every job a pipeline leaves out shows with a ▶ to run it by hand, and `nightly-jobs` offers each nightly job alone.
- A build job of a push pipeline reuses an earlier success on the same tree instead of building again.
- Scene time scale goes up to 100000 (`Scene::setTimeScale`, Lua `time.set_scale`).
- Visual scripts compile to readable Lua: names from the pins, single-use values inlined, locals instead of the shared slot table, no `do` block per node.
- Execution paths that merge in a visual script run their common nodes from one Lua function instead of a copy per path.
- Scripts hold entity handles (registry id + 1, exact in a Lua number) instead of UUIDs; `scene.find_by_uuid` converts a UUID written as text.
- Luau 0.746 replaces Lua 5.5: one VM with an interrupt-based time quota, `lua_breakpoint` breakpoints and the `bit32` and `buffer` libraries.
- A whole number a script stores in the game state is an integer: Luau numbers are doubles.
- Sample games: each game's menus have a look of their own: Breakout an arcade cabinet, Sokoban crates and a clipboard, Wolfenstein DOS menus with a skull cursor, Ring Runner cockpit displays, The Moon Lantern a storybook, the tower defence raised planks.
- The repository audit (`doc/audit/`) and the documentation describe the GitLab CI, Luau and Jolt as they are, without TeamCity leftovers or history wording.

### Removed

- Box2D and the `OWL_PHYSICS_AVX2` option.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- The game export packs what the prefabs named in a data table use (the meshes and textures of the Ring Runner enemies), not only the prefab files.
- A shift of the floating origin moves the 3D physics bodies in z and the points the AI keeps (navigation meshes, agent goals and paths, steering targets, behaviour tree points).
- Luau raises its errors as C++ exceptions instead of `longjmp`: a Lua error inside an engine binding runs the destructors of its objects.
- Asteroid Field: the enemies no longer fly into a freighter and shoot it from inside; they break off at close range and their shots must cross the gap.
- The export packs the prefabs a script spawns (a `.owlprefab` path quoted in a script or a script property) with what their entities use.
- The visual script compiler hung on a function with two unread results, and could start a statement with a parenthesis Luau read as a call.
- `path.find` and `path.find_now` declare their `mode` as any value: it takes the options table too.
- Demo and sample scripts no longer pass a nil `tonumber` result to `math.floor` or a numeric `for`.
- `Scene::copy` reversed the entity and component order, so the editor's Play could simulate differently from the runner.
- Lua raw input and the mouse-look of the controllers read the devices directly and escaped the fixed input frame.
- Owl Nest: stopping a Play that had moved to another level kept that level's renderers, so the edited scene and the next Play drew no meshes.
- Published Doxygen documentation: the screenshots of the pages show again, the `fix_md_links.py` filter naming the `doc/images` files Doxygen copies into `html/`.
- `EngineSystems.h` includes the EnTT header it uses, which the nightly include check reported.
- A vector or colour variable of a visual script that is not a property starts keyed by component (`{ x = 0, y = -1 }`), not as a list its graph read as nil.
- A visual script link ending on a pin its node does not have is a compile error instead of being dropped, the input silently taking its default.
- A `ShipController` ignores a jump of the captured cursor (a capture, a warp) instead of turning the ship by it.
- A visual script is compiled once per text instead of once per entity running it, so a Play of the platformer house starts about four times faster.
- Nightly: the editor tests no longer time out under ThreadSanitizer, and the export tests get twice their timeout under arm64 emulation.
- The end-to-end export tests keep their cooked assets in `OWL_TEST_COOK_CACHE` across runs, and every CI build job keeps it as a cache: an export cooks only what changed.
- Rail shooter: the fighters of a squadron hold the formation of their leader again, their steering agent back on the ship instead of a trail.

## [0.6.0] - 2026-11-03

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Owl Nest and engine documentation: screenshots of the localisation, visual script, dialogue, material, sequence, data table and sound cue editors in the pages of their editors.
- Owl Nest Localisation document: a **Languages** panel (an eye per language to show or hide its column, a context menu, a new-language field) and a **Language & Tables** panel (language properties, table filter, rename, create and remove, **Move Selection**).
- Owl Nest Localisation toolbar: a **Missing only** chip, and a string table that scrolls sideways beyond 3 shown languages.
- Owl Nest image viewer opens `.hdr` images tone-mapped (Reinhard and sRGB), the info reading "HDR, shown tone-mapped".
- Documentation: a *Sample Games* overview and one page per sample game (features shown, files, screenshots), in the Doxygen tree and in the Owl Nest help.
- Owl Nest viewport: **Standard**, **Orbit**, **Fly** and **Pan** navigation modes in the view overlay choose what the left drag does, kept in the editor settings, with a click still selecting.
- Owl Nest viewport: a fly speed button and a **Fly Speed** camera setting, kept across sessions and followed by the wheel during a flight.
- `CameraEditor::Navigation::leftDrag`: orbit, look around (flying with the keys) or pan on a left drag without modifier.
- Editor manual: a *Navigating the scene* section with every mouse and key gesture, per mode and per rendering style.
- Project templates **2D platformer** (Box2D platforms, run and jump), **3D** (meshes, sun, procedural sky, first-person player) and **Isometric** (tilemap island and sprites), each with a scenario and a preview image.
- Owl Nest **New Project** dialog: a grid of template cards (preview, name, description, style tags) filtered by tag and walked with the arrow keys, the details of the selected template, and a checked name and location (`panel::validateNewProject`).
- `tools/demo/generate_templates.py` writes the meshes, the isometric atlas, tileset and map of the templates.
- `OWL_CORE_DEBUG` / `OWL_DEBUG` and Lua `log.debug`: the Debug level the Log panel filters on has its messages.
- Owl Nest log level: a list in the Log panel toolbar and **Settings > Log** set the lowest level recorded, kept in the editor settings; the tab also sets the period of the per-frame traces.
- `OWL_CORE_WARN_ONCE`, `OWL_CORE_ERROR_ONCE` and `OWL_WARN_ONCE`: a fault a frame loop repeats is logged the first time only.
- `OWL_LOG_VERBOSITY` environment variable: the log level a program starts at (`trace` to `off`).
- Owl Nest Content Browser **Packaged files**: only the files a game export packs, and the folders holding them.
- Owl Nest **Settings > General > Show All Files**: the Content Browser hides the compiled shaders, the engine logos and the assets of Owl Nest unless it is on.
- `Application::getAssetOrigin`: whether an asset directory is a project, the application's, the working directory's or the engine's.
- Owl Nest code editor: a double click on a `gid:` reference or a bare GUID opens the asset it names.
- Owl Nest Content Browser **New Lua Script**: a starter script with one property and the lifecycle hooks, opened in the code editor.
- Tutorial "Create a new game" (`tutorial-first-game.md`): a first game in Owl Nest from the Empty 2D template, from the project to the export.
- Documentation reading levels: a `Level:` line under each page title (beginner, confirmed, expert) and three entry paths in the README.
- Engine Demo: the world map is the only way into the scenes, the main menu shortcuts are gone and one door script (`place_door.lua`) opens every place.
- Engine Demo: six places (platformer, raycast, iso town, voxel, tavern with its cellar, observatory), the portal wakes at six of six; the far orbit asks to dock with a debris, then returns to the hub.
- Engine Demo hub: a `HudMarker` on each place left and a minimap with the hero and one dot per place left.
- Engine Demo hub: day and night with an ambient tint and 2D lamp and window lights, and Kenney Tiny Farm and Tiny Dungeon art.
- Engine Demo hub: the sound yard folded into a north-west cave with a reverb zone, torch, drips and the adaptive hub music; its scene is gone.
- Engine Demo tavern: the character yard folded in, with a barkeeper holding a tankard on a socket, a server walking a spline, two seated patrons and four dialogues; its scene is gone.
- `SplineFollower` stops: the entity waits some seconds on chosen control points of its spline, edited in the inspector, read by Lua `spline.is_waiting`.
- Engine Demo tavern: the server pauses at the patrons' table and by the bar, idle while she waits (`tavern_server.lua`).
- Engine Demo main menu: a live diorama of a 3D tavern under a day and night sky with the 2D village in front.
- Engine Demo: a scenario for every scene, checked by `GameExportCoverage.EveryDemoSceneHasAScenario`.
- `ShipController` component (`owl.ships`): assisted inertial spaceflight, mouse pitch and yaw, roll, thrust, strafe and a flight assist toggle, moving a `WorldPosition` in double, with its Owl Nest inspector and `entity.*_ship_*` Lua bindings.
- Built-in actions `ship_thrust`, `ship_roll`, `ship_strafe` and `ship_assist`, with keyboard and gamepad bindings, in the action map and the project templates.
- Engine Demo far orbit: flown from a cockpit HUD (canopy frame, reticle, speed, throttle, flight assist, dock distance) with a `ShipController`.
- Engine Demo far orbit: a star field sky, a sun with a lens flare, a closer planet, a lit station with solar wings and beacons, faceted debris rocks and space dust.
- Engine Demo far orbit: the precision gauge is a ruler of glowing beads 20 cm apart by the debris, labelled by a `HudMarker`.

- Skeletal animation: `MeshLoader` reads the first glTF skin, its clips and its `socket_*` nodes, drawn skinned on the GPU (`skinned3d.slang`).
- `Animator` component: a state machine of clips with parameters, conditions, exit times and cross-fades, driven from Lua (`animator.*`).
- Mesh levels of detail: built by the cook (`OWLM` container) from the `.owlmeta` settings and picked at runtime by screen size.
- Mesh sockets: `MeshSockets` and `SocketAttachment` snap entities on a socket or a bone (`Scene::attachToSocket`, `socket.*`).
- Owl Nest: skeleton, clip timeline and LOD views in the mesh document, Animator and socket inspectors, `entity.attach_socket` / `entity.detach_socket`.
- `asset.set_import` and the Import panel set the levels of detail of a mesh.
- Owl Nest socket gizmo: click a socket marker (or select it in the inspector) and move it with the transform gizmo, one `entity.set_socket` per drag.
- Cutscene sequences: `.owlseq` assets with camera tracks (shots, Smooth, Linear or Step keys) and event tracks, played by the `SequencePlayer` component (`owl.sequences`) and the Lua `sequence` table.
- Owl Nest Sequencer, docked under the scene it previews on: timeline, sequence, track and key settings in Properties, `sequence.*` commands and a **New Sequence** entry in the Content Browser.
- Owl Nest viewport draws the camera paths, key frustums and playhead camera of the previewed sequence, **Look through** shows its camera and **Key from view** keys the view at the playhead.
- Engine Demo tavern opens on an intro cutscene (`sequences/tavern_intro.owlseq`) that Space skips.
- Colour-blind modes: the `color_blind_mode` and `color_blind_strength` settings correct the whole frame, HUD included, in a last `colour vision` pass (`renderer::ColorVision`).
- Owl Nest viewport **Show > Colour vision preview** simulates protanopia, deuteranopia or tritanopia in Edit and in Play.
- The `reduced_motion` setting turns the camera motion blur off, stills the film grain and draws the transition wipes as fades.
- Subtitles: a **Subtitle** on a Sound Source is shown while the sound plays within hearing, `ui.show_subtitle` / `ui.clear_subtitles` show others, sized by `subtitle_scale` and turned off by `subtitles`.
- `scene::Accessibility` reads the accessibility settings and registers their defaults.
- Scenarios check a game setting with `expect: {setting: <key>, ...}`.
- Engine Demo settings menu: colours, reduced motion and subtitles buttons; the platformer camera stops shaking with reduced motion.
- Ring Runner, the rail shooter sample game (`samples/rail_shooter/`): one lane on a spline through the asteroid ring of a planet, squadrons from a wave table, a boss, sequences, medals and the best score kept; hits flash and knock their target, explosions throw fire, smoke, embers, shards and a shock wave (chained pops on the big ones), rocks break into tumbling chunks.
- Ring Runner menus: live 3D backdrops flying through the ring, the cockpit look of the game, music and effects volumes on the mixer buses.
- Scenarios `rail_title`, `rail_fly`, `rail_shoot`, `rail_settings`, `rail_game_over` and `rail_win` play Ring Runner with the keyboard, the mouse and the gamepad.
- Breakout and Sokoban settings: music and effects volume sliders on the mixer buses (`volume_music`, `volume_sfx`).
- Breakout: broken bricks burst into sparks of their colour with a flash of light, the ball leaves a neon trail and lights the field, bloom on the levels.
- Sokoban: a push raises dust behind the crate and a crate set on a goal sparkles.
- Scenarios `breakout_settings`, `sokoban_settings` and `sokoban_pause`; `breakout_serve` and `sokoban_push` check the bursts and the sparkles.
- `RendererParticles` layer `Projection: Raycast` (with its `Fov`): particles drawn in the first-person view of a raycast layer, edited in the Scene Settings overrides of Owl Nest.
- Wolfenstein mini: home-made music in the menus and on the floors, with music and effects volume sliders on the mixer buses beside the master volume.
- Wolfenstein mini: the pause stops the scene clock (`time.set_paused`).
- Wolfenstein mini: HUD markers on the keys and the elevator switch once they were seen, hidden for the ride.
- Wolfenstein mini: an elevator ride cutscene (`sequences/elevator.owlseq`) between the switch and the tally, skipped with use, accept or pause.
- Wolfenstein mini: gold and blue sparks burst ahead of the view on every pick-up.
- Wolfenstein mini settings: colour vision correction, reduced motion (still title view, no turn in the ride) and subtitles (the secret walls and the ride).
- Scenarios `wolf_markers` and `wolf_settings`; `wolf_exit`, `wolf_tally` and `wolf_pickup` follow the ride and the sparks.
- Tower defence: home-made music for the menus and the levels on the Music bus, and the master, music and effects volumes in its settings.
- Tower defence: the accessibility settings (colour vision correction, reduced motion, subtitles of the horn, the blows at the keep, the coins and the defeat bells).
- Tower defence: particles for blood, blasts, dust, embers, splinters, frost, the shield wall and the rain of arrows from pooled emitters, trails behind the projectiles, embers on the burning ground and the torches at night.
- Tower defence: the briefing of each level is a dialogue (`dialogues/briefing_NN.owldlg`): the captain of the keep speaks, its answers are the To arms! and Skip tutorial buttons.
- Scenario `tower_settings` (music volume and accessibility); `tower_defend` and `tower_tutorial_skip` also check the particles, the subtitles and the briefing answers.

- Asset GUIDs: every asset of a project opened in Owl Nest gets a `.owlmeta` sidecar, and `AssetRegistry` maps GUID and path.
- Asset references written by GUID (`gid:<guid>:<path hint>`): renaming or moving a file keeps every reference valid.
- Asset cook: the export cooks every packed asset through a content-addressed cache in `<project>/.owl/cache/cooked/`.
- Texture compression: KTX2 Basis Universal (UASTC, ETC1S) with mips, transcoded at load to BC7, ASTC 4x4 or RGBA8.
- Binary scenes: scenes, prefabs and HUDs are cooked to a binary tree loaded without parsing, 1.7x to 2.2x faster.
- Owl Nest Import panel and `asset.*` commands (import settings, rename, move, delete, cook, clear cache).
- `OwlNest --upgrade-assets` creates sidecars and rewrites references by GUID; `--export` takes `--cook-cache`.
- Project setting **ImGui overlay** (`imGui`): an exported game creates its ImGui layer and packs its fonts only when it is on.
- `readAssetBytes`, `findPackedAsset` and `isPackedAsset`: one lookup, the open pack first, for every loader.
- The export compiles the project shaders and bakes the font atlases into the pack (`ExportReport::shadersBaked`).
- `WorldPosition` component in double and a scene floating origin (`FloatingOrigin:`, `scene.set_floating_origin`) for worlds far from zero.
- A shift of the world origin carries the physics bodies, their interpolation and the behaviour rest positions along: a running scene goes on unbroken.
- Owl Nest moves the world origin with an undoable `scene.set_world_origin` (viewport Camera menu, Scene Settings field), the view following it.
- Lua `transform.get_world_position` / `set_world_position` in double and `scene.get_world_origin`.
- Engine Demo far orbit (`far_orbit.owl`, reached from the hub observatory): a station one astronomical unit away, sharp to the centimetre.
- Visual scripts (`.owlvs`): event graphs compiled to Lua at load, usable wherever a `.lua` script is, their variables as script properties.
- Owl Nest visual script editor: Blueprint-style canvas with inline values, node library to drag from, variables and node details in the Graph panel, graph / split / coloured Lua views, two-tone icons of the value types and node families, copy / paste, undo.
- Visual scripts: colour and vector values (`Color`, `Vector 2`, `Vector 3`), as variables, make / break nodes, and the `r g b a` / `x y z` parameters of a binding (also prefixed, `vx vy`, `cell_x cell_y`) as one pin that splits into its components; constants have only an output.
- Content Browser: visual scripts have an icon and a colour of their own.
- Engine Demo: the tavern cellar ladder is a visual script.
- Engine Demo: a tavern window glows with a rectangle area light casting soft shadows, and a room reflection probe makes the brass and copper reflect the fire.
- Engine Demo: the tavern is half a stop brighter, with a slight chromatic aberration and film grain.
- Script debugging: breakpoints on Lua lines (gutter, F9) and on visual-script nodes (F9, context menu), the game pausing once the script call ends (`ScriptDebugger`).
- Owl Nest **Script Debug** panel: the hit (script, line, entity, locals) with Continue and Open, and the variables of the scene, HUD and entity scripts (`ScriptInstance::getWatchValues`).
- Visual scripts show the last value of each wire during Play (`CompileMode::Debug`, `compileForDebug`) and outline the node the game stopped on.
- Visual-script functions and macros with typed parameters, results and execution exits (`GraphFunction`, `func.entry`, `func.return`, `func.call`), edited in the Functions tab of the Graph panel.
- Visual-script library graphs: the functions of another `.owlvs` of the project are palette nodes compiled into the caller, and the export packs the library files.
- HUD scripts: a `.owlhud` has a scene script (`SceneScript`, `Scene::getHudScript`) run with every scene that draws it.
- Inspector handler rows have an **Edit in Graph** button that creates the script of the scene or HUD when missing and opens the custom event of the handler.
- Console Lua mode: globals kept between lines, expression values printed, multi-line blocks, `help(editor)`, commands still accepted.
- Lua `editor` module, one function per registry command, errors and Play refusals as Lua errors, journal source `script`.
- Editor scripts: `.lua` files under `editor/` run from the Console menu or the Content Browser as one undo step, and `.owlmacro` files export to Lua.
- `ScriptConsole`: a Lua state for tools with a REPL and host functions, apart from the game sandbox.
- Procedural generation graphs: `.owlpcg` node graphs edited in Owl Nest generate a tilemap region from a seed (`TilemapAsset::generator`).
- Tileset editor: compose the atlas from source images by dropping files or folders, clear, move and grow slots, undoable.
- Tileset opacity map (`opacityTexture`): its red channel multiplies the atlas alpha in the tilemap, isometric, raycast and voxel shaders.
- Mipmapped pixel-art atlases: `FilterMode::PixelArt` builds mipmaps cell by cell, sampled inside the cell by the voxel, raycast and tilemap shaders.
- `gpu::TextureCube` on OpenGL, Vulkan and Null, filled from memory or a render target (`Framebuffer::copyAttachmentToCube`).
- `Light.angularRadius`: a directional light of apparent size casts soft shadows (PCSS), widens its highlight and sizes the sun disc of a `DayNightCycle` sky.
- Point and spot light shadows: a cube per point light, a perspective map per spot light, the nearest to the camera within 4 of each on OpenGL and 16 on Vulkan.
- Area lights: `Light` types `Rectangle` and `Disc` shaded through linearly transformed cosines, `Sphere` through a representative point, with soft cube shadows (PCSS) and their Owl Nest markers.
- Reflection probes: a `ReflectionProbe` component captures the scene into a prefiltered cube that replaces the environment reflections inside its box or sphere, with parallax, blending, realtime updates and its Owl Nest markers, inspector and commands.
- Post-process: chromatic aberration, film grain, depth of field and camera motion blur in `PostProcessSettings`, edited in the camera inspector.
- Node-graph link waypoints: added from the link menu (right-click a link), dragged or deleted, **Alt**+click to cut the link, in visual scripts, PCG graphs and `NodeCanvas` graphs.
- Node editors: a link can be given a colour of a palette (its pins take it), except the typed links of PCG graphs and visual script data, kept with the graph.
- Node editors: **Snap to Grid** (the magnet of the toolbars, **Snap** in the Scene Flow ribbon) lands moved nodes and waypoints on the grid.
- Dialogue editor: chevron pins, and each node kind has the colour of its glyph in the graph and the Nodes panel.
- Sound cues (`.owlsound`, `sound::SoundCue`): random weighted takes of one sound, trimmed and looped, with a volume and pitch varied at each play.
- `sound.*` and `locale.*` editor commands: every edit of a sound cue or of the localisation is journaled and reachable from the Console, macros and MCP.
- Owl Nest sound editor: takes on their waveform with draggable trim and loop markers, cue and take preview, `sound.create`, **New Sound Cue**, a double-click on an audio file.
- `SoundHelper::playAsset` plays an audio file or a cue for the scene sources, `sound.play` and the inspector; `readSoundDuration` gives a file's length.
- Localisation (`localisation.yml`, `data::localisation::Localisation`): languages with a font each, a fallback language and string tables, the export packing the exported languages only.
- Owl Nest localisation editor: languages, and a grid of keys by language with table filter, search, missing texts, bulk duplicate, move and delete.
- `UiText::textKey` shows a translated text in the HUD; Lua `tr` and the `locale` table; the built-in `language` setting.
- Engine Demo settings menu in English and French, with a language button.
- Owl Nest **Import settings...**, offered at the first start: the settings of a previous installation applied at the next start.
- Audio mixer: every sound plays on a bus (Master, Music, SFX, Ambient, Voice) with volume, mute, solo and fades, the scene mix saved as `Mixer:`.
- Music crossfades: `SoundHelper::playMusic` and Lua `sound.play_music` crossfade with equal-power curves, `sound.crossfade` for any two sounds.
- `ReverbZone` component: box or sphere volumes with EFX reverb presets (cave, hall, underwater...) and a filter, blended at the listener.
- Low-pass, high-pass and band-pass filters on sound sources, combined with the filter of the reverb zones.
- Doppler effect on moving spatial sources and the listener, from world positions in double (a floating origin shift is not motion).
- `AdaptiveMusic` component: synced looping layers, states fading them in and out with a stinger, driven by Lua or a game state key; its layers and stingers are referenced by GUID, so moving or renaming a music file keeps them.
- Lua `sound` bus and music bindings: `set_bus_volume`, `set_bus_muted`, `play_music`, `stop_music`, `crossfade`, `set_music_state`.
- Owl Nest Mixer panel (`scene.set_mixer`, `sound.set_live_bus` in Play), reverb zones drawn and sized in the viewport, inspectors for zones, filters and adaptive music; one undo step per bus edited.
- Engine Demo hub cave: a cave reverb, a torch and drips, with an adaptive music turning from calm by day to night and danger in the cave.
- Engine Demo settings menu: a volume slider for each mixer bus (master, music, effects, ambient, voice).

- GPU particles: `ParticleEmitter` simulated by a compute shader on OpenGL and Vulkan (CPU reference on the Null backend), up to 65536 particles per emitter.
- `RendererParticles` render-stack layer drawing particles and trails over the 2D, isometric, voxel and mesh layers, under the HUD.
- Alpha-blended particles sorted far to near on the GPU; additive particles through the new `BlendMode::Additive`.
- Colour over life (gradient) and size over life (curve), shapes, gravity, drag, spin, world or local space, bursts, loops and presets (`ParticlePreset`).
- Ribbon trails behind particles and behind entities (`Trail` component).
- Emissive particles and trails: a luminance in nits, pre-exposed like the lights, glowing through the bloom.
- Lens flares of the sun and the lights with a `flare` strength, occlusion tested on the GPU (camera `lensFlare*` settings).
- Particles and trails follow a shift of the floating origin.
- Owl Nest: particle emitter and trail inspectors, gradient editor, live viewport preview in Edit mode (play, pause, restart, stop, burst).
- Owl Nest **Create > Effects** and the `entity.create_particle_emitter` and `particles.preview` commands.
- Owl Nest appends a `RendererParticles` layer to the project stack for the first emitter, and draws a pickable sparkle at every emitter in the viewport.
- Lua `entity.particles_play` / `pause` / `stop` / `restart` / `emit` / `is_emitting` and `entity.set_trail_enabled`.
- Benchmarks `particles/simulate_cpu/*` and `particles/advance_gpu/256_emitters`; image tests of particles, 2D particles and trails, and lens flares.
- Engine Demo: embers with trails and smoke rise from the tavern hearth, whose fire flares in the lens.
- World partition: the `WorldPartition:` scene key cuts the world into cubic cells on world coordinates, each a scene streamed in and out around the camera by the `owl.world_streaming` system, without a loading screen.
- `StreamingSource` component: the points the cells stream around, with a radius factor; the primary camera when a scene has none.
- `RendererPlanet` layer and `Planet` component: a cube-sphere terrain with quadtree LOD, chunks built in the background, horizon culling and lighting by the scene lights.
- Planet atmosphere (single scattering, Rayleigh and Mie, seen from the ground and from orbit) and scaled space for far planets.
- PCG `output.height` node (**Write Heights**): the height map of a planet from a `.owlpcg` graph.
- Owl Nest planets and streaming: Planet and Streaming Source inspectors, hierarchy Effects > Planet, viewport picking and cell outlines, Scene Settings World Partition section, `entity.create_planet` and `scene.*_world_*` commands.
- Lua `scene.is_world_cell_loaded`, `scene.get_loaded_world_cells`, `scene.set_world_streaming` and `scene.get_planet_altitude`.
- Engine Demo far orbit: planet Cinder with a PCG relief and atmosphere, streamed debris cells, altitude and loaded cells in the HUD.

- `Spline` component: linear, Catmull-Rom or Bezier paths, open or closed, sampled by distance through an arc-length table, with named lanes beside the curve.
- `SplineFollower` component (`owl.spline_followers`): an entity rides a spline or one of its lanes, once, in a loop or back and forth, facing the curve.
- Owl Nest spline editing: curve, lanes and points drawn in the viewport, click / Ctrl+click to select points, group gizmo, Shift+click inserts, Delete removes, Bezier handles dragged, and a Spline inspector.
- `spline.add_point`, `insert_point`, `delete_points`, `move_points` and `set_point` commands, one undo step each.
- Data tables (`.owltable`): typed columns (integer, float, bool, text, enum, asset, reference to a row of a table), read once per engine context (`DataTableLibrary`).
- Owl Nest data table document: a grid to add, move, duplicate and remove rows and columns, typed cells, references picked from a list, through the `table.*` commands.
- Lua `spline.*` (sample by distance, tangent, nearest distance, points, follower speed, lane and distance) and `datatable.*` (cells, rows, keys, columns, references, find).
- Walkable areas: the `WalkArea` component holds 2D floors with holes, cut into triangles, and finds the shortest path across them (A* then funnel).
- `WalkAgent` component (`owl.walk_agents`): an actor walks its path, scaled and sorted by depth, turned the way it walks and driving its `Animator` speed.
- `WalkBehind` component: a sprite of the backdrop hides the actors behind its baseline, 2D sprites and meshes alike.
- Lua `walk.*`: paths, inside test, nearest point, scale at a point, agents sent, stopped and polled.
- The navigation overlay draws the walk areas and the paths of the walking agents.
- Owl Nest walk area editing: vertices selected, Ctrl+click, group gizmo, Shift+click inserts, Alt+click adds a hole or a floor, Delete removes, and a Walk Area inspector.
- `walk.add_polygon`, `add_hole`, `delete_ring`, `insert_vertex`, `move_vertices`, `set_vertex` and `delete_vertices` commands, one undo step each.
- Engine Demo: five pedestrians stroll on the paved plaza of the iso town, a walk area following its buildings (`iso_town_walkers.lua`).
- Point-and-click sample game The Moon Lantern (`samples/point_and_click/`): three rooms, 3D actors on pixel-art backdrops, a bag, two dialogues, an ending sequence, English and French.
- Owl Nest: Frame on a selected walk area centres the view on its floors.
- The export packs the tables a script names, the tables they reference and the assets of their cells.
- Benchmarks `spline/rebuild`, `spline/sample_distance`, `spline/sample_lane` and `spline/nearest`.
- Engine Demo: two barrel carts ride the lanes of a spline in the character yard, their speed, lane and cargo read from two linked data tables.
- Dialogue trees (`.owldlg`): lines, choices with Lua conditions, branches and events, a graph editor with a preview in Owl Nest (`dialogue.*` commands) and the `dialogue` Lua API; the wizard of the Engine Demo hub talks through one.
- Owl Nest prepared for translation: stable window and tab IDs, system fallback fonts for CJK, Arabic, Hebrew, Devanagari and Thai, the ribbon scrolls sideways under the wheel instead of clipping.
- `HudMarker` component: an icon and a label over a world entity with an off-screen edge arrow, projected through the render layer of the entity (2D, isometric, raycast, voxel, 3D), with its inspector.
- Lua `entity.set_hud_marker_enabled`, `entity.is_hud_marker_enabled` and `entity.set_hud_marker_label`.
- Engine Demo: **F** (gamepad Back) shows an "Exit" marker over the elevator of the raycast level.
- HUD widget boxes (`UiBox`): rounded corners, vertical gradient, border, soft shadow and nine-slice texture on panels, buttons, sliders, bars, list rows and windows, drawn by one SDF rounded-box shader (`Renderer2D::drawBox`, `renderer2D/box.slang`).
- HUD themes (`.owlhudtheme`, `scene::HudTheme`): named styles a widget follows by name, its own fields kept as overrides, chosen per scene or HUD (`HudTheme:`) or project-wide (`DefaultHudTheme`) and packed with their textures and fonts.
- Owl Nest HUD theme document (`theme.*` commands), a **New HUD Theme** in the Content Browser, a style picker and a **Box** section in the widget inspectors, the theme in Scene Settings (`scene.set_hud_theme`) and the Project Settings, previewed live.
- Lua `ui.set_style` makes the widgets of an entity follow a style.
- Benchmark `hud/frame/500_styled_widgets`: the 500-widget HUD drawn through the rounded-box shader.
- Engine Demo skin `huds/engine_demo.owlhudtheme` (warm wood and brass, nine-slice textures from `tools/demo/generate_ui_skin.py`), the project default, followed by every menu and HUD but the far-orbit cockpit.
- Pixel-art mesh layers: `PixelHeight`, `PixelColorLevels` and `PixelOutline` draw a `RendererMesh` layer at a low resolution, composited with its depth by `PixelArtPass`, set from Owl Nest Scene Settings.
- Engine Demo tavern: a pixel-art patron stands in the room (`mesh_pixel` layer).
- `window::CursorMode::Hidden` and Lua `input.set_cursor_visible` / `input.is_cursor_visible`: a game drawing its own cursor hides the system one, in Owl Nest only over the game viewport.

### Changed

- Owl Nest Editor Settings window: edits are a draft, **OK** applies and closes, **Apply** applies and stays open, **Cancel** forgets the changes since the last **Apply**, shortcuts included.
- Owl Nest theme, log level and frame-trace period take effect on **Apply** rather than at once.
- Owl Nest Project Settings: the five sections are tabs and the dialog fits the screen.
- Owl Nest floating windows have a visible 1 px border.
- `tools/doc/capture_nest.py` forces its own user directory (`OWL_USER_DIR`) and disables the idle wait.
- Logs: a release build starts at Info and a debug build at Debug instead of Trace; per-asset loads, timings and setup details moved to Debug or Trace, the levels of warnings, errors and critical messages follow one rule, and every message reads `Subsystem: Sentence.`
- The build-type definitions are `OWL_DEBUG_BUILD` and `OWL_RELEASE_BUILD`, freeing `OWL_DEBUG` for the debug log macro.
- CI: the coverage presets `linux-gcc-debug` and `linux-clang-debug` give each test binary 1200 s, the image test shards ran up to 600 s on a loaded agent.
- `entity.set_tint` and `entity.get_tint` also reach the colour of a `ParticleEmitter`.
- Breakout: the power-ups and the bursts are prefabs spawned and destroyed by `game.lua`, no longer pools of hidden entities.
- Sokoban: the levels are the rows of the data table `tables/levels.owltable`, read by the title, the level select, the levels and the victory screen; the pause stops the scene clock (`time.set_paused`).
- Tower defence: the towers, the enemies and the waves of each level are data tables (`samples/tower_defence/tables/`) with the same values, editable in the Owl Nest grid.
- Tower defence: the roads are `Linear` splines with seven lanes (`Road`, `Road B`) in place of the waypoint entities, and the trees, rocks, towers and keep draw a level of detail when small.
- Project template **Mixed styles** opens on a 3D yard with depth-tested 2D billboard trees and a 2D minimap in one frame; its raycast room is `scenes/room.owl`.
- Project templates: the Empty 2D player moves with WASD and the Voxel template has a sky, a sun and a HUD; `template.yml` lists tags and contents, and `preview.png` stays out of the new project.
- The export end-to-end test plays every project template from its export folder.
- A particle emitter that does not emit and whose particles all died is idle (`ParticleSystem::isIdle`): neither simulated nor drawn.
- The Moon Lantern: the bag stays open with an object in hand and after a combination, a click on the room closes it, and the object in hand is the cursor.
- The Moon Lantern: the actors are drawn as toon-shaded pixel art with an outline, matching the backdrops, and the objects to pick are lighter, outlined and glow under the cursor.
- A glTF with one skin per mesh over the same joints (as Quaternius exports its characters) is skinned whole, not only its first mesh.
- Scenario and frame-bench runs read the `localisation.yml` of their project: the texts show translated as in the game.
- Each scenario test runs with a user directory of its own (`OWL_USER_DIR`): parallel scenarios no longer share saves and settings.
- `mesh3d.slang` shares its surface shading with the new `skinned3d.slang` through `common/mesh_surface.slangh`; its output is unchanged.
- Compute shaders resolve their `#include`s like the graphics shaders and the shader bake.
- Roadmap: an Engine Demo revamp around the world map, 2D walkable areas, a rail shooter and a point-and-click sample in v0.6.0; every pool game possible at 1.0.
- Roadmap: material graphs, a custom Lua node, entities as Lua userdata and the evaluation of Luau in v0.7.0, Luau with the mod API in v0.8.0, plugins after 1.0.
- Sample games are picked from the pool once the features of a release are done, none planned per release; hot reload of a C++ game module moves after 1.0.
- `Light.castShadows`, `shadowResolution` and `shadowBias` apply to point and spot lights too; the 3D shadow cascades move to texture slots 16 to 19.
- Shipped projects carry sidecars and GUID references; the Engine Demo PBR textures are cooked to ETC1S and UASTC.
- An exported game packs only its engine files and initialises only its renderer families (`RendererSet`): packs about 3.3 MiB smaller.
- An exported game reads its textures, sounds, fonts and shaders from the pack in memory: no `assets/` extraction, no cache written next to it.
- `GameExportEndToEnd` also plays every exported project on lavapipe and fails on a shader compiled at start or a file written beside the game.
- Widget callbacks (button, slider, list...) also reach the HUD script and the scene script, after the widget's own scripts and before the entity scripts.
- CI: one tree per configuration; the tested release tree is the one packaged, so no configuration builds a second preset.
- CI: Linux x64 Clang Release is the fast verdict (drafts, ready pull requests, doc-only pull requests, `main`); drafts run Code Style and it only.
- CI: coverage is measured on Linux x64 GCC (every ready pull request and `main`) and by Clang Debug nightly, each with its coverage-drop gate; Windows measures none.
- CI: Windows x64 Clang and Linux x64 GCC run on ready pull requests and `main` only, no longer on drafts nor `Experiment/*`.
- CI: `linux-cross-arm64` is a Release tree, tested under QEMU at night and packaged by Package Linux arm64.
- CI: the `slow` tests run in a nightly Slow Suite on the Linux x64 release tree; arm64 and Clang Debug leave them out.
- `/check --quick`: the fast loop for agents (touched tests and CodeStyle), with `--fix` to apply the formatters first.
- Docs: screenshots of the tower defence (title, world map, briefing, two levels) in Getting Started and the sample games page.
- Scene Flow and every `NodeCanvas` share the node style of visual scripts (`gui/widgets/NodeStyle.h`): one row per pin, title bar, coloured curves.
- Docs: the engine developer guide lists every renderer: the 2D, tilemap, isometric, 3D and post-process sections join the voxel and raycaster pages.
- Bench: the Linux baseline takes the binary scene load and far-orbit cases, and the 1000-box octree brute-force cull at 15.3 µs, a code layout drift of `main` the confirmation rounds reproduce.
- Settings, saves, logs and caches go to `user/` beside the executable (`platform::getUserDirectory`), the user profile only when it is read-only.
- The `volume_music` and `volume_sfx` settings, and the new `volume_ambient` and `volume_voice`, set the player's volume of the mixer buses; `volume_master` sets Master instead of the listener gain.
- The Null sound backend keeps the state of every source and of the listener, so the mixing logic is tested headless.
- The roadmap page keeps the upcoming versions and the last release only; what earlier versions shipped is in the changelog.

- The focus frame of a rounded button or slider follows its corners.

### Removed

- The top-level `borderColor` / `borderWidth` keys of a `UiPanel`, which drew nothing: the border is `Box: borderWidth`.
- CI: Windows GCC configuration, the `package-linux` and `package-linux-cross-arm64` presets (`cmake/CMakePresetsPackage.json`), the `release_preset` mechanism and the Windows-only coverage step.
- Owl Nest: the Scene Flow view; the sample games chain their scenes from Lua, which it did not show.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- Documentation side menu: the expand arrows of the chapters show at all times (the theme hid them until hovered), and the image tables of the sample game pages render.
- Owl Nest Localisation document: the toolbar buttons are no longer hidden behind the full-width search field.
- Owl Nest: Slang headers (`.slangh`), `.hlsl` and `.glsl` shaders open in the code editor from the Content Browser.
- `settings.apply()` resizes the window only in the runner and only for a window setting that changed: changing the language or the subtitles in Play no longer resizes Owl Nest, nor a game window the player resized.
- Engine Demo tavern: the two patrons sit on their stools instead of through them, and the server's `ServerRoute` loops between the bar and the patrons' table around the furniture, the trapdoor and the player's spawn.
- The export scans the scenes named in the `Asset` cells of a data table, with their scripts and assets.
- A scene that gave the mouse back by itself, a dialogue pausing the walker, captures it again when it ends, in Play and in the runner; Escape still waits for a click.
- HUD markers were mirrored vertically on Vulkan: `renderer::projectToViewport` takes the clip space of the active layer.
- `entity.particles_emit` (`ParticleSystem::emit`) bursts an emitter that never played (no play on start), which spawned nothing, and an emitter moved while idle bursts where it is instead of along a streak from where it was.
- Walk-behind: a mesh actor of a depth-sorted `WalkArea` is drawn flat at the depth of its feet, so a mask or another actor never hides one limb and not the rest.
- The Moon Lantern: the pie crust is drawn over the table it lies on instead of sharing its depth.
- Node editors: a link routed backwards through waypoints crosses them towards where it goes instead of looping.
- Content Browser: **Delete** and **Rename** open their confirmation again once the context menu has closed; `Delete` and `F2` are their shortcuts.
- Mixer: drawn with the widget kit and the theme (property grid, sub-headers, themed mute / solo switches and meter), docked with Properties, and its ribbon button shows and hides it.
- Data table editor: the remove button of a column stays inside the column, and the toolbar and column widths follow the font size.
- The Owl Nest **Log** follows the new messages again, and its lines can be copied (right click) or selected as text.
- `linux-clang-minimal` builds and passes again: shader baking and shader reload are tied to the render module, and the tests that need physics or the renderer skip without it.
- The export tests play each game on lavapipe only when `OWL_RENDER_TESTS` is on: the emulated arm64 build no longer times out on the Tower Defence.
- Owl Nest: the Hierarchy and Properties panels follow the active document whatever its type (code, node graph, animation), with an empty state when it has nothing to show.
- `NodeCanvas` (Scene Flow): the mouse wheel no longer zooms the graph while a menu over it scrolls, and links meet their pins.
- The ktx recipe probes the CPU type with the cross `--target`: the arm64 build no longer compiles the x86 AVX2 ASTC encoder.
- ThreadSanitizer ignores the lock-free hand-off inside OpenAL Soft: the exported Tower Defence, which plays a sound at start, passes again.
- GLFW on X11 keeps Xlib and its extensions loaded after `glfwTerminate`: LeakSanitizer no longer reports their caches as leaks when a game window closes.
- The coverage presets (`linux-gcc-debug`, `linux-clang-debug`) multiply the Lua time quota by 4: a gcov build of the Tower Defence scenarios ran out of it on a busy agent.
- `transcodeKtx2` refuses data shorter than a KTX2 header before libktx, which leaked its memory stream on it (Sanitizer Address).
- `PackReader::readEntry` is thread-safe: asynchronous texture loads no longer share one file stream unguarded.
- ETC1S texture cook under ASan: a local `ktx` recipe patches libktx to allocate the BasisLZ global data with `malloc`, as `ktxTexture2_Destroy` frees it with `free`.
- `Coverage` reads only the notes of its own build tree: another compiler's tree in the same checkout no longer makes gcov fail.
- `LuaSandbox.cppExceptionInBindingBecomesLuaError` runs under a roomy time quota: throwing C++ exceptions under QEMU no longer exceeds the 50 ms one.
- `FramePacer.WaitSleepsOutThePeriod` measures from the start of the period: a late thread under QEMU no longer makes the wait look short.
- The sanitizer presets give each test binary 30 minutes: the Tower Defence export end-to-end test outgrew 10 minutes under TSan.
- `owl_bench --filter` measures `hud/frame/1000_row_list` and `scene/set_parent/wide10000_build` alone: the Bench confirmation rounds of these two re-measured nothing (or crashed) and kept the full-run median.
- HUD markers on the Vulkan backend: drawn where their entity is, not mirrored across the middle of the screen (`renderer::projectToViewport` follows the clip space).

## [0.5.0] - 2026-10-25

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Frame rate cap: `Application::setFrameRateLimit` and `frameRateLimit` in `config.yml`; Owl Nest settings *Frame Rate Limit* and *Background Frame Rate* (15 fps by default while another window has the focus).
- `lowLatencyPresent` in `config.yml` (*Engine parameters > Backends*): Vulkan MAILBOX for a lower input latency, without display pacing.
- Stats > **Measure at Full Load**: 3 s without vsync, frame rate limit or idle wait, then the real frame rate and its CPU and GPU cost (`panel::FullLoadProbe`); Vulkan rebuilds its swap chain when the vsync changes at runtime.
- Owl Nest idle mode: in Edit with nothing held or pending, the editor waits for an input (*Idle Wait*, 250 ms at most) instead of drawing every frame; MCP requests wake it.
- `core::FramePacer`, `Application::requestIdleWait`, `Scheduler::hasPendingTasks`, `FontPreviewCache::hasPending`, `Window::isFocused`, `waitEvents`, `wakeUp` and `setLowLatencyPresent`.
- `Renderer2D` layer keys `Billboard` and `DepthTest`: sprites in a 3D scene face the camera, are depth-tested and
  follow its sky, sun and exposure (`Renderer3D::getSurfaceLight`), 2D lights on the ground plane.
- Sample game Tower defence (`samples/tower_defence/`): a campaign of 10 levels in 3D on an inked world map, nine kinds
  of the Horde as 8-direction billboards, towers raised to level 3 then a power-up, a build wheel, spells, day and
  night with their effects, level modifiers and briefings, a skippable tutorial, unlocks and upgrades bought with the
  stars.
- Lua `require` of the modules of a project (sandboxed, packed by the export), modal `UiWindow`, `ui.set_size` and
  `ui.get_rect`, `RenderTarget.hiddenLayers` to keep markers out of a minimap.
- `AnimatedSpriteRenderer.lit`, and Lua `ui.set_text` / `ui.get_text` reach a world `TextRenderer`.
- Engine Demo tavern: a hub level played on foot with the `FirstPersonController` component.
- Lua `scene.spawn_prefab`, `entity.add_component`, `scene.pick_entity`, `time.set_scale` / `set_paused` and
  `ui.set_image`.
- `ProceduralSky`, `DayNightCycle`, `LightFlicker`, `Oscillator`, `Patrol`, `Drift`, `RenderTarget` and `FollowTarget`
  components.
- Silhouette outline of an entity (`Scene::setOutline`, `renderer::OutlinePass`) and picking of meshes and voxel worlds
  in 3D.
- Reversed-Z depth and camera-relative 3D shading, precise far from the origin.
- `renderer::RenderGraph`, HDR scene colour with per-camera tone mapping and a per-camera post-process stack (bloom,
  vignette, `.cube` LUT).
- `MeshRenderer` component and `RendererMesh` layer for `.gltf`, `.glb` and `.obj` meshes, with `renderer::MeshCache`.
- `Light` component (`Directional`, `Point`, `Spot`) with forward lights, cascaded shadow maps and physical units (lux,
  lumens, `ev100`).
- PBR materials (`.owlmat`: `Standard`, `Unlit`, `Toon`), image-based lighting through `Environment`, voxel
  `BlockSurface`.
- Mesh culling and batching: `data::geometry::LooseOctree`, instanced draws, GPU frustum culling, Hi-Z occlusion.
- `Light2D` component with 2D shadows, normal-mapped sprites, lit tilemaps and isometric tiles.
- `SceneScript` (one script per scene) and script properties `color`, `vec2`, `vec3`, `entity`, lists, ranges and reset
  buttons.
- Owl Nest: prefab, mesh and material documents, mesh drop and thumbnails, 3D viewport navigation, **Pilot Selected
  Camera**.
- Owl Nest: script hooks and handlers listed in the inspector with an **Open** button, layer overrides in Scene
  Settings.
- Help panel: mermaid diagrams as SVG (`tools/doc/mermaid_svg.py`), task lists, list indents, and pages describing the
  editor.
- Help panel: images fit table columns and enlarge on click, roadmap status as coloured tags, links to a heading,
  browser-like Back / Forward (mouse side buttons) restoring the scroll.
- A save keeps the tilemap cells changed in game; `core::task::Scheduler::parallelFor` prepares large scenes in
  parallel.

### Changed

- Roadmap replanned toward 1.0 at the end of 2026: v0.6.0 to v0.9.0 two weeks apart, a 0.9.x hardening phase, Android and the Web in 1.0, every target exported from every Owl Nest host, localisation, accessibility and a local crash reporter.
- Vulkan presents in FIFO under vsync instead of MAILBOX, and under Wayland in MAILBOX paced to the refresh rate: an idle Owl Nest no longer keeps the GPU at full load.
- The viewport frame chip shows the CPU and GPU cost of a frame, the waits for the display excluded (`FrameTimings::workMs`, `panel::FrameMeter`); the frame rate it allows and the draw calls stay in Stats.
- A viewport hidden behind another tab no longer draws its scene, unless the MCP server is on.
- Documentation reorganised: short README, one guide per audience, help sidebar grouped by theme, diagrams redrawn as
  mermaid.
- Meshes and voxel worlds are lit by the `Standard` model, depth is `Depth32F`, scene format 6 converts to physical
  lights and format 7 moves camera scripts to `SceneScript`.
- Build: C++ module scan off, lld on Clang presets, a warm ccache rebuild hits every unit; `Renderer2D::drawString`
  keeps unchanged laid-out strings.
- CI: benchmarks run on ready pull requests, Clang-Tidy is scoped by `clang-scan-deps`, heavy jobs and image tests are
  sharded or nightly.
- Help panel: hovered links underlined, internal and web links told apart, headings in clear H1–H4 steps.
- Lua API reference split into one generated page per theme behind an index (`getLuaReferencePages`).
- Owl Nest screenshots taken from a neutral path (`/home/user/OwlEngine`): no local path shows.
- The version is written only in `CMakeLists.txt`; Owl Nest shows it in its title bar and Lua `engine.version()` returns
  it.

### Removed

- The emulated arm64 TeamCity build (*Clang (emulated)*, weekly) and its `linux-emulated` preset: the cross compiled arm64 build covers arm64.
- `OWL_HELP_FETCH_BADGES` option: the help shows no remote badge.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- OpenGL on the SPIR-V path no longer draws the scene upside down under an upright HUD: the fragment origin is the OpenGL lower left, as on the GLSL path.
- F1 opens the help, and F5 to F10 drive Play, while a panel of Owl Nest holds the keyboard focus, not only over the viewport.
- **Pack Game** and **Pack Scene** no longer do nothing after a progress popup that ImGui closed by itself: the popup lets go once its operation ends, and a refused pack is logged.
- The native file dialogues get an absolute default folder with native separators, and paths go through UTF-8 both ways.
- Inspector rows of Owl Nest keep their fields and reset buttons inside the component frame: the field column no longer shifts by one indent inside the component group.
- A string script property is edited in a multiline field that wraps its text and grows up to eight lines.
- **Show > HUD** in the viewport hides the scene HUD while editing; Play always draws it (`Scene::setEditorHudVisible`).
- The villagers of the Engine Demo hub count five levels, the tavern included.
- `docker_run.sh --gui` writes the desktop entries into the host applications folder, so Owl Nest started from the image has its icon on Wayland.
- An export follows the scenes and assets named in a list-of-strings script property; it packs the external images of
  a `.glb`; Owl Nest no longer crashes on **Play** without a primary camera; Lua
  `save.*` listing never throws.
- GCC 15 HDR decoding, MinGW renderer test link, Vulkan blending on non-blendable formats and mirrored normal maps on
  Vulkan.
- Mesh entities drawing an unchanged file material share it, so the mesh pass instances them: one draw per model and
  material instead of one per entity.

## [0.4.0] - 2026-10-20

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Sample games in `samples/` (Breakout, Wolfenstein mini, Sokoban), installed with Owl Nest and listed under **Sample
  games** on the File screen.
- Isometric layer `RendererIsometric` with a 2:1 dimetric `IsometricCamera`, depth-tested billboards, `IsometricObject`
  component and an isometric viewport mode in Owl Nest.
- Isometric terrain: a corner-height grid on `TilemapAsset` with 19 slopes, terraforming, overlays, slope-aware picking
  and a node tool in the tilemap editor.
- Isometric Engine Demo: a 64x64 iso town with roads, junctions, buildings and vehicles with eight headings, generated
  by `tools/iso_atlas`.
- Tile-graph pathfinding (`scene::nav`) read from overlays or terrain rules, with `PathOptions` for vehicles and a
  navigation overlay (`path.set_debug`).
- Draw-order sort key: every 2D primitive carries a `depth`; isometric tilemaps keep persistent GPU chunk buffers.
- HUD asset: `.owlhud` files loaded by a `HudLibrary`, drawn by an implicit `HudPass` in pixels, found by `ui.find` and
  packed by the exporter.
- HUD widgets: `UiWindow`, `UiLayout`, `UiScrollView` and virtualised lists, `UiTooltip`, `UiToolCursor`, clipping
  (`Renderer2D::setScissor`) and relative units (`size_unit`, `offset_unit`).
- HUD keyboard and gamepad focus, and the `ui_scale` player setting.
- Owl Nest HUD editor, `hud.extract_canvas` command, and a read-only image viewer.
- Owl Nest action map editor (`input_actions.yml`) and the input action map with Lua `input.is_action_*`.
- Fixed simulation tick (`simulation.tickRate`, `SimulationClock`, Lua `on_tick`) and `InputFrame` edges in C++ and Lua.
- Gamepads: 16 slots with buttons, sticks, triggers, dead zones and response curves (`input::AxisResponse`), and Lua
  `input.is_gamepad_*`.
- `session::EditorSession` with a `HeadlessSession`, the `OwlNestMcp` JSON-RPC dispatcher, an opt-in MCP HTTP transport
  on `127.0.0.1` and the `play.run` tool.
- Editor console, command journal, `.owlmacro` macros, and command API v2 (`component.set`, `scene.save`, `edit.undo`,
  `edit.redo`).
- Text: aspect-correct layout with alignment, word wrap and fit modes, UTF-8 code points, an outline and background box,
  and a font document in Owl Nest.
- Persistent 32x32 tilemap chunks and `.owltilemap` format 2 (binary payload, migrated from format 1).
- Owl Nest `.slang` syntax highlighting, a **Show Current Frame** toggle in the Animation editor, a hideable frame stats
  chip.
- Lua `scene.find_entities(tag)`, `entity.get_link`, `entity.set_tint` and `entity.get_tint`.
- A `SoundSource` with `playOnStart` loads its sound on first use.
- Engine Demo: hub redesigned as an RPG village, rebuilt platformer, Wolfenstein E1M1 raycast level with a fog-of-war
  minimap, Kenney CC0 art, sounds and victory objectives.
- Windows binaries carry the Owl icon and version information, with optional code signing in the `Package` action.
- `owl_bench` group `mcp`, and scenario files take `project` and `assets`.

### Changed

- Engine Demo controls appear as timed hints, its HUDs scale with the interface size, and the project is named
  `OwlEngineDemo` (`sample_project/` becomes `engine_demo/`).
- Engine systems and scripts read input actions instead of keys; `RaycastDoor` / `RaycastPushWall` `interactionKey`
  becomes `interactionAction`.
- Repository layout: `docker_run.sh` at the root, tests, `bench/`, `fuzz/` under `test/`, shaders in
  `engine_assets/shaders/<renderer>/`, generators in `tools/demo/`.
- Text stays smooth at any size (font atlas distance range 6 px) and `Renderer2D` transients no longer allocate in a
  frame.
- Tilemaps render from cached chunks, culled against the view, without the 16384-cell cap.
- Owl Nest file dialogues on Linux use `xdg-desktop-portal` over D-Bus; Windows programs open no console window.
- Owl Nest documentation illustrated by real screenshots and the README showcases Owl Engine and its sample games.
- Roadmap replanned: later releases merged into v0.5.0 to v0.8.0, 1.0 expected 2027-10-31; sample games planned in
  `design/sample-games.md`.

### Deprecated

- Lua `input.is_key_pressed`, `is_key_just_*`, `is_mouse_button_pressed` and `is_mouse_button_just_*`: read an action
  instead.

### Removed

- Unused engine fonts, engine sample content (`engine_assets/{scenes,templates,textures,animations,tilesets}`) and
  unused Engine Demo assets and scenes.
- `UiPanel::layout`, `spacing` and `padding` (a `UiLayout` arranges children).

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- Vulkan: a driver older than 1.3 no longer crashes (the OpenGL fallback opens its window first),
  `GraphContext::getVersion` reports the minor version and `drawIndexedIndirect` enables its feature.
- Owl Nest no longer crashes in the Stats panel after Stop, nor when Play is stopped from the viewport or F7, and
  switching project unloads the previous one.
- Play reads `game_settings.yml` like the runner and no longer leaves `isometric.set_cell` edits in the edit scene.
- Export packs the scene paths and sounds named in `LuaScript` properties and the `UiToolCursor` texture; Lua
  `gamestate.set` keeps digit strings as strings.
- Saving a scene or HUD keeps its entity order, and a Lua callback failing every frame logs once.
- Text drawing is about 5 times faster again and HUD text cheaper per frame.
- CI: `PublishDoc` and `PublishPackage` send only filled fields, a stalled `OwlRunner --scenario` ends after 120 s, and
  sanitizer and arm64 runs scale the Lua time quota.
- Packages no longer carry run leftovers and the Windows packages include the Slang standard modules.

## [0.3.0] - 2026-10-11

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Owl Nest default layout with Default and Hierarchy Left presets, a status bar, a command palette (`Shift` twice) and
  `OwlNest --project <dir>`.
- Owl Nest File screen and reorganised ribbon with quick access, duotone SVG icons and the Lucide icon font
  (`gui/IconFont.h`).
- GUI widget kit (`gui/widgets/`: property grids, toggles, checkboxes, tooltips, chips, `ToastQueue`), the Inter UI font
  and a style guide (`design/nest-style-guide.md`).
- Owl Nest panels in the inspector style: Hierarchy search and icons, Content Browser folder tree, family chips,
  previews of scenes, prefabs, sounds, tilesets and meshes.
- Owl Nest viewport overlays, 2D / 3D views, Frame selection, Local / World gizmo axes, camera views with a view cube,
  and context menus.
- Owl Nest Editor Settings in tabs, text size shortcuts (`Ctrl+=`, `Ctrl+-`, `Ctrl+0`) and **Open** / **Clear** buttons
  on asset fields.
- Owl Nest project templates (empty 2D, raycast, voxel, mixed), session restore, autosave with crash recovery
  (`RecoveryManager`) and the sample project on the File screen.
- Hot reload of textures, scenes, tilesets, tilemaps and Lua scripts, and live recompilation of Slang shaders
  (`platform::FileWatcher`, `app::HotReload`).
- Editor command API: `commands::CommandRegistry` (`entity.create`, `component.add`, `prefab.instantiate`, ...) with
  scenario `command` / `undo` / `redo` steps.
- `scene::SystemSchedule` (named systems in fixed phases) and `scene::ComponentRegistry` for game-defined components.
- `OwlShaderBake` precompiles engine shaders; actionable errors with a `Fix:` hint; typed Lua binding registry
  generating the [Lua API reference](lua-api.md).
- Versioned file formats (`FormatVersion`, migration chain in `core::DocumentFormat`) with atomic writes
  (`platform::writeFileAtomic`).
- Optional engine modules (`OWL_MODULE_RENDER`, `PHYSICS`, `AUDIO`, `SCRIPT`, `GUI`) and the `linux-clang-minimal`
  preset.
- `GameExporter` shared by *Pack Game*, `OwlNest --export` and tests; runner `--headless`, `--smoke-test` and
  `--scenario <file.owltest>`.
- `OwlRunner --frame-bench` with CPU phases, GPU timestamps, cold start and `--capture <png>`; `owl_bench` harness with
  a baseline.
- Conan 2 for every preset (`conanfile.py`, `conan.lock`, `conan/recipes/`), `conan create .` packaging checked by
  `test_package/`, and an optional binary cache.
- `./docker_run.sh` runs any build, test or CI command in the Docker build image (`--gui`, `--perf`).
- CI: `DependencyReport`, `Fuzz` (libFuzzer nightly), `Bench`, a Clang Static Analyzer configuration and the `PR Ready`
  composite check.
- CI: diff-scoped `ClangTidy`, a coverage gate, CodeStyle sub-checks (`python`, `secrets`, `test-assertions`,
  `doc-identifiers`) and Windows MinGW Conan profiles.

### Changed

- Scenes, prefabs and snapshots are read with rapidyaml (about 17 times faster) and prefab instantiation is about 60
  times faster.
- Vulkan records one command buffer with two frames in flight, uses a per-frame ring and the Vulkan Memory Allocator,
  and `readPixel` no longer stalls.
- Owl RHI named and documented, with `PipelineState` objects and explicit `bindTextures`.
- Physics runs at a fixed step (60 Hz, per-scene settings) on a multi-threaded Box2D solver; each scene owns its physics
  world and script bindings.
- `find_package(OwlEngine)` exposes EnTT as its only public dependency (imgui in the optional `Owl::Gui` target) and
  `libOwlEngine.so` exports only `OWL_API` symbols.
- Dependencies updated; windowing: `OWL_WINDOW_PLATFORM` (`auto`, `wayland`, `x11`), per-application `app_id`, clean
  `SIGINT` / `SIGTERM` exit.
- Performance: 10000 sprites under target, closed-form `math::Transform`, faster raycast, Lua bindings and Vulkan
  batching.
- Lighter pull-request CI on a single Ubuntu 26.04 image (GCC 15, Clang 22), arm64 cross-compiled with qemu tests, heavy
  jobs nightly.
- Roadmap rethought toward 1.0.0 and the changelog split into `CHANGELOG.md` and `doc/pages/changelog.md`.

### Deprecated

- `OWL_ENABLE_PROFILING` (use `OWL_PROFILER=chrome`) and `OWL_FORCE_X11=1` (use `OWL_WINDOW_PLATFORM=x11`).

### Removed

- Theme presets Dark, Dark Blue, Nord and Solarized, and the editor `theme.yml`.
- DepManager (`depmanager.yml`, `cmake/Depmanager.cmake`, `ConfigureRemote`), the unused `tinyxml2`, `zeus` and
  `debugbreak` dependencies and the LeakSanitizer preset.
- Dead code: `ScriptEngine::loadScript`, `parallelForEach`, `core::IFactory`, `RenderCommand::drawLine`,
  `Scene::updateRaycastDynamicWalls` and unused `NOLINT` names.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- Wayland: GLFW from a local recipe, no freeze after the first frame, framebuffer at window size, no multi-viewports.
- OpenGL: SPIR-V draws on NVIDIA, picking without stalls, `generateMips`, `R8` and `Rgba32F` uploads.
- Vulkan: samplers, background quad, descriptor sets and Owl Nest text with ImGui 1.92.9.
- Editor undo restores entities in place, deleting keeps children in place, and the dirty flag follows an undo
  generation counter.
- Prefab update and revert work in place, and exports rewrite `pat:` texture paths and pack voxel tilesets and `UiText`
  fonts.
- `scene.destroy_entity` is deferred to the end of the frame, Lua `on_collision(other_id)` is called, and a teleport to
  a missing level keeps the current one.

### Security

- CI secrets never reach argv or the log (`OWL_DEPLOY_PASSWORD`, `ci.utils.secrets`), and publication no longer runs the
  server's `api.py`.
- `.owlpack` reader hardened against forged packs, and CMake configure no longer prints `.env` values.
- Lua sandbox hardened (no bytecode, `string.dump` removed) with per-instance memory and time quotas (`ScriptQuotas`).

## [0.2.1] - 2026-06-27

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Voxel data model `owl::data::voxel` (`BlockRegistry`, 16³ `Chunk` with RLE, sparse `VoxelWorld`) and `ChunkMesher`
  with greedy meshing and ambient occlusion.
- Block metadata (orientation and state per block), transparent and water pass, and a `Renderer3D` depth-tested forward
  path with one directional light.
- `RendererVoxel` layer and `VoxelWorld` component, with voxel worlds rendered and navigable in the editor viewport.
- Procedural terrain (`math::PerlinNoise`, `TerrainGenerator`) streamed in and out around the camera.
- `VoxelPlayer` first-person controller with voxel collision, and block breaking and placing through `raycastVoxel`.
- Owl Nest voxel editor: Voxel Palette brush and `.owlvoxstruct` structures.
- `Camera3DController` and `FlyCamera` component, DCC-style editor camera navigation and `Window::setCursorMode`.
- New `voxel_blocks.owltileset` and regenerated 2D platformer and world-map atlases.

### Changed

- Module taxonomy reorganised (breaking, public namespaces changed): `app` split from `core`.

### Removed

- Chunk Inspector panel.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- `math::Matrix` initializer-list constructor read out of bounds.
- Vulkan: pipeline storm, device-destruction leak, descriptor update cascade, validation errors, batch-fence deadlock
  and render-pass incompatibility.
- OpenGL: all `Renderer2D` content was invisible; voxel atlas bleeding.

## [0.2.0] - 2026-06-02

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Renderer stack architecture: composable per-scene `RenderLayer` / `RenderStack` pipeline.
- Raycasting renderer `RendererRaycast` with textured floors and ceilings, fog, billboard sprites, variable and
  transparent walls.
- Animated `RaycastDoor` and `RaycastPushWall` components.
- Tilemap system: `scene::Tileset` (`.owltileset`), standalone `.owltilemap` `TilemapAsset` and an editor.
- Camera markers in the editor viewport and snap-to-grid translation gizmo.
- Scene transition effects (`Fade*`, `Wipe*`) with Lua `ui.transition_play`.
- GPU compute foundation (`gpu::ComputeShader`, `gpu::StorageBuffer`) with `WorldTransformPass`, `RaycastDDAPass` and
  `BitonicSortPass`.
- Per-renderer Vulkan descriptor blocks (`gpu::RendererDescriptors`).

### Changed

- `Renderer2D` rewritten as instanced with a per-instance storage buffer, and tilemaps routed through the instanced
  `RendererTilemap`.
- Scene loading about 550 times faster.
- `Scene.EnabledRenderers` overrides layer order, and editor shortcuts (`Ctrl+S`, `Ctrl+Z`, ...) bypass
  `WantCaptureKeyboard`.
- Renderer sources reorganised by kind; the `CodeStyle` CI action is one read-only command.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- Tilemaps and raycast tilesets were missing from packaged games; packaged games ship the engine assets they need.
- Vulkan `ComputeShader::dispatch` recorded into the wrong command buffer.
- Raycaster: player rotation, wall drawing and HUD rotating with the camera.
- Editor drew tilemaps in 2D regardless of `RendererTag`; empty render-stack layers flickered multi-scene views.
- Hidden triggers no longer fire.
- mingw-gcc 15 link on Windows and a resilient `get_git_hash`.

## [0.1.1] - 2026-04-30

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Markdown rendering in the in-editor help and live preview: `codeEditor::MarkdownDocument` (md4c, CommonMark + GFM)
  and `codeEditor::MarkdownPreview` draw headings, emphasis, tables, lists, quotes, images and links.
- Code blocks in the Markdown preview are syntax highlighted, with a new Bash language definition alongside Lua, C,
  C++, Python, YAML, JSON, Markdown and XML.
- External links and `https://` images in rendered Markdown open in the default browser through
  `core::utils::openExternalUrl`, restricted to `http(s)://` and `mailto:`.
- `cmake/HelpAssets.cmake` strips Doxygen syntax from the bundled pages and localises their images, badges included,
  so the help never fetches anything at runtime.
- `nest::panel::HelpPanel` opens on the project README and has a draggable splitter between page tree and content.
- Live preview for markup documents: `codeEditor::SvgPreview` rasterises SVG through `lunasvg`, and Markdown or
  XML/SVG documents get a splitter toggled by the new Text > Preview ribbon button.
- In-editor help pages: `doc/pages/*.md` and the root README, CHANGELOG and CONTRIBUTING are bundled with an index,
  with search, categories and back/forward history in `nest::panel::HelpPanel`.
- `help.context` action (F1) opens the help page of the component header last hovered, and a Getting Started entry
  on the Welcome screen points to the new `doc/pages/getting_started.md`.
- Animation editor: the reusable `.owlanim` asset (`scene::AnimationClip`) and `nest::AnimationDocument` with live
  spritesheet preview, properties (texture drop target, frame range, duration, loop, speed curve) and a timeline.
- `gui::widgets::sequencer()` wraps `ImSequencer` behind an Owl API (`SequencerEntry` / `SequencerOptions`).
- Contextual `Animation` ribbon tab (Playback, Frame, File), a New Animation entry, and `.owlanim` routing from the
  Content Browser with its own icon.
- `sample_project/animations/coin.owlanim` showcases the new asset.
- Scene Flow link editing: dragging a scene node's `+ Add teleport` pin onto another scene creates the `Trigger`
  (`Type=Teleport`) and the link in one undoable step; deleting a Teleport link removes the trigger.
- Right-click a scene node > `Edit teleport target` edits the pin's `Trigger.targetName` through a
  `ModifyEntityCommand`.
- `commands::SceneFlowCompositeCommand`, `AddPinAndLinkCommand` and `RemovePinAndLinkCommand` make a scene change and
  its canvas change a single undo step.
- `EditorLayer::loadOrOpenSceneDocument(path)` opens a scene for editing without taking focus.
- `NodeCanvas` hides pin labels below 0.6 zoom and node titles below 0.3
  (`gui::widgets::shouldDrawPinLabels` / `shouldDrawNodeTitles`), and gets `addOutputPin` / `addInputPin` /
  `removeOutputPin` / `removeInputPin` that strip dangling links.
- Content Browser drag-and-drop onto inspector fields through `gui::widgets::assetDropTarget`, validated per
  `AssetKind` (textures, fonts, sounds, scripts, scenes, prefabs).
- `gui::widgets::textureField()` replaces the duplicated texture pickers of all texture-aware components.
- Texture thumbnails show `(loading...)` while an async texture decodes and `(failed)` on error.
- Font preview in the Text component through the new `gui::FontPreviewCache`.
- Sample project showcases the release: UTF-8 / Latin-1 main-menu subtitle and a Smooth `speedCurve` on level 2 coins.
- Curve editor for animated properties: `math::Curve` (Constant / Linear / Smooth keyframes, YAML round-trip) and
  `gui::widgets::curveEditor`.
- `AnimatedSpriteRenderer.speedCurve` remaps the animation speed over the clip.
- Scene Flow nodes draw pin labels inside the node frame, as compact kind-hinted source names, with a layered
  breadth-first layout from `Project::firstScene` that puts orphan scenes in their own column.
- Scene Flow nodes auto-size from their content, show pin labels permanently, and drop the `.owl` extension from
  their titles.
- Scene Flow output pins show the source trigger entity and its destination, with Death and Victory transitions styled
  distinctly, and Lua `scene.load_scene("...")` exits appear as extra pins.
- Scene Flow right-click menu: Edit scene, Delete scene (with confirmation) on a node, Add new scene on empty space.
- The Scene Hierarchy and Properties panels show the scenes and the selected scene's transitions while Scene Flow is
  active, through the new `Document::overridesGlobalPanels()` hooks.
- Node graph framework: the reusable `gui::widgets::NodeCanvas` widget (typed pins, pan/zoom/selection, link
  validation, callbacks) and the `.owlflow` YAML format of `gui::widgets::NodeCanvasSerializer`, with subset
  copy/paste.
- `NodeGraphDocument` with its own undo stack (`AddNodeCommand`, `RemoveNodeCommand`, `MoveNodeCommand`,
  `AddLinkCommand`, `RemoveLinkCommand`), a Graph ribbon tab and `.owlflow` opening from the Content Browser.
- `SceneFlowDocument` shows the project's scenes as a graph with one node per `.owl` file and one pin per Teleport
  trigger, reachable from the File ribbon tab through Views > Scene Flow.
- `UndoCommand` and `UndoManager` are templates over the edited target, with `SceneUndoCommand` /
  `SceneUndoManager` for the scene editor.
- Async texture loading: `Texture2D::createFromSerializedAsync` returns a real-sized placeholder at once and uploads
  the pixels when decoded, built on the CPU-only `TextureDecoder`.
- Scene components load textures asynchronously, so runner scene changes no longer hitch on rich scenes.
- Async editor operations with an `AsyncProgressModal`: Pack Game and Pack Scene with progress and cancel, Save Scene,
  Open Scene, Content Browser directory scans and runner scene transitions.
- Deferred shader compilation with a loading screen showing per-shader progress at startup
  (`Renderer::initContext()` / `Renderer::initShaders(callback)`).
- Packaging wizard: destination, target platform and compress/obfuscate options, replacing the bare folder dialog.
- The packaging wizard validates the project first and lists unresolvable texture, sound, font, script and trigger
  scene references (`AssetScanner::scanScene` / `scanProject` collect the warnings) with Proceed anyway / Cancel.
- The packaging wizard detects a missing `OwlRunner` or an empty asset list, and the completion modal reports asset
  count, pack size and duration.
- `gui::widgets::Ribbon`: an Office-style banner of tabs, groups and large or small icon buttons, with
  `UiLayer::setTopBarCallback()` hosting it and `Ribbon::setTabHighlighted()` accenting the File tab.
- Ribbon tabs File, Edit, Scene (contextual) and Text (contextual) hold every editor action, plus the new
  `saveProjectAs()`.
- `CodeEditorDocument` (`DocumentType::Code`) opens text and source files in tabs, with highlighting (YAML and
  SVG/XML added), a status footer and Ctrl+S, backed by imgui_color_text_edit 1.92.6.
- Content Browser double-click routes Lua, Python, C/C++, YAML, JSON, Markdown, SVG and XML files to the code editor.
- Engine fonts ship as loose TTFs in `engine_assets/fonts/`, with JetBrains Mono for the code editor.
- `EditorSettings::uiFontSize` (14-24) and `codeEditorFontSize` (8-48) settings, applied at startup through
  `UiLayer::setUiFontSize()` and `setCodeFontSize()`; modal buttons scale with the font size.
- Multi-document architecture: `Document`, `DocumentManager` and `SceneDocument` let several scenes be open as tabs
  with their own Viewport, framebuffer and undo stack.
- Document tab behaviour: unsaved marker, Discard changes modal on close, `Ctrl+W` to close, `Ctrl+Tab` /
  `Ctrl+Shift+Tab` to cycle, and Play toolbar and gizmo bar shown only on the running tab.
- Scenes of non-active tabs keep simulating in Play mode without rendering.
- Per-extension Content Browser file icons (sound, mesh, source, docs, images, scenes, fonts, scripts) and a theme
  accent matching the Owl Nest amber.
- Redrawn and clarified editor icons, and icons on the Welcome screen, Pack Wizard, validation, progress, rename,
  delete and settings dialogs.
- Play / Stop preview of the `SoundSource` sound in the inspector.
- Recent projects persisted in `EditorSettings::recentProjects` (10 entries), with a Welcome screen when no project
  is loaded.
- Descriptive tooltips with a hover delay on every trigger type and on the PhysicBody, Player, Camera, SoundSource,
  SoundListener, Canvas and UI component fields, through the `fieldTooltip()` helper.
- `scene.quit()` Lua API for a clean application exit.
- `SettingsManager::loadDefaultsFromString()` loads settings from a pack, and `PackWriter` gets a progress callback
  and a cancel check.
- `AssetScanner` also scans UIImage, AnimatedSpriteRenderer, every trigger `LevelName`, `sound.play()` in Lua and
  deferred `scene.load_scene` calls, covered by 18 unit tests.
- Mermaid diagram support in Doxygen and diagrams in the architecture, scene, scripting, editor, sound and physics
  pages.
- Doxygen favicon, GitHub community files (CONTRIBUTING.md, CODE_OF_CONDUCT.md, SECURITY.md, CHANGELOG.md) and the
  `.claude/rules/documentation.md` conventions.
- 16 unit tests for `NodeCanvas` and `NodeCanvasSerializer`.

### Changed

- Version bumped to 0.1.1.
- The editor menu bar, floating Play/Pause toolbar and gizmo `ButtonBar` are replaced by the ribbon; Show Stats moves
  to the Editor Settings panel.
- `imgui_markdown` is replaced by the md4c-based renderer.
- Engine fonts are loaded from loose TTFs instead of embedded headers.
- Latin-1 and UTF-8 text renders correctly in `Font::getGlyphBox` and `Renderer2D::drawString`.
- UI rounding is reduced across all theme presets for a crisper look.
- `UiLayer::codeFontSize()` returns the user-configured size.
- `ContentBrowser` mutations request an asynchronous rescan instead of scanning every frame.
- Tests touching process-level resources (freetype, GLFW, OpenAL, msdfgen, script) serialise through CMake
  `RESOURCE_LOCK`.
- `LuaBindings::findEntity` loses its unused `iArgIndex` parameter.

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- The sample project main menu no longer floods the log with `string.format` errors on float mouse coordinates.
- ARM64 Linux CI works again: `ci.utils.venv` detects a Poetry venv built for another architecture and recreates it.
- Windows Debug test binaries load again: the Release third-party mapping is applied at directory scope, and tests
  copy their runtime DLLs through `TARGET_RUNTIME_DLLS`.
- Closing a document tab no longer crashes: `EditorLayer::closeDocument` defers the destruction to the next frame.
- The `ImGuiLayer.creation` unit test no longer crashes when the editor fonts cannot be resolved.
- Pack filesystem errors show an error modal instead of crashing the editor.
- `AssetScanner` resolves absolute sound and scene paths and skips nonexistent scene files.
- Missing directories no longer crash `AssetLibrary` and `FontLibrary`.
- Mouse Y is no longer inverted in the packed runner UI.
- `writeLinuxLauncher` no longer breaks the Windows build.
- `game_settings.yml` is included in the packed game.
- Scene Flow right-click on a node body opens the Edit / Delete menu.
- Markdown table alignment across the doc pages.
- Clang-tidy cognitive complexity warnings in `UIInputSystem` and `AssetScanner`, and a `lua_CFunction` signature
  warning in `LuaBindings`.
- Flaky tests: each test uses a unique temporary directory.
- First-time Slang shader compilation no longer freezes the window.
- Test scene textures use portable `nam:textures/mario.png` paths.

## [0.1.0] - 2026-04-16

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Lua 5.5 scripting with full engine API (13 tables, 58 functions)
- In-game Canvas UI system (8 widget types: Text, Image, Button, Slider, ProgressBar, Panel, Rect)
- Game state and save/load system with multiple slots
- Two-layer settings system (game defaults + user overrides)
- Prefab system with UUID remapping and override tracking
- Undo/Redo command system with merge coalescing
- Extended trigger system (7 types: Victory, Death, Teleport, Timer, Interaction, LuaCallback, Target)
- Asset packing pipeline (.owlpack format with zstd compression)
- Runner with packaging (renamed executable, launcher script, metadata)
- Scene fade transitions (fade in/out)
- Sample game demonstrating all engine features (6 scenes, 12 scripts)
- AnimatedSpriteRenderer component
- SpriteRenderer tiling factor separated into X/Y
- scene.quit () Lua API for clean exit
- Sound pause/resume/volume control from Lua

### Fixed

- The planet reference says how to draw blended effects over the ground and sky of a planet: a mesh layer after the planet layer ([Planets](planets.md#planets-set-up-the-layer)).
- A `Spin` that is off leaves the frame of its `Planet` to the rotation of the `Transform`, as the reference says.
- Mouse Y inversion in packed runner UI
- Assets not found in packed game (AssetScanner now scans UIImage, AnimatedSpriteRenderer,
  Death/Victory triggers, sound.play in Lua)
- recursive_directory_iterator crash on missing directories
- OpenAL source leak on scene end
- GameState lost on scene transitions
- UISlider callback never fired
- writeLinuxLauncher undefined on Windows

## [0.0.3] - 2026-04-09

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Sound effects, music, and spatial audio (OpenAL backend)
- Animated sprites with spritesheet grid support
- Mesh loading (OBJ, glTF, GLB, FBX)
- Configurable keymap
- Scene hierarchy with parent-child entities
- Asset packing (.owlpack binary format)
- Task system (Taskflow backend)
- Project system in Owl Nest
- Icon system with runtime SVG rendering

## [0.0.2] - 2026-03-03

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Backgrounds / skyboxes
- Slang shader migration
- Pause / unpause / frame stepping
- General settings management
- Scene-to-scene jumping

## [0.0.1] - 2025-02-06

### Added

- Material graph nodes *Scene Colour*, *Scene Depth* and *Screen UV*: a blended material reads the scene drawn before its layer (heat haze, refraction), copied before each mesh layer when a visible material reads it; the tavern hearth hazes the air ([Material graphs](editor_documents.md)).
- Planet `stamps` (`Flatten`, `Raise`, `Dig`) edit the ground at places for the drawing, the collision, the scatter and the ground queries, edited in Owl Nest, and Lua `scene.planet_stamp` adds them in Play; Pebble of the far orbit has a pad ([Stamps](planets.md#planets-stamps)).
- Planet rings with shadows: `castShadow` (the ring shadows the ground), `receivePlanetShadow` (the planet shadows the ring) and `ringThickness` (denser edge on), edited in Owl Nest; Cinder of the far orbit has one ([Clouds and rings](planets.md#planets-shells)).
- Planet `overlay` (`Mix`, `Multiply`, `Emit`, `EmitNight`) laid over the ground, edited in Owl Nest, and Lua `texture.create` / `texture.update` for runtime textures (`runtime://<name>`); the map of the far orbit lays a scan grid over Cinder ([Overlay](planets.md#planets-overlay)).
- `GameSession::setTransportFactory` and `Transport::Type::Custom`: a game brings its own transport (Steam lobbies and relays), `join` passing its host string as an opaque address ([Transports](networking.md#networking-transports)).
- EVA for a `CharacterController`: `freeFloat` (edited in Owl Nest), and Lua `physics.set_character_velocity`, `add_character_impulse`, `set_character_thrust`, `set_character_free_float`, `character_grab` and `character_release`; an astronaut rides the carousel of the planet walk ([Character Controller](physics.md#character-controller)).
- `PhysicCommand::setIslandTransform` and Lua `physics.set_island_transform` move a body and every body joined to it as one, their relative poses and joint states kept ([Joints](physics.md#joints)).
- Per-wheel control of a `WheeledVehicle`: `enabled`, `friction`, `brakeShare` and `steerShare` of each wheel, edited in Owl Nest, and Lua `physics.set_wheel` (differential brakes, steering, retracted gear) ([Wheeled Vehicles](physics.md#vehicles)).
- Lua `mesh.create` / `mesh.update` take `normals` (creases) and `submeshes` (a material slot each), and `mesh.update` rebuilds the hull or mesh colliders of the bodies showing the mesh (`PhysicCommand::rebuildCollider`); the habitat crate of the planet walk is one ([Renderer](renderer.md)).
- Per-entity material values: `graphValues` of a `MeshRenderer` slot (*Graph Values* in Owl Nest) and Lua `entity.set_material_param` override a field (the emission and its luminance) or a graph parameter for one entity ([Instances and overrides](renderer.md)).
- `Atmosphere` `temperature`, `molarMass`, `heatRatio` and a measured `profile` by altitude (density, temperature, gas), edited in Owl Nest: the pressure from the ideal gas law, and Lua `physics.get_atmosphere` adds the temperature and the speed of sound; Cinder of the far orbit has a cold carbon dioxide air ([Atmosphere](scene.md#atmosphere-component)).
- `PhysicBody` `anchor`: a static or kinematic body rides on an entity (a pad on a turning planet, a dock on a station), moved each step with its frame, a kinematic one at the speed of its point; edited in Owl Nest, a carousel in the planet walk ([Physics and Hierarchy](physics.md#hierarchy)).
- A `PhysicJoint` on an entity without a body joins the body of its nearest ancestor: a body holds several joints through its joint children, and Lua `physics.create_joint` adds one in Play and returns its handle ([Joints](physics.md#joints)).
- `PhysicCommand::getContacts` and Lua `physics.get_contacts` list the contacts an entity began in the last frame: the part of its assembly that touched, what it touched, the point, the normal, the closing speed and the impulse ([Collision Events](physics.md#collision-events)).
- `GravitySource` type `Axial`: the spin gravity of a turning habitat, away from an axis and in proportion to the distance, followed by bodies, vehicles and characters ([Gravity Source](scene.md)).
- Lua `entity.get_field` / `set_field` reach every field any component writes in a scene file, by a path dotted through its maps and lists (`"rate"`, `"shells.1.opacity"`), read back as an Owl Nest edit during Play ([Scripting](scripting.md)).
- Lua `on_late_update(dt)` runs after the physics with the transforms holding the poses the frame draws, and `physics.get_interpolation_alpha()` gives the blend: a camera or a rig follows a moving body without shaking ([Physics](physics.md#fixed-step)).
- OwlRunner `--user-dir` keeps the saves and settings of a headless run in a folder of its own; a headless run flushes each log line and Lua `print`, and Owl Nest loads a script of more than 200 constant locals as the runner does ([Building](building.md)).
- `ModManager::addSource` and Lua `mods.add_source` add folders of mods beside the mods folder, such as Steam Workshop items ([Mod manager](mods.md#mods-manager)).
- `extraAssets` in `owl_project.yml` (*Project Settings*, `ExportSettings::extraAssets`) packs the files that match its patterns with what they reference: the scenes and prefabs a script loads by a computed name ([Game export](design/game-export.md#game-export-content)).
- Lua `physics.set_vehicle_wheels` gives an entity a `WheeledVehicle` with wheels from tables, built again on the next step; a spawned prefab keeps its vehicle ([Wheeled Vehicles](physics.md#vehicles)).
- Initial release: minimal viable engine with scene-based games
