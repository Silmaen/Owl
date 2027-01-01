# Documents {#page-editor-documents}

[TOC]

**Level:** Confirmed. **Read first:** [The Owl Nest window](editor.md).

Every file you open is a document: a tab in the centre with its own undo history, its unsaved-changes dot and, for a
scene, its own Play state. The ribbon's last tab holds the commands of the active document.

| Document       | Files                                       | Page or section                                                            |
|----------------|---------------------------------------------|----------------------------------------------------------------------------|
| Scene          | `.owl`                                      | [Viewport](editor_viewport.md), [Hierarchy and inspector](editor_scene.md) |
| Prefab         | `.owlprefab`                                | [Prefabs](editor_scene.md#prefabs)                                         |
| HUD            | `.owlhud`                                   | [HUD editor](editor_hud.md)                                                |
| Tilemap        | `.owltilemap`                               | [Tilemaps and tilesets](editor_tilemaps.md)                                |
| Tileset        | `.owltileset`                               | [Tilemaps and tilesets](editor_tilemaps.md)                                |
| Code           | `.lua`, `.slang`, `.py`, `.json`, `.yml`... | [Code and text](#code-and-text)                                            |
| Node graph     | `.owlflow`                                  | [Node graphs](#node-graphs)                                                |
| Visual script  | `.owlvs`                                    | [Visual scripts](visual-scripts.md)                                        |
| PCG graph      | `.owlpcg`                                   | [PCG graphs](pcg_graphs.md)                                                |
| Behaviour tree | `.owlbt`                                    | [AI](ai.md#ai-editor)                                                      |
| Animation      | `.owlanim`                                  | [Animation clips](#animation-clips)                                        |
| Material       | `.owlmat`                                   | [Materials](#materials)                                                    |
| Sound cue      | `.owlsound`                                 | [Sound cues](#sound-cues)                                                  |
| Localisation   | `localisation.yml`                          | [Localisation](languages.md)                                               |
| Data table     | `.owltable`                                 | [Data tables](data_tables.md#data-tables-editor)                           |
| Dialogue       | `.owldlg`                                   | [Dialogues](dialogues.md#dialogues-editor)                                 |
| Sequence       | `.owlseq`                                   | [Cutscene sequences](sequences.md#sequences-editor)                        |
| Image          | `.png`, `.jpg`, `.jpeg`, `.bmp`, `.tga`     | [Image viewer](#image-viewer)                                              |
| Mesh           | `.gltf`, `.glb`, `.obj`                     | [Mesh viewer](#mesh-viewer)                                                |
| Font           | `.ttf`, `.otf`, `.owlfont`                  | [Fonts](#fonts)                                                            |
| Action map     | `input_actions.yml`                         | [Input actions](#editor-action-map)                                        |

- The active document is the one whose tab or content was clicked last. The Hierarchy and Properties panels show
  what it offers (a scene's entities, a tileset's tiles, a visual script's nodes and variables), or an empty state.
- `Ctrl+S` saves the active document without a dialog (its tab loses the unsaved mark; a failure shows a message),
  `Ctrl+W` closes it (save, discard or cancel when it has changes), `Ctrl+Tab` and `Ctrl+Shift+Tab` go to the next and
  previous tab.
- A tab's context menu: **Save**, **Close**, **Close Others**, **Reveal in Content Browser**, **Copy Path**.
- One scene plays at a time; a scene left while playing keeps running without being drawn, its tab shows its state.
- **Home > Create > New** starts an untitled scene, HUD, animation, tilemap or tileset, written by its first Save.

## Code and text

Text files open in a code editor with syntax colours for Lua, C, C++, Python, YAML, JSON, Markdown, XML / SVG and
Slang (`.slang`, `.slangh`, `.hlsl`; `.glsl` opens with the C colours). The footer gives the language, the cursor line
and column and the insert mode. A Slang shader is checked when the engine loads it: its errors show in the Log.

A Lua script is type-checked as you type (Luau, `script::ScriptTypeChecker`), against the declarations of every engine
binding (`getScriptDefinitions`, generated from the binding registry): a misspelt table or function, a wrong argument
type or count, a nil passed where a number is expected. Errors mark their line number in red, lint warnings (unused
local, shadowed name) in amber, with the message as a tooltip; the footer counts them and unfolds the list, a click on
a problem selects its line. The properties of the script, the globals the engine sets (`entity_id`, `tr`, the HUD
values) and the modules it requires (read from the asset folders as `require` reads them) are known. A global the
script reads without setting it is a warning, an error when it looks like a misspelt engine global. `--!strict` on the
first line asks for strict typing. Editor scripts (`editor/*.lua`) are not checked: they run against the `editor`
module of the console.

A double click on an asset reference opens the asset it names: a `gid:<GUID>:<path>` reference of a scene, prefab or
material opened as text, or the bare GUID of an `.owlmeta`.

Markdown and SVG documents split into the source and a live preview, with a draggable splitter; **Text > Preview**
hides the preview. The Markdown preview is the renderer of this help: headings, tables, lists, code, images and
links (web links open in your browser).

## Node graphs

A node graph pans with the middle button, zooms with the wheel, moves nodes by drag; its context menu deletes the
node or fits the view. More in [Node graph](node_graph.md).

## Animation clips

An `.owlanim` is a reusable sprite-sheet clip. Its document has a **Preview** (the current frame, Previous /
Play-Pause / Stop / Next), the **Spritesheet** (texture, columns, rows; **Show Current Frame** outlines it), the
**Playback** (first and last frame, frame duration, loop), the **Speed Curve** and a **Timeline**: drag its handles
to move the first and last frames, click the ruler to scrub (it pauses). The **Animation** ribbon tab repeats the
playback buttons.

## Materials

An `.owlmat` is a material for meshes. Open one with a double-click, **New Material** in the Content Browser, or the
open button of a mesh slot.

- **Parameters**, in sections: **Surface** (shading model `Standard`, `Unlit` or `Toon`, base colour, metallic,
  roughness, normal scale, occlusion strength), **Maps** (base colour, metallic, roughness, normal, occlusion,
  emissive, filled by drops from the Content Browser, with the channel to read), **Emission**, **Layers**
  (clearcoat, sheen, anisotropy), **Toon** (bands, rim) and **Alpha** (mode, cutoff, double-sided).
- **Reset**: the ↺ left of a field restores its default; **Reset all** does it for every field. **Use the occlusion
  map as ARM** reads metallic and roughness from the same image.
- **Parent**: drop another `.owlmat` to make this one an instance of it; a box per field says whether the instance
  overrides it, the others follow the parent.
- **Preview**: a sphere or a cube drawn with the material; drag to orbit, wheel to zoom, double-click to reset.
- **Save** updates every entity using the material, in every open scene.

![The material `old_brass.owlmat`: the parameters on the left, the sphere preview on the right](../images/nest/material_editor.png)

### Material graphs

A material graph writes the surface of a root material as nodes (every node: [Material graph
nodes](nodes-materials.md)). **New Material Graph** in the Content Browser creates one; **Convert to Graph** in the
toolbar of a parameter material turns it into the graph of its parameter surface (*Parameter Surface* linked to
*Surface*, drawn the same), and **Convert to Parameters** drops the graph. Both are undoable.

- **Canvas**: the nodes of the graph, or of the function shown in the scope list of the toolbar (**←** goes back to
  the graph). Right-click the background for the palette, drag from an output pin to an input pin to link (an input
  takes one link), **Alt**+click a link to cut it, drag a box or **Ctrl**+click to select many, drag to move them,
  **Del** deletes, **Ctrl+C** / **Ctrl+V** / **Ctrl+D** copy, paste and duplicate (a paste brings the parameters, custom
  nodes and functions the nodes name), **Home** frames every node. Pin colours: green number, yellow `Float2`, purple
  `Float3`, pink `Float4`, grey as wide as the widest input.
- The **Material Graph** panel (the Hierarchy): the **Nodes** palette, searchable, by category, entries dragged onto the
  canvas; **Parameters**; **Custom**; **Functions**.
- The **Node** panel (the Properties): the settings of the selected node (number, vector, colour picker, choice, name of
  a parameter, custom node or function of the graph) and the values of its unlinked inputs; an input reading the mesh
  (`@uv`, `@position`, `@normal`) does so until a value is set, the ↺ gives it back.
- **Diagnostics**: a node the compiler refuses has a red frame and says why in its tooltip; the list under the preview
  names every problem, a click selects the node, and the toolbar badge counts them.
- **Previews**: the sphere or cube on the right draws the material, compiled again a quarter of a second after the last
  edit; each node with an output shows that output unlit on a small sphere (only the nodes on screen, refreshed on
  edit), **Node Previews** in the toolbar hides them.
- **Settings** (under the preview): shading model, alpha mode and cutoff, double sided, IOR, clearcoat IOR, toon
  bands and rim; the surface itself comes from the graph.
- **Asset**: the graph is the `graph` section of the `.owlmat`; a child material takes the graph of its parent and
  sets the values of its parameters in `graphValues`. A graph exposes 8 number parameters and 6 texture parameters.
- **Renderers**: the graph drives the static, skinned and instanced meshes. The voxel, planet and particle layers do
  not read its surface.
- **Limits**: Triplanar, Parallax and the parameter surface sample with derivatives, so they run in the fragment stage
  only; a graph refuses them in the world position offset, where the texture sample reads mip 0. A texture parameter
  takes the map slots from the base colour on, and the maps of the material keep the slots after them. The Time input
  wraps every hour (3600 seconds).

| Category | Nodes                                                                                                                                    |
|----------|------------------------------------------------------------------------------------------------------------------------------------------|
| Inputs   | UV, Screen UV, World Position, World Normal, View Direction, Time, Vertex Occlusion, Number, Vector, Color, Parameter                    |
| Maths    | Add, Subtract, Multiply, Divide, Min, Max, Power, Step, Lerp, Clamp, Smoothstep, Remap, Saturate, One Minus, Negate, Abs, Square Root,   |
|          | Floor, Ceil, Fraction, Sine, Cosine, Normalize, Length, Distance, Dot, Cross                                                             |
| Vectors  | Split, Combine, Tiling and Offset, Panner, Rotate UV                                                                                     |
| Textures | Sample Texture, Triplanar, Parallax, Scene Colour, Scene Depth                                                                           |
| Effects  | Value Noise, Gradient Noise, Fractal Noise, Voronoi, Fresnel, Height Blend, Detail Blend, Blend Normals, Normal Strength                 |
| Surface  | Parameter Surface, Surface (the result: base colour, alpha, normal, metallic, roughness, occlusion, emissive, layers, offset)            |
| Graph    | Custom, Function, Function Inputs, Function Outputs                                                                                      |

- **Parameters**: a name (a Slang identifier; its nodes follow a rename), a kind (`Float`, `Vector`, `Color`,
  `Texture`) and a default; a texture default is an image dropped from the Content Browser. The palette has a
  *Parameter* entry per value and a *Sample* entry per texture. A graph exposes 8 number parameters and 6 textures at
  most: the textures take the 6 map slots of the material.
- **Custom nodes**: a name, a title, typed inputs and outputs (`Float` to `Float4`, an input with its default) and a
  Slang body that assigns every output from the inputs.
- **Functions**: a name, typed inputs and outputs, and a body edited on the canvas (**Edit Body**) between its
  *Function Inputs* and *Function Outputs* nodes; a *Function* node of the graph calls it.
- **Instances**: a material whose parent is a graph lists the parameters of that graph under **Graph Parameters**; a
  checked one is set by the instance (`graphValues`), the others follow the parent, without a recompile.
- **Scene behind**: *Scene Colour* and *Scene Depth* read what the frame drew before the layer of a blended material,
  at a screen uv (*Screen UV*, the fragment's by default): heat haze and refraction with a shifted uv, a soft edge
  from *Behind*. The frame copies the scene before each mesh layer when a visible material reads it, so the effect
  goes in a mesh layer after what it distorts (`mesh_fx`); such a graph keeps four textures (the scene takes map slots
  5 and 6). Under a reduced render scale or multisampling the layer reads white. The hearth of the tavern hazes the
  air above its fire.
- **Limits**: the 8 numbers and 6 textures above; *Triplanar*, *Parallax*, *Parameter Surface*, *Screen UV* and the scene nodes run in the
  fragment stage only, so the nodes feeding the *World Position Offset* input of the surface (the vertex stage) cannot use
  them (*Sample Texture* reads the first mip there).

Every gesture runs a `material.*` command (see the [Console](editor_console.md)): it is undoable, journaled and
reachable from macros and MCP.

## Sound cues

![The cue `steps.owlsound`: its four takes, the waveform of the first and the Sound Cue panel](../images/nest/sound_editor.png)

An `.owlsound` is a sound made of takes, one picked at random at each play, wherever an audio file is accepted (a
`SoundSource`, `sound.play` in Lua). Open one with a double-click, or create it with **New Sound Cue** in the Content
Browser. A double-click on an audio file opens the cue of the same name beside it, or a new cue of that one take,
written next to the file by its first **Save**.

The cue takes over the side panels while it is the active tab: **Takes** in place of the Scene Hierarchy, **Sound
Cue** in place of the Properties; the tab itself shows the selected take.

- **Sound Cue**: volume and pitch of every take, with the random change of each at every play, and **Loop**.
  **Play** (or **Space**) plays the cue as a game does.
- **Takes**: drop audio files from the Content Browser on the panel. Click selects, **Ctrl** and **Shift** select
  many; the arrows move the selection, **Ctrl+D** duplicates it, **Delete** removes it; double-click plays a take, the
  right click opens its menu.
- **Take** (the tab): its waveform with the trim markers (white, the part that plays) and the loop markers (green, the part a
  looping cue repeats): drag them, double-click one to reset it. The fields below set the same points to the
  millisecond and the **Weight**, the chance of the take against the others. Drop another file on its name to
  replace it.
- Every edit is one undo step; **Save** makes the next play of the cue in the editor or the game read it again.

## Image viewer

A read-only tab (`.hdr` images included, shown tone-mapped with Reinhard and sRGB; the info reads "3 (HDR, shown tone-mapped)"): the wheel zooms around the cursor (5 % to 3200 %), a left or middle drag pans, **Fit** (`F`,
double-click) and **1:1** (`1`). A checkerboard shows behind transparent pixels and a pixel grid from 800 %; the
status line gives the zoom, the size and the pixel under the cursor. The **Image** panel gives size, channels, file
size and the tilesets that use the image; pick one to draw its tile grid with the index of the hovered tile.

## Mesh viewer

A read-only tab, opened by **Open** in the context menu of a mesh or the **Mesh** field of the inspector: drag to
orbit, wheel to zoom, double-click to reset; **Mesh View** shows the material or plain grey, **Place in Scene** adds
the mesh to the active scene. The **Mesh** panel gives vertex and triangle counts, bounds, base colour and texture.
A skinned mesh adds its **Skeleton** tree (select a bone to highlight it in the preview, drawn with the sockets) and an
**Animation** section: pick a clip, play it, scrub it on the timeline. A mesh with levels of detail lists them in
**Levels of detail**, with their triangle counts, and draws the one picked ([Skinned meshes](skinned_meshes.md)).

## Fonts

A font opens on **Samples** (an editable text at 12 to 64 px, drawn by the engine, with **Outline** and **Box**) and
its **Atlas** (hover a glyph for its code point and Unicode block). The **Font Charset** panel lists the default
Latin set, its coverage per Unicode block and the **extra ranges**: **+** adds a block (Greek, Cyrillic, arrows,
box drawing...) or a custom range, each range edits its first and last code point, `Delete` removes the selected
ones. **Save** writes the `.owlfont` beside the font and rebuilds the atlas.

## Input actions {#editor-action-map}

`input_actions.yml` is the action map of the project: what the game reads as `jump` or `move`, whatever the key or
pad. Open it from the Content Browser, **Home > Project > Input Actions** or **Edit Input Actions** in the Project
Settings; without the file the document starts from the built-in actions and the first save creates it. The format
is in [Actions](event_input.md#actions).

![The action map of the Engine Demo: actions on the left, the details of `pause` on the right](../images/nest/action_map.png)

- **Left list**: the actions with a live bar; **+** adds one, the trash removes it, the circular arrow restores the
  built-in ones; a built-in action missing from the file shows dimmed, **+** copies it in.
- **Details**: **Name** (applied on `Enter`), **Kind** (`Button`, `Axis`, `Vector`), the **Live reading** and the
  **Bindings** (source: key, mouse, gamepad, raw joystick or touch; key or button, pad or joystick slot, `-1` for
  any, vector component, scale; for an axis, a stick or a touch drag, dead zone, curve and exponent).
- **Add by pressing an input** binds the next key, button, axis or joystick input you push (a `Vector` takes a whole stick); a
  binding's key button rebinds it; `Esc` cancels.
- The live reading uses the real devices, in Edit and in Play, before you save. **Save** applies the map to the
  editor and to a running Play from the next frame.
