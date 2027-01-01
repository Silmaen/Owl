# HUD system {#page-design-hud-system}

[TOC]

A HUD authored once and drawn on top of any rendering style (2D, raycast, voxel, isometric), in pixels, at any
resolution, edited in its own document in Owl Nest — and rich enough for a management game: several windows, toolbars,
tooltips and construction tools at once, as in Transport Tycoon.

## Text

- UTF-8 decoded to code points, `Font` API on `char32_t`, default charset Latin only (Latin-1 + Latin Extended-A +
  punctuation + €), extra ranges per font, atlas cached on disk.
- Glyphs drawn at their **native aspect ratio**: the pen advances by each glyph's metrics with one uniform scale per
  em; the rectangle governs layout (wrap width, line height, alignment), never the glyph shape.
- Horizontal (left / centre / right) and vertical (top / middle / bottom) alignment, optional word wrap, fit mode
  (clip / shrink to fit / overflow), on `UiText` and on world-space `Renderer2D::drawString`.
- **Outline and background box** (default none, absent from the file): `outlineWidth` (reference pixels) and
  `outlineColor` draw a contour around the glyphs in the same draw as the text, `backgroundColor` (zero alpha = none) and
  `backgroundPadding` a box behind the measured text block. They keep white text readable on a light map. `Text` has the
  same four fields, in text heights. Edited in the inspector, undoable like any component edit.

## HUD layer

```mermaid
flowchart LR
    L["Renderer-stack layers<br/>2D, raycast, voxel, isometric"] --> O["renderOverlays<br/>voxel highlight, crosshair"]
    O --> H["HudPass, in pixels<br/>scene canvases, then the .owlhud"]
    H --> T[Toasts] --> X[Screen transition]
    HL["HudLayout, once per frame"] --> H
    HL --> I["UiInputSystem hit-test"]
```

- An implicit last pass of the frame, in pixel space, after the renderer stack and the overlays, before the toasts and
  the screen transition (`HudPass`); it cannot be misordered, whatever the layers underneath draw, in Play
  as in the editor viewport (where a click on a widget selects it). The voxel highlight and crosshair are
  `SceneRenderer::renderOverlays`; `RendererTag` does not route a canvas, so the `ui` layer of the templates stays empty.
- `HudLayout` lays the canvases out once per frame (in ascending `sortOrder`,
  depth first, a parent before its children) and `UiInputSystem` hit-tests that same layout, so a click lands on the
  rectangle that was drawn; the topmost button or slider under the mouse takes it, labels and panels over it do not.
- Canvas order: a **higher `sortOrder` is drawn above** a lower one. Each canvas is drawn whole, boxes, images and
  texts, before the next one, so a full-screen panel of a higher canvas (a loading screen) hides every element of the
  canvases below it, their labels and images included; give two overlapping canvases distinct orders.
  Inside a canvas, a window covers what lies under it the same way, and a text lies over the boxes of its own window.
  The canvases of the scene's `.owlhud` lie above those embedded in the scene, whatever their orders.
- Nested `UiRect`: the nearest ancestor carrying a `UiRect` is the parent rectangle, an entity without one passes
  its parent on, a hidden entity hides its subtree.
- Y-down pixels with the origin at the top left; scene and prefab format 4 converts older files without moving a
  widget.
- Anchors: `anchorMin` / `anchorMax` (normalised, a distinct pair stretches the widget, `size` is then added to the
  span) besides the 9 presets (`UiRect::setAnchor`, `getAnchor`), which stay as shortcuts in the inspector.
- Relative units: each of `size.x`, `size.y`, `offset.x` and `offset.y` has a `UiRect::Unit`, `Pixels` (default,
  reference pixels, scaled by the scale mode) or a ratio (0.25 = a quarter) of `ParentWidth`, `ParentHeight`,
  `ScreenWidth` or `ScreenHeight` (the parent content area or the whole canvas). `HudLayout` resolves them in
  reference pixels at layout time against the parent and the canvas (the scale is uniform, so this is the ratio of the
  screen pixels too, in every scale mode); a square widget uses `ParentHeight` for both sizes, a child of a `UiLayout`
  is measured the same way. Files write `sizeUnit: [X, Y]` / `offsetUnit: [X, Y]` only when a number leaves the pixels,
  (absent means `Pixels`, an unknown name too).
  `UiRect::convertSizeUnit` / `convertOffsetUnit` change a unit keeping the screen rectangle, `moveBy` moves in
  reference pixels whatever the units (window drag, `hud.move`).
- `Canvas::referenceResolution` (1280×720 by default) with `Canvas::scaleMode`: `ConstantPixels`, `ScaleWithHeight`
  (default) or `MatchSmallerSide`; widgets are authored in reference pixels, fonts scale with them.
- Player scale: the `ui_scale` setting (`SettingsManager`, 1 by default, clamped to 0.5 – 3) multiplies the canvas scale
  of every HUD in game, never in the HUD editor (`HudLayout::getUserScale`).
