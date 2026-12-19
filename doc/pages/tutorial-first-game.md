# Tutorial: Create a New Game {#page-tutorial-first-game}

[TOC]

**Level:** Beginner. **Read first:** nothing but [Getting Started](getting_started.md) to run Owl Nest.

You will make a tiny game in about 30 minutes, with Owl Nest only: an orange square you move with `W A S D`, a score
shown on screen that goes up when you press `Space`, then a game folder you can hand to a friend. No C++ and no
build step.

What you will learn:

- How a scene is made of entities, and an entity of components.
- How a Lua script reads the input actions and moves an entity.
- Why the score lives on the HUD, a layer of its own, and how a script writes to it.
- How to play, stop and pack the game.

```mermaid
flowchart LR
    N[New project] --> S[Look at the scene]
    S --> E[Add an entity]
    E --> L[Write the script]
    L --> H[Edit the HUD]
    H --> P[Play]
    P --> X[Pack Game]
```

## 1. Create the project

A project is a folder that holds everything the game needs (scenes, scripts, HUDs, textures) plus an
`owl_project.yml`. A template gives you a working starting point instead of an empty folder.

1. Start **Owl Nest**. The **File** screen opens.
2. Click **New project**. The **New Project** window shows a card per template; the chips above them filter by style.
3. Click the **Empty 2D** card (a 2D world and a HUD layer, with a camera, a ground and a player sprite moved by a
   script).
4. Under **Project**, leave the **Name** `MyGame` and choose a **Location** (a folder you own).
5. Click **Create**. The folder `<Location>/MyGame` exists, with an `owl_project.yml`, and the first scene,
   `scenes/main.owl`, opens in a tab.

![The Empty 2D template opened in Owl Nest: viewport and hierarchy](../images/nest/tutorial_2d_scene.png)

