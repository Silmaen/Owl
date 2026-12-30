# Console, Log and Commands {#page-editor-console}

[TOC]

**Level:** Confirmed. **Read first:** [The Owl Nest window](editor.md).

Every change Owl Nest makes to a scene is a named **command**: a gizmo drag, an inspector edit, a hierarchy drop as
well as a line typed in the Console, a macro or a request of an [MCP](mcp.md) client. They all go to the same undo
history and to the session journal, which the Console shows.
The edits of a sound cue (`sound.*`), of the localisation (`locale.*`) of a data table (`table.*`), of a PCG graph (`pcg.*`) and of a dialogue (`dialogue.*`) are commands too: they open the file in its
tab when it is not, and go to the undo history of that tab. A drag or a typed text runs one command when it ends.

## Log

Engine and game messages, newest at the bottom. Chips filter by level (Trace, Debug, Info, Warning, Error, Critical,
with their counts) and by logger (Engine, Game); the search field filters by text; **Clear** empties it. The tab
title counts the warnings and errors; the status bar counts the new ones and opens the Log on a click.

A failed scene, script or pack names the file, the entity (name, id, line) and ends with a `Fix:` hint:

```
SceneSerializer: Cannot load scene 'scenes/level.owl': entity #1 (id 42) 'Broken' at line 5 is malformed
(YAML: Bad conversion at line 7.). Fix: fix or remove the reported entity in the file, then
reload the scene.
LuaEngine: Error in on_update of script 'scripts/hero.lua' on entity 'Hero' (77): [string "scripts/hero.lua"]:2:
boom. Fix: fix the script at the first line of the traceback; the callback runs again on its next call.
```

## Console {#editor-console}

