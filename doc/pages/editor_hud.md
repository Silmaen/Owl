# HUD Editor {#page-editor-hud}

[TOC]

**Level:** Confirmed. **Read first:** [The Owl Nest window](editor.md).

A HUD is the screen layer of a game: scores, health bars, menus, dialogs. It is a tree of widgets under a
**Canvas**, kept in an `.owlhud` file shared by several scenes, or inside a scene. The HUD editor lays it out in
reference pixels, as the player will see it.

![The HUD editor on the gameplay HUD of the Engine Demo, the score label selected](../images/nest/hud_editor.png)

## Opening it

- An `.owlhud` opens in the HUD editor: a scene tab whose hierarchy, inspector and undo work as for a scene;
  **Save** writes the file. **Home > Create > New > HUD** creates one holding a full-screen canvas.
- In a scene with canvases, **Scene > Scene > HUD Editor** swaps the viewport for the HUD editor; press it again to
  go back to the scene view. Play always shows the scene.
- The HUD a scene draws is set in [Scene Settings](editor_scene.md#scene-settings), the project default in the
  [Project Settings](editor_projects.md#project-settings). **Extract Canvas to .owlhud...** (Scene Hierarchy menu of a
  root canvas) moves an in-scene canvas to its own file, one undo step.

The scenes drawing a HUD read it again when it is saved; Play reads the HUD files again at its start and end, so
nothing the game changed stays.

## Layout

- **Toolbar**: the preview resolution (presets or custom), fit / 1:1 (the wheel zooms, a middle drag pans, `F`
  fits), outlines and the reference frame, the backdrop (a colour or a dropped image), snapping (pixel grid, edges),
  draw order and delete.
- **Palette**: Canvas, Panel, Label, Image, Button, Slider, Check Box, Drop-down, Progress Bar, Window, Layout, Scroll
  View, List, Table, Tree, Plot, Line. A click adds the widget at the centre; a drag drops it into the panel, window or
  scroll view under the mouse, else into the canvas (created when missing). A texture dragged from the Content Browser
  makes an Image.
- **Preview**: a click selects, `Ctrl`-click toggles, a drag on empty space selects with a box. The selection is the
  Scene Hierarchy's.

| Gesture                                    | Effect                                                  |
|--------------------------------------------|---------------------------------------------------------|
| Drag the body                              | Move the selected widgets together                      |
| Drag an edge or a corner handle            | Resize; the opposite edge stays                         |
| Alt + drag the circle                      | Move the pivot; the widget stays where it is            |
| Drag a diamond (Ctrl+Alt when under pivot) | Move the anchors; the widget stays where it is          |
| Arrow keys (Shift: 10 pixels)              | Nudge the selection                                     |
| Delete                                     | Delete the selection and its children                   |
| Shift while dragging                       | Snap nothing                                            |
| Right click                                | Add a widget here, bring to front, send to back, delete |

Positions snap to whole reference pixels and to the edges and centres of the siblings, the parent and the screen (red
guides). Every gesture is one undo step.

## Widget properties

The inspector edits each widget:

- **Canvas**: sort order, reference resolution, scale mode (`ConstantPixels`, `ScaleWithHeight`, `MatchSmallerSide`);
  the focus can wrap around.
- **UI Rect**: anchor preset (Custom when stretched), Anchor Min / Max, Pivot, Width, Height, Offset X / Y in
  reference pixels or, with the unit selector, a ratio of the parent or of the screen (changing the unit keeps the
  widget in place). Its **Follow** section pins the widget in Play to an entity of the world (picked by name) or to a
  world point: the local or world point, a screen offset, hide behind the camera or off screen, clamp to the screen
  edge with a margin ([UiRect follow](hud-components.md#uirect-follow)); the preview keeps the anchored place.
- **UI Text / Image / Panel / Button / Slider / Progress Bar**: their content, colours and the Lua handler a button
  or a slider calls.
- **UI Line**: its points (add, remove, reverse, clear), in pixels or fractions of the rectangle, width, colour,
  closed, dashes, arrow heads, and its two ends attached to another widget (picked by name, a point of its rectangle)
  or to an entity of the world ([UiLine](hud-components.md#uiline)).
- **UI Window / Layout / Tooltip / Tool Cursor**: a draggable closable window, a row, column or grid, a hover
  tooltip, a sprite that follows the mouse.
- **UI Focus**: focusable, initial, its neighbours by name, its callback and the colour of its frame, for pads and
  keyboards.

The widgets, their fields and their Lua side: [Scene and components](scene.md#components) and
[Scripting](scripting.md).

## Themes {#editor-hud-themes}

A HUD theme (`.owlhudtheme`) gives the widgets of every HUD and menu of a project one look: named styles of colours
per state, rounded corners, a gradient, a border, a soft shadow, a nine-slice texture, a font, a font size and an
outline ([Scene > HUD themes](hud-components.md#scene-hud-themes)).

- **New HUD Theme** in the Content Browser folder menu writes a theme holding a starting set of styles (panel, button,
  title, text, slider, bar, list, table, window) and opens it; a double-click opens an existing one.
- The theme tab lists its styles on the left (add, duplicate, move up or down, delete) and the properties of the
  selected one on the right, each behind a box telling whether the style sets it. Every edit is one undo step
  (`theme.*` commands); a dragged value shows live and is committed when released.
- The HUDs and scenes following the theme show its edits live in their own tabs, before it is saved.
- The theme of a scene or an `.owlhud` is chosen in [Scene Settings](editor_scene.md#scene-settings) (HUD section,
  **Theme**: project default, none or a file, also by drop); the project default in the
  [Project Settings](editor_projects.md#project-settings) (**Default HUD Theme**).
- In the inspector, each widget has a **Style** field listing the styles of its scene's theme. A property the style
  sets is read only, its value the style's, until the box before it is ticked: the widget then keeps its own value
  (an override). A **Box** sub-section edits the corners, gradient, border, shadow and nine-slice of the widget itself.