- Legibility floor: a scale mode that shrinks (scale under 1) never draws a text below 12 screen pixels of em height
  (a 16 px font at 640×360 draws at 12 px, not 8); the scale of that text is raised, never past 1, and its layout runs at
  that scale, so a box too small for it wraps or clips the text as for any other size. Authored sizes at scale 1 or
  more, and boxes, are untouched.
- Every field is edited in the inspector, undoable through `component.set`; bench `hud/{layout,frame}/500_widgets`;
  image tests `hud_raycast` and `hud_voxel` at 320×180, 480×270 and 240×240.

## `.owlhud` asset

- A HUD is an `.owlhud` file (scene entity format, own `DocumentFormat`) loaded into its own scene by a `HudLibrary`
  cached per path in `EngineContext`: shared by several scenes, kept across scene transitions.
- A scene references it with `Hud: huds/gameplay.owlhud` (empty for none); `owl_project.yml` may set a `DefaultHud`.
- Canvases embedded in a scene stay legal (full-screen menu scenes) and draw through the same pass; `RendererTag` is
  ignored on them.
- Lua: `ui.find(name)` searches the active HUD then the scene; `scene.find_entity` falls back to the HUD.
- Saves record the HUD path and its widget values. Content Browser kind and thumbnail.

Implementation notes:

- `SceneSerializer(scene, DocumentKind::Hud)` reads and writes the file: root key `Hud`, `FormatVersion` of its own
  `DocumentFormat` (`SceneSerializer::format(DocumentKind::Hud)`), the entities only. A
  scene remembers the document it was loaded from (`Scene::getDocumentKind`), so every save goes back to the right one.
- `HudLibrary::get(path)` reads the open pack, then the asset folders, then the plain path; a failure is logged once and
  cached. A scene loaded from an `.owlhud` has an explicit empty `Hud:`: a HUD never draws another one.
- `Scene::getHudPath()` is nothing (project `DefaultHud`), empty (no HUD) or a path; `Scene::getHud()` resolves it.
- `HudPass` draws the scene's canvases, then the HUD's. `UiInputSystem` lets a HUD widget take the mouse before the
  scene's own. The HUD scene does not run its scripts: a button callback runs on the nearest script above it, else on
  the first script of the active scene defining it.
- Saves add `HudData` (the effective path and the HUD entities); loading puts the widget values back by UUID into the
  shared HUD scene. Widget UUIDs of a HUD and of the scenes using it should not collide (Lua ids look in the scene
  first).
- The exporter follows `Hud:` keys and `DefaultHud` (`runner.yml` carries it) and packs the HUD with its textures and
  fonts. The editor reads the HUD files again after a save and when Play starts or stops.

## Management-game widgets

- `UiWindow`: a title bar over the body; the title bar drags the window (kept inside the screen), a click raises it
  (it becomes the last child of its parent, hence drawn last), the close button hides it (`Visibility`, Lua
  `ui.set_visible` shows it again, `onCloseCallback` runs first). The rectangle includes the bar; the children live in
  the content area under it and are clipped to it. A `resizable` window has a grip over its content in the bottom-right
  corner, a `collapsible` one folds to its bar; `getWindowParts` gives the parts to the input and to the drawing.
- A window under the mouse blocks every widget under it, in the scene and in the HUD, and the world
  (`UiInputSystem::isUIConsuming`); so does a drag in progress.
- `UiLayout`: row, column and grid arrangement of the children that carry a `UiRect`, with spacing, padding, a cross
  alignment and, for a grid, a column count and an optional cell size. The children keep their `size`; their anchors
  and offset do not apply.
- Clipping by scissor for windows and for `UiPanel::clipChildren`: the layout gives every node the clip rectangle of
  its ancestors (`HudNode::clip`), the pass sets it on `Renderer2D` and hit-testing stops at it too.
- `UiTooltip`: text after a hover delay, sized to the text, kept inside the screen, drawn over every window; it
  belongs to the widget and to its descendants without a tooltip of their own, and hides while the button is down.
- `UiToolCursor`: a sprite following the mouse in the HUD, active from Lua (`ui.set_tool_cursor`), paired with the tile
  highlight of the isometric layer for construction tools ("build road", "raise land").
- Each window has a rank in the `Renderer2D` sort key (and, inside it, shapes under circles under text), so a window
  covers the text of the window under it without a batch of its own.

Implementation notes:

- `HudLayout` is computed once per frame. A node has `content` (the area its children live in), `clip` /
  `clipped`, `clipsChildren` and `window` (index of the nearest window above it, itself included, which the pass uses to
  break batches). A window is clamped to the screen in the layout, and the drag clamps the stored offset too, so the
  window follows the mouse again as soon as it comes back.
- `UiInputSystem::update` takes the frame time (tooltip delay). Window state (drag, tooltip, mouse position) lives in
  the active scene's `UiInputState`, with a flag telling whether the entity belongs to the HUD asset.
- Scissor in the RHI: `RenderAPI::setScissor` / `clearScissor` (Y-down rectangle plus the target height, OpenGL counts
  from the bottom), applied by `Renderer2D::flush` inside the open batch and lifted at its end; on Vulkan it is the
  dynamic scissor of the open render pass.
