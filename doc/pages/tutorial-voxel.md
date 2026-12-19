# Tutorial: A Voxel World {#page-tutorial-voxel}

[TOC]

**Level:** Beginner. **Read first:** [Tutorial: Create a New Game](tutorial-first-game.md), for the project, Play and
the export.

You will explore and build a block world in about 30 minutes, with Owl Nest only: a landscape generated from a seed, a
shape of your own, blocks you place and break, then a game folder you can hand to a friend. See [Voxel engine](voxel.md)
for how the world is stored and drawn.

## What you will learn

- How a voxel world is generated from a seed and streamed around the player.
- How the generator settings shape the landscape.
- How to place and break blocks, and why a regenerate drops them.
- How to edit the HUD of the game.
- How to pack the result into a game folder.

```mermaid
flowchart LR
    N[New project] --> W[Walk the world]
    W --> T[Change the terrain]
    T --> B[Build with blocks]
    B --> P[Play]
    P --> X[Pack Game]
```

## 1. Create the project

A voxel world is not a list of entities, one per block: it is one component that stores blocks in chunks and meshes
them for the voxel layer of the renderer.

1. Click **New project** in **Owl Nest** and choose the **Voxel** card. The card is a terrain generated around a
   first-person player.
2. Set the **Name** `MyGame` under **Project**, choose a **Location** and click **Create**. The scene `scenes/main.owl`
   opens.

   ![The Voxel template opened in Owl Nest, terrain in the viewport](../images/nest/tutorial_voxel_scene.png)

3. Read the **Scene Hierarchy**. It lists `Sky`, `Sun`, `Player` and `Terrain`.
4. Press `F5`. The world plays.

   ![The Voxel template in Play: blocks of grass and stone seen from the player](../images/nest/tutorial_voxel_play.png)

5. Walk with `W A S D`, look with the mouse and jump with `Space`.
6. Press `F7`. Play stops. See [Play mode](editor_play.md).

> [!NOTE]
> The world is cut in chunks of 16 x 16 x 16 blocks, stored only where something exists. Each chunk is meshed on its
> own, with hidden faces removed, so only the visible surface costs anything to draw.

```mermaid
flowchart LR
    S[Seed + settings] --> G[Generator]
    G --> C[Chunks of blocks]
    C --> M[Chunk meshes]
    M --> V[Voxel layer]
```

## 2. Look at the world

The terrain is a recipe, not a stored map: the blocks come from a seed and are generated around the player as it moves,
the same seed always giving the same land. That keeps the project small and the world as large as you walk.

1. Select `Terrain`.
2. Read its **Voxel World** component. It holds the **Tileset** (`tilesets/blocks.owltileset`, the textures of the
   blocks) and **Procedural Terrain**, ticked.
3. Read the generator settings under it: **Seed**, **Frequency**, **Octaves**, **Base Height**, **Amplitude**, **Sea
   Level** and the caves.

## 3. Shape the terrain

1. Change **Seed** to another number.
2. Click **Regenerate**. A new landscape appears in the viewport.
3. Lower **Frequency** for wide hills, or raise it for a jagged land.
4. Raise **Amplitude** for taller mountains.
5. Keep a landscape you like. The `Player` starts high over the origin and falls to the ground in Play.
6. Press `Ctrl+S`.

> [!WARNING]
> **Regenerate** drops every block you placed by hand: shape the terrain first, build after.

## 4. Build with blocks

Placing a block changes the chunk that holds it, and that chunk alone is meshed again. The editor edits the world
through the palette, so each gesture is an undo step like any other.

1. Hold `Alt` and drag in the viewport to orbit the editor camera and look at the ground. The wheel zooms.
2. Open the **Voxel Palette** panel, docked beside **Properties**.
3. Click a block in the **Blocks** section to pick it. Its name is in the tooltip; the eraser is the first button.
4. Tick **Active**. The block under the cursor is outlined.
5. Left-click to place the picked block against the face you point at.
6. Right-click to erase a block.
7. Build a small tower or a wall. A drag is one undo step: `Ctrl+Z` takes it back.
8. Set **Orientation** to `Axis X` and place a block. Its textures turn, as for a pillar laid on its side.
9. Untick **Active** and press `Ctrl+S`. The blocks you changed are saved with the scene.

> [!TIP]
> Hold the button and drag across the ground: the whole stroke is one history entry, so a wall is one undo.

## 5. Edit the HUD

The HUD is a separate document drawn over the game, in pixels, after every layer. The template's HUD holds one line of
text, the controls.

1. Double-click `huds/gameplay.owlhud` in the Content Browser.
2. Select the text.
3. Change it in **Properties**, in its **UI Text** component.
4. Press `Ctrl+S` and go back to the `main.owl` tab. See [HUD editor](editor_hud.md).

## 6. Play

1. Press `F5`. The player lands on the terrain.
2. Walk to your tower and climb on it with `Space`.
3. Press `F7`. The scene is back as saved, tower included.

## 7. Export the game

Packing copies the scene and every asset it references into one folder, so the game runs without Owl Nest.

1. Press `Ctrl+S` on every tab you changed.
2. Choose **Home > Project > Pack Game**.
3. Fix or accept the missing references it lists.
4. Choose the **Output folder**.
5. Open `<output>/MyGame/` and run the game from there. Copy the whole folder to give it away.

The folder is described in [Projects and export](editor_projects.md#exporting-a-game).

## Where next

- How a world is stored, meshed and streamed: [Voxel engine](voxel.md).
- Change the look of the blocks: open `tilesets/blocks.owltileset`, see [Tilemaps and Tilesets](editor_tilemaps.md).
- Break and place blocks from a script: the `voxel` table of the [Lua API](lua-api-voxel.md).
- Mix voxels with other rendering styles: the **Mixed styles** template of the File screen.
