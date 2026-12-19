# Tutorial: An Isometric Map {#page-tutorial-isometric}

[TOC]

**Level:** Beginner. **Read first:** [Tutorial: Create a New Game](tutorial-first-game.md), for the project, Play and
the export.

You will build a small isometric island in about 40 minutes, with Owl Nest only: tiles painted on a diamond grid, hills
raised by hand, a tree standing on the map, a flag you walk around, then a game folder you can hand to a friend.

What you will learn:

- Why a map is a tilemap painted with the tiles of a tileset.
- How to paint tiles and raise the corners of cells to make hills.
- How a sprite stands on the map, and how its position maps to cells.
- How to play and pack the island.

```mermaid
flowchart LR
    N[New project] --> I[Look at the island]
    I --> P[Paint tiles]
    P --> R[Raise the ground]
    R --> S[Add a sprite]
    S --> G[Play]
    G --> X[Pack Game]
```

## 1. Create the project

The Isometric template is a finished small scene: opening it first shows what the tools below produce.

1. Start **Owl Nest** and click **New project**.
2. Choose the **Isometric** card: an island of tiles with trees and a lamp, and a flag walked around by a script.
3. Under **Project**, set the **Name** `MyGame` and choose a **Location**.
4. Click **Create**. The scene `scenes/main.owl` opens.
5. Look at the **Scene Hierarchy**. It lists `Player` (the flag, with the camera as its child), `Sky`, `Island` (the
   tilemap) and the sprites `Oak`, `Pine`, `PineSouth` and `Lamp`.
6. Press `F5` and walk with `W A S D`.
7. Press `F7` to stop. See [Play mode](editor_play.md).

## 2. Open the map

A tileset cuts one texture into tiles; a tilemap is a grid of layers painted with the tiles of one tileset. Painting
from a tileset keeps the map small (a cell stores a tile, not a picture) and makes every cell look consistent. In an
isometric tileset the tiles are 2:1 diamonds with a height.

1. Right-click `Island` in the **Scene Hierarchy** and choose **Open in Tilemap Editor**. The map opens in an
   isometric preview.
2. Pan with the middle button and zoom with the wheel.
3. Look at the **Tile Palette** panel. It shows the tiles.
4. Look at the left column. Its **Grid** section holds the **Width** and **Height** of the map in cells; its
   **Layers** section lists the layers.

![The island.owltilemap of the Isometric template in the tilemap editor](../images/nest/tutorial_iso_tilemap.png)

> [!NOTE]
> The scene shows the map through a Tilemap component on `Island`; the `.owltilemap` file holds the cells. See
> [Tilemaps and Tilesets](editor_tilemaps.md).

## 3. Paint tiles

Painting is choosing a tile once and stamping it on cells, so you work at the scale of the map, not of single
pixels.

1. Pick the **Paint** tool in the toolbar.
2. Click a tile in the **Tile Palette**.
3. Click or drag on the map to paint grass in a patch.
4. Pick another tile and paint a path. The right button erases.
5. Click a cell. **Properties** shows its **Tile**, its slope and the heights of its four corners.

> [!TIP]
> Every stroke is one undo step: press `Ctrl+Z` after a bad stroke instead of repainting.

## 4. Raise the ground

Each cell has a height at each of its four corners; the tileset knows the slopes that result. That is how a flat
diamond grid becomes hills.

1. Pick the **Raise** tool.
2. Click near the corner of a cell. The corner goes up one step, and its neighbours follow, so each cell keeps a
   slope the tileset knows.
3. Click several other corners to make a hill. The right button lowers a corner.
4. Press `Ctrl+S`.

> [!NOTE]
> **Lower** does the opposite of **Raise**, and **Level** brings an area to one height.

## 5. Add a sprite

A tree is not a tile: it is a sprite, an entity of the scene standing on the map, so it can be placed between cells
and drawn in front of or behind the walkers.

1. Go back to the `main.owl` tab.
2. Right-click `Oak` in the **Scene Hierarchy** and choose **Duplicate Entity**.
3. Select the copy.
4. In **Transform**, set the translation to a free cell of your map, for instance `6.5, 8.5, 0`.
5. Change the **Texture** of its **Sprite Renderer** to `textures/pine.png` to get a pine instead.
6. Press `Ctrl+S`.

> [!NOTE]
> The map `x` runs to the lower right of the screen and `y` to the lower left, a cell is one unit, and `.5` is its
> centre.

## 6. Play

1. Press `F5`. The viewport is framed in blue.
2. Walk the flag with `W A S D`. The camera follows.
3. Walk behind the tree you added. The sprites are drawn in order of depth.

![The isometric island in Play: the flag walking among the trees](../images/nest/tutorial_iso_play.png)

4. Press `F7` to stop.
5. Select `Player`. The `speed` property shows in its **Lua Script** component.
6. Change `speed` to walk faster.

## 7. Export the game

1. Press `Ctrl+S` on every tab you changed.
2. Choose **Home > Project > Pack Game**.
3. Fix or accept the missing references it lists, then choose the **Output folder**.
4. Open `<output>/MyGame/` and run the game from there. Copy the whole folder to give it away.

The folder is described in [Projects and export](editor_projects.md#exporting-a-game).

## Where next

- Every tool of the map editor, overlays and procedural generation: [Tilemaps and Tilesets](editor_tilemaps.md).
- Move characters along roads: [Pathfinding](pathfinding.md).
- Add scripted behaviour: [Tutorial: A Game Without Code](tutorial-visual-script.md).
- Open the **Engine Demo** from the File screen: its isometric town uses every tool above.
