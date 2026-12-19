# Tutorial: A 3D Scene {#page-tutorial-3d-scene}

[TOC]

**Level:** Beginner. **Read first:** [Tutorial: Create a New Game](tutorial-first-game.md), for the project, Play and
the export.

You will build a small lit 3D scene in about 45 minutes, with Owl Nest only: a metal crate with a material of your own,
a warm light, a crate that falls on the ground under physics, then a game folder you can hand to a friend. No C++ and no
code.

## What you will learn

- How a mesh, a material and a light combine to give a lit surface.
- Why a material is a separate file that several entities can share.
- How a body under physics differs from a plain mesh, and why only a static body can be the ground.
- How the camera entity decides what the player sees.
- How to pack the result into a game folder.

```mermaid
flowchart LR
    N[New project] --> W[Walk the scene]
    W --> M[Place a mesh]
    M --> T[Give it a material]
    T --> L[Add a light]
    L --> P[Add physics]
    P --> C[Check the camera]
    C --> X[Play and export]
```

## 1. Create the project

A 3D scene is a set of entities: a camera, lights, a sky and meshes. The template gives you all of them, so you start
from a scene that already draws something.

1. Click **New project** in **Owl Nest** and choose the **3D** card. The card is a lit yard of meshes under a procedural
   sky, walked through in first person.
2. Set the **Name** `MyGame` under **Project**, choose a **Location** and click **Create**. The scene `scenes/main.owl`
   opens.

   ![The 3D template opened in Owl Nest, with its yard](../images/nest/tutorial_3d_scene.png)

3. Read the **Scene Hierarchy**. It lists `Player` (the camera), `Sun`, `Sky`, `Ground`, four crates and a pillar.
4. Press `F5`. The scene plays.

   ![The 3D template in Play: the yard seen from the player](../images/nest/tutorial_3d_play.png)

5. Walk with `W A S D` and look with the mouse or the arrows.
6. Press `F7`. Play stops and the scene is back as you left it.

