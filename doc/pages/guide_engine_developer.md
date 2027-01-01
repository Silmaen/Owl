# Engine for C++ Developers {#page-guide-engine-developer}

[TOC]

**Level:** Expert. **Read first:** [Building from Source](building.md).

The pages for people who use or extend the engine in C++: the module layout, the renderers, the subsystems the
scripts sit on. Build the engine first ([Building from Source](building.md)); the API reference is the generated
Doxygen documentation of `source/owl/public/`.

## Start here

| Page                                     | What you learn                                                   |
|------------------------------------------|------------------------------------------------------------------|
| [Architecture Overview](architecture.md) | Modules, backends, applications, project system, shader pipeline |
| [API Stability](api_stability.md)        | What 1.x keeps compatible, deprecation                          |
| [Renderer](renderer.md)                  | Renderer stack, batches, cameras, shaders, textures, text        |
| [Scene and Components](scene.md)         | The ECS on EnTT: components, hierarchy, serialization            |
| [HUD Components](hud-components.md)      | HUD widgets, `.owlhud` asset, themes                             |

## Renderers

Each rendering style is a layer of the renderer stack; the voxel engine and the raycaster have their own page, the
others a section of the renderer page.

| Page                                                     | What you learn                                   |
|----------------------------------------------------------|--------------------------------------------------|
| [Renderer2D](renderer.md#renderer2d)                     | The batch renderer of sprites, shapes and text   |
| [Chunked tilemaps](renderer.md#chunked-tilemaps)         | GPU tilemap chunks rebuilt only when changed     |
| [Isometric layer](renderer.md#renderer-isometric)        | The 2:1 dimetric layer and its entities          |
| [Raycaster](renderer.md#renderer-raycaster)              | The raycast layer: pipeline, configuration, pose |
| [Raycaster Method](raycaster_method.md)                  | The raycast wall and floor algorithm             |
| [Voxel Engine](voxel.md)                                 | Chunks, meshing, streaming                       |
| [3D Forward Renderer](renderer.md#renderer3d)            | Meshes, materials, image-based lighting          |
| [Post-process](renderer.md#renderer-post-process)        | The post-process settings of a camera            |

## Subsystems

| Page                                      | What you learn                                            |
|-------------------------------------------|-----------------------------------------------------------|
| [Physics](physics.md)                     | Jolt integration                                          |
| [Sound](sound.md)                         | The OpenAL backend and the sound components               |
| [Events and Input](event_input.md)        | Event dispatch, input backends                            |
| [Lua Scripting](scripting.md)             | How the Lua state, the sandbox and the bindings are wired |
| [Node Graph](node_graph.md)               | The node canvas widget and its documents                  |
| [Profiling](profiling.md)                 | Profiler scopes, Tracy, benchmarks                        |
| [Owl Nest internals](editor_internals.md) | Editor structure, commands, sessions, MCP, scenarios      |

Changing the engine itself: [contributors](guide_contributor.md). Making a game with it: [game makers](guide_game_maker.md).
