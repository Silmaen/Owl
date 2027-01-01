# HUD Components {#page-hud-components}

[TOC]

The HUD is the 2D interface of a scene: its widgets are UI components, drawn over the world by the HUD pass. This page
describes the HUD asset, the themes and box fields that style the widgets, and every widget component; the other
components are in [Scene and Components](scene.md).

## Layout and drawing

UI elements are drawn by the **HUD pass**, the implicit last pass of the frame, in pixels over every render layer
(`RendererTag` does not route them). A HUD is a tree under a `Canvas` entity; each `UiRect` lives in its parent's
rectangle (nearest ancestor with a `UiRect`, or the screen), in Y-down pixels from the top left. `HudLayout`
(`Scene::getHudLayout`) lays it out once per frame and `UiInputSystem` hit-tests that same layout:

```mermaid
flowchart LR
    S["scene canvases"] --> L["HudLayout<br/>once per frame"]
    H[".owlhud of the scene<br/>HudLibrary, shared"] --> L
    L --> D["HudPass: draw<br/>scene canvases, then the HUD"]
    L --> I["UiInputSystem: hit-test<br/>the HUD first"]
```

Design: [HUD system](design/hud-system.md).

## HUD asset (`.owlhud`) {#hud-asset}

A HUD can live in its own file instead of in each scene: `.owlhud` holds the same entities as a scene under a root
`Hud:` key with its own `FormatVersion`. A scene names it with `Hud: huds/gameplay.owlhud` (nothing: the project's
`DefaultHud`; an empty value: no HUD). `app::EngineContext::getHudLibrary()` loads each file once into a scene shared by
every scene asking for it, so its widget values survive a scene transition; `Scene::onStartRuntime` loads it before the
scripts start, so no `on_create` pays for its fonts against its time quota. The HUD is drawn after, and clicked before,
the scene's own canvases; Lua `ui.find(name)` searches it first and `scene.find_entity` falls back to it. Saves keep
its widget values. Design: [HUD system](design/hud-system.md).

## HUD themes and widget boxes {#scene-hud-themes}

The box of a `UiPanel`, `UiButton`, `UiSlider`, `UiCheckbox`, `UiDropdown`, `UiProgressBar`, `UiList` (its rows) and
`UiWindow` is a `UiBox`, written under a `Box:` map of the widget only when it is not a flat rectangle:

| Field          | Type      | Default        | Description                                                                           |
|----------------|-----------|----------------|---------------------------------------------------------------------------------------|
| `cornerRadius` | `float`   | `0`            | Radius of the rounded corners, in reference pixels (0: square)                        |
| `bottomTint`   | `vec4`    | `(1, 1, 1, 1)` | Multiplied with the fill colour at the bottom edge: a vertical gradient (white: flat) |
| `borderWidth`  | `float`   | `0`            | Border drawn inside the edge, in reference pixels (0: none)                           |
| `borderColor`  | `vec4`    | `(1, 1, 1, 1)` | Colour of the border                                                                  |
| `shadowColor`  | `vec4`    | `(0, 0, 0, 0)` | Soft shadow outside the box (alpha 0: none)                                           |
| `shadowOffset` | `vec2`    | `(0, 4)`       | Offset of the shadow, right and down                                                  |
| `shadowBlur`   | `float`   | `8`            | Softness of the shadow edge                                                           |
| `texture`      | `texture` | none           | Nine-slice background tinted by the fill colour                                       |
| `sliceInsets`  | `vec4`    | `(0, 0, 0, 0)` | Borders of the texture kept unstretched, in texture pixels: left, top, right, bottom  |

A plain box is drawn as a flat quad; any of these fields draws it through the rounded-box shader
(`Renderer2D::drawBox`, `renderer2D/box.slang`). A fill (slider, bar) and a window title bar lie inside the border.