> [!NOTE]
> Play runs on a copy of the scene, which is why nothing you do while playing is kept. See
> [Play mode](editor_play.md). The other templates are listed in
> [Projects and export](editor_projects.md#project-templates).

## 2. Place a mesh

A mesh is a 3D model file; the scene draws it through a **Mesh Renderer** component, so the same file can be used by
any number of entities. The template ships `meshes/crate.glb` and `meshes/ground.glb`.

1. Open the folder `meshes` in the Content Browser.
2. Drag `crate.glb` onto the viewport, in front of the player. A new entity with a **Mesh Renderer** lands on the
   surface under the mouse.
3. Select the new entity.
4. Rename it *FallingCrate* in the **Entity name** field of **Properties**.
5. Set the translation of its **Transform** to `0, 3, 2` (x, y, z). The crate floats three metres above the ground, in
   front of the player.
6. Press `W` over the viewport and drag the gizmo. The crate moves by hand.
7. Press `R` to scale it and `E` to turn it, then press `Ctrl+Z` to go back.

> [!TIP]
> A double-click on the mesh in the Content Browser places it at the origin instead of under the mouse. See
> [Viewport and gizmos](editor_viewport.md).

## 3. Give it a material

A material (`.owlmat`) says how a surface reacts to light: how metallic it is, how rough, what colour. It lives in its
own file so that several entities can share it, and a change reaches all of them.

1. Enter a folder of your own in the Content Browser (right-click, **Create Folder**).
2. Right-click the background and choose **New Material**. `New Material.owlmat` opens in the material editor.
3. Choose **Rename** in its context menu and give it a name.
4. Set **Metallic** to `1` in the **Surface** section.
5. Set **Roughness** to `0.3`.
6. Pick a gold **Base colour**. The sphere on the right shows the result; drag it to orbit.
7. Click **Save**.
8. Select *FallingCrate*.
9. Drag the `.owlmat` file onto the material field of the slot in its **Mesh Renderer**. The crate turns to metal at
   once.

> [!NOTE]
> The three values are those of a physically based (PBR) surface: a metal takes its colour from the reflections of the
> sky, a rough one spreads them. Change the material, press **Save**, and every entity using it follows. See
> [Documents](editor_documents.md#materials).

### A material graph (optional)

A material graph writes the same surface as nodes, for effects a few sliders cannot give. This one adds a glow on the
edges of the mesh.

1. Right-click the background of the Content Browser and choose **New Material Graph**. The graph opens with a
   **Parameter Surface** node linked to the **Surface** node.
2. Right-click the canvas and add a **Fresnel**, a **Multiply** and a **Color** node.
3. Set the colour of the **Color** node in the **Node** panel.
4. Link **Fresnel** and **Color** to the two inputs of **Multiply**.
5. Drag from **Multiply** to the **Emissive** input of **Surface**. An input takes one link, so the new one replaces
   the old.
6. Click **Save**, then drop the file on a slot as above. The edge of the crate glows.

The nodes are listed in [Material graph nodes](nodes-materials.md).

## 4. Add a light

Without light a 3D surface is black: every pixel is computed from the lights, the sky and the material. The template's
`Sun` is a directional light, like the real sun; a point light is a lamp that shines in every direction from one place.

1. Right-click the background of the **Scene Hierarchy**.
2. Choose **Light**, then **Point**. A light entity appears.
3. Rename it `Lamp`.
4. Set its translation to `0, 2, 2`.
5. Pick a warm **Color**.
6. Set **Power (lm)** to `2000`.
7. Leave **Cast Shadows** ticked. The crate throws a shadow.
8. Move the light with its marker in the viewport. The crate and the ground change with it.

> [!NOTE]
> The power is in lumens, a real unit: a 60 W bulb gives about 800 lm, the default of a new light. The renderer turns
> it into an intensity, so values from a datasheet look right. See [Renderer](renderer.md) and
> [Scene and components](scene.md#components).

## 5. Add physics

A mesh is only a picture: it has no weight and nothing stops it. A **Physical body** gives an entity a collision shape
and, when dynamic, makes gravity move it. Physics runs only in Play, so the editor view stays still while you work.

1. Select *FallingCrate*.
2. Click **Add Component** in **Properties** and choose **Physical body**.
3. Set **Dimension** to `Space`, a 3D body.
4. Set **Shape** to `Box` and **Size** to `1, 1, 1`. **Type** stays `Dynamic`: gravity moves it.
5. Set **Restitution** to `0.4`. The crate will bounce a little.
6. Select `Ground` and add a **Physical body** to it too.
7. Set its **Type** to `Static`, **Dimension** to `Space` and **Shape** to `Mesh`.
8. Press `Ctrl+S`.

> [!WARNING]
> The ground must be `Static` with a `Mesh` shape: a dynamic ground would fall under its own weight, and a `Mesh` shape
> makes the collider follow the triangles of the ground mesh. The fields are listed in
> [Physics](physics.md#physicbody-component).

## 6. Check the camera

The player sees the scene through the **Camera** component of an entity: here `Player`, the entity the first-person
controller walks. Where that entity stands and looks is what ends up on the screen.

1. Select `Player`. The bottom-right corner of the viewport shows what its camera sees; the crate and the lamp must be
   in it.
2. Choose **Pilot Selected Camera** in the viewport to change the framing.
3. Move the view as usual. The camera follows it, one undo step per gesture.
4. Click **Stop** on the banner at the bottom.

## 7. Play

1. Press `F5`. The crate falls, bounces and stops on the ground, lit by the lamp and the sun.

2. Walk around it with `W A S D`.
3. Press `F7`. The crate is back three metres up, as saved.

If the crate goes through the ground, check the **Physical body** of `Ground`: its **Dimension** must be `Space` and
its **Shape** `Mesh`. The **Log** panel names any other problem.

## 8. Export the game

Packing copies the scene and every asset it references into one folder, so the game runs without Owl Nest.

1. Press `Ctrl+S` on every tab you changed.
2. Choose **Home > Project > Pack Game**.
3. Fix or accept the missing references it lists.
4. Choose the **Output folder**.
5. Open `<output>/MyGame/` and run the game from there. Copy the whole folder to give it away.

The folder is described in [Projects and export](editor_projects.md#exporting-a-game).

## Where next

- Learn the renderer layers and the lighting: [Renderer](renderer.md).
- Add scripted behaviour: [Tutorial: A Game Without Code](tutorial-visual-script.md).
- Other rendering styles: [a raycast maze](tutorial-raycast.md), [a voxel world](tutorial-voxel.md), [an isometric
  map](tutorial-isometric.md).
- Mix 3D with other styles in one game: the **Mixed styles** template of the File screen.
- Learn the editor: [Owl Nest Help](nest_help.md), then [The Owl Nest window](editor.md).