- Scene and `.owlhud` files list the siblings of a parent in the reverse of their hierarchy order (the serializer
  walks the entity storage backwards): the last window listed in a file is the first child, hence the one drawn
  under the others.

## HUD editor

- `HudDocument` (`document/HudDocument.h`) holds the state of the editor of a scene's canvases: preview resolution
  (presets 640 x 360, 1280 x 720, 1920 x 1080, 2560 x 1440, 1024 x 768, 720 x 1280, or a custom size), backdrop (a
  colour or an image), snapping, selection and the gizmo gestures. It owns no scene and no undo history: it edits the
  scene of a `SceneDocument`, an `.owlhud` or the canvases embedded in a scene, so the hierarchy, the inspector, the
  autosave, the hot reload and Save work as they do for a scene.
- `panel::HudEditor` draws it in the tab of the document in place of the 3D viewport: an `.owlhud` always opens in it,
  a scene switches with **HUD Editor** of the Scene ribbon tab (Play brings the viewport back). The preview is the
  HUD drawn into its own framebuffer at the chosen resolution (`Scene::renderHud`), zoomed to fit or 1:1, panned with
  the middle button; the reference resolution of each canvas is framed.
- Rect gizmo on the primary selected widget: move (body), eight resize handles, the pivot (Alt), the anchors (diamonds on
  the parent rectangle; Ctrl+Alt when they sit under the pivot). Dragging the pivot, an anchor or an edge keeps the rest
  of the rectangle where it is on screen (`solveHudRect` finds the offset and the size). Snapping rounds to the pixel
  grid (step 1 to 64 reference pixels) and sticks to the edges and centres of the siblings, the parent and the screen
  (guides are drawn); Shift snaps nothing.
- Selection: click, Ctrl-click, box; shared with the Scene Hierarchy (the primary widget). Group move by dragging or the
  arrow keys (Shift = 10 pixels), Delete removes the group; a widget under another selected one follows it.
- Palette: Canvas, Panel, Label, Image, Button, Slider, Progress Bar, Window and Layout, by click (centre of the preview)
  or drag and drop into the container under the mouse; a texture dropped from the Content Browser makes an Image.
  Fonts are still assigned from the inspector.
