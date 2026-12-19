# Tutorial: A Game Without Code {#page-tutorial-visual-script}

[TOC]

**Level:** Beginner. **Read first:** [Tutorial: Create a New Game](tutorial-first-game.md), for the project and the HUD.

You will make the same tiny game as in the first tutorial, in about 45 minutes, without typing any Lua: an orange
square you move with `W A S D`, a score shown on screen that goes up when you press `Space`. The logic is a visual
script (`.owlvs`) you draw in the graph editor of Owl Nest; Owl turns it into Lua when it loads.

What you will learn:

- How an event node starts a chain of nodes, and what the two kinds of pin carry.
- Why a variable is exposed or not.
- How to read input and move an entity with nodes.
- How a branch counts the score and writes it to the HUD.
- How to watch values and set a breakpoint while the game plays.

```mermaid
flowchart LR
    N[New project] --> G[Create the graph]
    G --> V[Add the variables]
    V --> M[Move the player]
    M --> S[Count the score]
    S --> H[Edit the HUD]
    H --> P[Play]
```

## 1. Create the project and the graph

A visual script is an asset like a `.lua` file: it is attached to the same Lua Script component, so everything the
engine does with scripts (properties, hooks, packing) works the same with a graph.

1. Start **Owl Nest**, click **New project** and choose the **Empty 2D** card.
2. Under **Project**, set the **Name** `MyGame` and choose a **Location**.
3. Click **Create**. The scene `scenes/main.owl` opens.

![The Empty 2D template opened in Owl Nest: viewport and hierarchy](../images/nest/tutorial_2d_scene.png)

4. In the Content Browser, enter the folder `scripts`.
5. Right-click the background and choose **New Visual Script**. The file `New Visual Script.owlvs` is created and
   opens in a tab: the graph already holds an `On Create` and an `On Update` event.
6. Select `Player` in the **Scene Hierarchy** of the `main.owl` tab.
7. Drag `New Visual Script.owlvs` from the Content Browser onto the **Script** field of its **Lua Script**
   component. It replaces `player.lua`, and the **Hooks** list shows the events of the graph.

![The visual script editor, here on a graph of the Engine Demo](../images/nest/visual_script.png)

> [!NOTE]
> The graph is not interpreted: Owl compiles it to Lua when the scene loads. Everything below happens in its tab, see
> [Visual scripts](visual-scripts.md) for the whole editor.

## 2. Add the variables

A variable is a value the script keeps from one frame to the next. An exposed variable is a script property: it shows
in the inspector and is saved with the scene, so a designer can tune it without opening the graph. A variable that is
not exposed is the internal state of the script.

1. Open the **Graph** panel (right of the graph) on its **Variables** tab.
2. Click **Add Variable**.
3. Name it `speed`, keep its type `float`, set its default to `4` and leave **Exposed** ticked.
4. Click **Add Variable** again.
5. Name it `score`, set its type to `int`, leave its default at `0` and untick **Exposed**.
6. Drag the header of `speed` from the **Variables** tab onto the graph twice. Two read pills appear.
7. Drag the header of `score` onto the graph twice. Two more pills appear; you will wire all four below.

## 3. Move the player

The graph is a flow. An event (`On Update`, once per frame) starts a chain of nodes; the white arrow pins carry the
order of execution and the round coloured pins carry values from one node to the next.

```mermaid
flowchart LR
    I["input.get_action_vector"] -- x, y --> C["Multiply, Add / Subtract"]
    G["transform.get_position"] -- x, y, z --> C
    D["On Update dt"] --> C
    C --> S["transform.set_position"]
```

Each node you need is in the palette: right-click the background of the graph, type a few letters in the search field
and click the node.

1. Add `transform.get_position`. Leave its **Entity** empty: an empty entity means the entity running the script, the
   player.
2. Right-click its output pin and choose **Split Pin**. It now shows `x`, `y` and `z`.
3. Add `input.get_action_vector`, then type `move` in its `action` field.
4. Split its output pin. `x` is right, `y` is down.
5. Add `transform.set_position` and split its input pin the same way.
6. Link the **Then** pin of `On Update` to its **Exec** pin.
7. Add two **Multiply** nodes and one **Add** node, to compute the new `x`.
8. Link the `x` of `input.get_action_vector` and `speed` to the first **Multiply**.
9. Link its **Result** and the `dt` pin of `On Update` to the second one.
10. Link the `x` of `transform.get_position` and the second **Result** to **Add**.
11. Link the result of **Add** to the `x` of `transform.set_position`.
12. Compute the new `y` the same way, with a **Subtract** node instead of **Add**, and link the result to the `y` of
    `transform.set_position`.
