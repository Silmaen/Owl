# Lua API: Game state, saves and settings {#page-lua-api-saves}

[TOC]

Generated from the binding registry, do not edit by hand: see the [Lua API reference](lua-api.md) for the conventions and the other pages.

## `gamestate`

Values kept across levels and stored in saves.

| Function                                     | Returns      | Description                                                                                                                 |
|----------------------------------------------|--------------|-----------------------------------------------------------------------------------------------------------------------------|
| `gamestate.set(key: string, value: any)`     |              | Store a value (integer, number, string, boolean, or a table with nested tables and arrays) kept across levels and in saves. |
| `gamestate.get(key: string, [default: any])` | `value: any` | Stored value (a copy for a table), or `default` (nil when absent) when the key is missing.                                  |
| `gamestate.remove(key: string)`              |              | Remove a key.                                                                                                               |
| `gamestate.clear()`                          |              | Remove every key.                                                                                                           |

## `save`

Save slots (applied after the frame).

| Function                                                                           | Returns           | Description                                                                                                                                                                                                                                                                                                                                          |
|------------------------------------------------------------------------------------|-------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `save.save_game(slot: integer)`                                                    |                   | Save the level and the game state to a slot after this frame.                                                                                                                                                                                                                                                                                        |
| `save.load_game(slot: integer)`                                                    |                   | Load a slot after this frame; the level keeps running when the slot does not load.                                                                                                                                                                                                                                                                   |
| `save.register_migration(version: integer, migrate: any)`                          |                   | Declare version `version` of the game data and the function that brings the game state from the version before to it: a game loaded from an older save runs the migrations above its version, in order, once the scene script is created. Call it at the top level or in `on_create` of the scene script; saves record the highest version declared. |
| `save.set_autosave(interval: number, [on_scene_change: boolean], [slot: integer])` |                   | Set when the game saves itself, for this run: every `interval` seconds (0 for never), when a scene starts, into `slot` (99 by default). The project settings give the starting policy.                                                                                                                                                               |
| `save.get_autosave()`                                                              | `policy: table`   | The autosave policy as `{interval, on_scene_change, slot}`.                                                                                                                                                                                                                                                                                          |
| `save.has_save(slot: integer)`                                                     | `exists: boolean` | Whether a slot holds a save.                                                                                                                                                                                                                                                                                                                         |
| `save.delete_save(slot: integer)`                                                  |                   | Delete the save of a slot.                                                                                                                                                                                                                                                                                                                           |
| `save.list_saves()`                                                                | `saves: table`    | Every save, as a list of `{slot, timestamp, scene}`.                                                                                                                                                                                                                                                                                                 |
| `save.write_prefab(entity_id: entity, name: string)`                               | `path: string`    | Write the entity and its children as a prefab of the game (`prefabs/` of its user directory, replacing one of that name), its root at its world place; the path for `scene.spawn_prefab`, nil when the name (letters, digits, `_`, `-`) or the entity is refused.                                                                                    |
| `save.list_prefabs()`                                                              | `prefabs: table`  | Every prefab the game wrote, as a list of `{name, path}` sorted by name.                                                                                                                                                                                                                                                                             |
| `save.delete_prefab(name: string)`                                                 | `done: boolean`   | Delete a prefab the game wrote; false when there was none.                                                                                                                                                                                                                                                                                           |

## `settings`

Game settings: defaults from `game_settings.yml`, user overrides.

| Function                                    | Returns       | Description                                                                        |
|---------------------------------------------|---------------|------------------------------------------------------------------------------------|
| `settings.get(key: string, [default: any])` | `value: any`  | Setting value: user override, else game default, else `default` (nil when absent). |
| `settings.set(key: string, value: any)`     |               | Set a user override (integer, number, string or boolean).                          |
| `settings.save()`                           | `ok: boolean` | Write the user overrides to `settings.yml`.                                        |
| `settings.load()`                           |               | Reload the user overrides from `settings.yml`.                                     |
| `settings.reset(key: string)`               |               | Remove a user override (back to the game default).                                 |
| `settings.reset_all()`                      |               | Remove every user override.                                                        |
| `settings.apply()`                          |               | Apply the built-in keys to the window and the sound.                               |
