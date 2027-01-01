# Making Games with Owl {#page-guide-game-maker}

[TOC]

**Level:** Beginner. **Read first:** [Getting Started](getting_started.md).

The pages for people who make a game with Owl Nest and Lua, without touching the engine's C++. Start with
[Getting Started](getting_started.md) and the [tutorial](tutorial-first-game.md), then follow the path below.

```mermaid
flowchart LR
    G[Getting Started] --> T[Tutorial: first game]
    T --> E[The Owl Nest window]
    E --> S[Scene and components]
    S --> L[Scripting games in Lua]
    L --> P[Pack the game]
```

## Core path

| Page                                                       | What you learn                                                       |
|------------------------------------------------------------|----------------------------------------------------------------------|
| [Getting Started](getting_started.md)                      | Run Owl Nest, open the Engine Demo and the sample games, ship a game |
| [Tutorial: first game](tutorial-first-game.md)             | A moving square and a score, played and exported in 30 minutes       |
| [Tutorial: A Game Without Code](tutorial-visual-script.md) | The same game drawn as a visual script, no Lua                       |
| [Tutorial: A 3D Scene](tutorial-3d-scene.md)               | A lit scene with a material, a light and a falling body              |
| [Tutorial: A Raycast Maze](tutorial-raycast.md)            | Painted walls, a door and a sprite in a first-person maze            |
| [Tutorial: A Voxel World](tutorial-voxel.md)               | A generated block world you reshape and build in                     |
| [Tutorial: An Isometric Map](tutorial-isometric.md)        | Painted and raised tiles with sprites, walked by a flag              |
| [The Owl Nest window](editor.md)                           | The editor, then one page per part: viewport, inspector, documents   |
| [Scene and Components](scene.md)                           | Entities, hierarchy, every component, HUD, triggers, serialization   |
| [HUD Components](hud-components.md)                        | Widgets of the HUD, the `.owlhud` asset and the themes               |
| [Scripting Games in Lua](scripting.md)                     | Scripts on entities, lifecycle, properties, sandbox                  |
| [Lua API Reference](lua-api.md)                            | Every Lua table and function, one page per theme (generated)         |
| [Sample Games](samples.md)                                 | Six complete games to read, what each shows and where                |

## Gameplay systems

| Page                               | What you learn                           |
|------------------------------------|------------------------------------------|
| [Events and Input](event_input.md) | Keyboard, mouse, gamepad, input actions  |
| [Physics](physics.md)              | Jolt bodies, colliders, triggers         |
| [Sound](sound.md)                  | Effects, music, listeners, spatial audio |
| [Pathfinding](pathfinding.md)      | Tile-graph navigation on tilemaps        |
| [AI](ai.md)                        | Steering behaviours and behaviour trees  |
| [Particles](particles.md)          | Particles, trails and lens flares        |
| [MCP Server](mcp.md)               | Drive Owl Nest from an AI agent          |

## Rendering styles

| Page                                    | What you learn                                                  |
|-----------------------------------------|-----------------------------------------------------------------|
| [Renderer](renderer.md)                 | Renderer stack, sprites, text, tilemaps, isometric, 3D, shaders |
| [Voxel Engine](voxel.md)                | Blocks, chunks, voxel terrain                                   |
| [Raycaster Method](raycaster_method.md) | The raycast renderer                                            |

What is planned and what shipped: [Roadmap](roadmap.md) and [Changelog](changelog.md). The other guides:
[C++ engine developers](guide_engine_developer.md), [contributors](guide_contributor.md).