The **Console** (Ctrl+&#96;) is a command line over the editor commands and the journal of the session.

![The Console: commands sent over MCP in the journal, then `help entity.rename` typed in the command line](../images/nest/console.png)

- **Command line**: one [command](#command-line) per input, run on the active scene with `Enter`. The result shows
  as `$n  description  (data)`, an error with its column. `help` lists the commands, `help <command>` its arguments;
  `Tab` completes the command, then the argument names, then their choices; `↑` / `↓` browse the last 100 lines.
- **Journal**: one line per command run, whatever its source (gesture, console, palette, MCP, macro, scenario), with
  its number `$n`, its source and its result. The source chips filter it; **Clear** empties the view.

### Lua mode {#editor-lua}

The code button of the Console switches the command line to **Lua**.

- The globals are kept from one line to the next; an expression prints its value.
- A line that leaves a block open continues on the next line; **Esc** cancels the input.
- `help(editor)` lists the functions of the module, `help(editor.entity)` those of one group.
- A line in command syntax still runs as a command.
- The module `editor` has one function per command of the registry: `editor.entity.create{name = "Tree"}` returns a
  table with `entity`, `description` and the fields of the result. A refused or failing command, and a command refused
  during Play, raises a Lua error. The journal records them with the source `script`.
- The Lua state is separate from the game: it has the sandbox rules of the game scripts, no engine binding (`transform`,
  `physics`...), and never runs inside Play.

### Editor scripts

An editor script is a `.lua` file under an `editor/` folder of an asset folder of the project, for instance
`engine_demo/editor/plant_row.lua`. Run it from the **Editor Scripts** menu of the Console, or from the context menu of
the file in the Content Browser (**Run as Editor Script**). A whole script is one undo step; an error undoes what it did.

A `.owlmacro` file has **Export to Lua** in the Content Browser: it writes the equivalent `.lua` file.

### Macros

Select lines of the journal and **Save as Macro**: a `.owlmacro` file replays them, the entities they created written
as `$n` references. A double-click on the file in the Content Browser (which also offers **Edit as Text**) or
`macro.run path=...` replays it as one undo step; the first failing line stops it, undoes it and reports its line.

A command that runs other commands (`macro.run`, a command of an [Owl Nest plugin](mods.md#mods-nest-plugins)) is
journaled with the commands it ran, marked as nested: a macro saved from the journal keeps the command and leaves its
nested commands out, so it replays the command once.

## Command palette

`Shift` twice (outside a text field), or a click in the search box of the ribbon, opens a search over every editor
action, every command, the entities of the active scene and the asset files. Letters in order match (`svdoc` finds
*Save Document*), word starts first; arrows move, `Enter` runs, `Escape` closes. An entity is selected, an asset
opened.

A command without arguments runs at once; otherwise a form takes its place: text and number fields, boxes, vectors,
a colour picker, a list for a choice or an entity (the selection by default). **Run** (`Ctrl+Enter`) stays disabled,
with the reason, until the form is valid; the result shows in a toast. Commands that edit the scene are greyed during
Play.

## Commands

A refused command changes nothing and logs why (a bad argument, an edit during Play). The main ones:

| Command                           | Arguments                                                                                               |
|-----------------------------------|---------------------------------------------------------------------------------------------------------|
| `entity.create`                   | `name` (`Empty Entity`), `parent` (root when absent)                                                    |
| `entity.delete`                   | `entity`, `children` (delete the subtree, else the children move up)                                    |
| `entity.duplicate`                | `entity`, `children` (duplicate the subtree)                                                            |
| `entity.reparent`                 | `entity`, `parent` (root when absent); the world position is kept                                       |
| `entity.delete_many`              | `entities` (UUIDs or tags), `children`; one undo step                                                   |
| `entity.reparent_many`            | `entities`, `parent` (root when absent); one undo step                                                  |
| `entity.copy`                     | `entities`; the result field `text` is the clipboard text                                               |
| `entity.paste`                    | `text`, `parent`; new UUIDs, one undo step                                                              |
| `entity.set_layer`                | `entity`, `layer`                                                                                       |
| `prefab.create`                   | `entity` (root), `path` (the `.owlprefab` written), `name`; the scene is not changed                    |
| `prefab.update`, `prefab.revert`  | `entity` (instance root), `path` (the prefab file)                                                      |
| `prefab.revert_component`         | `entity`, `component`, `path`                                                                           |
| `voxel.set_blocks`                | `entity`, `blocks` (`x y z id [meta]` separated by `;`), `description`                                 |
| `voxel.fill`                      | `entity`, `from`, `to` (corner blocks), `block` (name, id or `air`), `meta`, `hollow`, `description`    |
| `voxel.set_block_type`            | `entity`, `name` (added when new), `faces` (one tile or six), `render`, `solid`, `breakable`, `metallic`, `roughness`, `emissive` |
| `asset.copy_in`                   | `sources` (separated by `;`), `folder` (created when missing), `overwrite`; undoable                    |
| `font.add_range`, `font.set_range` | `path`, `first`, `last` (code points), `index` for `set_range`                                          |
| `font.remove_ranges`              | `path`, `indices` (`0, 2`)                                                                              |
| `tileset.create`                  | `path` (new `.owltileset`), `columns`, `rows` (4), `tile_width`, `tile_height` (32 pixels)              |
| `tileset.set_filter`, `tileset.set_kind` | `path`, `filter` (`Linear`, `Nearest`, `PixelArt`) or `kind` (`Orthogonal`, `Isometric`)                |
| `tileset.add_slope_set`           | `path`, `id`; `remove_slope_set` and `set_slope_set_id` take `index`                                    |
| `tileset.set_slope_tile`          | `path`, `index`, `slope`, `tile`, `foundation`                                                          |
| `tileset.set_tile_connections`    | `path`, `tile`, `connections` (mask 0 to 15, -1: no road)                                               |
| `tileset.insert_tile_images`      | `path`, `from`, `images` (image files or folders separated by `;`)                                      |
| `tileset.clear_tiles`             | `path`, `tiles` (indices separated by spaces)                                                           |
| `tileset.move_tiles`              | `path`, `tiles`, `offset` (signed number of slots)                                                      |
| `tileset.resize_grid`             | `path`, `columns`, `rows`                                                                               |
| `tileset.set_tile_size`           | `path`, `width`, `height` (pixels)                                                                      |
| `tileset.set_texture`             | `path`, `map` (texture, normal, roughness, opacity), `texture` (empty to clear)                         |
| `tileset.set_tile_meta`           | `path`, `tile`, `name`, `collidable`, `wall_height`, `transparent` (absent kept)                        |
| `tilemap.create`                  | `path` (new `.owltilemap`), `width`, `height` (16), `cell_size` (1), `layer`, `tileset`                 |
| `tilemap.add_layer`               | `path`, `name`; `rename_layer` (`index`, `name`), `remove_layer` (`index`)                              |
| `tilemap.set_layer_visible`       | `path`, `index`, `visible`; `set_layer_parallax` (`x`, `y`), `move_layer` (`down`)                      |
| `tilemap.set_tileset`             | `path`, `tileset` (a `.owltileset`, empty to clear)                                                     |
| `tilemap.set_cells`               | `path`, `cells` (`layer x y terrain [overlay [flags]]` separated by `;`), `description`                 |
| `tilemap.set_corner_heights`      | `path`, `corners` (`x y height` separated by `;`), `description`                                        |
| `tilemap.resize`                  | `path`, `width`, `height` (cells, content kept)                                                         |
| `tilemap.set_cell_size`           | `path`, `size` (world units)                                                                            |
| `tilemap.set_generator`           | `path`, `graph`, `seed`, `layer`, `origin`, `size`, `remove`                                            |
| `tilemap.generate`                | `path`, `seed` (absent keeps the seed)                                                                  |
| `nodegraph.set_link_waypoints`    | `path` (`.owlflow`), `link` (its id), `points` (`x,y; x,y`)                                             |
| `nodegraph.set_link_color`        | `path`, `link`, `color`                                                                                 |
| `entity.rename`                   | `entity`, `name`                                                                                        |
| `entity.set_transform`            | `entity`, `translation` / `rotation` (radians) / `scale`                                                |
| `entity.create_light`             | `type` (`Directional`, `Point`, `Spot`, `Rectangle`, `Disc`, `Sphere`), `name`, `translation`, `parent` |
| `entity.create_light2d`           | `type` (`Ambient`, `Point`, `Spot`), `name`, `translation`, `parent`                                    |
| `entity.create_reflection_probe`  | `name`, `translation`, `parent`                                                                         |
| `entity.create_planet`            | `name`, `radius`, `graph`, `translation`, `parent`                                                      |
| `entity.create_planet_river`      | `planet`, `name`, `length`, `liquid`, `lake`                                                            |
| `entity.create_particle_emitter`  | `type` (`Fire`, `Smoke`, `Sparks`, `Magic`, `Snow`), `name`, `translation`, `parent`                    |
| `component.add`                   | `entity`, `component` (display name `Circle Renderer` or file key)                                      |
| `component.remove`                | `entity`, `component`                                                                                   |
| `component.set`                   | `entity`, `component`, `values` (a YAML / JSON map merged into the component), `replace`                |
| `component.set_field`             | `entity`, `component`, `field`, `value` (a number, a boolean, a text, or a list `[1, 0, 0]`)            |
| `prefab.instantiate`              | `path` (prefab file), `asset_path`                                                                      |
| `mesh.create`                     | `path` (mesh file), `asset_path`, `name`, `translation` (world), `parent`, `layer`                      |
| `material.create`                 | `path` (new `.owlmat`), `parent` (an instance when given), `graph` (a material graph)                   |
| `material.set_parent`             | `path` (an open or openable `.owlmat`), `parent` (empty: a root material)                               |
| `material.set_values`             | `path`, `values` (a `MaterialOverrides` YAML map), `merge`                                              |
| `material.convert_to_graph`       | `path`: the parameter surface linked to the surface node; `convert_to_parameters` back                  |
| `material.add_node`               | `path`, `type` (`math.multiply`...), `x`, `y`, `item` (parameter, custom, function), `function`         |
| `material.remove_nodes`           | `path`, `nodes` (identifiers, space separated), `function` (a body, the graph when empty)               |
| `material.move_nodes`             | `path`, `layout` (`node x y; node x y`), `function`                                                     |
| `material.link`                   | `path`, `from_node`, `from_pin`, `to_node`, `to_pin`, `function`; `material.unlink` (`to_*`)            |
| `material.set_node_value`         | `path`, `node`, `name` (setting or input), `value`, `reset`, `function`, `merge`                        |
| `material.paste_nodes`            | `path`, `nodes` (the copied text), `x`, `y`, `function`                                                 |
| `material.add_parameter`          | `path`, `name`, `type` (`Float`, `Vector`, `Color`, `Texture`), `default`; `remove_parameter`           |
| `material.set_parameter`          | `path`, `name`, `new_name` (its nodes follow), `type`, `default`, `merge`                               |
| `material.add_custom_node`        | `path`, `name`; `remove_custom_node`, `set_custom_node` (`title`, `inputs`, `outputs`, `code`)          |
| `material.add_function`           | `path`, `name`; `remove_function`, `set_function` (`new_name`, `inputs`, `outputs`)                     |
| `material.set_graph_value`        | `path` (an instance), `name` (a parameter of the parent graph), `value`, `reset`                        |
| `sound.create`                    | `path` (new `.owlsound` file), `file` (the audio file of a first take, none when absent)                |
| `sound.set`                       | `path`, `volume`, `volume_change` (0 to 1), `pitch`, `pitch_change` (0 to 0.9), `loop`                  |
| `sound.add_take`                  | `path`, `file` (an audio file)                                                                          |
| `sound.set_take`                  | `path`, `take` (from 0), `file`, `trim_start`, `trim_end`, `loop_start`, `loop_end`, `weight`           |
| `sound.remove_takes`              | `path`, `takes` (indices, `0,2`)                                                                        |
| `sound.duplicate_takes`           | `path`, `takes`                                                                                         |
| `sound.move_takes`                | `path`, `takes`, `down`                                                                                 |
| `locale.add_language`             | `path` (a `localisation.yml`), `code`, `name`                                                           |
| `locale.remove_language`          | `path`, `code`                                                                                          |
| `locale.set_language`             | `path`, `code`, `name`, `font`, `exported`                                                              |
| `locale.set_fallback`             | `path`, `code`                                                                                          |
| `locale.add_string`               | `path`, `key` (made unique), `table`                                                                    |
| `locale.rename_key`               | `path`, `key`, `new_key`                                                                                |
| `locale.set_value`                | `path`, `key`, `language`, `value` (empty: the fallback shows)                                          |
| `locale.set_table`                | `path`, `keys` (`a,b`), `table`                                                                         |
| `locale.remove_strings`           | `path`, `keys`                                                                                          |
| `locale.duplicate_strings`        | `path`, `keys`                                                                                          |
| `table.create`                    | `path` (new `.owltable` file): a table with a text column and a row                                     |
| `table.add_row`                   | `path`, `key` (made unique), `after` (the row it follows, appended when absent)                         |
| `table.remove_rows`               | `path`, `keys` (`a,b`)                                                                                  |
| `table.duplicate_rows`            | `path`, `keys`                                                                                          |
| `table.move_rows`                 | `path`, `keys`, `down`                                                                                  |
| `table.rename_row`                | `path`, `key`, `new_key`                                                                                |
| `table.set_cell`                  | `path`, `key`, `column`, `value` (as text: `12`, `1.5`, `true`, a choice, a path, a row key)            |
| `table.add_column`                | `path`, `name`, `type` (`Integer` ... `Reference`), `choices` (`a,b`), `table`, `after`                 |
| `table.remove_column`             | `path`, `column`                                                                                        |
| `table.move_column`               | `path`, `column`, `right`                                                                               |
| `table.set_column`                | `path`, `column`, `name`, `type` (the cells are converted), `choices`, `table`                          |
| `pcg.create`                      | `path` (new `.owlpcg` file, its folders created), `empty`: a graph without node                         |
| `pcg.add_node`                    | `path`, `type` (`source.rooms`), `position`; gives `node`                                               |
| `pcg.remove_nodes`                | `path`, `nodes` (`12,34`)                                                                               |
| `pcg.move_nodes`                  | `path`, `nodes`, `offset`, `merge` (a drag is one undo step)                                            |
| `pcg.link`                        | `path`, `from_node`, `from_pin`, `to_node`, `to_pin`                                                    |
| `pcg.unlink`                      | `path`, `from_node`, `from_pin`, `to_node`, `to_pin` (every link matching the ends given)               |
| `pcg.set_value`                   | `path`, `node`, `key`, `value` (empty: the default), `merge`                                            |
| `pcg.set_link_waypoints`          | `path`, `to_node`, `to_pin`, `points` (`x,y; x,y`)                                                      |
| `dialogue.create`                 | `path` (new `.owldlg` file): a Start node linked to an End node                                         |
| `dialogue.add_node`               | `path`, `kind`, `position`, `from` and `output` (the node and output that lead to the new one)          |
| `dialogue.remove_nodes`           | `path`, `nodes` (`a,b`)                                                                                 |
| `dialogue.duplicate_nodes`        | `path`, `nodes`, `offset`                                                                               |
| `dialogue.move_nodes`             | `path`, `nodes`, `offset`                                                                               |
| `dialogue.link`                   | `path`, `from`, `output`, `to` (empty unlinks)                                                          |
| `dialogue.set_node`               | `path`, `node`, `speaker`, `speaker_key`, `text`, `text_key`, `sound`, `function`                       |
| `dialogue.add_option`             | `path`, `node`, `text`                                                                                  |
| `dialogue.remove_option`          | `path`, `node`, `option` (from 0)                                                                       |
| `dialogue.move_option`            | `path`, `node`, `option`, `down`                                                                        |
| `dialogue.set_option`             | `path`, `node`, `option`, `text`, `text_key`, `condition`                                               |
| `dialogue.set_route`              | `path`, `node`, `output`, `points` (`x,y;x,y`)                                                          |
| `spline.add_point`                | `entity`, `position` (space of the entity), `index` (appended when absent)                              |
| `spline.insert_point`             | `entity`, `distance` along the curve; the shape is kept                                                 |
| `spline.delete_points`            | `entity`, `points` (indices from 0, `0,2`)                                                              |
| `spline.move_points`              | `entity`, `points`, `offset` (space of the entity)                                                      |
| `spline.set_point`                | `entity`, `point`, `position`, `tangent_in`, `tangent_out` (Bezier handles, offsets from the point)     |
| `walk.add_polygon`                | `entity`, `position` (space of the entity), `size` (side of the square floor, 4)                        |
| `walk.add_hole`                   | `entity`, `polygon`, `position`, `size` (side of the square hole, 1)                                    |
| `walk.delete_ring`                | `entity`, `polygon`, `ring` (0 the floor, 1 + n its hole n)                                             |
| `walk.insert_vertex`              | `entity`, `polygon`, `ring`, `index` (of the new vertex), `position`                                    |
| `walk.move_vertices`              | `entity`, `vertices` (`polygon:ring:index`, `0:0:2,0:1:0`), `offset`                                    |
| `walk.set_vertex`                 | `entity`, `polygon`, `ring`, `index`, `position`                                                        |
| `walk.delete_vertices`            | `entity`, `vertices`; a ring left with fewer than three goes                                            |
| `material.assign`                 | `entity`, `slot` (from 0, -1 for every slot), `material` (empty for the file's own)                     |
| `scene.save`                      | `path` (the scene file when absent)                                                                     |
| `project.create`                  | `path` (absolute, absent or empty), `template` (engine template id, a bare project when absent), `name` |
| `project.set_first_scene`         | `path` (a scene of the project); saved in the project file                                              |
| `project.add_render_layer`        | `type`, `name`, `position`, `config` (its `DefaultConfig`, a YAML map); saved in the project file       |
| `project.move_render_layer`       | `name`, `position` (from 0, clamped to the stack); saved in the project file                            |
| `project.remove_render_layer`     | `name`; saved in the project file                                                                       |
| `project.set_render_layer_config` | `name`, `config` (its `DefaultConfig`, a YAML map, empty for none); saved in the project file           |
| `scene.new`                       | `kind` (`scene`, or `hud` with its root canvas); the next commands edit it, refused in a macro          |
| `scene.open`                      | `path` (`.owl`, `.owlhud` or `.owlprefab`); the next commands edit it, refused in a macro               |
| `scene.capture_reflection_probes` | none: every probe is captured again (not an undo entry)                                                 |
| `scene.set_world_partition`       | `enabled`, `cell_size`, `load_radius`, `unload_radius`                                                  |
| `scene.add_world_cell`            | `cell` (`x y z`), `scene`                                                                               |
| `scene.set_world_cell_scene`      | `cell`, `scene`                                                                                         |
| `scene.remove_world_cells`        | `cells` (`x y z; x y z`)                                                                                |
| `scene.move_world_cells`          | `cells`, `offset` (cells)                                                                               |
| `particles.preview`               | `action` (`Play`, `Pause`, `Stop`, `Restart`, `Burst`), `entity` (all emitters when absent)             |
| `asset.set_import`                | `path` (texture or folder), `nearest`, `compression` (`None`, `Uastc`, `Etc1s`), `mips`; undoable       |
| `asset.rename`                    | `path`, `name`; the sidecar follows, references follow the GUID                                         |
| `asset.move`                      | `path`, `folder`; the sidecar follows, references follow the GUID                                       |
| `asset.delete`                    | `path` (file or folder); not an undo step                                                               |
| `asset.cook`                      | `path` (file or folder), cooked into the project cache                                                  |
| `asset.clear_cache`               | none                                                                                                    |
| `asset.upgrade_references`        | none; rewrites the references of every project document by GUID                                         |
| `extension.list`                  | none; the packs of `<project>/extensions` (`count`, `ids`)                                              |
| `extension.create`                | `id`, and the fields of `extension.set`; a folder and its `extension.yml`                               |
| `extension.set`                   | `path`, `name`, `version`, `kind`, `load_order`, `author`, `description`, `dependencies`; undoable      |
| `extension.enable`                | `path`, `enabled`; saved in the project, the packs mounted again (not an undo step)                     |
| `extension.export`                | `path`, `output` (`exports/<id>.owlmod` when absent)                                                    |
| `extension.script`                | `path`, `editor` (true: the script of the Owl Nest plugin, else the game entry script)                  |
| `plugin.list`                     | none; the Owl Nest plugins loaded and what they add (`ids`, `commands`, `panels`, `drawers`...)         |
| `plugin.reload`                   | none; runs the editor scripts of the enabled packs again                                                |
| `plugin.show_panel`               | `id` (a plugin panel), `visible`                                                                        |
| `plugin.document_set`             | `path` (an open plugin document), `text`; undoable in the tab                                           |
| `asset.import`                    | `path` (a source file), `importer` (a plugin importer, the first fitting one when absent); undoable     |
| `edit.undo`, `edit.redo`          | none                                                                                                    |
| `macro.run`                       | `path` (`.owlmacro`)                                                                                    |
| `script.create`                   | `path` (new `.lua`), `text` (`on_create` and `on_update` when absent); not an undo step                 |
| `script.set_text`                 | `path` (a `.lua`), `text`: the whole script, as the code editor saves it; an open tab reloads           |
| `script.edit`                     | `path`, `find` (exactly once in the script), `replace`; an open tab reloads                             |
| `actions.set`                     | `path` (`input_actions.yml`), `name`, `type` (`button`), `bindings` (a YAML list as in the file)        |
| `actions.remove`                  | `path`, `name`; the action map file is written, not an undo step                                        |
| `hud.create`                      | `path` (new `.owlhud`), `resolution` (1280 x 720); a root canvas, opened by `scene.open`               |
| `hud.add_widget`                  | `kind` (`panel`, `label`...), `name`, `parent`, `size`, `anchor`, `offset`, `size_unit`, `offset_unit`  |
| `hud.set_rect`                    | `entity`, `anchor_min`, `anchor_max`, `pivot`, `size`, `offset`, `size_unit`, `offset_unit`             |
| `hud.move`, `hud.delete`          | `entities` (comma separated), `delta` for a move                                                        |
| `hud.extract_canvas`              | `entity` (root canvas), `path` (`.owlhud`)                                                              |

`help` in the Console lists every command with its arguments, defaults included.

### Command line

One command per line, arguments as `name=value`, `#` starting a comment:

```
entity.create name="Tree" parent=$1          # parent: the entity of command 1
entity.set_transform entity=$_ translation=(0, 2, 0) scale=(1, 1, 1)
component.add entity="Tree" component="Circle Renderer"
component.set entity=$1 component=Transform values="{translation: [4, 3, 0]}"
```

| Type    | Written as                                                                                |
|---------|-------------------------------------------------------------------------------------------|
| bool    | `true`, `false`                                                                           |
| integer | `-12`                                                                                     |
| number  | `0.25`, `1e-3`                                                                            |
| text    | `"quoted"` (escapes `\"`, `\\`, `\n`, `\t`) or a bare word                                |
| entity  | a UUID, a name (`"Tree"`), `$n` (the entity of command `n`) or `$_` (of the last command) |
| vectors | `(1, 2)`, `(1, 2, 3)`, `(1, 2, 3, 4)`                                                     |
| colour  | `#rrggbb`, `#rrggbbaa` or `(r, g, b[, a])`                                                |
| choice  | the choice, bare or quoted                                                                |

`$n` counts the session journal in the Console and the macro's own commands in a macro, so a recording needs no
fixed id.

## Undo and redo

`Ctrl+Z` and `Ctrl+Y` (or the arrows of the ribbon) step through the history of the active document; the buttons
name the next step ("Undo Delete 'Player'"). Undo puts an entity back in place: same id, children, position in the
hierarchy and selection. Each document has its own history, kept until it closes.

## Stats

The **Stats** tab of the bottom strip (switched on in **Settings > General**) shows the displayed frame rate, the
frame cost (CPU and GPU time, the waits for the display excluded) and the frame rate it allows, the memory in use
and its peak, the allocations of the frame, the entity under the mouse, the draw calls and quads of the 2D renderer,
the viewport size and, on Vulkan, the submits, queue drains, fence waits and pacing wait of the last frame with their
maximum over two seconds.

Under vertical sync the displayed rate is the refresh rate whatever a frame costs; the frame cost measures the frame
itself, averaged over half a second. Capped by the display, the CPU and the GPU lower their clocks: a frame then costs
several times more than at full load (the Engine Demo hub: 0.79 ms CPU and 0.55 ms GPU at 60 Hz, 0.20 and 0.07 ms
uncapped), so the possible rate is no capacity. **Measure at Full Load** lifts vsync, the frame rate limit and the
idle wait for 3 s (1 s for the clocks to rise, 2 s measured) and shows the real frame rate with its CPU and GPU
cost; `OwlRunner --frame-bench` remains the reference to compare builds.
