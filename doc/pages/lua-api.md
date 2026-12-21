# Lua API reference {#page-lua-api}

[TOC]

**Level:** Confirmed. **Read first:** [Scripting Games in Lua](scripting.md).

Every table and function a script can call, one page per theme. These pages are generated from the binding registry (`getLuaBindings()` in `source/owl/private/script/LuaBindings.cpp`): do not edit them by hand. When a binding changes, `owl_script_tests_unit_test` fails and writes the new pages to `lua-api/` in its working directory (the failure names the folder): copy them over `doc/pages/`. See [Lua scripting](scripting.md) for the callbacks, the properties and the sandbox.

An `entity` is the handle of an entity, a whole number valid during the Play session (`entity_id` in its own script, `scene.find_entity` for the others); `[name: type]` is optional.

## Pages

| Page                                                                               | Table       | Content                                                                                                                                  |
|------------------------------------------------------------------------------------|-------------|------------------------------------------------------------------------------------------------------------------------------------------|
| [Entities and transforms](lua-api-entities.md)                                     | `entity`    | Entity queries.                                                                                                                          |
|                                                                                    | `transform` | Local transform of an entity.                                                                                                            |
| [Scene, engine and log](lua-api-scene.md)                                          | `scene`     | Entities of the running level and level changes.                                                                                         |
|                                                                                    | `engine`    | The engine running the game.                                                                                                             |
|                                                                                    | `log`       | Engine log.                                                                                                                              |
|                                                                                    | `math`      | Random values drawn from the scene seed and elementary functions with the same bits on every target, over the Lua standard `math` table. |
|                                                                                    | `table`     | Sorted iteration over the Lua standard `table` table.                                                                                    |
| [Input](lua-api-input.md)                                                          | `input`     | Actions of the game's input map, then the raw keyboard, mouse and gamepad state.                                                         |
| [Physics](lua-api-physics.md)                                                      | `physics`   | Physics body of an entity.                                                                                                               |
| [Sound](lua-api-sound.md)                                                          | `sound`     | Sound playback by handle, the mixer buses and the music.                                                                                 |
| [Time and timers](lua-api-time.md)                                                 | `time`      | Frame and fixed-tick time.                                                                                                               |
|                                                                                    | `trigger`   | Timer triggers.                                                                                                                          |
| [HUD](lua-api-ui.md)                                                               | `ui`        | HUD widgets and screen transitions.                                                                                                      |
| [Game state, saves and settings](lua-api-saves.md)                                 | `gamestate` | Values kept across levels and stored in saves.                                                                                           |
|                                                                                    | `save`      | Save slots (applied after the frame).                                                                                                    |
|                                                                                    | `settings`  | Game settings: defaults from `game_settings.yml`, user overrides.                                                                        |
| [Localisation](lua-api-locale.md)                                                  | `locale`    | Texts of the game in its languages (`localisation.yml`).                                                                                 |
| [Raycast doors and push-walls](lua-api-raycast.md)                                 | `door`      | Raycast doors.                                                                                                                           |
|                                                                                    | `pushwall`  | Raycast push-walls.                                                                                                                      |
| [Tilemaps, isometric terrain, paths and walkable areas](lua-api-isometric.md)      | `tilemap`   | Cells and asset of the `Tilemap` of an entity, whatever layer draws it.                                                                  |
|                                                                                    | `isometric` | Terrain picking, heights and zoom of the isometric layer.                                                                                |
|                                                                                    | `path`      | Shortest paths over the graph a tilemap's `navigation` rules describe (roads, tracks), searched over several frames.                     |
|                                                                                    | `walk`      | Free walking on the 2D floors of the `WalkArea`s: paths around the holes, the agents walking them, the scale by depth.                   |
| [Voxel worlds](lua-api-voxel.md)                                                   | `voxel`     | Blocks of a `VoxelWorld` and the aim of a `VoxelPlayer`; its edits call `on_block_broken` and `on_block_placed`.                         |
| [Navigation meshes](lua-api-navigation.md)                                         | `nav`       | Navigation meshes of the 3D scenes: paths over the floors and the links, the agents walking them around each other.                      |
| [Steering and behaviour trees](lua-api-ai.md)                                      | `steer`     | Steering behaviours of the `SteeringAgent`s: targets, weights, formations, on the 2D plane, the ground or in space.                      |
|                                                                                    | `bt`        | Behaviour trees of the `BehaviourTreeAgent`s: their blackboard, their status, the tree they run.                                         |
| [Animation and sockets](lua-api-animation.md)                                      | `animator`  | State machine of the `Animator` of a skinned mesh: parameters and states.                                                                |
|                                                                                    | `socket`    | Entities snapped on the sockets of a mesh or of an entity.                                                                               |
| [Splines, polylines, runtime meshes, planet maps and data tables](lua-api-data.md) | `spline`    | Splines sampled by distance, and the entities following them.                                                                            |
|                                                                                    | `polyline`  | Points, colour and width of the `Polyline` lines drawn in the world, rewritten each frame without allocating.                            |
|                                                                                    | `mesh`      | Runtime meshes built from arrays of positions and indices, rewritten while the game runs, shown by the entities that name them.          |
|                                                                                    | `planetmap` | Maps of a planet baked into textures for the HUD: heights, layers, colours.                                                              |
|                                                                                    | `datatable` | Typed records of the `.owltable` data tables, by row key and column.                                                                     |
| [Dialogues](lua-api-dialogue.md)                                                   | `dialogue`  | Conversations over the `.owldlg` dialogues: lines, choices, Lua conditions and actions.                                                  |
| [Cutscene sequences](lua-api-sequence.md)                                          | `sequence`  | Cutscenes of the `.owlseq` sequences: play, stop and seek a `SequencePlayer`.                                                            |
| [Multiplayer](lua-api-network.md)                                                  | `net`       | Multiplayer: the session and its lobby, the remote calls, the replicated entities, the lockstep inputs and the lag compensation.         |
| [Mods](lua-api-mods.md)                                                            | `mods`      | The mods of the game: list them, enable, disable and reorder them, see their conflicts and apply the choices of the player.              |