13. Link the `z` of `transform.get_position` to the `z` of `transform.set_position`. The height does not change.

> [!NOTE]
> The `y` uses **Subtract** because the `y` of the pad is positive downwards and the `y` of the world upwards. The
> `dt` factor makes the speed independent of the frame rate.

> [!TIP]
> The toolbar of the graph shows **Compiles to Lua** when every pin is wired. If it counts errors, click it: each
> error centres its node.

## 4. Count the score

Counting needs a decision, so the flow forks: a **Branch** sends the execution one way when its condition is true. The
score is an `int` variable, and the text shown on the HUD is built from it with a **Format** node.

```mermaid
flowchart LR
    U["On Update"] --> P["transform.set_position"]
    P --> B["Branch"]
    B -- True --> S["Set Variable score"]
    S --> T["ui.set_text"]
    G["input.is_action_just_pressed"] -- pressed --> B
```

1. Add a **Branch** node and link the **Then** of `transform.set_position` to its **Exec** pin.
2. Add `input.is_action_just_pressed`, type `jump` in its `action` field and link its `pressed` pin to the
   **Condition** of the **Branch**.
3. Add a **Set Variable** node.
4. In the **Node** tab of the **Graph** panel, choose `score` as its **Variable**.
5. Link the **True** pin of the **Branch** to its **Exec** pin.
6. Add an **Add** node, link a `score` pill and the number `1` (type it in its **B** field) to it, and link its
   **Result** to the **Value** of **Set Variable**.
7. Add `ui.set_text` and link the **Then** of **Set Variable** to its **Exec** pin.
8. Add `ui.find`, type `Title` in its `name` field and link its `entity_id` to the `entity_id` of `ui.set_text`.
9. Add a **Format** node and type `Score: %d` in its **Format** field.
10. Link a `score` pill to its **A** pin and link its result to the `text` of `ui.set_text`.
11. Press `Ctrl+S`.

> [!NOTE]
> `Title` is the HUD text of the template; `ui.find` looks an entity up by its name, so the name must match.

> [!TIP]
> Pick the **Split** button of the toolbar to read the Lua the graph produces next to the nodes; the **Lua** view shows
> it alone. It is read-only: you change the graph, never the Lua.

## 5. Show the score on the HUD

The HUD is a layer of its own, drawn over the world in screen pixels, so the score stays in place while the game moves.
The template's HUD holds one text, `Title`: the graph rewrites it. See [HUD editor](editor_hud.md).

1. Double-click `huds/gameplay.owlhud` in the Content Browser.
2. Select `Title`.
3. In **Properties**, change the text of its **UI Text** to `Score: 0`.
4. Press `Ctrl+S`.
5. Go back to the `main.owl` tab.

## 6. Play

Play runs the real compiled graph, so the graph tab can show what happens in it: each wire carries the last value that
crossed it.

1. Press `F5`. The viewport is framed in blue.
2. Hold `W A S D`. The orange square moves.
3. Press `Space`. The text reads `Score: 1`, then `Score: 2`.
4. Keep the graph tab open while it plays. Each wire shows its last value.
5. Select a node and press `F9`. A breakpoint is set: the game pauses after the call that reached it.
6. Press `F7` to stop.
7. Select `Player`. The **Lua Script** component lists the `speed` property.
8. Change `speed` and play again. The square goes faster.

> [!WARNING]
> If nothing moves, open the **Log** panel and the error list of the graph: an unwired pin or a wrong name stops the
> chain. See [Play mode](editor_play.md) and [Debugging visual scripts](visual-scripts.md#visual-scripts-debugging).

## 7. Export the game

The graph is packed with the game as an asset and compiled when it loads, exactly as in Play.

1. Press `Ctrl+S` on every tab.
2. Choose **Home > Project > Pack Game**. See [Projects and export](editor_projects.md#exporting-a-game).

## Where next

- Every node, with its pins and defaults: [Visual script nodes](nodes-visual-scripts.md).
- Group a part of the graph into a function, or write a few lines of Lua in a custom node:
  [Visual scripts](visual-scripts.md).
- React to a collision or a trigger with `On Collision` and `On Trigger Enter`, see [Physics](physics.md).
- Build a 3D scene: [Tutorial: A 3D Scene](tutorial-3d-scene.md), a [raycast maze](tutorial-raycast.md), a
  [voxel world](tutorial-voxel.md) or an [isometric map](tutorial-isometric.md).
- Read a complete game made of graphs: the sample games of the File screen.