- Every action is a named command of the registry (`hud.add_widget`, `hud.set_rect`, `hud.set_anchors`,
  `hud.set_pivot`, `hud.move`, `hud.delete`, `hud.reparent`, see [Editor](../editor_console.md#commands)): undoable,
  journaled, replayable in macros and reachable through the MCP server. A gesture previews on the scene; when it ends
  the scene is put back and one command runs with the final values (a drag is one undo step, a nudge merges into the
  previous one within a second).
- A HUD file starts from `hud.create` or `scene.new kind=hud`; the text, image, style and callback of a widget are
  fields of its components, set by `component.set` as the inspector does.
- The project `DefaultHud` stays a field of Project Settings, applied with the dialog: it is a project setting, not a
  scene edit, so it has no undo entry and no command (the dialog applies and saves the whole project at once).

Implementation notes:

- `HudRectsCommand` records the `UiRect` of one or several widgets before and after and merges with the next change of
  the same widgets; `HudReparentCommand` adds the parent and the index. Creation and deletion reuse
  `CreateEntityCommand`, `DeleteSubtreeCommand` and `UndoGroupCommand`.
- Positions in the commands are reference pixels, except the `size` and `offset` of `hud.add_widget` and `hud.set_rect`,
  which are read in `size_unit` / `offset_unit` (one unit name for both axes or two separated by a comma, the
  widget's own units when absent; the gizmo writes in each field's current unit through `solveHudRect`, and `hud.move`
  moves a ratio offset by the equivalent ratio, the unit kept); `keep_bounds` (default true on `hud.set_anchors`, `hud.set_pivot`
  and `hud.reparent`) lays the HUD out at `resolution` (the reference resolution of the canvas when absent) to read
  the parent rectangle.
- Tests: `HudDocument_test.cpp` (resolution, selection, hit-testing, gestures, snapping, creation by drop) and the
  `HudCommandsTest` cases of `CommandRegistry_test.cpp`.

## Focus navigation {#focus-navigation}

Keyboard and gamepad focus on buttons and sliders, driven by the built-in `ui_up` / `ui_down` / `ui_left` /
`ui_right` / `ui_accept` / `ui_cancel` actions of the scene's action map (`UiInputSystem::navigate`, called by
`update` with `Scene::getActions()`; held directions repeat after 0.4 s, then every 0.1 s).

- **Where the focus goes.** A direction picks, among the focusable widgets of the scene then of its HUD, the one whose
  centre lies past the current one in that direction with the lowest `distance + 2 × sideways drift`, from the layout
  `HudPass` draws (`HudLayout`): what is seen is what is reached, a widget cut away by its clipping panel is not.
  No wrap-around unless the menu's `Canvas` has `wrapFocus`: with nothing ahead, the focus then jumps to the widget at
  the opposite end of that canvas (the left stick never navigates). A `UiFocus` names a neighbour by entity UUID per
  direction, which wins over the layout (a missing entity falls back to it); duplicating a subtree or instantiating a
  prefab points the neighbours inside the copy at the copies, like `EntityLink`. The inspector picks a neighbour by
  name among the UI entities of the scene (with a filter), undoable through `component.set`.
- **Who can take it.** A `UiButton` not disabled, a `UiSlider`, an enabled `UiCheckbox`, an enabled `UiDropdown` or a
  `UiList` (so a `UiTable` and a `UiTree`), unless its `UiFocus` has `focusable` off. While a `UiWindow` is open the
  focus stays in the window drawn last (the HUD's over the scene's), and goes to the widgets behind when it closes.
- **The world waits.** While a `UiWindow` of the scene or of its HUD is shown (a pause menu, an inventory), and on the
  frame whose click closes it, the engine fires no world interaction: no `RaycastDoor` / `RaycastPushWall` built-in
  activation, no `Interaction` trigger callback (`UiInputSystem::isWorldInteractionBlocked`). Scripts reading
  `input.is_action_just_pressed` still see the press; `ui.is_world_blocked()` tells them to ignore it.
- **Starting.** Nothing is focused until a `ui_*` direction or `ui_accept` is pressed: the first press only shows the
  focus, on the widget flagged `UiFocus::initial`, else the first one in hierarchy order. A widget flagged `initial`
  takes the focus, shown, as soon as the scene plays: a menu a gamepad can drive from the first frame.
- **Acting.** `ui_accept` runs the `onClickCallback` of the focused button, toggles a check box and opens the list of a
  drop-down. `ui_left` / `ui_right` change the focused slider by `UiSlider::step` (a twentieth of the range by default)
  and run its callback, unless the `UiFocus` names a neighbour on that side. On a focused tree, `ui_right` unfolds a
  folded node or moves to its first child, `ui_left` folds an unfolded node or moves to its parent. `ui_cancel` closes
  the top window when it is closable. A cancel never starts the navigation, so the `pause` key of a game that shares
  Escape keeps working.
- **Mouse.** The mouse takes the focus where it moves or clicks and hides the highlight (`focusVisible`); the next
  key press shows it again, from the widget under the mouse. A motionless mouse never takes it back.
- **The popup.** A drop-down's list and a menu opened by `ui.open_menu` share one popup per scene (`ui::UiPopup`,
  `Scene::UiInputState::popup`); opening one replaces the open one. While it is open it takes the mouse and the
  navigation before the windows and the widgets: `ui_up` / `ui_down` move the hover over the enabled rows, `ui_accept`
  or a click on an enabled row chooses it, `ui_cancel` or a click outside closes it, and the wheel scrolls it.
  A menu's rows can carry a submenu (`ui::UiMenuRow::items`): the submenus are `UiPopup::submenus` of the root, each
  placed right of its row and flipped left when it does not fit, and `ui_right` (or accept on such a row) opens the
  deepest one, `ui_left` closes it. Hovering a row of a level opens its submenu and closes the deeper ones; a header or
  disabled row is never hovered. Choosing closes the menu first, unless the row is `keepOpen`, after its `checked`
  state is toggled; then a drop-down sets its selection and runs its callback, and a menu calls its Lua function with
  `_menu_index`, `_menu_text`, `_menu_id`, `_menu_path` and `_menu_checked`. The list of a drop-down closes when its
  drop-down is removed, hidden or disabled; a menu has no owner and stays open until it is chosen, closed by
  `ui.close_menu`, or replaced.
- **Look of a menu.** A row with a check state reserves a slot at its left for a filled mark in `checkColor`; a row with
  a submenu shows a `>` at its right end; a header row draws in `headerColor` with a rule under it; `borderColor` with a
  non-zero alpha draws a 1 pixel frame around each level.
- **Look.** A focused button draws as hovered and a frame in the `UiFocus` colour and thickness (default gold, 2
  reference pixels) is drawn just outside it, over the windows, in the HUD pass overlay.
- **Lua.** `ui.set_focus(id)`, `ui.get_focus()`, and `UiFocus::onFocusCallback`, called with `_focused_entity` when the
  widget takes the focus.
- The state (`focus`, `focusInHud`, `focusVisible`, repeat) lives in `Scene::UiInputState`, like the hover state.

## Extracting a canvas