A HUD theme (`.owlhudtheme`, `scene::HudTheme`) holds named styles. Every widget above and `UiText` carry a `style`
(and `styleOverrides`, a list of property names); each frame the HUD pass writes the properties the style defines into
the widget (`scene::applyHudTheme`). **Precedence**: a property listed in `styleOverrides` keeps the widget's value;
else the style's value wins when the style defines it; else the widget's own value stays. A scene or a `.owlhud` names
its theme with a root `HudTheme:` key (nothing: the project's `DefaultHudTheme`; an empty value: none), read once by
`app::EngineContext::getHudThemeLibrary()`. Without a theme, or for a widget naming no style, nothing changes.

| Style key                         | Property       | Sets                                                                                        |
|-----------------------------------|----------------|---------------------------------------------------------------------------------------------|
| `background`                      | `Background`   | Panel background, button normal colour, slider track, bar background, list row, window body |
| `hover`, `pressed`, `disabled`    | same           | Button states; `hover` also the hovered list row                                            |
| `accent`                          | `Accent`       | Slider and bar fill, selected list row, window title bar                                    |
| `secondary`                       | `Secondary`    | Slider handle, alternate list row                                                           |
| `textColor`, `font`, `fontSize`   | same           | `UiText` (also list rows and window titles, but `font`)                                     |
| `outlineColor`, `outlineWidth`    | `Outline`      | Outline of a `UiText`                                                                       |
| `padding`                         | `Padding`      | `UiLayout` padding of a styled panel                                                        |
| `cornerRadius`, `bottomTint`, ... | box properties | The `UiBox` fields above (`CornerRadius`, `Gradient`, `Border`, `Shadow`, `NineSlice`)      |

```yaml
HudTheme: Engine Demo
FormatVersion: 1
Styles:
  - name: button
    background: [0.82, 0.56, 0.27, 1]
    hover: [0.98, 0.74, 0.38, 1]
    cornerRadius: 10
    texture: gid:9bb9af1accef8dc0:textures/ui/skin_button.png
    sliceInsets: [16, 16, 16, 16]
```

Lua `ui.set_style(id, name)` makes every widget of an entity follow a style. Lua `ui.set_color(id, r, g, b, [a])` sets
the main colour of every widget of an entity, with or without a theme (`UiText` colour, `UiPanel` background,
`UiProgressBar` fill, `UiImage` tint): the property joins the overrides of the widget, so a style keeps it. Owl Nest edits a theme in its own tab
([HUD editor > Themes](editor_hud.md#editor-hud-themes)). Design: [HUD system](design/hud-system.md#hud-themes).

## Canvas

| Field                 | Type   | Default           | Description                                                       |
|-----------------------|--------|-------------------|-------------------------------------------------------------------|
| `space`               | `enum` | `ScreenOverlay`   | `ScreenOverlay`                                                   |
| `sortOrder`           | `int`  | `0`               | Canvases draw in ascending order, the last one on top             |
| `referenceResolution` | `vec2` | `(1280, 720)`     | Resolution the widgets are authored at (1280×720 by default)      |
| `scaleMode`           | `enum` | `ScaleWithHeight` | `ConstantPixels`, `ScaleWithHeight` (default), `MatchSmallerSide` |
| `wrapFocus`           | `bool` | `false`           | Keyboard and gamepad focus wraps at the ends of the menu (off)    |

## UiRect

| Field                          | Type    | Default      | Description                                                                       |
|--------------------------------|---------|--------------|-----------------------------------------------------------------------------------|
| `anchorMin`                    | `vec2`  | `(0.5, 0.5)` | Anchor of the top-left corner in the parent, (0, 0) top-left, (1, 1) bottom-right |
| `anchorMax`                    | `vec2`  | `(0.5, 0.5)` | Anchor of the bottom-right corner; distinct from `anchorMin`, the rect stretches  |
| `pivot`                        | `vec2`  | `(0.5, 0.5)` | Point of the rect placed at the anchors plus the offset, (0, 0) top-left          |
| `size`                         | `vec2`  | `(100, 100)` | Reference pixels, added to the span of the anchors                                |
| `anchorOffset` (YAML `offset`) | `vec2`  | `(0, 0)`     | Offset of the pivot from its anchor, positive Y down                              |
| `rotation`                     | `float` | `0`          | Turn about the pivot in radians, counter-clockwise; written when not 0            |

A turned widget (`rotation`, Lua `ui.set_rotation`, **Rotation** in degrees in the inspector) draws its image, panel,
button, bar, text and sprite turned about its pivot, and its children turn with it about the same point: a compass
needle, a dial, a tilted label. A click reaches it where it shows. Windows, lists, scroll views, sliders, plots and
tables are drawn upright, and a clip rectangle stays upright. The layout itself does not change: the anchors and the
size of the children are those of the unturned widget.

The 9 presets (`UiRect::Anchor`, `setAnchor`, `getAnchor`) put both anchors on one point of the parent. Older files
migrate without moving a widget ([Format versions](scene.md#format-versions-and-migrations)).

### Following a world entity or point {#uirect-follow}

In Play, a `UiRect` with a `follow` puts its pivot where the frame draws an entity of the world, or a world point, plus
a screen offset: a label over a craft, a window pinned to a part of a vessel. The point is projected in the HUD pass,
through the camera of the frame and the layer of the entity, from the poses the frame draws (interpolated physics,
the floating origin, a child composed in double from its root), so the widget never shakes against what it follows.
Its children move with it. The HUD editor shows the anchored place. The entity is looked up in the scene drawn under
the HUD, so a widget of an `.owlhud` follows an entity of the scene playing it (`ui.follow` sets it from a script).

| Field           | Type    | Default     | Description                                                               |
|-----------------|---------|-------------|---------------------------------------------------------------------------|
| `target`        | `enum`  | `None`      | `None`, `Entity` or `Point`                                               |
| `entity`        | `UUID`  | `0`         | Entity followed (`Entity`)                                                |
| `offset`        | `vec3`  | `(0, 0, 0)` | Point in the frame of the entity (its rotation and scale apply), or world |
| `screenOffset`  | `vec2`  | `(0, 0)`    | From the projected point to the pivot, in reference pixels, Y down        |
| `hideBehind`    | `bool`  | `true`      | Hide the widget while the point is behind the camera (on by default)      |
| `hideOffscreen` | `bool`  | `false`     | Hide the widget while the point is outside the viewport                   |
| `clampToEdge`   | `bool`  | `false`     | Keep the widget on the screen edge towards the point when out of view     |
| `edgeMargin`    | `float` | `8`         | Distance between a clamped widget and the border, in reference pixels     |

The `follow` map is written only when `target` is not `None`. The same projection is public:
`Scene::worldToViewport` (a point of the scene, an optional camera entity and an entity routing it to a layer) and
`Scene::entityToViewport` (a point in the frame of an entity) give viewport pixels, the depth along the view axis and
whether the point is ahead. Outside the frame they use the primary camera (or the one given) at its pose of now; a camera
with a `RenderTarget` projects into its target, relative to its eye when it is far from the floating origin. Lua:
`scene.world_to_viewport`, `scene.entity_to_viewport`, `scene.points_to_viewport` and `scene.entities_to_viewport`
(batches) take points in scene coordinates, relative to the floating origin; `scene.world_position_to_viewport` and
`scene.world_positions_to_viewport` (`Scene::worldPositionToViewport`) take world positions in double, as
`transform.get_world_position` gives them. A camera carried by a parent, on the ground of a turning planet, is composed
in double too: what it looks at does not shake. Also `ui.follow`, `ui.follow_point`, `ui.unfollow`.

```yaml
UiRect:
  pivot: [0.5, 1]
  size: [150, 28]
  follow:
    target: Entity
    entity: 4500000000000000060
    offset: [0, 0, 0]
    screenOffset: [0, -24]
    hideBehind: true
    hideOffscreen: false
    clampToEdge: false
    edgeMargin: 8
```

## UiText

| Field                 | Type     | Default             | Description                                                         |
|-----------------------|----------|---------------------|---------------------------------------------------------------------|
| `text`                | `string` | `""`                | Display text (UTF-8)                                                |
| `font`                | `string` | none (default font) | Font name (default font when absent)                                |
| `fontSize`            | `float`  | `16`                | Ascender-to-descender height, in pixels                             |
| `color`               | `vec4`   | `(1, 1, 1, 1)`      | Text colour (RGBA)                                                  |
| `horizontalAlignment` | `enum`   | `Left`              | `Left` (default), `Center`, `Right` in the `UiRect`                 |
| `verticalAlignment`   | `enum`   | `Middle`            | `Top`, `Middle` (default), `Bottom`, `Baseline` (first one centred) |
| `wrap`                | `bool`   | `false`             | Break the lines on spaces within the rectangle width                |
| `fit`                 | `enum`   | `Overflow`          | `Overflow` (default), `Clip` at the rectangle, `Shrink` the font    |
| `minFontSize`         | `float`  | `8`                 | Smallest size `Shrink` reaches (8 by default)                       |
| `kerning`             | `float`  | `0`                 | Extra advance between glyphs, in ems (0.08: 8 % of the size)        |
| `lineSpacing`         | `float`  | `0`                 | Extra space between lines, in ems (fractions of the size)           |
| `outlineWidth`        | `float`  | `0`                 | Outline reach in reference pixels; absent or `0`: none              |
| `outlineColor`        | `vec4`   | `(0, 0, 0, 1)`      | Outline colour (black by default), written with the width           |
| `backgroundColor`     | `vec4`   | `(0, 0, 0, 0)`      | Box behind the text block; absent or alpha `0`: none                |
| `backgroundPadding`   | `float`  | `4`                 | Margin of the box around the text block, in pixels (4 by default)   |
| `markup`              | `bool`   | `false`             | Read the markup of the text: styles, icons, links (below)           |

With `markup`, tags in angle brackets style the text: `<b>…</b>` bold, `<i>…</i>` italic, `<color=#rrggbb>…</color>`
(also `#rrggbbaa` or `r,g,b[,a]` from 0 to 1, nested), `<icon=textures/coin.png>` an inline image about one em wide, and
`<link=key>…</link>` a link: a click on it calls `on_text_link(id, key)` in the text's script, the HUD script, the scene
script or a mod script. `<<` writes one `<`; an unknown tag stays as text.

Glyphs keep the font aspect; the rectangle drives wrap, alignment and fit. `fontSize` is the ascender-to-descender
height of the font. Files of format 2 or older read it as the ink height of the string, so their texts draw smaller.

## UiImage

| Field                        | Type     | Default        | Description                                                                                                         |
|------------------------------|----------|----------------|---------------------------------------------------------------------------------------------------------------------|
| `texture`                    | `string` | none           | Texture file path                                                                                                   |
| `tint`                       | `vec4`   | `(1, 1, 1, 1)` | Tint colour multiplier                                                                                              |
| `renderTarget`               | `string` | `""`           | Name of a [`RenderTarget`](scene.md#rendertarget) of the scene shown in place of the texture; empty for the texture |
| `previewSource`              | `string` | `""`           | Mesh (`.glb`, `.gltf`, `.obj`) or prefab (`.owlprefab`) shown as a thumbnail ([preview](#preview))                  |
| `previewSize`                | `vec2`   | `(128, 128)`   | Size of the thumbnail, in pixels                                                                                    |
| `previewPitch`, `previewYaw` | `float`  | `-0.4`, `0.6`  | Rotation of the object, in radians                                                                                  |
| `columns`                    | `uint`   | `1`            | Columns of the sprite sheet grid of the texture (1, the default, shows the whole texture)                           |
| `rows`                       | `uint`   | `1`            | Rows of the sprite sheet grid                                                                                       |
| `frame`                      | `uint`   | `0`            | Frame of the grid shown, row-major from the top left (Lua `ui.set_image_frame`)                                     |

### Preview {#preview}

A `UiImage` that names a `previewSource` shows that mesh or prefab as a thumbnail (an item, a unit, a building). When the
scene starts to play, the engine builds a small rig far from the world (a pivot turning the object, a camera framing it
to fill the image, a light), whose camera carries a `RenderTarget` named `preview_<entity uuid>` that the image shows. The
scene needs the renderer layer that draws meshes. Its camera draws `OnRequest`: the picture is redrawn when the preview
turns, and each frame only when the source moves by itself (a prefab with an `Animator`, an `AnimatedSpriteRenderer`,
a `ParticleEmitter`, a script, a spin or a trail). The rigs sit side by side, each in the first free place.
`scene::renderPreview` does the same from C++ and `scene.render_preview` or `ui.set_image_preview` from Lua; calling them
again with the same source only turns the object.

## UiPanel

| Field             | Type   | Default                | Description                                      |
|-------------------|--------|------------------------|--------------------------------------------------|
| `backgroundColor` | `vec4` | `(0.2, 0.2, 0.2, 0.8)` | Background colour                                |
| `clipChildren`    | `bool` | `false`                | Cut the descendants at the panel edges (scissor) |
| `Box`             | `map`  | flat                   | Corners, gradient, border, shadow, nine-slice    |
| `style`           | `str`  | none                   | Style of the HUD theme the panel follows         |

## UiButton

| Field             | Type     | Default                   | Description                                |
|-------------------|----------|---------------------------|--------------------------------------------|
| `normalColor`     | `vec4`   | `(0.3, 0.3, 0.3, 1)`      | Default background colour                  |
| `hoverColor`      | `vec4`   | `(0.4, 0.4, 0.4, 1)`      | Colour when hovered                        |
| `pressedColor`    | `vec4`   | `(0.2, 0.2, 0.2, 1)`      | Colour when pressed                        |
| `disabledColor`   | `vec4`   | `(0.15, 0.15, 0.15, 0.5)` | Colour when not interactive                |
| `onClickCallback` | `string` | `""`                      | Lua callback on click                      |
| `clickSound`      | `string` | `""`                      | Sound or cue played on click (empty: none) |

The text of a button is a `UiText` on the same entity.

## UiSlider

| Field        | Type     | Default | Description                                                                                 |
|--------------|----------|---------|---------------------------------------------------------------------------------------------|
| `value`      | `float`  | `0`     | Current value                                                                               |
| `minValue`   | `float`  | `0`     | Minimum value                                                                               |
| `maxValue`   | `float`  | `1`     | Maximum value                                                                               |
| `step`       | `float`  | `0`     | Change per `ui_left` / `ui_right` press when focused (0: a twentieth of the range)          |
| `clickSound` | `string` | `""`    | Sound or cue played at each step of the value (a drag: once per notch crossed; empty: none) |

## UiCheckbox {#uicheckbox-component}

A box with a label, checked or unchecked by a click or by `ui_accept` while it is focused. With a `group` it is a radio
button: checking it unchecks the other check boxes of the same group in the scene, and clicking a checked radio button
leaves it checked. The callback runs when the player changes the state; `ui.set_checked` does not run it. A disabled box
takes no click and no focus ([HUD system](design/hud-system.md#focus-navigation)). Lua: `ui.set_text` sets the label,
`ui.set_checked(id, checked)` and `ui.is_checked(id)` read and write the state.

| Field              | Type         | Default               | Description                                                                       |
|--------------------|--------------|-----------------------|-----------------------------------------------------------------------------------|
| `label`            | `string`     | `""`                  | Text shown right of the box                                                       |
| `checked`          | `bool`       | `false`               | Whether the box is checked                                                        |
| `enabled`          | `bool`       | `true`                | Whether the box takes clicks and the focus                                        |
| `group`            | `string`     | `""`                  | Radio group name (empty: an independent check box)                                |
| `boxSize`          | `float`      | `18`                  | Side of the box, in reference pixels                                              |
| `spacing`          | `float`      | `8`                   | Gap between the box and the label, in reference pixels                            |
| `fontSize`         | `float`      | `14`                  | Font size of the label, in reference pixels                                       |
| `boxColor`         | `vec4`       | `(0.2, 0.2, 0.2, 1)`  | Colour of the box when unchecked                                                  |
| `hoverColor`       | `vec4`       | `(0.3, 0.3, 0.3, 1)`  | Colour of the unchecked box under the mouse                                       |
| `checkedColor`     | `vec4`       | `(0.2, 0.45, 0.8, 1)` | Colour of the checked box                                                         |
| `markColor`        | `vec4`       | `(1, 1, 1, 1)`        | Colour of the mark inside a checked box                                           |
| `textColor`        | `vec4`       | `(1, 1, 1, 1)`        | Colour of the label                                                               |
| `disabledTint`     | `vec4`       | `(0.5, 0.5, 0.5, 1)`  | Multiplier of the box and label colours while disabled                            |
| `box`              | `UiBox`      | flat                  | Look of the box (see [HUD themes and widget boxes](#scene-hud-themes))            |
| `style`            | `UiStyleRef` | none                  | Style of the HUD theme the widget follows                                         |
| `onChangeCallback` | `string`     | `""`                  | Lua function run when the state changes (`_checkbox_entity`, `_checkbox_checked`) |

## UiDropdown {#uidropdown-component}

A box showing the selected option, or the placeholder, with a mark pointing down. A click or `ui_accept` on the focused
box opens its list under it, or above it when there is no room, with the selected option highlighted. Choosing a row
selects it and runs the callback; choosing the selected row runs nothing. A click outside the list or `ui_cancel` closes
it without a choice. The list is the popup shared with `ui.open_menu`
([HUD system](design/hud-system.md#focus-navigation)), as wide as its rows or the width of its menu row (see
[Scripting](scripting.md)). The selection is 0-based in the component and 1-based in Lua.
Lua: `ui.get_dropdown_index(id)` and `ui.set_dropdown_index(id, index)` (1-based, 0 for none; the callback does not
run), `ui.set_dropdown_options(id, options)` replaces the options and drops a selection past the end, and
`ui.is_dropdown_open([id])` tells whether a list is open (that drop-down's, or any drop-down's without an id).

| Field              | Type         | Default                    | Description                                                                                     |
|--------------------|--------------|----------------------------|-------------------------------------------------------------------------------------------------|
| `options`          | `list`       | `[]`                       | Texts of the options, in order                                                                  |
| `selectedIndex`    | `int`        | `-1`                       | Selected option, 0-based (-1 for none)                                                          |
| `placeholder`      | `string`     | `"Select..."`              | Text shown when no option is selected                                                           |
| `enabled`          | `bool`       | `true`                     | Whether the drop-down takes clicks and the focus                                                |
| `maxVisible`       | `int`        | `8`                        | Options shown at once; the list scrolls past them                                               |
| `fontSize`         | `float`      | `14`                       | Font size of the texts, in reference pixels                                                     |
| `backgroundColor`  | `vec4`       | `(0.2, 0.2, 0.2, 1)`       | Colour of the box                                                                               |
| `hoverColor`       | `vec4`       | `(0.3, 0.3, 0.3, 1)`       | Colour of the box under the mouse                                                               |
| `textColor`        | `vec4`       | `(1, 1, 1, 1)`             | Colour of the selected text and of the mark                                                     |
| `listColor`        | `vec4`       | `(0.12, 0.12, 0.14, 0.98)` | Background of the list                                                                          |
| `listHoverColor`   | `vec4`       | `(0.2, 0.36, 0.62, 1)`     | Colour of the row under the mouse or the keyboard                                               |
| `disabledTint`     | `vec4`       | `(0.5, 0.5, 0.5, 1)`       | Multiplier of the box and text colours while disabled                                           |
| `box`              | `UiBox`      | flat                       | Look of the box (see [HUD themes and widget boxes](#scene-hud-themes))                          |
| `style`            | `UiStyleRef` | none                       | Style of the HUD theme the widget follows                                                       |
| `onChangeCallback` | `string`     | `""`                       | Lua function run when a row is chosen (`_dropdown_entity`, `_dropdown_index`, `_dropdown_text`) |

## UiProgressBar

| Field             | Type    | Default              | Description                                                                                          |
|-------------------|---------|----------------------|------------------------------------------------------------------------------------------------------|
| `value`           | `float` | `0.5`                | Current value (0–1)                                                                                  |
| `backgroundColor` | `vec4`  | `(0.2, 0.2, 0.2, 1)` | Track colour                                                                                         |
| `fillColor`       | `vec4`  | `(0.3, 0.7, 0.3, 1)` | Fill bar colour                                                                                      |
| `shape`           | enum    | `Bar`                | `Bar`: a bar filled from a side, or `Radial`: an arc of the largest circle in the rectangle (no box) |
| `direction`       | enum    | `Right`              | `Right`, `Left`, `Up` or `Down`: the way a bar fills                                                 |
| `startAngle`      | `float` | `-135`               | Angle of an empty radial gauge, in degrees clockwise from the top                                    |
| `endAngle`        | `float` | `135`                | Angle of a full one; below `startAngle` it fills anticlockwise, 360 degrees apart make a ring        |
| `innerRadius`     | `float` | `0.75`               | Radius of the hole of a radial gauge, as a share of its radius (0: a pie)                            |

## UiWindow

A panel with a title bar, drawn as a batch of its own over the windows before it. Its `UiRect` includes the bar; the
children are laid out in the area under it and clipped to it. A window stays inside the screen, blocks the mouse for
the widgets and the world under it, comes to the front when clicked (it becomes the last child of its parent), moves
with its title bar and hides itself with the close button (`Visibility`; `ui.set_visible` shows it again). A modal
window is a dialog: while it is shown, the focus stays in it and the mouse reaches nothing outside it, the other
windows included.

| Field                | Type        | Default                    | Description                                                                                    |
|----------------------|-------------|----------------------------|------------------------------------------------------------------------------------------------|
| `title`              | `string`    | `"Window"`                 | Text of the title bar                                                                          |
| `titleBarHeight`     | `float`     | `24`                       | Height of the bar, in reference pixels                                                         |
| `titleFontSize`      | `float`     | `14`                       | Font size of the title                                                                         |
| `bodyColor`          | `vec4`      | `(0.12, 0.13, 0.16, 0.95)` | Colour of the body                                                                             |
| `titleColor`         | `vec4`      | `(0.2, 0.3, 0.5, 1)`       | Colour of the title bar                                                                        |
| `titleTextColor`     | `vec4`      | `(1, 1, 1, 1)`             | Colour of the title and of the close mark                                                      |
| `closeColor`         | `vec4`      | `(0.65, 0.18, 0.18, 1)`    | Colour behind the close mark; transparent for the mark alone                                   |
| `closeHoverColor`    | `vec4`      | `(0.82, 0.25, 0.25, 1)`    | Colour behind the close mark while the mouse is over it                                        |
| `closeIcon`          | `Texture2D` | none                       | Texture drawn on the close button in `titleTextColor`; empty for a cross                       |
| `foldColor`          | `vec4`      | `(0, 0, 0, 0)`             | Colour behind the fold mark; transparent for the mark alone                                    |
| `foldHoverColor`     | `vec4`      | `(1, 1, 1, 0.15)`          | Colour behind the fold mark while the mouse is over it                                         |
| `foldIcon`           | `Texture2D` | none                       | Texture drawn on the fold button of an open window in `titleTextColor`; empty for a minus sign |
| `unfoldIcon`         | `Texture2D` | none                       | Texture drawn on the fold button of a folded window in `titleTextColor`; empty for a plus sign |
| `draggable`          | `bool`      | `true`                     | The title bar drags the window                                                                 |
| `closable`           | `bool`      | `true`                     | Show the close button                                                                          |
| `resizable`          | `bool`      | `false`                    | A grip in the bottom-right corner resizes the window, its top-left corner in place             |
| `minSize`            | `vec2`      | `(120, 60)`                | Smallest size the grip gives, in reference pixels                                              |
| `collapsible`        | `bool`      | `false`                    | Show the button folding the window to its bar                                                  |
| `collapsed`          | `bool`      | `false`                    | Folded: only the bar shows (the editor shows the window open)                                  |
| `modal`              | `bool`      | `false`                    | While shown, keep the focus and the mouse in it                                                |
| `onCloseCallback`    | `string`    | `""`                       | Lua function called when the close button is hit                                               |
| `onMoveCallback`     | `string`    | `""`                       | Lua function called when a drag of the bar ends                                                |
| `onResizeCallback`   | `string`    | `""`                       | Lua function called when a drag of the grip ends                                               |
| `onCollapseCallback` | `string`    | `""`                       | Lua function called when the fold button is hit                                                |

The move, resize and collapse callbacks read `_window_entity`, `_window_x`, `_window_y`, `_window_width`,
`_window_height` (as `ui.set_offset` and `ui.set_size` take them, so a script saves them and puts the window back) and
`_window_collapsed`. `ui.set_window_collapsed` folds a window from a script.

## UiLayout

Arranges the children that carry a `UiRect` in hierarchy order, inside the content area of the widget (under the
title bar for a `UiWindow`) minus `padding`. Each child keeps the `size` of its own `UiRect`; its anchors and offset
do not apply, and a hidden child takes no room.

| Field         | Type    | Default  | Description                                                              |
|---------------|---------|----------|--------------------------------------------------------------------------|
| `arrangement` | `enum`  | `Column` | `Row`, `Column` or `Grid`                                                |
| `crossAlign`  | `enum`  | `Start`  | `Start`, `Center` or `End` across the direction (in the cell for a grid) |
| `spacing`     | `float` | `4`      | Space between two children, in reference pixels                          |
| `padding`     | `float` | `4`      | Space between the content area and the children                          |
| `columns`     | `uint`  | `2`      | Cells per line of a grid                                                 |
| `cellSize`    | `vec2`  | `(0, 0)` | Size of a grid cell; 0 on an axis takes the largest child                |

## UiTooltip

Shown near the mouse once the widget, or a descendant without a tooltip of its own, has been hovered for `delay`
seconds; hidden while the button is pressed. Sized to its text, kept inside the screen, drawn over every window.

| Field             | Type     | Default                    | Description                            |
|-------------------|----------|----------------------------|----------------------------------------|
| `text`            | `string` | `""`                       | Text (line feeds allowed)              |
| `delay`           | `float`  | `0.5`                      | Hover time before it shows, in seconds |
| `fontSize`        | `float`  | `14`                       | Font size, in reference pixels         |
| `padding`         | `float`  | `4`                        | Space between the text and the border  |
| `offset`          | `vec2`   | `(14, 18)`                 | Offset of the box from the mouse       |
| `backgroundColor` | `vec4`   | `(0.05, 0.05, 0.07, 0.95)` | Colour of the box                      |
| `textColor`       | `vec4`   | `(1, 1, 1, 1)`             | Colour of the text                     |

## UiToolCursor

A sprite following the mouse over the HUD while a construction tool is active, pairing with the tile highlight of the
isometric layer, or the object in hand of an adventure game. It needs no `UiRect`; the first active one is drawn last,
in play only. Lua `ui.set_tool_cursor`; `input.set_cursor_visible(false)` hides the system cursor under it
(`window::CursorMode::Hidden`, `Scene::wantsCursorHidden`), in Owl Nest only while the mouse is over the game viewport,
shown again when the play stops.

| Field     | Type      | Default        | Description                                                           |
|-----------|-----------|----------------|-----------------------------------------------------------------------|
| `texture` | `texture` | none           | Sprite                                                                |
| `tint`    | `vec4`    | `(1, 1, 1, 1)` | Colour multiplied with the texture                                    |
| `size`    | `vec2`    | `(32, 32)`     | Size in reference pixels                                              |
| `hotspot` | `vec2`    | `(0.5, 0.5)`   | Point of the sprite on the mouse ((0,0) top-left, (1,1) bottom-right) |
| `active`  | `bool`    | `false`        | Whether it is drawn                                                   |

## UiFocus

Optional: a `UiButton` (not disabled), a `UiSlider`, an enabled `UiCheckbox`, an enabled `UiDropdown` or a `UiList` (so
a `UiTable` or a `UiTree`) already takes part in the keyboard and gamepad navigation
([HUD system](design/hud-system.md#focus-navigation)); this component tunes it. A neighbour is the UUID of another
widget among the focusable widgets of the scene and its HUD (remapped to the copies when a subtree is duplicated or a
prefab instantiated).

| Field                | Type     | Default             | Description                                                             |
|----------------------|----------|---------------------|-------------------------------------------------------------------------|
| `focusable`          | `bool`   | `true`              | Whether the widget can take the focus                                   |
| `initial`            | `bool`   | `false`             | Takes the focus, shown, as soon as the scene plays                      |
| `up`                 | `uuid`   | `0`                 | Widget `ui_up` goes to (0: the nearest one above)                       |
| `down`               | `uuid`   | `0`                 | Widget `ui_down` goes to (0: the nearest one below)                     |
| `left`               | `uuid`   | `0`                 | Widget `ui_left` goes to (0: the nearest one on the left)               |
| `right`              | `uuid`   | `0`                 | Widget `ui_right` goes to (0: the nearest one on the right)             |
| `onFocusCallback`    | `string` | `""`                | Lua function called when the widget takes the focus (`_focused_entity`) |
| `highlightColor`     | `vec4`   | `(1, 0.82, 0.2, 1)` | Colour of the frame drawn around the focused widget                     |
| `highlightThickness` | `float`  | `2`                 | Thickness of the frame, in reference pixels                             |

## UiScrollView

Shows a window of a content larger than the widget: the children are laid out in the viewport (the rectangle minus the
bars), shifted by `scrollOffset` and clipped to it. The content is `contentSize`, or, on an axis at 0, the extent of the
children a `UiLayout` of the same widget places, else the viewport. The offset is kept inside the content when the HUD
is laid out. Wheel, bars, `ui_scroll` and the focus scroll it, Lua `ui.scroll_get` / `ui.scroll_set`
([HUD system](design/hud-system.md#scroll-views-and-virtualised-lists)).

| Field            | Type    | Default           | Description                                                                   |
|------------------|---------|-------------------|-------------------------------------------------------------------------------|
| `vertical`       | `bool`  | `true`            | Scrolls up and down                                                           |
| `horizontal`     | `bool`  | `false`           | Scrolls left and right                                                        |
| `contentSize`    | `vec2`  | `(0, 0)`          | Size of the content in reference pixels; 0 on an axis takes the layout extent |
| `scrollOffset`   | `vec2`  | `(0, 0)`          | Distance scrolled, in reference pixels                                        |
| `wheelStep`      | `float` | `48`              | Scroll distance of a wheel notch, in reference pixels                         |
| `showScrollBar`  | `bool`  | `true`            | Draw the bars (they take room) when the content overflows                     |
| `scrollBarWidth` | `float` | `8`               | Thickness of a bar, in reference pixels                                       |
| `trackColor`     | `vec4`  | `(1, 1, 1, 0.08)` | Colour of the bar track                                                       |
| `thumbColor`     | `vec4`  | `(1, 1, 1, 0.45)` | Colour of the bar thumb                                                       |

## UiList

A virtualised vertical list: a model of `itemCount` rows of which only those in view are drawn and bound, whatever the
count. A script gives the count (`ui.list_set_count`) and fills the rows in view in `onBindCallback`
(`ui.list_set_row(list, _row_index, text, detail, icon, icon_frame, icon_color)`); a row not filled shows `Item N`. The
icons are cut from the sprite sheet grid of the list, `iconColumns` by `iconRows` (1 by 1 for the whole texture): the
frame of a row picks a cell (0-based, row-major from the top left) and its colour tints it. A click or `ui_up` /
`ui_down` on the focused list selects a row and runs `onSelectCallback`. Rows and indices are 1-based in Lua, 0-based
in the file.

| Field               | Type     | Default                    | Description                                                                        |
|---------------------|----------|----------------------------|------------------------------------------------------------------------------------|
| `itemCount`         | `uint`   | `0`                        | Number of rows of the model                                                        |
| `rowHeight`         | `float`  | `28`                       | Height of a row, in reference pixels                                               |
| `rowSpacing`        | `float`  | `2`                        | Space between two rows                                                             |
| `selectedIndex`     | `int`    | `-1`                       | Selected row (-1 for none)                                                         |
| `scrollOffset`      | `float`  | `0`                        | Distance scrolled, in reference pixels                                             |
| `wheelStep`         | `float`  | `56`                       | Scroll distance of a wheel notch                                                   |
| `fontSize`          | `float`  | `14`                       | Font size of the row texts                                                         |
| `rowColor`          | `vec4`   | `(0.16, 0.17, 0.21, 0.95)` | Colour of the rows                                                                 |
| `rowAltColor`       | `vec4`   | `(0.19, 0.20, 0.25, 0.95)` | Colour of every other row                                                          |
| `hoverColor`        | `vec4`   | `(0.26, 0.30, 0.40, 1)`    | Colour of the row under the mouse                                                  |
| `selectedColor`     | `vec4`   | `(0.20, 0.36, 0.62, 1)`    | Colour of the selected row                                                         |
| `textColor`         | `vec4`   | `(1, 1, 1, 1)`             | Colour of the texts                                                                |
| `iconColumns`       | `uint`   | `1`                        | Columns of the sprite sheet grid the row icons are cut from (1: the whole texture) |
| `iconRows`          | `uint`   | `1`                        | Rows of the sprite sheet grid the row icons are cut from (1: the whole texture)    |
| `showScrollBar`     | `bool`   | `true`                     | Draw the bar (it takes room) when the rows overflow                                |
| `scrollBarWidth`    | `float`  | `8`                        | Thickness of the bar, in reference pixels                                          |
| `trackColor`        | `vec4`   | `(1, 1, 1, 0.08)`          | Colour of the bar track                                                            |
| `thumbColor`        | `vec4`   | `(1, 1, 1, 0.45)`          | Colour of the bar thumb                                                            |
| `onSelectCallback`  | `string` | `""`                       | Lua function called when the selection changes (`_selected_index`)                 |
| `onBindCallback`    | `string` | `""`                       | Lua function called once for a row in view not filled (`_row_index`)               |
| `reorderable`       | `bool`   | `false`                    | A row dragged onto another row of the list moves there                             |
| `onReorderCallback` | `string` | `""`                       | Lua function called after a row moved (`_from_index`, `_to_index`)                 |

## UiTable

A table over a `UiList` of the same entity (adding a `UiTable` adds the list, which carries the rows: height, spacing,
scrolling, colours, bar and selection). A header of columns sits above the rows; a click on a header sorts by its
column (ascending, then descending), a click on a row selects it. The table holds the cells: a script fills them
(`ui.table_set_rows`) and a scene may ship some. Numbers sort as numbers, any other text without regard to case. A
column is `{title, weight, alignment, sortable}`; its `weight` is its share of the width. Rows, columns and indices are
1-based in Lua, 0-based in the file.

| Field              | Type     | Default                               | Description                                                                 |
|--------------------|----------|---------------------------------------|-----------------------------------------------------------------------------|
| `columns`          | `list`   | `Name` (weight 2), `Value` (weight 1) | `{title, weight, alignment (Left, Center, Right), sortable}` of each column |
| `headerHeight`     | `float`  | `28`                                  | Height of the header, in reference pixels                                   |
| `headerColor`      | `vec4`   | `(0.10, 0.11, 0.15, 1)`               | Colour of the header                                                        |
| `headerTextColor`  | `vec4`   | `(0.85, 0.88, 0.95, 1)`               | Colour of the header texts                                                  |
| `gridColor`        | `vec4`   | `(1, 1, 1, 0.08)`                     | Colour of the lines between the columns                                     |
| `sortColumn`       | `int`    | `-1`                                  | Column the rows are sorted by (-1 keeps the order of the data)              |
| `sortAscending`    | `bool`   | `true`                                | Direction of the sort                                                       |
| `onSortCallback`   | `string` | `""`                                  | Lua function run after a header click (`_sort_column`, `_sort_ascending`)   |
| `onSelectCallback` | `string` | `""`                                  | Lua function run when the selection changes (`_selected_row`)               |
| `rows`             | `list`   | `[]`                                  | The cells, one list of texts per row, in the order of the data              |

## UiTree {#uitree-component}

A tree drawn as a list. The entity holds a `UiList` next to the `UiTree` (added with it): the list draws the rows,
scrolls, selects and takes the focus. The nodes are flat, in display order; the parent of a node is the closest previous
node of lower depth. A node with children shows an arrow: a click on it folds or unfolds the node. Rows are the shown
nodes only, the descendants of a folded node are skipped. On the focused tree, `ui_right` unfolds a folded node or, when
it is unfolded, selects its first child; `ui_left` folds an unfolded node or, when it has no children to fold, selects
its parent ([HUD system](design/hud-system.md#focus-navigation)). A selection hidden by a fold moves to its nearest
shown ancestor. Each row shows the text of its node, an optional right-aligned `detail`, an optional `icon` at its left
and an optional `color` for its text (the list's text colour when none); `rebuild` writes them into the rows, so they
follow their node through a fold. The icon is a cell of the sprite sheet grid of the list (`iconFrame`, 0-based), tinted
by `iconColor` (white when none). Lua: `ui.set_tree(id, nodes)` takes `{text, depth, expanded, detail, icon, icon_frame, icon_color, color}`
tables (`color` is `{r, g, b[, a]}`) and keeps the selected node number (1-based index in the list given), or its
closest shown ancestor when that node is folded away; `ui.set_tree_node(id, node, fields)` changes the `text`,
`detail`, `icon`, `icon_frame`, `icon_color` or `color` of one node and only them, and its row in place; `ui.set_tree_expanded`,
`ui.is_tree_expanded`, `ui.get_tree_selected` and `ui.set_tree_selected` (1-based, 0 for none) complete it. The
callbacks do not run on a script change.

| Field              | Type     | Default                 | Description                                                                                                                |
|--------------------|----------|-------------------------|----------------------------------------------------------------------------------------------------------------------------|
| `nodes`            | `list`   | `[]`                    | The nodes in display order, each `{text, depth, expanded, detail, icon, iconFrame, iconColor, color}` (depth 0 for a root) |
| `indent`           | `float`  | `16`                    | Indentation of one level, in reference pixels                                                                              |
| `arrowColor`       | `vec4`   | `(0.85, 0.88, 0.95, 1)` | Colour of the arrow of a node with children                                                                                |
| `onToggleCallback` | `string` | `""`                    | Lua function run when an arrow folds or unfolds a node (`_tree_entity`, `_tree_node`, `_tree_expanded`)                    |

## UiDragDrop

Drag and drop between HUD elements: a widget the mouse picks up (`dragSource`), one that receives what is dropped on
it (`dropTarget`), or both. A press on a source followed by a move of a few pixels starts a drag, and the HUD draws the
`payload` at the mouse until the button goes up. Released over a target that `accepts` the payload, the target's
`onDropCallback` runs and reads `_drop_source`, `_drop_target`, `_drop_payload`, `_drag_row` (the row of the source list
picked up, 1-based, 0 without one) and `_drop_row` (the row of the target list under the mouse, 0 without one). A
`UiList` with `reorderable` set moves a row dragged onto another row of the same list (a `UiTable` moves its data when
it is not sorted) and runs `onReorderCallback` (`_list_entity`, `_from_index`, `_to_index`); the list may also be a
drag source, to drag its rows onto other widgets.

| Field            | Type     | Default                  | Description                                                                      |
|------------------|----------|--------------------------|----------------------------------------------------------------------------------|
| `dragSource`     | `bool`   | `false`                  | The mouse can pick the widget up (the row under the mouse for a list)            |
| `dropTarget`     | `bool`   | `false`                  | Something dragged can be dropped on the widget                                   |
| `payload`        | `string` | `""`                     | Text a drag from the widget carries and draws at the mouse (its name when empty) |
| `accepts`        | `string` | `""`                     | Payload a target takes (empty takes every payload)                               |
| `onDropCallback` | `string` | `""`                     | Lua function called on a target after a drop (`_drop_*`, `_drag_row`)            |
| `ghostColor`     | `vec4`   | `(0.2, 0.36, 0.62, 0.9)` | Colour of the box drawn at the mouse during a drag                               |

## UiPlot

Line series over axes: a background, a grid and tick labels on both axes, the lines (clipped to the axes, so a fixed
range may cut them) and a legend. A script fills it (`ui.plot_add_series`, `ui.plot_set_points`, `ui.plot_add_point`),
a scene may ship some series. With `maxPoints` a value added each frame draws a scrolling curve. A degenerate or empty
range is widened so the axes always have a length.

| Field                    | Type     | Default                                    | Description                                                                          |
|--------------------------|----------|--------------------------------------------|--------------------------------------------------------------------------------------|
| `series`                 | `list`   | `[]`                                       | `{name, color, width, points}` of each line, the points a flat list `x1, y1, x2, y2` |
| `autoRange`              | `bool`   | `true`                                     | The axes follow the points; off, `xRange` and `yRange` frame the plot                |
| `xRange`, `yRange`       | `vec2`   | `(0, 10)`, `(0, 1)`                        | Range of each axis when `autoRange` is off                                           |
| `xTicks`, `yTicks`       | `uint`   | `5`, `4`                                   | Labelled intervals of each axis                                                      |
| `xLabel`, `yLabel`       | `string` | `""`, `""`                                 | Titles of the axes (empty for none)                                                  |
| `fontSize`               | `float`  | `12`                                       | Font size of the labels, in reference pixels                                         |
| `showGrid`, `showLegend` | `bool`   | `true`, `true`                             | Draw the grid lines and the legend of the lines                                      |
| `maxPoints`              | `uint`   | `0`                                        | Points kept per line, the oldest dropped first (0 keeps them all)                    |
| `backgroundColor`        | `vec4`   | `(0.09, 0.10, 0.13, 0.95)`                 | Colour of the background                                                             |
| `axisColor`, `gridColor` | `vec4`   | `(0.75, 0.78, 0.85, 1)`, `(1, 1, 1, 0.10)` | Colour of the axes and of the grid lines                                             |
| `textColor`              | `vec4`   | `(0.85, 0.88, 0.95, 1)`                    | Colour of the labels and of the legend                                               |

## UiLine {#uiline}

A polyline drawn by the HUD pass: links and arrows between widgets, a leader line from a window to a part of a vessel.
Its points are in reference pixels from the top-left corner of its `UiRect` (fractions of its size with `normalized`),
so the line moves, scales and turns with its widget. A solid line has square caps; a dashed one runs its pattern on
across the corners. Either end may attach to another widget of the same HUD (a point of its laid out rectangle) or to
an entity of the world (a point of its frame, projected as a [UiRect follow](#uirect-follow)): it replaces the first or
the last point, or is added when the line has fewer than two, and follows its target every frame without a script. A
line whose attached end cannot be placed (a hidden widget, an entity behind the camera) is not drawn.

| Field                     | Type    | Default                                                             | Description                                                                   |
|---------------------------|---------|---------------------------------------------------------------------|-------------------------------------------------------------------------------|
| `points`                  | `list`  | `[]`                                                                | Flat list `x1, y1, x2, y2, ...`                                               |
| `normalized`              | `bool`  | `false`                                                             | The points are fractions of the size of the rectangle                         |
| `width`                   | `float` | `2`                                                                 | Thickness, in reference pixels                                                |
| `color`                   | `vec4`  | `(0.85, 0.9, 1, 1)`                                                 | Colour of the line and of its arrow heads (the accent of a HUD theme style)   |
| `closed`                  | `bool`  | `false`                                                             | The last point joins the first                                                |
| `dashLength`, `gapLength` | `float` | `0`, `4`                                                            | Dash and gap, in reference pixels; a dash of 0 draws a solid line             |
| `startArrow`, `endArrow`  | `bool`  | `false`, `false`                                                    | Arrow heads at the first and the last point                                   |
| `arrowSize`               | `float` | `10`                                                                | Length of an arrow head, in reference pixels                                  |
| `start`, `end`            | `map`   | `attach: None`, target `0`, anchor `(0.5, 0.5)`, offset `(0, 0, 0)` | `attach` (`Widget`, `Entity`), `target` (UUID), `anchor` (widget) or `offset` |

Lua: `ui.set_points`, `ui.get_points`, `ui.line_attach`, `ui.line_detach`, `ui.get_line_path` (the drawn points),
`ui.set_color`.

```yaml
UiLine:
  points: []
  width: 2
  dashLength: 8
  gapLength: 5
  endArrow: true
  start: {attach: Widget, target: 4500000000000000022, anchor: [1, 0.5]}
  end: {attach: Entity, target: 4500000000000000060, offset: [0, 0, 0]}
```

## HudMarker {#hudmarker}

An icon and a label drawn over a world entity by the HUD pass, with an arrow on the screen edge when the entity is out
of view (see [HUD system](design/hud-system.md#world-markers)). It goes on a world entity, not in a canvas.

| Field                | Type      | Default            | Description                                                         |
|----------------------|-----------|--------------------|---------------------------------------------------------------------|
| `enabled`            | `bool`    | `true`             | Whether the marker is drawn                                         |
| `icon`               | `texture` | none               | Icon; a diamond of `color` when absent                              |
| `color`              | `vec4`    | `(1, 0.8, 0.2, 1)` | Colour multiplied with the icon, also the colour of the edge arrow  |
| `size`               | `vec2`    | `(24, 24)`         | Size of the icon, in reference pixels                               |
| `offset`             | `vec3`    | `(0, 0, 0)`        | Anchor relative to the entity origin, in world units                |
| `label`              | `string`  | `""`               | Text under the icon                                                 |
| `labelColor`         | `vec4`    | `(1, 1, 1, 1)`     | Colour of the label                                                 |
| `fontSize`           | `float`   | `14`               | Font size of the label, in reference pixels                         |
| `showDistance`       | `bool`    | `false`            | Append the distance to the player (else the camera), e.g. `12m`     |
| `maxDistance`        | `float`   | `0`                | Hide the marker farther than this distance; 0 never hides it        |
| `offscreenIndicator` | `bool`    | `true`             | Keep the marker on the screen edge with an arrow when out of view   |
| `edgeMargin`         | `float`   | `32`               | Distance between an edge marker and the border, in reference pixels |
| `arrow`              | `texture` | none               | Edge arrow sprite pointing right; a chevron of `color` when absent  |

```yaml
HudMarker:
  enabled: false
  color: [1, 0.8, 0.2, 1]
  size: [24, 24]
  offset: [0, 0, 1]
  label: Exit
  showDistance: true
  offscreenIndicator: true
  edgeMargin: 32
```
