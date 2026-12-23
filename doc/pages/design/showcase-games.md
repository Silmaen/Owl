# Showcase games {#page-design-showcase-games}

[TOC]

The sample games grow into small games that impress, never full games, authored in Owl Nest alone, in three
phases: the editor commands they need, every existing sample enriched, then new samples from the
[pool](sample-games.md#sample-games-pool). The two v1.0 showcase games lead the second phase and mix every rendering
style of Owl Engine: **The Sunken Shrine** for 2D, **Wolfenstein mini** for 3D. The rules stay those of the
[sample games](sample-games.md).

## Authored in the editor {#showcase-games-editor}

- Every change to an enriched or new sample is an editor command (`CommandRegistry`), run from the console, a macro
  or the [MCP server](../mcp.md); no file of these games is written by a script or by hand.
- The generator of a sample in `tools/samples/` stops at the state the game has when its enrichment starts and is
  removed: the game is no longer regenerated, Owl Nest is its only author.
- Textures and sounds come in through `asset.import` / `asset.copy_in`; images and sounds are still made outside the
  editor, as in any game.
- A gesture the build needs and no command covers is a gap of the editor, closed in the editor first.

### Commands to add first {#showcase-games-commands}

| Need                      | Commands                                                                                                                 |
|---------------------------|--------------------------------------------------------------------------------------------------------------------------|
| Visual scripts (`.owlvs`) | `vs.create`, `vs.add_node`, `vs.remove_nodes`, `vs.move_nodes`, `vs.link`, `vs.unlink`, `vs.set_value` and the variables |
| New tilemap and tileset   | `tilemap.create`, `tileset.create`                                                                                       |
| New HUD                   | `hud.create`, plus the widget properties beyond the rectangle (text, image, style, binding)                              |
| New prefab                | `prefab.create` from an entity of the scene                                                                              |
| New voxel world           | Creation of the voxel world data of a `VoxelWorld` component                                                             |

The gestures of the visual-script editor become these commands in the same change, so the editor and the console
share one path ([every edit gesture is an editor command](ongoing-quality.md)).

## The Sunken Shrine: 2D with every style {#showcase-games-shrine}

The dungeon of six tilemap rooms stays the heart of the game; around it:

| Part           | Rendering                                                                      |
|----------------|--------------------------------------------------------------------------------|
| Approach       | An isometric map outside: the village, the path and the entrance of the shrine |
| Rooms          | The 2D tilemap rooms, each over a 3D or voxel background (water, pillars)      |
| Dark crypt     | Voxel, the braziers lighting it, the block pushed in volume                    |
| Guardian's den | 3D: meshes, PBR lights, a camera looking down                                  |

## Wolfenstein mini: 3D with every style {#showcase-games-wolfenstein}

The three raycast floors stay the heart of the game; around them:

| Part                | Rendering                                                                                 |
|---------------------|-------------------------------------------------------------------------------------------|
| Floors              | Raycast, with 3D meshes in the same view: the elevator, the pick-ups, the weapons in hand |
| Courtyard           | A level in full 3D between two floors: sky, meshes, Jolt physics                          |
| Elevator and ending | 3D cutscenes (sequences): the climb of the elevator, the escape                           |
| Briefing            | A 2D tilemap map of the next floor between two floors                                     |

The meshes in the raycast view need the raycast layer and the mesh layer to share the depth of one frame; checked
first, before any level is built on it.

## Every sample enriched {#showcase-games-enrich}

After the two showcase games, each other sample gets one more act and a finished look, in a merge request of its own.
Where the game calls for it, a second rendering style joins the first, the positioning of Owl Engine. The leads below
are proposals, settled with the maintainer at the first playthrough.

| Game             | Lead                                                                                          |
|------------------|-----------------------------------------------------------------------------------------------|
| Breakout         | Brick kinds (armoured, moving, explosive), a boss level, a 3D backdrop the broken bricks wake |
| Sokoban          | The levels in isometric relief over the same tilemaps, a level editor in the game             |
| Tower defence    | Already the richest: what the playthrough finds, nothing planned                              |
| Ring Runner      | A boss at the end of the rail, a stage over a planet surface                                  |
| The Moon Lantern | A second chapter of three rooms                                                               |
| Lunar Lander     | Several landing sites, then the climb back to the orbiter and its docking                     |
| Asteroid Field   | A campaign of three missions, each with its briefing                                          |
| Bridge Builder   | More gorges, a train as a load, the cost of each bridge kept as a best score                  |

## New samples {#showcase-games-new}

Then new samples from the pool, authored in Owl Nest from their first file, one merge request each. The order puts
first the styles no sample shows yet:

| Order | Game                  | Shows                                 |
|-------|-----------------------|---------------------------------------|
| 1     | Mini Minecraft        | Voxel: build, break, a hotbar         |
| 2     | Mini Transport Tycoon | Isometric management, roads, routes   |
| 3     | Marble                | 3D Jolt physics, shadows              |
| 4     | Orbital golf          | 2D gravity fields, trajectory preview |
| 5     | Mini roguelike        | Levels from PCG graphs, saves         |
| 6     | Visual-script puzzle  | Rules in visual scripts only          |
| 7     | Networked Bomberman   | Lockstep multiplayer on a tilemap     |

The other games of the pool follow when picked.

## Shown on the delivery site {#showcase-games-site}

The site lists every sample from the catalog the CI publishes ([Sample catalog](sample-catalog.md)). Agreed with the
delivery server before any change of the catalog, the additions stay in schema 1, which Owl Nest reads ignoring the
keys it does not know:

- Per sample, from its page `doc/pages/sample_<id>.md`: a one-line summary, its rendering styles (2D, raycast, voxel,
  isometric, 3D), its genre, its inputs (keyboard, mouse, gamepad, touch) and its place in the list.
- Screenshots taken by the CI from a scenario of the sample, instead of the images of its page.
- Each sample exported in a job of its own; the catalog keeps the files of the last success of a sample whose export
  failed.

## Steps {#showcase-games-steps}

1. The missing commands, with their tests and the visual-script editor moved onto them.
2. The Sunken Shrine, part by part, each part played with the maintainer before the next.
3. Wolfenstein mini, the same way.
4. The release protocol of the sample games ([release protocols](release-protocols.md)) on both games.
5. The other samples enriched, one at a time.
6. The new samples, in the order above.

The catalog additions go along, as soon as the delivery server agrees on them.