- `hud.extract_canvas` (Scene Hierarchy context menu, [Editor](../editor_console.md#commands)) writes a root canvas and
  its widgets to an `.owlhud`, removes them from the scene and sets the scene's `Hud:` key, as one undo step (a
  `DeleteSubtreeCommand` and a `SetSceneHudCommand` in a group). The file is written when the command is prepared and
  stays after an undo.
- Scene and prefab format 5 drops `RendererTag: ui` from every entity carrying a `Canvas` or a `Ui*` component; no
  shipped `.owl` or `.owlhud` names the `ui` layer (`EngineSceneTemplates.NoShippedWidgetNamesTheUiLayer`).
- The project templates (`empty_2d`, `mixed`, `raycast`) each ship a `huds/gameplay.owlhud`; the menus keep their
  embedded canvas.

## Scroll views and virtualised lists {#scroll-views-and-virtualised-lists}

- **`UiScrollView`.** The children are laid out in the viewport (the rectangle minus the bars the overflow needs),
  shifted by `scrollOffset`, and clipped to it by the same scissor as a window: a click, a hover or the focus reaches
  only what is in view. The content is `contentSize`, or, on an axis left at 0, the extent of the children a
  `UiLayout` of the same widget places (a column of buttons scrolls with no size to write), or else the viewport.
  `HudLayout` keeps the offset inside the content and writes it back to the component.
- **`UiList`.** A model of `itemCount` rows of `rowHeight` and `rowSpacing`, drawn by the pass: only
  `visibleRows` (the rows at least partly in view) are drawn, hit-tested and bound, whatever the count (a 1000-row list
  costs the same as a 10-row one). A row holds a text, a right-aligned detail and an icon (`UiListRow`), filled from
  Lua by `ui.list_set_row`; the engine calls `onBindCallback` once for a row in view that nobody filled
  (`_list_entity`, `_row_index`, 1-based), so a script builds the row it is asked for and nothing else. A row not filled
  shows `Item N`. `ui.list_invalidate` binds the rows in view again after the data changed. There is no row template
  entity: the rows are drawn by the engine, which keeps a row at a few quads.
- **`UiTree`.** A `UiTree` writes its shown nodes into the rows of the `UiList` of its entity (`UiTree::rebuild`): the
  text, the detail, the icon reference and the colour of each node; a row whose icon reference changes drops its
  resolved texture, the draw resolves the new one. `UiTree::updateRow` rewrites one shown row, which
  `ui.set_tree_node` uses to change one node without a rebuild.
- **`UiTable`.** A table over the `UiList` of its entity: the list gives the rows, the scroll and the selection, the table
  a header of weighted columns (`UiTableColumn`), the cells (`rows`) and the sort. `HudLayout` takes `headerHeight` off
  the top of the list viewport (`HudScroll::headerHeight`), so the scroll, the row hit test and the bar work on the
  rows only; the pass draws each row as cells in the columns, then the header above the rows in the sort key (a row
  scrolled under it is hidden). A click on a header toggles the sort of its column and runs `onSortCallback`
  (`_table_entity`, `_sort_column`, `_sort_ascending`); a selection runs `onSelectCallback` with the row of the data
  (`_selected_row`), whatever the sort. `UiList::selectedIndex` is a position of the sorted view; the table maps it to
  the row of the data (`getSelectedRow`) and keeps the selected row selected across a sort. Editor: `table` in the
  palette and in `hud.add_widget`; columns, header, colours and callbacks in the inspector, through `component.set`.
- **Drag and drop.** `UiDragDrop` marks a drag source and a drop target; `UiList::reorderable` lets a row be dragged
  within its list. `UiInputSystem::updatePointer` keeps the drag in `Scene::UiInputState` (`dragDropPending` on a press
  over a source, `dragDropActive` once the mouse moved 6 pixels, the payload, the row picked up). The release drops it on
  the topmost widget under the mouse whose `UiDragDrop` accepts the payload (HUD asset first), else reorders the source
  list when the mouse is on one of its rows. A drag blocks the world (`consuming`); the HUD pass draws the payload in a
  box at the mouse above every window. Editor: `UI Drag Drop` in the Add Component menu, `Reorderable` and `On Reorder` in
  the `UiList` inspector, undoable through `component.set`.
- **`UiPlot`.** Series of `(x, y)` points drawn by the HUD pass over the rectangle of the widget: the plot area is the
  rectangle minus margins for the tick labels and the axis titles; the grid, the axes and the lines are quads turned
  along their segment, the lines clipped to the area (`UiPlot::clipSegment`). The axes follow the points or a fixed range
  (`getRange` widens a flat one); `maxPoints` drops the oldest points of a series. Editor: `plot` in the palette and in
  `hud.add_widget` (a sample line), every field in the inspector, undoable through `component.set`.
- **Previews.** `scene::renderPreview` (`scene/ScenePreview.h`) shows a mesh or a prefab as an image through the render
  target path: the object hangs from a pivot of a rig placed far from the world (`Preview:<name>` entities), a
  non-primary camera framing its bounds (`MeshGeometry` bounds of the meshes of the subtree) carries the `RenderTarget`, a
  point light sits near it. A `UiImage` with a `previewSource` gets a target named `preview_<uuid>` when the scene starts
  (`startImagePreviews`, also for the images of its HUD asset); `ui.set_image_preview` does it at run time. Editor: the
  preview fields are in the `UiImage` inspector.
- **Input.** The wheel scrolls the nearest container above the widget under the mouse that can move (`wheelStep`
  reference pixels per notch; a view that only scrolls sideways takes the vertical wheel); a bar is dragged by its
  thumb and a click on its track brings the thumb there. A click on a list row selects it and runs `onSelectCallback`
  (`_list_entity`, `_selected_index`, 1-based); the hovered row is lit. `UiInputSystem::update` takes the wheel of the
  frame (`Input::readState().wheel` in the runner, ImGui in the editor viewport).
- **Focus.** A list takes the focus like a button: `ui_up` / `ui_down` step the selection (and scroll it into view),
  and past the first or last row the focus moves on to the next widget. A widget scrolled out of a `UiScrollView` stays
  reachable (it is not cut away by a clipping panel): moving the focus to it scrolls the view just enough to show it,
  once per focus change and only while the focus is shown, so the mouse never scrolls by hovering. The built-in
  `ui_scroll` action (right stick, Page Up / Page Down) scrolls the view or list holding the focus.
- **Look.** The bar track and thumb are drawn after the content of the view, over it, with the clip of the view.
- **Saves.** `scrollOffset`, `selectedIndex` and `itemCount` are component fields of the HUD entity, hence saved with
  its widget values; the rows are not, a script binds them again (they are asked for once the list is loaded).
- **Editor.** Scroll View (a panel with a column `UiLayout`) and List are in the HUD editor palette and in
  `hud.add_widget` (`scroll_view`, `list`); every field is in the inspector, undoable through `component.set`, and a
  widget dropped into a scroll view lands in its scrolled content. The gizmo and `keep_bounds` read the parent rectangle
  shifted by the scroll (`HudNode::childArea`). The preview shows `Item N` rows from `itemCount`.

Implementation notes:

- `scene/ui/ScrollMath.h` holds the pure maths (offset clamp, thumb length and position, reveal of a range, geometry of
  the viewport and bars, visible rows, row at a position); `HudLayout` adds a `HudScroll` per container
  (`getScrolls`, `HudNode::scroll`, `scrollOffset`, `scrollAncestor`) that the pass, the input system and Lua read.
- The pass draws the rows of a list in its own scissor (bounds clipped by the ancestors) and the bars of a scroll view
  once its last descendant is drawn.
- A bar is interactive for the hit-test, so it takes the click before the widgets and the world under it.
- Tests: `ScrollMath_test.cpp`, `HudScroll_test.cpp` (layout, clipping, hit-testing through the clip, wheel, bars,
  focus, virtualisation counted in quads), `LuaScrollList_test.cpp`, the `hud.add_widget` and `component.set` cases of
  `CommandRegistry_test.cpp`, bench `hud/frame/1000_row_list`.

## Inventory demo

Collectible objects and an inventory window with slots in the raycast level of `engine_demo/`
(`scenes/raycast_demo.owl`), navigable with the gamepad.

- **Window.** `huds/raycast.owlhud` is the scene's `Hud:` (one HUD per scene): a closable `UiWindow` holding a grid of
  nine `UiButton` slots (a `UiImage` icon and a `UiText` count each, a `UiTooltip` with the item name) and an info
  text. A slot exists per item; its icon and count show once the count is above zero (`ui.set_visible`, `ui.set_text`),
  so no image binding is needed.
- **Opening.** The `inventory` action (Tab, gamepad Y) shows the window and `ui.set_focus` puts the focus on the first
  filled slot; the window then keeps the focus, `ui_*` walk the slots (no wrap), `ui_accept` inspects, `ui_cancel`
  closes (`onCloseCallback`), `onFocusCallback` updates the info text. The player is still while it is open.
- **State.** The inventory is the gamestate keys `inv_<item>` (counts), so a save keeps it; `picked_<tag>` keeps taken items, F6 / F9 quick-save and load slot 2.
- **Journal.** A `UiList` under the info text lists every message of the game (pick-ups, doors, saves), grown by
  `inventory.lua` with `ui.list_set_count`, scrolled to the newest, its rows bound on demand (`onBindCallback`); a
  selected line shows in full in the info text.
- **Scripts.** `pickup.owlvs` (`Trigger.Type=LuaCallback`), `inventory.lua` (window, toast, save keys), `raycast_player.owlvs` (still while the window is open). Scenario
  `test/unit/scenarios/raycast_level.owltest` picks an ammo clip, opens the window, navigates it and takes the elevator.

## Demo HUD rules (DemoHudLayout test)

The Engine Demo HUDs and menu canvases follow one recipe, checked by `DemoHudLayout_test.cpp` for every viewport from
640×360 to 3440×1440 (4:3 to 21:9) and every `ui_scale` from 0.75 to 2:

- Authored for `ui_scale` 1: body text 24 to 30 reference pixels, titles 64 to 72; the player scales them up or down.
- A corner holds one `UiLayout` column or row anchored to it, sized in `ScreenWidth` / `ScreenHeight` ratios, its
  children sized in `ParentWidth` / `ParentHeight` ratios with wrapped `Shrink` text; pixels are kept to a few of
  spacing and padding, so a group never needs more room than its ratio gives it. A square uses `ScreenHeight` for
  both sizes.
- A *top-level widget* is a direct child of a canvas (an entity without `UiRect` is transparent). Two top-level widgets
  must not intersect, whatever they hold; with every hidden widget made visible, that is the worst case (toast, speech and
  buttons shown at once).
- What lives inside a group (a label in its panel, an icon under a count) may overlap on purpose, except the children
  of a `UiLayout`, which must stay inside the content area of their container.
- A popup (a window hidden at start: the information board, the inventory) is compared with the other popups only; a
  modal popup (`UiWindow.modal`, a dialog taking the mouse and the focus while shown) is not compared at all; every
  top-level widget must fit in the viewport.
- Controls are never on screen for good in game: the main menu lists them (the pause leads there), and a level shows
  its own keys in a hint that `controls_hint.owlvs` hides after a few seconds, last in its corner group so that hiding
  it moves nothing.

## Minimap {#minimap}

A minimap is a second camera drawn off-screen and shown by a `UiImage`; nothing is specific to a rendering style.

- **`RenderTarget`** on an entity with a `Camera`: the camera draws the scene into an image of `size` pixels, under the
  name `targetName` (default `minimap`), cleared to `clearColor`; `enabled` off keeps the last image.
- **`UiImage.renderTarget`**: the name of a `RenderTarget` of the scene; the widget shows that image in place of its
  texture.
- **`FollowTarget`**: keeps the camera above the player (`target`, `offset`, `followYaw` to turn with its heading).
- The voxel level (`scenes/voxel_terrain.owl`) holds the entity `MinimapCamera` and shows its image in
  `huds/voxel.owlhud`. See [Scene > RenderTarget](../scene.md#rendertarget).

## World markers {#world-markers}

A marker is an icon and a label drawn in pixels over a world entity, with an arrow on the screen edge when the entity
is out of view; it needs no canvas.

- **`HudMarker`** on a world entity: `icon` (a diamond of `color` without one), `size` in reference pixels, world
  `offset`, `label`, `labelColor`, `fontSize`, `showDistance` (distance to the primary `Player`, else the camera,
  appended as `12m`), `maxDistance` (0 always shows), `offscreenIndicator`, `edgeMargin`, `arrow` (a chevron without a
  texture). A marker hidden by its entity visibility is not drawn.
- **Off-screen indicator**: the marker slides to the screen edge with an arrow pointing at the entity; a point behind
  the camera goes to the edge on the side to turn to.
- **Projection** goes through the render layer the entity is routed to (`RendererTag`, the first layer when untagged):
  `RenderLayer::projectToViewport` projects through the effective view-projection (2D, isometric, voxel, 3D), a
  neutral camera matrix (NDC Y up on every backend), and the raycast layer overrides it with its sprite projection
  (X / Y on the map plane, Z as height above the horizon in cells). `Scene::projectToViewport` is valid during a frame
  only; `scene::ui::placeHudMarker` computes the placement.
- Drawn by the HUD pass under every canvas, scaled like a default canvas (1280×720, scale with height, times the
  `ui_scale` setting), in the editor viewport too.
- Lua: `entity.set_hud_marker_enabled`, `entity.is_hud_marker_enabled`, `entity.set_hud_marker_label`.
- Owl Nest: inspector for every field, **HUD Marker** in Add Component, a flag icon in the Scene Hierarchy.
- Engine Demo: the `ExitElevator` of `scenes/raycast_demo.owl` holds a disabled marker "Exit" with distance; the
  `objective` action (**F** / gamepad Back) shows it for `objective_time` seconds
  (`scripts/raycast/raycast_level.lua`); scenario `test/unit/scenarios/raycast_exit_marker.owltest`.
  See [Scene > HudMarker](../hud-components.md#hudmarker).

## Themes and widget looks {#hud-themes}

A theme gives every HUD and menu of a project one skin, authored in one file.

### Box of a widget

- `component::UiBox` (`scene/component/UiStyle.h`) on `UiPanel`, `UiButton`, `UiSlider`, `UiCheckbox`, `UiDropdown`,
  `UiProgressBar`, `UiList` (rows) and `UiWindow`: corner radius, bottom tint (vertical gradient multiplied with the
  fill), inner border, soft shadow (colour, offset, blur), nine-slice texture and insets. Written under `Box:` only when
  not plain.
- A plain box keeps the flat quad of the quad batch: a HUD without box fields keeps its pixels, and the 500-widget bench
  keeps its path. The top-level `borderColor` / `borderWidth` keys of a `UiPanel` file are ignored (they draw
  nothing); the border is the box's.
- Any other box is one instance of `Renderer2D::drawBox`: `renderer2D/box.slang`, an SDF rounded rectangle in frame
  units (pixels for the HUD), the quad grown by the shadow reach plus one pixel. Fill, gradient, border, nine-slice
  (`SampleLevel` 0, borders kept, middle stretched, insets scaled down when the box is smaller than them) and shadow
  (outside the box only, `smoothstep` over the blur) in one fragment; antialiasing from `fwidth` of the distance.
  Instance data lives in its own storage buffer (`BoxInstance`, 144 bytes), its fragment inputs are flat varyings: no
  new binding, the Renderer2D block is unchanged. Null backend: the batch is counted, nothing drawn.
- Draw order: a box is a fifth run kind (`RunKind::Box`). Equal depths sort by kind, so the HUD pass raises the depth
  of the shapes of a window one step (1/1024 of the layer) each time it switches between flat quads and boxes
  (`ShapeOrder`): the painter's order of a window holds across the two buffers. A canvas holding any rounded box
  draws its flat shapes (plain boxes, images, render targets, scroll bars, list icons; tiled sprites excepted) as
  square boxes (`BoxData::uvRect` carries the frame of a sprite sheet), so its shapes stay one batch.
- A fill (slider, bar) and a title bar lie inside the border, corners following the inner edge; list rows and slider
  handles cast no shadow. The focus frame of a rounded button or slider is a rounded border box.

### Theme asset

- `.owlhudtheme`, root `HudTheme: <name>`, `FormatVersion` 1 (`HudTheme::format()`), `Styles:` a list of maps, each
  holding only the properties it defines. Read with `HudTheme::load` (pack, asset folders, disk), cached by
  `HudThemeLibrary` in the `EngineContext`; Owl Nest replaces the cached theme with the edited one (`set`) for the
  live preview.
- A scene or an `.owlhud` names its theme with a root `HudTheme:` key (an asset reference); nothing falls back to
  the project's `DefaultHudTheme` (`owl_project.yml`, forwarded to `runner.yml`). The exporter packs the theme, its
  nine-slice textures and its fonts (`AssetScanner::scanHudTheme`).
- Widgets reference a style by name (`UiStyleRef`: `style`, `styleOverrides`). Each frame, before the layout, the HUD
  pass writes the defined properties of the style into the widget (`applyHudTheme`): **an override of the widget
  keeps its field; else the style's value wins when the style defines it; else the widget's field stays.** A runtime
  look change goes through `ui.set_style` (a hover state is the style's `hover`), never by writing a styled colour.

| Decision             | Choice                                                                                 |
|----------------------|----------------------------------------------------------------------------------------|
| Where the look lives | On each widget (`UiBox`), so a widget can be rounded without a theme                   |
| Style resolution     | Written into the widget fields each frame: layout, inspector and saves see the values  |
| Precedence           | Override flag > style (when defined) > widget field                                    |
| Style reference      | Per widget component (a button entity names its `UiButton` and its `UiText` styles)    |
| Gradient             | A bottom tint multiplied with the state colour, so hover and press keep their gradient |
| Nine-slice           | In the same shader, tinted by the fill colour; the texture's borders in texture pixels |

### Owl Nest

- `HudThemeDocument`: style list and properties (`gui::component::renderProps(HudStyle&)`, each property behind a
  "defined" box), its own undo history, every edit a `theme.*` command (`theme.create`, `add_style`, `remove_style`,
  `rename_style`, `move_style`, `set_style`, `set_name`) through `DocumentHost::openHudTheme`.
- Widget inspectors: a **Style** picker (styles of the inspected scene's theme), the fields the style sets read only
  behind an override box, a **Box** sub-section. Scene Settings: the theme of the scene or HUD (`scene.set_hud_theme`).
  Project Settings: **Default HUD Theme**. Content Browser: **New HUD Theme**.

### Engine Demo skin

`huds/engine_demo.owlhudtheme`, the project default: warm wood and brass. `panel` (nine-slice board in a brass frame,
`textures/ui/skin_panel.png`), `card` and `hud` (dark translucent, brass border), `button` and `button.danger`
(nine-slice bevelled plaque tinted amber or red, `skin_button.png`), `slot`, `slider`, `bar`, `list`, `window`, and the
text styles `title`, `heading`, `label`, `text`, `hint`. The textures are drawn by `tools/demo/generate_ui_skin.py`.
Every menu (`main_menu`, `settings_menu`, `game_over`, `victory`) and every HUD but `far_orbit.owlhud` follow it; the
sample games name no style: their widgets keep their own look.

## Tests

Layout maths (anchors, pivot, nesting, scale modes), hit-testing and focus order, text layout (pen advance, wrap,
shrink, constant glyph aspect), `.owlhud` round-trip and legacy fixture, sharing between two scenes and across a
transition, Lua lookup, save and load, image tests of one HUD over 2D, raycast, voxel and isometric scenes at three
resolutions, the HUD editor commands, a bench at 500 widgets, and the markers (projection per rendering style, edge placement, round-trip, Lua).
Themes (`HudTheme_test`): file round-trip, unversioned and newer formats, style serialization, precedence on every
widget kind, the theme of a scene and its library, the `HudTheme:` key, the box data (scaled lengths, flipped shadow,
inner fill); `theme.*` and `scene.set_hud_theme` commands, `ui.set_style`, the bench at 500 styled widgets, and the
image tests of the iso town HUD (Vulkan, OpenGL).
