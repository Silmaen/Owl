# Tutorial: A Raycast Maze {#page-tutorial-raycast}

[TOC]

**Level:** Beginner. **Read first:** [Tutorial: Create a New Game](tutorial-first-game.md), for the project, Play and
the export.

You will build a first-person maze in about 40 minutes, with Owl Nest only: walls painted on a grid, a door you open
with `E`, a sprite standing in the corridor, then a game folder you can hand to a friend. A raycast layer draws the
grid as walls seen from the inside, in the style of the first shooters; see [Raycaster method](raycaster_method.md).

## What you will learn

- Why a raycast map is a tilemap seen from the inside.
- How to paint walls and gaps on the grid, and what a solid tile does.
- Why doors and sprites are entities tagged for the raycast layer.
- How to snap an entity on a tilemap cell with the gizmo.
- How to pack the result into a game folder.

```mermaid
flowchart LR
    N[New project] --> W[Walk the room]
    W --> P[Paint walls]
    P --> D[Add a door]
    D --> S[Add a sprite]
    S --> G[Play]
    G --> X[Pack Game]
```

## 1. Create the project

The scene holds two things: a camera that walks and a grid of walls. The raycast layer of the renderer stack turns the
second into what the first sees.

1. Click **New project** in **Owl Nest** and choose the **Raycast** card. The card is a room of walls seen from the
   inside, with a HUD.
2. Set the **Name** `MyGame` under **Project**, choose a **Location** and click **Create**. The scene `scenes/main.owl`
   opens.
3. Read the **Scene Hierarchy**. It lists `Player` (the camera, with a physics body and a script) and `Walls` (the
   grid).
4. Press `F5`. The room plays.

   ![The Raycast template in Play: the walls of the room seen from inside](../images/nest/tutorial_raycast_play.png)

5. Hold `W` and `S` to walk, `A` and `D` to turn.
6. Press `F7`. Play stops. See [Play mode](editor_play.md).

> [!NOTE]
> Each frame, one ray per screen column walks the grid from the player until it meets a wall; the distance sets the
> height of the stripe drawn. The 3D view is therefore computed from the tilemap alone.

```mermaid
flowchart LR
    G[Tilemap grid] --> R[Raycast layer<br/>one ray per column]
    C[Player camera] --> R
    R --> V[First-person view]
```

## 2. Open the grid

The map is a tilemap: a grid of tiles taken from a tileset (`tilesets/walls.owltileset`). Each tile is a wall
texture and a cell with no tile is empty floor. That is why the same file is a flat plan in the editor and a room in
Play. A tile marked solid in the tileset blocks the player.

1. Right-click `Walls` in the **Scene Hierarchy**.
2. Choose **Open in Tilemap Editor**. The file `room.owltilemap` opens in a tab, drawn flat from above.

   ![room.owltilemap in the tilemap editor](../images/nest/tutorial_raycast_tilemap.png)

3. Look at the **Tile Palette** panel. It shows the tiles of the tileset.
4. Click a stone or brick tile to pick it.
5. Click a cell. **Properties** shows its **Position** (column, row), its **Tile** and whether it is **Passable**.

## 3. Paint the walls

1. With a wall tile picked, press the left button on empty cells. A drag paints a line.
2. Press the right button on a painted cell to erase it. Every stroke is one undo step.
3. Paint a wall across the room that leaves a gap of one cell. The room is now two rooms.
4. Pick a different tile and paint the second wall. The textures change.
5. Click the cell of the gap and note its **Position** `column, row`.
6. Erase that cell if it holds a tile.
7. Press `Ctrl+S`, go back to the `main.owl` tab and press `F5`. The walls are in the 3D view and the player stops
   against them.
8. Press `F7` to stop.

## 4. Add a door

A raycast layer draws only the tilemap walls by itself. Anything else, a door or a sprite, is an entity that you tag
with a **Renderer Tag** to say which layer draws it. A door fills one cell and slides open into the wall beside it.

1. Right-click the background of the **Scene Hierarchy**.
2. Choose **Create Root Entity** and name it `Door` in the **Entity name** field.
3. Click **Add Component** in **Properties** and choose **Renderer Tag**.
4. Set its **Layer** to `raycast_world`.
5. Click **Add Component** again and choose **Raycast Door**.
6. Switch the viewport to the **2D** view.
7. Press `W` and drag the arrows of the gizmo with `Ctrl` held. With a tilemap in the scene the snap step is its cell,
   and the door lands on the centre of the cell when you release the button (**Settings > Gizmo Snap**, **Step from
   Tilemap**).
8. Drop `tilesets/walls.owltileset` on the **Tileset** field of the **Raycast Door** component.
9. Click the thumbnail of **Face Tile** and pick the tile of the door.
10. Pick a **Lateral Tile** for the jambs.
11. Choose the **Opening Direction** along the wall.
12. Press `Ctrl+S`.

> [!WARNING]
> The door must sit on the cell of the gap, and that cell must hold no wall tile: a door inside a wall is hidden by it.
> Hold `Ctrl` while dragging so the gizmo snaps on the cell instead of landing between two.

## 5. Add a sprite

A sprite is a flat picture that always faces the player, as the objects of the first shooters do. It is a root entity
tagged for the same layer as the door.

1. Create another root entity and name it `Statue`.
2. Add a **Renderer Tag** with the **Layer** `raycast_world`.
3. Add a **Sprite Renderer**.
4. Drag a picture from the Content Browser onto the **Texture** field. `textures/tiles.png` is in the project; or drop a
   picture of your own onto the Content Browser first.
5. Drag the entity with `Ctrl` held to a free cell of the first room, as the door.
6. Set its **Scale** to `0.8, 0.8, 1`. The scale gives its size in cells.

## 6. Play

1. Press `F5`.
2. Walk to the door and press `E`. The plate slides into the wall, stays open a moment, then closes.
3. Walk around the sprite. It always faces you.
4. If the door is not where you expect, press `F7` and read the cell of the gap again in the tilemap editor.
5. Press `F7` to stop.

If a door or a sprite is missing, check its **Renderer Tag**: its **Layer** must be the raycast layer. The **Log**
panel names any other problem.

## 7. Export the game

Packing copies the scene and every asset it references into one folder, so the game runs without Owl Nest.

1. Press `Ctrl+S` on every tab you changed.
2. Choose **Home > Project > Pack Game**.
3. Fix or accept the missing references it lists.
4. Choose the **Output folder**.
5. Open `<output>/MyGame/` and run the game from there. Copy the whole folder to give it away.

The folder is described in [Projects and export](editor_projects.md#exporting-a-game).

## Where next

- Learn the raycast layer, its fog and its backdrops: [Raycaster method](raycaster_method.md).
- Add a secret passage that slides open: the `Raycast PushWall` component, in the same page.
- Edit tilesets and tilemaps: [Tilemaps and Tilesets](editor_tilemaps.md).
- Add scripted behaviour: [Tutorial: A Game Without Code](tutorial-visual-script.md).