The other templates are listed in [Projects and export](editor_projects.md#project-templates).

## 2. Look at the scene

A scene is a list of entities. An entity is only a name; what it looks like and does comes from the components
attached to it. That is why the same `Transform` moves a sprite, a light or a camera.

```mermaid
flowchart LR
    Scene --> P[Player]
    Scene --> G[Ground]
    Scene --> C[MainCamera]
    P --> T[Transform]
    P --> R[Sprite Renderer]
    P --> L[Lua Script]
```

1. Look at the viewport. It shows a green bar (the ground) and an orange square (the player).
2. Look at the **Scene Hierarchy** on the right. It lists three entities: `MainCamera`, `Ground` and `Player`.
3. Click `Player` in the hierarchy. The square is outlined and its components show in **Properties** (Transform,
   Sprite Renderer, Lua Script, Visibility, Hierarchy).
4. Press `W` and drag the gizmo. The square moves.
5. Press `Ctrl+Z`. The square goes back.
6. In **Properties**, change the colour of the **Sprite Renderer**. The square changes at once.

> [!NOTE]
> Every entity also gets an ID, a Tag, a Transform, a Visibility and a Hierarchy component automatically; the other
> components are the ones you add. See [Scene and components](scene.md).

## 3. Add an entity

Adding a thing to the game means creating an entity, then giving it the components that describe it. A coin needs a
position and something to draw, nothing more.

1. Right-click the background of the **Scene Hierarchy** and choose **Create Root Entity**. A new entity appears.
2. Type `Coin` in the **Entity name** field at the top of **Properties**.
3. Click **Add**, next to that field, and choose **Sprite Renderer**. The entity now draws a square.
4. Set the colour of the **Sprite Renderer** to yellow.
5. In its **Transform**, set the translation to `3, -2, 0.1` (x, y, z). The yellow square sits right of the player.
6. Press `Ctrl+S` to save the scene.

> [!TIP]
> The third value, `z`, orders the 2D drawing: a sprite with a lower `z` is drawn under one with a higher `z`. `0.1`
> keeps the coin above the ground.

## 4. Give the player a score

Game logic is a script attached to an entity through its Lua Script component. The script does not read the keyboard:
it asks for an *action* (`move`, `jump`), so the same game works with keys or a pad.

```mermaid
flowchart LR
    K["W A S D / stick"] --> M["action move"]
    M --> S["player.lua: on_update"]
    S --> T["Transform of Player"]
    J["Space / pad A"] --> A["action jump"]
    A --> S
    S --> U["HUD text Title"]
```

The template ships the built-in input actions of [`input_actions.yml`](editor_documents.md#editor-action-map): `move`
is `W A S D` or the left stick, `jump` is `Space` or the pad button A. Its `Player` already runs `scripts/player.lua`,
which moves it with `move`.

1. Select `Player`.
2. In its **Lua Script** component, find the **Hooks** list. It shows `on_update`.
3. Click its **Open** button. The script opens in the code editor at that function.
4. Replace the text of the script with the code below.
5. Press `Ctrl+S`. The **Hooks** list now shows `on_create` too.
6. Save the scene with `Ctrl+S`.

```lua
properties = {
    { name = "speed", type = "float", default = 4.0 },
}

local score = 0
local label = 0

function on_create()
    label = ui.find("Title")            -- the HUD text, found by its name
end

function on_update(dt)
    local mx, my = input.get_action_vector("move")   -- x right, y down
    local x, y, z = transform.get_position(entity_id)
    transform.set_position(entity_id, x + mx * speed * dt, y - my * speed * dt, z)

    if input.is_action_just_pressed("jump") then
        score = score + 1
        ui.set_text(label, "Score: " .. score)
    end
end
```

> [!NOTE]
> `on_update(dt)` runs once per frame; multiplying the move by `dt`, the time of the frame, keeps the speed the same
> on a fast and on a slow machine. The `speed` property above the hooks is the value the script reads: change it in
> the inspector, no code edit needed.

A script of your own starts from the Content Browser: right-click a folder, choose **New Lua Script**, then drag the
file onto the **Script** field of a **Lua Script** component (**Add** > **Lua Script**).

Every function and table used here is listed in the [Lua API reference](lua-api.md); the callbacks and the
properties are explained in [Scripting Games in Lua](scripting.md). If you prefer graphs to text, right-click a
folder of the Content Browser, choose **New Visual Script** and read [Visual scripts](visual-scripts.md): a graph
runs wherever a `.lua` does.

## 5. Show the score on the HUD

The HUD is the screen layer of a game, drawn over the world and laid out in screen pixels, not in world units. That
is why a score stays in its corner while the camera moves. The template's HUD holds one text, the entity `Title`: the
script above rewrites it.

1. Double-click `huds/gameplay.owlhud` in the Content Browser. The HUD editor opens.
2. Select `Title`.
3. In **Properties**, change the text of its **UI Text** to `Score: 0`.
4. Press `Ctrl+S`.
5. Go back to the `main.owl` tab.

> [!WARNING]
> The script finds the text by its name: if you rename `Title` in the HUD, `ui.find("Title")` finds nothing and the
> score stops showing. The HUD is laid out in reference pixels, see [HUD editor](editor_hud.md).

## 6. Play

Play runs the scene in the editor with its scripts; when you stop it, the scene you edit is back as you left it.

1. Press `F5` (or the Play button over the viewport). The viewport is framed in blue and the status bar says
   `PLAYING`.
2. Hold `W A S D`. The orange square moves.
3. Press `Space`. The text reads `Score: 1`, then `Score: 2`.
4. Press `F7` to stop. The scene is back exactly as you left it.

![The game in Play: the orange square on the ground and the score on the HUD](../images/nest/tutorial_2d_play.png)

> [!TIP]
> If nothing moves, open the **Log** panel: a script error names the file, the line and a `Fix:` hint. Details of what
> Play does in [Play mode](editor_play.md).

## 7. Export the game

Packing turns the project into a folder that runs without Owl Nest: the game executable plus one archive holding
every asset.

1. Press `Ctrl+S` on every tab you changed.
2. Choose **Home > Project > Pack Game**. Owl Nest lists the missing references, if any (fix them, or pack anyway).
3. Choose the **Output folder** (**Browse...**).
4. Open `<output>/MyGame/`. It holds the game executable, the shared libraries, `MyGame.owlpack` with every asset and
   `launch.sh` on Linux.
5. Run the game from there. Copy the whole folder to give it away.

The folder is described in [Projects and export](editor_projects.md#exporting-a-game).

## Where next

- Open the **Engine Demo** from the File screen and play its scenes: every feature is in it.
- Download a sample game from **Online sample games** of the File screen and read it: small and complete.
- Make the same game with a graph, no Lua: [Tutorial: A Game Without Code](tutorial-visual-script.md); build a lit 3D
  scene: [Tutorial: A 3D Scene](tutorial-3d-scene.md); then a [raycast maze](tutorial-raycast.md), a
  [voxel world](tutorial-voxel.md) or an [isometric map](tutorial-isometric.md).
- Learn the editor: [Owl Nest Help](nest_help.md), then [The Owl Nest window](editor.md).
- Learn the components: [Scene and components](scene.md); add a tilemap, sound or physics from the
  [game maker pages](guide_game_maker.md).
