# Scripting Games in Lua {#page-scripting}

[TOC]

**Level:** Beginner. **Read first:** [Getting Started](getting_started.md).

This page describes the Owl Engine Lua scripting system: how to attach scripts to entities,
write Lua callbacks, use the engine API from Lua, and manage script properties. Graphs edited in Owl Nest compile to
the same Lua: see [Visual scripts](visual-scripts.md).

## Overview

Owl Engine embeds [Luau](https://luau.org), the typed dialect of Lua, as its gameplay scripting language. Luau brings
gradual types, a sandbox built for untrusted code (an interrupt callback, memory per category, for the mods) and a
faster interpreter. Scripts are attached to entities via the `LuaScript` component, which provides lifecycle callbacks
(`on_create`, `on_update`, `on_destroy`, `on_collision`) and a property system for exposing configurable values in the
editor inspector.

Luau follows Lua 5.1 with additions (`+=`, `continue`, `if` expressions, string interpolation, optional types). A
number is a double: whole numbers stay exact up to 2^53, there are no bitwise operators (`bit32.band`, `bit32.bor`…
instead) and no `goto`. The sandbox opens `table`, `string`, `math`, `utf8`, `coroutine`, `bit32` and `buffer`;
`load` takes text only.

Each script instance runs in an **isolated Lua state** — global variables in one
script do not affect other scripts. The Lua environment is **sandboxed**: no file or
system access, source chunks only, and a memory and time quota per instance (see
[Sandbox and quotas](#sandbox-and-quotas)).

## Architecture

| Class            | Role                                                                  |
|------------------|-----------------------------------------------------------------------|
| `ScriptEngine`   | Static: default quotas, property extraction (no scene, no Lua state)  |
| `ScriptInstance` | Per-entity isolated Lua state with lifecycle callbacks                |
| `LuaEngine`      | Private low-level wrapper around `lua_State*` (not public)            |
| `LuaBindings`    | Registers engine API tables into Lua states (not public)              |
| `LuaScript`      | Scene component: `scriptPath`, `properties`, runtime `instance`       |

`ScriptEngine` and `ScriptInstance` are the public API (`source/owl/public/script/`).
`LuaEngine` and `LuaBindings` are engine-private (`source/owl/private/script/`).

```mermaid
flowchart LR
    subgraph Public API
        SE[ScriptEngine]
        SI[ScriptInstance]
    end
    subgraph Private
        LE[LuaEngine]
        LB[LuaBindings]
    end
    subgraph Scene
        LS[LuaScript Component]
    end
    LS -->|owns| SI
    SE -->|quotas, properties| SI
    SI -->|wraps| LE
    LE -->|registers| LB
    LB -->|exposes| API["25 tables: transform, physics, input, sound, scene, engine, time, log, entity, ui, gamestate, save,<br/>settings, trigger, door, pushwall, isometric, path, animator, socket, spline, datatable,<br/>dialogue, locale, sequence"]
```

## Adding a Script to an Entity

1. In the Content Browser, right-click a folder and choose **New Lua Script** (a starter with one property and the
   lifecycle hooks, opened in the code editor), or create a `.lua` file in the project (e.g. `scripts/player.lua`)
2. In Owl Nest, select an entity and click **Add > Lua Script**
3. Drop the script from the Content Browser on the **Script** field (it stores the relative path, e.g.
   `scripts/player.lua`); **Open** shows it in the code editor
4. The exposed properties appear under **Properties**; they are read again when the file changes, values already set
   are kept
5. Edit property values in the inspector — they are saved with the scene
6. The **Hooks** list shows each function the engine calls (`on_create`, `on_update`, `on_tick`, `on_destroy`,
   `on_collision`, `on_trigger_enter`, `on_trigger_exit`, `on_triggered`, `on_interact`, `on_timer`, the voxel hooks
   `on_block_broken` and `on_block_placed`, and the network hooks `on_player_join`, `on_player_leave`, `on_lobby_changed`,
   `on_match_start`, `on_desync`, `on_disconnected`, `on_subspace_change`, and the HUD hook `on_text_link`): a defined hook
   gives its line and an **Open** button that reveals it in the code editor, an undefined one is dimmed
7. A HUD widget (button, slider, list, window, focus), a timer, an interaction or a Lua-callback trigger that names a
   function shows the script of the scene that defines it, with the same **Open** button, or a warning when none
   does

The resulting scene YAML looks like:

```yaml
LuaScript:
  scriptPath: "scripts/player.lua"
  properties:
    - name: "speed"
      type: "float"
      value: 5.0
    - name: "jumpForce"
      type: "float"
      value: 12.0
```

## Writing a Lua Script

### Basic Structure

```lua
-- Exposed properties (parsed by the editor)
properties = {
    { name = "speed",     type = "float",  default = 5.0 },
    { name = "jumpForce", type = "float",  default = 12.0 },
    { name = "label",     type = "string", default = "Player" },
    { name = "active",    type = "bool",   default = true },
}

-- Called once when the scene enters Play mode
function on_create()
    log.info("Entity " .. entity_id .. " created!")
end

-- Called every frame during Play mode
function on_update(dt)
    if input.is_action_pressed("jump") then  -- Space or gamepad A, see input_actions.yml
        local x, y, z = transform.get_position(entity_id)
        transform.set_position(entity_id, x, y + speed * dt, z)
    end
end

-- Called when the scene exits Play mode
function on_destroy()
    log.info("Entity destroyed")
end

-- Called when this entity's physics body starts touching another entity's body
function on_collision(other_entity_id)
    log.info("Collided with " .. other_entity_id)
end
```

### Lifecycle Callbacks

| Callback                               | When                                                                                                                 | Arguments                     |
|----------------------------------------|----------------------------------------------------------------------------------------------------------------------|-------------------------------|
| `on_create()`                          | Scene enters Play mode                                                                                               | None                          |
| `on_update(dt)`                        | Every frame during Play mode                                                                                         | `dt`: delta time (seconds)    |
| `on_tick(dt)`                          | Every fixed simulation tick (60 Hz)                                                                                  | `dt`: tick duration (seconds) |
| `on_late_update(dt)`                   | Every frame after the physics, the transforms holding the poses the frame draws                                      | `dt`: frame time (seconds)    |
| `on_slow_update(dt)`                   | Up to `slow_update_rate` times a second (10 by default, 1 to 60), at most once a frame, spread across the scripts    | `dt`: seconds since last call |
| `on_destroy()`                         | Entity destroyed, or Play mode ends                                                                                  | None                          |
| `on_collision(other_id)`               | Body starts touching another entity's body                                                                           | `other_id`: handle            |
| `on_collision_exit(other_id)`          | Last contact with another entity's body ends                                                                         | `other_id`: handle            |
| `on_joint_break(other_id)`             | A breakable joint of the entity, or linked to it, breaks under its load                                              | `other_id`: handle, 0 = world |
| `on_joint_break(a, b)`                 | Any breakable joint breaks; in the scene, HUD and mod scripts                                                        | `a`, `b`: handles, 0 = world  |
| `on_physics_invalid(id)`               | The body of an entity got a pose that is not finite and was frozen; in its script and the scene, HUD and mod scripts | `id`: handle of the entity    |
| `on_block_broken(x, y, z, block)`      | A `VoxelPlayer` breaks a block; in the script of the player and of the voxel world                                   | position, the id it held      |
| `on_block_placed(x, y, z, block)`      | A `VoxelPlayer` places a block; in the script of the player and of the voxel world                                   | position, the id placed       |
| `on_demoted()`                         | The entity's `SimulationLod` demotes it                                                                              | None                          |
| `on_promoted()`                        | The entity's `SimulationLod` promotes it                                                                             | None                          |
| `on_coarse_tick(dt)`                   | Every `coarseInterval` ticks while demoted, instead of `on_update` and `on_tick`                                     | `dt`: seconds covered         |
| `on_scene_load()`                      | Every script of the level is created; reaches mod entry scripts                                                      | None                          |
| `on_scene_suspend()`                   | The scene is left with `keep`: it stays in memory; reaches every script of the scene                                 | None                          |
| `on_scene_resume()`                    | The game comes back to the kept scene; reaches every script of the scene                                             | None                          |
| `on_entity_spawn(id, root_id)`         | Each entity of a spawned subtree, root first; reaches scene, HUD and mod scripts                                     | `id`, `root_id`: handles      |
| `on_entity_destroy(id)`                | An entity is destroyed at run time, before it goes; reaches mod entry scripts                                        | `id`: handle                  |
| `on_player_join(player)`               | A player joins the lobby of the network session                                                                      | `player`: player number       |
| `on_player_leave(player)`              | A player leaves the session                                                                                          | `player`: player number       |
| `on_lobby_changed()`                   | The lobby changes (players, ready flags, input types)                                                                | None                          |
| `on_match_start()`                     | The match of the network session starts                                                                              | None                          |
| `on_desync(tick)`                      | A lockstep match diverged                                                                                            | `tick`: first diverging tick  |
| `on_disconnected(reason)`              | The network session ended or was refused                                                                             | `reason`: text                |
| `on_subspace_change(player, from, to)` | A player finished moving between two subspaces of a lockstep match                                                   | Player number, subspaces      |
| `on_text_link(id, key)`                | A link of a rich text (`UiText` with `markup`) is clicked                                                            | `id`: text handle, `key`      |

All callbacks are optional — missing callbacks are silently skipped.

`on_slow_update` is for what changes more slowly than the frame (a gauge, a link, a window's text): a script sets its
rate with `slow_update_rate = 5` at the top of the chunk, and the engine spreads the calls of the scripts of one rate so
they do not all run on the same frame. A frame runs at most one call of a script; after a long frame the missed calls
are dropped, and the next call's `dt` covers them. A script without the callback gets no call per frame. Its calls stop
while its entity is hidden or demoted by a `SimulationLod`, so the first call after that covers only the frames it was
offered.

`on_update` follows the frame rate; `on_tick` runs at the project's fixed rate (`simulation.tickRate`, 60 Hz by
default, see [Fixed simulation tick](scene.md#fixed-tick)), zero, one or several times per frame, right before each
physics step. Put in `on_tick` what must behave the same at any frame rate (driving bodies, counters, AI steps) and
in `on_update` what follows the display (input polling, UI, camera). Inside `on_tick`, `time.delta()` returns the
tick duration; `time.tick_alpha()` gives the fraction of a tick the frame stands at, to blend what a script draws
between two ticks.

```lua
function on_tick(dt)
    local vx, vy = physics.get_velocity(entity_id)
    physics.set_velocity(entity_id, vx * 0.98, vy)   -- the same damping per step at 30 or 240 FPS
end
```

`input.is_action_just_pressed(action)` / `is_action_just_released(action)` (and the deprecated
`input.is_key_just_pressed(key)` / `is_key_just_released(key)` with their mouse equivalents) and `get_mouse_wheel()`
read the scene's input frame: in `on_tick` the edge since the previous tick, in `on_update` the edge since the
previous frame. Each press is seen once at either rate, even when a frame runs several ticks or none, and a key held
when the scene starts gives no edge; no `was_down` latch is needed. `input.get_typed_text()` gives the characters typed
over the same interval, in UTF-8, with the keyboard layout, the dead keys and the input method of the system applied: a
field the player types into reads it rather than the keys, whatever the layout:

```lua
function on_update(dt)
    if input.is_action_just_pressed("pause") then   -- Escape or Start, once per press
        scene.transition_to("scenes/main_menu.owl", "fade_out", 0.3)
    end
end
```

### Collision Callback

`on_collision(other_id)` is fed by Jolt contact events. It needs a physics body on both sides: a `PhysicBody`
component, a collidable tilemap, or the automatic body of a raycast door or pushwall. Only the entity receiving the
callback needs a `LuaScript`.

- Both entities are notified, each with the other's handle, right after the physics step of the frame (before
  triggers).
- A pair is reported **once** when its first contact begins. It is reported again only after the two bodies have
  fully separated: resting on the ground, or sliding from one tilemap cell to the next, does not call it again.
- Entities that are hidden, or queued for destruction (themselves or through an ancestor), are skipped. The check is
  made before each call, so if the first entity's callback destroys the second, the second is not notified.
- `scene.destroy_entity` in the callback is deferred like everywhere else (see
  [Entity destruction](#entity-destruction)): destroying the entity itself or `other_id` is safe.
- Two static bodies never collide, and a body that only moves through `transform.set_position` does not move in
  the physics world (use `physics.set_velocity` or `physics.set_transform`).
- The same `physics` functions drive 2D and 3D bodies: a 3D body (`PhysicBody` dimension `Space`) takes a Z
  component (`physics.impulse(entity_id, fx, fy, fz)`) and `physics.get_velocity` returns `vx, vy, vz` for it.

### The `entity_id` Global

Every script instance has a global `entity_id` variable automatically set to the
handle of the owning entity. Use this to call engine API functions that require an entity
identifier.

A script never sees the UUID of an entity, only its handle: a whole number, `0` for no entity, that compares and keys
tables like any number. A handle is valid while the entity lives, in the current Play session only: save the tag or
the data of an entity, not its handle. `scene.find_by_uuid("<uuid>")` gives the handle of a UUID written in a scene
file.

### Properties Table

The `properties` table at the top level of a script declares configurable values.
Each entry must have:

| Field     | Type   | Description                                                                          |
|-----------|--------|--------------------------------------------------------------------------------------|
| `name`    | string | Property name (used as the Lua global variable)                                      |
| `type`    | string | A type of the table below                                                            |
| `default` | any    | Default value matching the declared type                                             |
| `min`     | number | Optional smallest value of a `float`, `int`, `vec2` or `vec3` (each component)       |
| `max`     | number | Optional largest value                                                               |
| `step`    | number | Optional drag step of the inspector field                                            |

| Type      | Lua value                                      | Inspector editor                       | `default`                |
|-----------|------------------------------------------------|----------------------------------------|--------------------------|
| `float`   | number                                         | Drag field                             | `5.0`                    |
| `int`     | integer                                        | Drag field                             | `3`                      |
| `string`  | string                                         | Text field                             | `'text'`                 |
| `bool`    | boolean                                        | Switch                                 | `true`                   |
| `color`   | table `{r, g, b, a}`, sRGB components in 0..1  | Colour picker with alpha               | `{1, 0.5, 0, 1}`         |
| `vec2`    | table `{x, y}`                                 | Two drag fields                        | `{0, 0}`                 |
| `vec3`    | table `{x, y, z}`                              | Three drag fields                      | `{0, 0, 0}`              |
| `entity`  | handle of an entity, `0` for none              | Combo of the entities of the scene     | `0`                      |
| `numbers` | sequence of numbers                            | List with **+** and remove buttons     | `{1, 2, 3}`              |
| `strings` | sequence of strings                            | List with **+** and remove buttons     | `{'a', 'b'}`             |

The editor reads this table to populate the inspector. When the scene enters Play mode,
the engine sets each property as a Lua global with the value configured in the inspector
(overriding the `default`). Every field of the inspector shows the `default` of the script in the tooltip of its reset
button, which puts the value back; a property the scene does not list takes the `default` of the script when the
script loads in Play; the values and the lists are saved with the scene (`name`, `type`, `value`), the
`min`, `max` and `step` stay in the script.

### Scene script

A scene can own one script of its own, the **Script** section of Scene Settings in Owl Nest (the `SceneScript:` key of
the `.owl` file). It has the hooks and the `properties` of an entity script and runs before the entity scripts in the
same frame, but it belongs to no entity: `entity_id` is `nil`, so it drives the scene through `scene.*`, `ui.*`,
`gamestate.*` and the other tables, and finds the entities it moves by name or tag. Put there what is not bound to one
entity; a script that moves its own entity stays a `LuaScript` of that entity.

A joint that breaks calls `on_joint_break(other_id)` in the scripts of its two entities, then `on_joint_break(a, b)` in
the scene script, the HUD script and the mod entry scripts: `a` is the entity of the `PhysicJoint`, `b` the other one (0
for the world), so the script that joined two bodies with `physics.add_joint` learns that the joint gave way.

`on_entity_spawn(id, root_id)` runs once per entity of a subtree spawned at run time, root first, once every script of
the subtree got its `on_create`; a script that acts on the spawned object as a whole keeps the call where
`id == root_id`.

### HUD script

A `.owlhud` file can own a scene script too (the `SceneScript` key, set in the Scene Settings of the HUD). It runs in
Play with every scene that draws the HUD, with the hooks and the `properties` of a scene script (`Scene::getHudScript`).
A widget callback (button `onClickCallback`, slider, list...) is looked up in the scripts of the widget, then in the HUD
script and the scene script, then in the entity scripts.

### Type checking

Owl Nest checks a script with the Luau type checker as you edit it ([Code and text](editor_documents.md)). The engine
tables are declared from the binding registry, so a call matches its reference page: `transform.get_position(entity_id)`
returns three numbers, and a misspelt function name of a table is an error. Annotations are optional (`local speed: number = 2`);
a `--!strict` first line makes every value typed.

## Engine API Reference

Every script sees the tables below. The full list of functions, with their typed parameters and returned values,
is the [Lua API reference](lua-api.md), generated from the binding registry; this section only adds what a
function table cannot say.

### Batch reads {#scripting-batch-reads}

A single-value read costs one Lua call per value, so a script reading many entities each frame batches them:
`transform.read_world(ids, out, rotations)`, `physics.read_parts(id, out, air)`, `physics.read_rails_orbits(ids, out, time)`,
`physics.read_rails_resources(ids, name, out, time)`, `physics.read_rails_path(id, times, out)`,
`physics.read_lines_of_sight(ax, ay, az, bx, by, bz, bodies, out)` and
`scene.read_planet_ground(planet_id, xs, ys, zs, out, normals)`. Each returns flat arrays by name, indexed from 1, with
`count` the length of the list; every value equals the single call it batches. The table given as `out` is refilled in
place, so a script reusing the table of its last call allocates nothing, and the entries past a shorter list are cleared.
The arguments of each read are in the [Lua API reference](lua-api.md).

### `input`

**Actions** are the way to read the player: `input.is_action_pressed(action)`, `is_action_just_pressed`,
`is_action_just_released`, `get_action_value(action)` (button 0 or 1, axis in [-1, 1]) and
`get_action_vector(action)` (x right, y down, in the unit disc) read the actions of the project's `input_actions.yml`
(plus the built-in `move`, `look`, `jump`, `sprint`, `interact`, `primary`, `secondary` and `ui_*`; see
[Actions](event_input.md#actions)). `input.has_action(action)` tells a misspelt name from a released action. They
follow the tick and frame rules above and work with the keyboard, the mouse and any gamepad without a line of code:

```lua
function on_update(dt)
    local dx, dy = input.get_action_vector("move")
    physics.set_velocity(entity_id, dx * speed, -dy * speed)
    if input.is_action_just_pressed("jump") then jump() end
end
```

`input.is_key_pressed`, `is_key_just_*`, `is_mouse_button_pressed` and `is_mouse_button_just_*` are **deprecated**: a
raw key cannot be rebound nor played with a pad. Key codes match the GLFW key constants (e.g. `65` = A, `87` = W,
`32` = Space).

Gamepads are read by slot (`0` to `15`, the first pad plugged in is `0`). Buttons use the Xbox layout: `0` = A,
`1` = B, `2` = X, `3` = Y, `4` / `5` = bumpers, `6` = Back, `7` = Start, `8` = Guide, `9` / `10` = stick clicks,
`11` to `14` = D-pad up, right, down, left. Axes: `0` / `1` = left stick x / y, `2` / `3` = right stick, y down, in
[-1, 1]; `4` / `5` = left / right trigger in [0, 1]. `input.get_gamepad_stick(pad, stick, dead_zone)` applies a
radial dead zone (0.15 when left out) and rescales past it, so a resting stick reads exactly `0, 0`;
`input.get_gamepad_axis(pad, axis)` is the raw value. The `_just_` functions follow the tick and frame rules above.

```lua
function on_tick(dt)
    if not input.is_gamepad_connected(0) then return end
    local x, _ = input.get_gamepad_stick(0, 0)
    physics.set_velocity(entity_id, x * speed, select(2, physics.get_velocity(entity_id)))
    if input.is_gamepad_button_just_pressed(0, 0) then jump() end
end
```

### `scene`

`scene.find_entity` scans every entity: call it once (in `on_create`) and keep the id. It looks in the scene, then in the
scene's HUD asset (`Hud:` key, see [Scene](hud-components.md#hud-asset)). `scene.find_entities(tag)` returns every entity of
the scene with the tag as an array (the iso town indexes its trees by cell with it).

`scene.spawn_prefab(path, [x, y, z])` instantiates a `.owlprefab` asset (read from the open pack, then the asset
folders) and returns the id of its root, placed at the position when one is given (0 when the prefab cannot be
read). Its scripts are created and get `on_create` at the next safe point of the frame (before or after the scripts
of the frame), never inside the call; its bodies join the physics world, its animations play, its timer triggers
start and its `playOnStart` sounds play. A spawned entity is destroyed like any other with `scene.destroy_entity`;
one destroyed in the frame it was spawned never starts. The export packs every prefab whose path is quoted in a script, one of its modules or a script
property. A prefab the game wrote itself (`save.write_prefab`) spawns from its `user://prefabs/<name>.owlprefab` path. `entity.add_component(id, key)` adds a component with its default values by YAML key:

```lua
local WAVE = { "prefabs/enemy.owlprefab", "prefabs/enemy.owlprefab", "prefabs/boss.owlprefab" }

function spawn_wave()
    for i, path in ipairs(WAVE) do
        local id = scene.spawn_prefab(path, -8.0 - i * 1.5, 2.0, 0.0)
        if id ~= 0 then enemies[#enemies + 1] = id end
    end
end
```

`scene.pick_entity([x, y])` returns the entity drawn under a viewport pixel, the mouse by default (0 when none): the
sprites, circles and meshes of the world, not the UI (`ui.is_mouse_over_ui()` tells when the mouse is on a widget).
An entity of an isometric layer is picked on its sprite as drawn, any other one on the ray of the primary camera (a
sprite of a billboard layer turned to it); a hit in a later layer of the render stack wins, then the nearest one. With
a tag (`scene.pick_entity(nil, nil, "Tower")`) only the entities of that tag and their children count, and a hit on a
child returns its tagged ancestor: a tower made of several meshes is picked as one.

`scene.get_unknown_components([entity])` lists the components the scene keeps without knowing them, those of a pack
that is not mounted ([Mods](mods.md#mods-components)): tables with `entity` and `key`.

### `events` {#scripting-events}

Messages between the scripts of a scene: the scene script, the HUD script, the entity scripts and the entry scripts of
the mods share one bus. Each script has its own Lua state, so a message carries plain data and each handler gets its
own copy:

```lua
-- In a mod: pay a bounty when the game says an enemy died.
function on_create()
    events.on("enemy_killed", function(payload, name)
        gold = gold + payload.reward
        events.emit("gold_changed", { gold = gold })
    end)
end

-- In the game script:
events.emit("enemy_killed", { id = enemy, reward = 5, at = { x = 3, y = 4 } })
```

| Function                          | Role                                                                                     |
|-----------------------------------|------------------------------------------------------------------------------------------|
| `events.on(name, handler)`        | Call `handler(payload, name)` for each message of the name; returns a token              |
| `events.off(name, handler)`       | Remove the handlers of the name this script added with that function, or with that token |
| `events.emit(name, [payload])`    | Send a message; false when it is refused or dropped                                      |
| `events.count(name)`              | Number of handlers of the name in every script                                           |

- **Payload**: nil (an empty table reaches the handlers), a boolean, a number, a string or a table of them, nested up
  to 32 levels and 4096 values. A function, a userdata, a coroutine or a table holding itself refuses the message with
  a warning naming the field: send an entity by its id.
- **Order**: an emit delivers at once, to the handlers of the name in the order they were added, the sender's own
  included. An emit from inside a handler is queued and delivered once the handlers of the current message are done,
  before the first emit returns: a handler never runs inside another one. One emit delivers at most 256 messages,
  queued ones included; the rest is dropped with a warning (two scripts answering each other forever).
- **Removal**: a handler removed while a message is delivered is not called any more; one added waits for the next
  message. A script that is destroyed (its entity, the end of Play) leaves the bus with all its handlers.
- **Errors and quotas**: an error in a handler is logged and the other handlers still run. A handler runs under the
  quotas of its own script: past them, that script is disabled and leaves the bus. The time the handlers take does not
  count against the sender's time quota.
- **C++**: `Scene::getEvents()` is the bus (`script::EventBus`): `emit(name, script::EventValue)` sends to the scripts,
  `on(name, handler)` listens.

### `time`

`time.delta()` is the duration of the frame (or of the fixed tick in `on_tick`) on the scene clock.
`time.set_scale(scale)` runs that clock faster or slower (0 to 100000, back to 1 when a scene starts): the ticks, the
physics, the animations, the behaviour components and `dt` follow it. `time.set_paused(true)` stops it: `on_update`
still runs, with a zero `dt`, so the script can drive its pause menu; no tick, physics step nor animation runs
until `time.set_paused(false)`. The UI, the screen transitions and `time.real_delta()` keep the real time:

```lua
function on_update(dt)
    if input.is_action_just_pressed("pause") then
        time.set_paused(not time.is_paused())
        ui.set_visible(pause_window, time.is_paused())
    end
    if input.is_action_just_pressed("fast_forward") then
        time.set_scale(time.get_scale() == 1.0 and 3.0 or 1.0)
    end
    menu_clock = menu_clock + time.real_delta()    -- runs during the pause too
end
```

`time.now()` reads a monotonic high-resolution clock in seconds at the call itself, so a long job spreads over frames
by the time it took rather than a guessed count:

```lua
function on_update(dt)
    local start = time.now()
    while next_cell <= #cells and time.now() - start < 0.002 do
        sample(cells[next_cell])
        next_cell = next_cell + 1
    end
end
```

### `ui`

`ui.find(name)` returns the first widget with this tag, searching the HUD asset before the scene (0 when none); the other
`ui.*` functions take its id wherever the widget lives. A button callback of a HUD widget runs on the script above it in
the HUD, else on the first script of the active scene that defines it.

The keyboard and the gamepad drive a focus over the buttons, sliders, check boxes, drop-downs and lists (`ui_*` actions,
see [HUD system](design/hud-system.md#focus-navigation)): `ui.set_focus(id)` gives it to a widget and shows it,
`ui.get_focus()` returns the widget holding it (0 when none), and a `UiFocus` with an `onFocusCallback` calls that
function when its widget takes the focus, with the widget id in `_focused_entity`. A script can also read
`input.is_action_just_pressed("ui_cancel")` to go back from a menu.

A `UiScrollView` or a `UiList` scrolls with the wheel, its bar and the focus; `ui.scroll_get(id)` and
`ui.scroll_set(id, x, y)` read and move it (reference pixels, kept inside the content). A list is a model fed by the
script, which only builds the rows in view ([HUD system](design/hud-system.md#scroll-views-and-virtualised-lists)):

```lua
function on_create()
    ui.list_set_count(ui.find("Vehicles"), 1000)      -- the rows exist, none is built yet
end

function on_bind_vehicle()                            -- the list's onBindCallback, once per row coming in view
    ui.list_set_row(_list_entity, _row_index, "Train " .. _row_index, "12 km/h", "textures/train.png")
end

function on_pick_vehicle()                            -- the list's onSelectCallback
    log.info("selected " .. _selected_index)          -- 1-based, as the rows
end
```

A `UiTree` is a list of nodes with folds: `ui.set_tree` gives the nodes, each with an optional `detail`, `icon` and
`color`, and `ui.set_tree_node` changes one of them in place:

```lua
function on_create()
    local tree = ui.find("Parts")
    ui.set_tree(tree, {
        {text = "Hull", depth = 0, detail = "80 %"},
        {text = "Frame", depth = 1, color = {1, 0.7, 0.3}},
    })
    ui.set_tree_node(tree, 2, {detail = "4 of 6"})   -- only the detail changes
end
```

The icon of a node is a cell of the sprite sheet grid of its list: `ui.list_set_icon_grid` sets the columns and rows
(1 by 1 shows the whole texture), `icon_frame` picks the cell (0-based, row-major from the top left) and `icon_color`
tints it (`icon_color = false` in `ui.set_tree_node` gives the white icon back):

```lua
function on_create()
    local tree = ui.find("Parts")
    ui.list_set_icon_grid(tree, 12, 38)
    ui.set_tree(tree, {
        {text = "Tower", depth = 0, icon = "textures/atlases/town_atlas.png", icon_frame = 148,
         icon_color = {1, 0.8, 0.3}},
    })
end
```

A `UiTable` is a list with columns whose rows a script gives at once; a click on a header sorts by the column, and
the selection and the sort are events:

```lua
function on_create()
    local stock = ui.find("Stock")
    ui.table_set_columns(stock, {"Item", {title = "Qty", weight = 1, align = "right"}})
    ui.table_set_rows(stock, {{"Iron", 12}, {"Copper", 7}, {"Gold", 30}})
end

function on_pick_item()                               -- the table's onSelectCallback
    log.info("row " .. _selected_row)                 -- the row of the data, whatever the sort
end
```

A check box or a drop-down runs its `onChangeCallback` when the player changes it; `ui.set_checked` and
`ui.set_dropdown_index` change it without running it:

```lua
function on_sound_toggled()                         -- the check box's onChangeCallback
    log.info("sound " .. tostring(_checkbox_checked))
end
```

`ui.open_menu` opens a menu at a point of the viewport, in pixels from the top left, moved to stay inside it. Its items
are strings or tables with the fields below; choosing an enabled row closes the menu, unless `keep_open` is set, and
calls the Lua function named in `callback`, in the script that opened the menu when it defines it. The callback reads
`_menu_index` (1-based), `_menu_text`, `_menu_id` (empty when the row has none), `_menu_path` (1-based rows from the
root, `"2.3"` for row 3 of the submenu of row 2) and `_menu_checked`.

| Field       | Meaning                                                                         |
|-------------|---------------------------------------------------------------------------------|
| `text`      | Text of the row.                                                                |
| `id`        | Identifier passed as `_menu_id`.                                                |
| `enabled`   | `false` dims the row; it cannot be chosen.                                      |
| `checked`   | Shows a check mark; choosing the row toggles it.                                |
| `header`    | A title in the header colour, with a rule under it; never chosen.               |
| `keep_open` | Choosing the row keeps the menu open.                                           |
| `width`     | Width of the submenu the row opens, in pixels; without it, as wide as its rows. |
| `items`     | A submenu, opened by a click or the right arrow; nested up to 8 levels.         |

The optional `options` table holds `width` (pixels; without it the menu is as wide as its rows), `font_size`,
`max_visible` (rows shown before the menu scrolls) and the
colours `background_color`, `hover_color`, `text_color`, `disabled_color`, `header_color`, `check_color` and
`border_color`, each `{r, g, b[, a]}`. `ui.close_menu` closes the menu, and `ui.is_menu_open` tells whether it is open;
`ui.is_dropdown_open([id])` tells whether a drop-down's list is open, or any drop-down's when no id is given.

```lua
function on_open_menu()
    ui.open_menu({
        {text = "Options", header = true},
        {text = "Sound", checked = true, keep_open = true, id = "sound"},
        {text = "Quality", items = {"Low", "High"}},
        {text = "Quit", enabled = false},
    }, 40, 60, "on_menu_choice")
end

function on_menu_choice()
    log.info("menu row " .. _menu_path .. ": " .. _menu_text .. " " .. tostring(_menu_checked))
end
```

Rows and widgets are dragged with `UiDragDrop` and a reorderable `UiList`; the script learns of a drop or a move
through a callback and applies it to its model:

```lua
function on_queue_reordered()                         -- the list's onReorderCallback (1-based)
    move_job(_from_index, _to_index)                  -- the script reorders its own model
    ui.list_invalidate(_list_entity)
end

function on_bin_drop()                                -- the bin's onDropCallback
    remove_job(_drag_row)                             -- the row picked up from the dragged list
end
```

`ui.is_dragging()` tells whether a drag is under way and its payload, `ui.drag_cancel()` drops nothing.

A `UiPlot` draws lines a script feeds, a point per frame for a scrolling curve (`maxPoints` of the widget bounds it):

```lua
local plot = ui.find("Signal")
local speed = ui.plot_add_series(plot, "speed", 0.4, 0.8, 1.0)   -- the line, 1-based
local elapsed = 0
function on_update(dt)
    elapsed = elapsed + dt
    local vx = physics.get_velocity(ship)
    ui.plot_add_point(plot, speed, elapsed, vx)
end
```

`ui.plot_set_points(id, series, {x1, y1, x2, y2, ...})` gives a whole line, `ui.plot_set_range` fixes the axes
(`ui.plot_set_auto_range` frees them), `ui.plot_clear` removes the lines.

A `UiImage` shows a mesh or a prefab as a thumbnail, drawn by the mesh layer of the scene into a render target:

```lua
local target = ui.set_image_preview(ui.find("ItemIcon"), "meshes/items/pickaxe.glb", -0.4, 0.6)  -- the target, or nil
ui.set_image_preview(ui.find("ItemIcon"), "meshes/items/pickaxe.glb", -0.4, angle)             -- turned in place
scene.render_preview("preview_wall", "prefabs/wall.owlprefab", 256, 256)   -- a target of your own, for any UiImage
```

`ui.table_sort(id, column, ascending)` sorts from a script, `ui.table_get_row`, `ui.table_set_cell`,
`ui.table_select` and `ui.table_get_selected` read and change the data.

`ui.list_invalidate(id)` binds the rows in view again after the data changed; `ui.list_set_selected(id, index)` selects
and scrolls without running the callback.

`ui.set_image(id, texture_path)` shows another texture in a `UiImage` (an empty path clears it). A `UiImage` whose
`Columns` and `Rows` cut its texture into a sprite sheet shows one frame of it: `ui.set_image_frame(id, frame)` picks
it (row-major from the top left, 0-based) and `ui.get_image_frame(id)` reads it, for a weapon view or hotbar icons.

While a `UiWindow` of the scene or of its HUD is shown (a pause menu, an inventory), the engine fires no world
interaction (doors, interaction triggers); `ui.is_world_blocked()` tells a script so, to ignore its own world clicks
in that frame.

#### Transition kinds

`ui.transition_play(type, duration, [r, g, b, a])` accepts:

| `type`         | Effect                                                        |
|----------------|---------------------------------------------------------------|
| `"fade"`       | Cross-fade *to* the configured colour (alias of `"fade_in"`). |
| `"fade_in"`    | Cross-fade from opaque colour to transparent.                 |
| `"fade_out"`   | Cross-fade from transparent to opaque colour.                 |
| `"wipe_left"`  | Coloured bar slides off-screen towards the left.              |
| `"wipe_right"` | Bar slides off-screen towards the right.                      |
| `"wipe_up"`    | Bar slides off-screen towards the top.                        |
| `"wipe_down"`  | Bar slides off-screen towards the bottom.                     |

The colour arguments are optional — passing only `type` and `duration`
defaults to opaque black. With three-colour
arguments, alpha defaults to `1`. `scene.transition_to(path, type, duration, [r, g, b, a])` takes the same colour
for its cover, its loading screen and the reveal of the next scene (the sample games give each its own). Its second
argument may be an options table instead: `kind`, `duration`, `hold` (the least time the loading screen stays up),
`color` (`{r, g, b, a}`) and `loading`, a scene or a HUD drawn and updated while the next scene loads (without it, the
`LoadingScreen` of the scene, see [Scene](scene.md)). `scene.preload(path)` loads a scene on the workers ahead of
its `scene.load_scene` or `scene.transition_to` and draws it off screen until its resources are on the graphics card;
they then switch to it without a stop; `scene.get_load_progress()`
gives its progress, from 0 to 1.

```lua
-- Preload the next level while this one plays, then show a loading HUD whose script reads the progress.
function on_create()
    scene.preload("scenes/planet_walk.owl")
end

function on_interact()
    scene.transition_to("scenes/planet_walk.owl", {kind = "fade", duration = 0.4, loading = "huds/loading.owlhud"})
end
```

`scene.load_scene(level, true)` and the option `keep = true` of `scene.transition_to` keep the scene left in memory,
suspended, instead of ending it: loading its level again, from any script or trigger, resumes it at once with its
entities, its script variables and its physics as they were. `scene.is_kept(level)` tells whether a level is kept,
`scene.drop_kept(level)` ends it, and `scene.set_kept_limit(count)` sets how many are kept (1 by default, the oldest
ends first). `on_create` does not run again: what must happen at each return goes in `on_scene_resume`. A kept level
needs no `scene.preload`. What a suspended scene does not keep is listed in [Kept scenes](scene.md#scene-kept).

```lua
-- Leave the base for a flight; the flight comes back with a plain scene.load_scene("scenes/base.owl").
local launches = 0

function on_launch()
    launches = launches + 1
    scene.transition_to("scenes/flight.owl", {kind = "fade", keep = true})
end

function on_scene_resume()
    log.info("Back at the base after flight " .. launches)
end
```

```lua
-- Cinematic exit before loading the raycast level: 0.3 s wipe-left in black.
pending_scene = "scenes/raycast_demo.owl"
ui.transition_play("wipe_left", 0.3)

-- 0.5 s magenta fade-out for a dramatic boss reveal.
ui.transition_play("fade_out", 0.5, 0.8, 0.1, 0.6, 1.0)
```

`ui.transition_fade_in(d)` and `ui.transition_fade_out(d)` remain available
as zero-allocation shorthands for scripts written before the wipe variants
existed.

### `entity`

`entity.has_component(id, name)` and `entity.get_name(id)` query an entity; `entity.set_tint(id, r, g, b, [a])` and
`entity.get_tint(id)` write and read the colour a `SpriteRenderer` or `AnimatedSpriteRenderer` multiplies into its
texture, which is how a script flashes a sprite on a hit or fades a coin out (false / nothing for an entity without a
sprite). See `engine_demo/scripts/platformer/platformer_player.lua` and `coin.owlvs`.
`entity.get_children(id)` returns the children of an entity as an array of ids, `entity.get_parent(id)` its parent
(nil for a root), and `entity.set_parent(id, parent_id)` moves it under another entity (to the root with nil) where it
stands in the world: the camera attached to a spawned rocket follows it without lag. `set_parent` returns false for the
entity itself or one of its children.
`entity.set_visible(id, visible)` shows or hides an entity in game (its `Visibility`, as the eye of the hierarchy panel
in the editor): a hidden entity draws none of its meshes, sprites, lights or particles, nor do its children, while its
body, its scripts and its sounds go on; `entity.is_visible(id)` reads its own flag. `entity.set_mesh(id, "")` empties a
`MeshRenderer` instead.
`entity.set_camera_size(id, size)` sets the orthographic size of a `Camera` (the height it shows, in world units) and
`entity.set_camera_fov(id, fov)` its vertical field of view in radians; `entity.get_camera_size(id)` and
`entity.get_camera_fov(id)` read them. The Sokoban sample frames each level with the first.
`entity.get_field(id, component, path)` and `entity.set_field(id, component, path, value)` reach any field a component
writes in a scene file, by the YAML key of the component and a path dotted through its maps and lists
(`entity.set_field(id, "ParticleEmitter", "rate", throttle * 400)`, `"shells.1.opacity"`, lists counted from 1): a map
reads as a table and a list as an array; a list grows by one when the path names the place after its end. A write is
read back by the component as an edit in Owl Nest during Play, so a field the scene file does not hold (a runtime state)
is refused. The fields of `Planet`, `GravitySource`, `Environment`, `Light`, `Spin` and the post process of a `Camera`
also go by their typed keys, a planet rebuilding its ground off the frame after a change. A vector or a colour goes by
its keys (`{x = 0, y = 0, z = 1}`) or as a list in order (`{0, 0, 1}`); `set_field` returns false when nothing was
written (an unknown field, a value of another type, an empty table). A field of a HUD widget set this way stays over
its theme style, as with `ui.set_color`. A `texture` also takes a runtime texture (`runtime://<name>`). A field the
component holds in double precision (the `angle` of a `Spin`, the `radius` of a `Planet`) keeps every digit.

`entity.bind_field(id, component, path)` finds a field once and returns a handle (a number): `entity.read_bound(handle)`
and `entity.write_bound(handle, value)` then read and write it with the values and side effects of `get_field` and
`set_field`, without the lookup. A `Planet`, `GravitySource`, `Environment`, `Light`, `Spin` or `Camera` post-process
field goes straight to its member; other fields take the same path as `get_field` and `set_field`, so they gain
nothing. Keep the handle from `on_create`:

```lua
local strength = nil
function on_create()
  strength = entity.bind_field(entity_id, "GravitySource", "strength")
end
function on_update(dt)
  entity.write_bound(strength, entity.read_bound(strength) + dt)
end
```

A bind with no such component, field or path returns nil and logs a warning. A handle resolves to nothing once its
entity, its component or its scene is gone: a read returns nil and a write returns false. A handle of an earlier scene
binding is refused the same way.

### `tilemap`

The `tilemap` functions take the entity carrying a `Tilemap`, whatever layer draws it (2D, isometric, raycast).
`tilemap.get_cell(map, layer, x, y)` and `tilemap.set_cell(map, layer, x, y, terrain, overlay)` read and write a cell
of a layer (layers from 0, -1 for none) without undo, which is how the sample town lays roads and the Sokoban sample
moves its crates, and `tilemap.get_size(map)` gives the grid width, height and cell size.
`tilemap.set_asset(map, "tilemaps/level_02.owltilemap")` shows another `.owltilemap` in the same entity: its
colliders and its navigation graph follow, so one scene plays every level, and a save keeps the path;
`tilemap.get_asset(map)` reads it. `tilemap.generate(map, "pcg/caves.owlpcg", seed)` fills a layer from a
[procedural generation graph](pcg_graphs.md#running-a-graph-from-lua): the same seed gives the same cave, the colliders
follow, and `layer`, `x`, `y`, `width` and `height` limit it to a region.

### `isometric`

The `isometric` functions take the entity carrying the isometric `Tilemap` (`scene.find_entity("Ground")`, cached).
`isometric.pick_cell(map)` returns the cell under the mouse (or under a window pixel), slope-aware, nothing when the
pixel is off the map. `isometric.get_slope(map, x, y)` and `isometric.get_height(map, x, y)` give the slope of a cell
and the world height of the surface under a world position, to stand vehicles on the terrain.
`isometric.set_zoom(level)` zooms the isometric layer (0 is one texel per pixel, each level doubles the scale, from -4
to 4) until the level changes and `isometric.get_zoom()` reads it, the `Zoom` of the scene at first.
`entity.set_sprite_frame(sprite, frame)` pins an `AnimatedSpriteRenderer` on one frame of its sheet
(`entity.get_sprite_frame(sprite)` reads it), so one entity shows the picture of its heading.
`ui.is_mouse_over_ui()` tells a click on the HUD from a click on the map. See `engine_demo/scripts/iso/iso_town.lua`
and `iso_town_traffic.lua`.

### `voxel`

The `voxel` functions take the entity carrying a `VoxelWorld`, or the one carrying the `VoxelPlayer` for its aim (see
[Voxel](voxel.md)). `voxel.get_block(world, x, y, z)` reads a block id (0 is air) and
`voxel.set_block(world, x, y, z, block)` writes one and re-meshes around it; `voxel.find_block(world, "stone")` and
`voxel.get_block_name(world, block)` go between the ids and the names of the palette.
`voxel.get_target(player)` gives the block the player aims at and the normal of the face it looks at, and
`voxel.set_place_block(player, block)` chooses the block it places (a hotbar). The edits of the player call
`on_block_broken(x, y, z, block)` and `on_block_placed(x, y, z, block)`. See
`engine_demo/scripts/voxel/voxel_builder.lua`.

### `path`

The `path` functions take the entity carrying a `Tilemap` with `navigation` rules (see [Pathfinding](pathfinding.md)).
`path.find(map, from_x, from_y, to_x, to_y)` queues a query and returns a request; the scene searches it over the
next frames, `path.poll(map, request)` answers `pending`, `found`, `not_found` or `unknown`, `path.get(map, request)`
returns the cells as `{x1, y1, x2, y2, ...}` and the cost in cells, `path.release(map, request)` frees the request.
`path.find_now` searches at once, `path.get_version(map)` changes when a road is built or bulldozed,
`path.is_valid(map, request, from_cell)` tells whether the rest of a path still exists and `path.get_edge_cost` and
`path.is_walkable` read the graph. See `engine_demo/scripts/iso/iso_town_traffic.lua`.

### `gamestate`

The game state persists across scene transitions and is included in save files. A value keeps its Lua type
(integer, number, string, boolean): a string that reads as a number, such as `"0110"`, stays a string, in the game
state as in `settings.set`.

A value may be a table: nested tables, arrays and named fields hold numbers, strings and booleans (a function or a
userdata is dropped, a table nested more than 32 levels deep or pointing to itself is refused). `gamestate.get` gives
a copy, so a script changes a table by reading it, editing it and calling `gamestate.set` again. Tables are saved
and loaded with the scalars, and kept across levels:

```lua
local colonies = gamestate.get("colonies", {})
colonies[#colonies + 1] = {name = "Alpha", stock = {iron = 3}, tags = {"mining"}}
gamestate.set("colonies", colonies)
```

A save of 500 records (id, name, population, a nested stock, two tags each) writes a file of about 80 KiB in about 20
ms and reads back in about 2 ms (Release build, Linux, measured by `PersistentWorld.ALargeSaveSizeAndLoadTime`).


### `save`

Save files are stored in `games/<game>/saves/` of the [user directory](architecture.md#architecture-user-directory)
(`user/` beside the game) as YAML `.owl_save` files. A save holds the game state, the scene, the HUD
widget values, the body velocities and the cells of every tilemap changed since it was read from its file
(`tilemap.set_cell`, roads and buildings laid in game): the load puts them back before the colliders are built. The
scene of a save keeps the edited chunks of a procedural `VoxelWorld`, the tilemap an entity shows, a slid
`RaycastPushWall` and a `RaycastDoor` that is not closed. The scenes kept in memory are not in the save, and loading one
ends them: a game that keeps its base saves from the base, or writes what matters in the game state.

A slot is written atomically, and the save it replaces, when it reads, stays beside it as `save_<slot>.owl_save.bak`.
A slot file that does not read (corrupt, cut short, without its header) gives way to that backup at the load, in the
list of the saves and for the scene path of the slot; `save.delete_save` removes both.

#### Migrating the data of older saves

A game that changes the shape of its game state numbers its data versions. The scene script declares each one with
`save.register_migration(version, migrate)`, at the top level or in `on_create`: `migrate` brings the game state from
the version before to `version`. A save records the highest version declared. A game read from a save of a lower
version runs the migrations above it, in order, once the scene script is created and before the other scripts start;
a new game runs none and takes the highest version. A save without a version is version 0.

```lua
save.register_migration(1, function()
    gamestate.set("gold", gamestate.get("old_gold", 0) * 2)
    gamestate.remove("old_gold")
end)
save.register_migration(2, function()
    gamestate.set("colonies", {})
end)
```

#### Autosave

The project settings (**Saves** tab of Project Settings, `autosave:` in `owl_project.yml`, `Autosave*` in `runner.yml`)
give the policy: an interval in seconds (0 for none), a save when a scene starts, and the slot (99 by default). A
script changes it for the run with `save.set_autosave(interval, on_scene_change, slot)` and reads it with
`save.get_autosave()`, a table `{interval, on_scene_change, slot}`. The save goes through the same deferred request as
`save.write_async`.

#### Saves written on a worker

`save.write_async(slot)` saves as `save.save_game` does, but the frame only waits for the snapshot of the level, its
entities shared between the threads when they are many: the text, the backup of the previous file and the write run on a
worker, so the disk does not hold the frame. The components a game or an extension adds are read on the main thread.
`save.poll_write(slot)` returns `"pending"`, then `"written"`, or `"error"` and the cause (`"idle"` when the slot was
never saved). The saves of a slot are written in the order they were asked; loading, deleting or listing a slot, and
leaving the game, wait for them. In C++: `SaveManager::saveAsync`, `getWriteState`, `waitWrites`.

`save.write_prefab(entity, name)` writes an entity and its children as a prefab of the game, in
`games/<game>/prefabs/` beside the saves, and returns its path (`user://prefabs/<name>.owlprefab`) for
`scene.spawn_prefab`; `save.list_prefabs()` lists them as `{name, path}` and `save.delete_prefab(name)` removes one
([Prefabs written by the game](scene.md#user-prefabs)):

```lua
local path = save.write_prefab(tower_id, "my_tower")
if path ~= nil then
    scene.spawn_prefab(path, 4.0, 0.0, 0.0)
end
```

An entity marked persistent (`entity.set_persistent(id, true)`, or a `Persistent` component in the editor) goes with
the game to the next level, with its children ([Persistent](scene.md#persistent-component)).

### `settings`

Persistent game settings with a two-layer system: game defaults (`game_settings.yml` in
project assets) overlaid with user overrides (`settings.yml` in user directory).

**Built-in keys** (auto-applied by `settings.apply()`):

| Key                           | Type   | Description                                                                                   |
|-------------------------------|--------|-----------------------------------------------------------------------------------------------|
| `resolution_width`            | int    | Window width in pixels                                                                        |
| `resolution_height`           | int    | Window height in pixels                                                                       |
| `fullscreen`                  | bool   | Fullscreen mode                                                                               |
| `resizable`                   | bool   | Window resizable                                                                              |
| `vsync`                       | bool   | Vertical synchronisation of the window                                                        |
| `present_mode`                | string | `auto` (from `vsync`), `fifo`, `mailbox` or `immediate` (Vulkan, see below)                   |
| `frame_rate_limit`            | int    | Most frames per second of the main loop, 0 for no limit                                       |
| `background_frame_rate_limit` | int    | Most frames per second out of focus or minimized, 0 for none (see below)                      |
| `volume_master`               | float  | Master bus volume                                                                             |
| `volume_music`                | float  | Music bus volume                                                                              |
| `volume_sfx`                  | float  | SFX bus volume                                                                                |
| `volume_ambient`              | float  | Ambient bus volume                                                                            |
| `volume_voice`                | float  | Voice bus volume                                                                              |
| `quality_preset`              | string | Graphics quality preset (`low`, `medium`, `high`, `ultra`, `custom`)                          |
| `quality_*`                   | float  | Graphics quality values, see [Graphics quality](renderer.md#renderer-quality)                 |
| `brightness`                  | float  | Brightness of the world, 0.5 to 2 (1 leaves it)                                               |
| `sound_max_voices`            | int    | Most sounds through a real source, the others virtual ([Voice budget](sound.md#sound-voices)) |
| `gamma`                       | float  | Gamma of the world, 0.5 to 3: above 1 brightens the mid tones                                 |

### Accessibility {#scripting-accessibility}

The player's accessibility keys are known to `settings.get` and `settings.reset` from the start. They apply at the next
frame, except the transition wipes of `reduced_motion`, which need `settings.apply()`.

| Key                    | Type   | Default | Effect                                                                                                                     |
|------------------------|--------|---------|----------------------------------------------------------------------------------------------------------------------------|
| `ui_scale`             | float  | 1       | Scales the HUD, the HUD markers and the subtitles, 0.5 to 3                                                                |
| `color_blind_mode`     | string | `none`  | `protanopia`, `deuteranopia` or `tritanopia`: the frame is corrected ([Colour vision](renderer.md#renderer-colour-vision)) |
| `color_blind_strength` | float  | 1       | Strength of the correction, 0 to 1                                                                                         |
| `reduced_motion`       | bool   | false   | No camera motion blur, one still film grain, wipes drawn as fades on the same timeline                                     |
| `subtitles`            | bool   | true    | Draws the subtitles of the sounds and of `ui.show_subtitle`                                                                |
| `subtitle_scale`       | float  | 1       | Size of the subtitles, 0.5 to 3                                                                                            |
| `subtitle_background`  | float  | 0.6     | Opacity of the band behind the subtitles, 0 to 1                                                                           |

A script with a camera shake of its own reads `settings.get("reduced_motion")` to calm it. `ui.show_subtitle(text,
seconds)` shows a subtitle, `ui.clear_subtitles()` removes them ([Sound](sound.md#sound-subtitles)).


The window keys (`resolution_*`, `fullscreen`, `resizable`, `vsync`, `frame_rate_limit`) apply to the game's own window
(the runner, an exported game), not to the window of Owl Nest, and only when they changed since the last
`settings.apply()`: a pace the game sets otherwise stays until the player changes the setting.
`background_frame_rate_limit` caps the loop while the window is out of focus (15 is a fair value on a handheld); a
minimized window draws nothing and its loop runs at that cap, 15 frames per second without one, the sound going on.
Owl Nest has its own *Background frame rate* in its settings.
`present_mode` picks how the Vulkan swap chain shows the frames: `fifo` waits for the display, `mailbox` replaces the
waiting frame (no tearing, lower latency), `immediate` shows it at once (tearing). A mode the display lacks falls back
towards `fifo` (`immediate`, then `mailbox`, then `fifo`); `auto` follows `vsync`. OpenGL follows `vsync` alone.

`brightness` and `gamma` adjust the world of the main view after its tone mapping, in the colour encoding
(`Renderer::setDisplayAdjust`): the HUD and the render targets keep their colours, so a brightness menu stays
readable while the player tunes it.

The `volume_*` keys are the player's volume of each mixer bus, multiplied by the designer mix of the scene
([Mixer](sound.md#sound-mixer)).

Custom game-specific keys (e.g., `player_speed`, `player_jump_impulse`) can be defined in
`game_settings.yml` and read from Lua the same way.

**Game defaults file** (`game_settings.yml` in project assets):

```yaml
GameSettings:
  - key: player_speed
    type: float
    value: 8.0
  - key: volume_master
    type: float
    value: 1.0
```

**User overrides** are saved to `games/<game>/settings.yml` in the
[user directory](architecture.md#architecture-user-directory) (`user/` beside the game).

### `trigger`

Control trigger entities from Lua.

## Trigger System

Triggers are entities with a `Trigger` component. They detect overlap with the player
and fire events. The engine provides 7 trigger types:

| Type            | Behaviour                                                       |
|-----------------|-----------------------------------------------------------------|
| **Victory**     | Ends Play with the outcome `victory` (game won)                 |
| **Death**       | Ends Play with the outcome `death` (game over)                  |
| **Target**      | Passive position marker (no action on overlap)                  |
| **Teleport**    | Teleports the player to a target entity, optionally cross-level |
| **Timer**       | Fires a Lua callback after a configurable duration              |
| **Interaction** | Fires a Lua callback when the player presses E in range         |
| **LuaCallback** | Fires a Lua callback every frame while overlapping              |

### Trigger Callbacks

`on_collision_exit(other_id)` is called when the last contact of the pair ends. A body with `sensor` set stops
nothing: the bodies entering and leaving it call `on_trigger_enter(other_id)` and `on_trigger_exit(other_id)` on both
entities. Physics queries read the world, for instance a line of sight (sensors are ignored; the hit is a table or `nil`):

```lua
local hit = physics.raycast_3d(ox, oy, oz, dx, dy, dz, 20)
if hit and hit.entity == target_id then log.info("seen at " .. hit.distance) end
```

All overlap-based triggers (except Victory, Death, Target) fire edge events, on the trigger entity's script and
on the player's script. `other_id` is the other side: the player's handle for the trigger, the trigger's handle for the
player.

```lua
-- Called once when the player enters the trigger volume
function on_trigger_enter(other_id)
    log.info("Player entered!")
end

-- Called once when the player exits the trigger volume
function on_trigger_exit(other_id)
    log.info("Player left!")
end
```

Each type also has a primary callback. The callback name is configurable in the
inspector (the **Callback** field); if left empty, the default name is used:

| Type            | Default Callback | When it fires                         |
|-----------------|------------------|---------------------------------------|
| **Timer**       | `on_timer`       | When the timer duration expires       |
| **Interaction** | `on_interact`    | When the player presses E in range    |
| **LuaCallback** | `on_triggered`   | Every frame while the player overlaps |

`on_triggered` receives the player's handle as its only argument (`on_triggered(other_id)`); `on_timer` and
`on_interact` take no argument. `on_interact` does not fire while a `UiWindow` is shown (a pause menu, an inventory),
nor on the frame whose click closes it; the built-in activation of a raycast door or secret wall waits the same way.

### Timer Example

```lua
-- Attach this script to an entity with a Timer trigger (2s, repeating).
local count = 0

function on_timer()
    count = count + 1
    log.info("Timer fired! Count: " .. count)
end
```

### Interaction Example

```lua
-- Attach this script to an entity with an Interaction trigger.
function on_interact()
    log.info("Player interacted with this object!")
    -- Open a door, pick up an item, start dialogue, etc.
end

function on_trigger_enter()
    log.info("Press E to interact")
end
```

## Screen Transitions

Use `ui.transition_fade_out()` and `ui.transition_fade_in()` to create smooth
transitions between scenes. The transitions render a full-screen black overlay
with animated alpha.

```lua
function on_start_clicked()
    ui.transition_fade_out(0.5)  -- fade to black over 0.5 seconds
end

function on_update(dt)
    -- After fade completes, load next scene
    if not ui.is_transition_active() and fading then
        scene.load_scene("game_level_1")
    end
end
```

## Menu Scenes

The Engine Demo (`engine_demo/scenes/`) holds ready-made screens to copy into a project and adapt (text, colours, Lua
callbacks): `main_menu.owl` (Play, Continue, Settings and Quit buttons), `settings_menu.owl`, `game_over.owl` (Retry and
Main Menu buttons) and `victory.owl`, driven by `engine_demo/scripts/ui/`.

## Scene Lifecycle Integration

```mermaid
sequenceDiagram
    participant S as Scene
    participant I as ScriptInstance (one Lua state per entity)
    S->>I: onStartRuntime: create, bind to the scene (setScene), load from file or .owlpack
    S->>I: properties of the component set as globals, then on_create()
    loop every frame
        S->>I: on_update(dt)
        loop every fixed tick of the frame
            S->>I: on_tick(dt), physics step, on_collision(other_id) for each contact begun
        end
        S->>I: triggers: on_trigger_enter / on_trigger_exit / callbacks
        S->>S: deferred destructions flushed
    end
    S->>I: onEndRuntime: on_destroy(), instances reset
```

The scene binding (`ScriptInstance::setScene`) makes the bindings act on that scene only, so the scripts of several
scenes run side by side.

Each scripted entity has a Lua state of its own, for isolation. An engine table (`scene`, `transform`, `net`...) is
created in a state the first time its script reads it, so a state pays only for the tables its script uses: an empty
script costs about 64 KiB (`owl_bench`, `script/memory/bytes_per_instance`).

### Spawned entities {#spawned-entities}

The entities of `scene.spawn_prefab` exist as soon as the call returns (their transform and components can be set),
and start at the next safe point of `onUpdateRuntime()`: just before the scripts of the frame, or just after them.
Each script of the prefab is then created bound to the scene, gets its properties, then `on_create()`.
A `Planet` of the prefab builds its height map on the workers: it is drawn and collides once it is built
([Planets](planets.md#planets-planet-component)).

### Entity destruction {#entity-destruction}

`scene.destroy_entity(id)` does not destroy anything right away: it queues the entity, which stays valid
until the end of the current `onUpdateRuntime()`, after scripts, physics and triggers have run. A script
may therefore destroy its own entity and keep running. At that point the entity and all its children are
destroyed; each of them gets `on_destroy()` once, loses its physics body and stops its `SoundSource`.
`entity.destroy(id)` is the same call; `entity.destroy(id, {keep_children = true})` destroys the entity alone: its children move to its parent (to the
root without one) right away, where they stand in the world, and a child merged into its assembly breaks off with the
parts below it as a body of its own: the camera of an exploded rocket stays, the rocket goes.

## Sandbox and quotas {#sandbox-and-quotas}

### Libraries

| Available                                          | Removed or restricted                                         |
|----------------------------------------------------|---------------------------------------------------------------|
| `base` (print, type, pairs, ipairs, tostring, ...) | `io`, `os`, `debug`, `package`: not opened                    |
| `table` (insert, remove, sort, ...)                | `dofile`, `loadfile`: removed                                 |
| `string` (format, find, sub, ...)                  | `string.dump`: removed                                        |
| `math` (sin, cos, sqrt, random, ...)               | `load`: text chunks only, whatever `mode` the script passes   |
| `utf8`                                             | `setmetatable`: a metatable with `__gc` is refused            |
| `coroutine`                                        | `collectgarbage`: only `"count"` and `"isrunning"`            |
|                                                    | `getmetatable("")`: returns `false` (string metatable locked) |
| `require` (the modules of the project)             | `require`: module names only, text chunks, see below          |

Scripts and packs are loaded as **source text only**: a precompiled (bytecode) chunk is
refused by the engine and by `load`, since forged bytecode can crash the interpreter.
`load(text, name, mode, env)` still works, its chunk runs in the script's own state.

### Modules (`require`)

A long script splits into modules: `require("scripts.game.towers")` reads `scripts/game/towers.lua` of the project
(the open pack, then the asset folders, like the scripts), runs it once as a text chunk and returns what it returns
(`true` when it returns nothing); every later `require` of the same name in the same script instance returns that
value. A module name is words of letters, digits and `_` joined by dots: no path, no `..`. A module requiring itself
while it loads, a missing module and a syntax error raise an error in the caller. A module shares the globals of its
script (its `properties` among them, read inside functions: the module runs before they are set), and runs under the
memory ceiling and the time budget of the call that required it. Keep the hooks (`on_create`, `on_update`, the HUD
callbacks) in the script of the entity, where Owl Nest lists them; the modules hold the rest. Require them in
`on_create` (or in a function): the inspector reads the `properties` of a script by running its top level alone,
without its modules.

```lua
-- scripts/game/towers.lua
local towers = {}
function towers.range(kind) return kind == "archer" and archer_range or 3.0 end
return towers

-- scripts/game/defence.lua
local towers
function on_create() towers = require("scripts.game.towers") end
function on_update(dt) local r = towers.range("archer") end
```

### Long computations: jobs {#scripting-jobs}

A route planner, a survey or a search that takes longer than a frame runs as a **job**: a Lua module on a worker thread,
in a Lua state of its own.

```lua
-- scripts/game/plan.lua: a job module returns the function to run
return function(args)
    local best = math.huge
    for _, cost in ipairs(args.costs) do
        if cost < best then best = cost end
    end
    return { best = best }
end
```

```lua
local job
function on_create() job = jobs.start("scripts.game.plan", { costs = { 4, 2, 9 } }) end
function on_update(dt)
    if not job then return end
    local state, result = jobs.poll(job)
    if state == "running" then return end
    job = nil
    if state == "done" then log.info("best: " .. result.best) else log.warn(tostring(result)) end
end
```

- **Data**: the argument and the result are copies: nil, booleans, numbers, strings, buffers and tables of them, 16 MiB at
  most. A function, a userdata, a table with a metatable or holding itself is refused. An entity is only a number in a
  job: send the positions or the values it needs, not the handle.
- **What a job can call**: the Lua libraries of the sandbox, `math`, `table` and `log`, and the functions marked *Also in
  jobs* in the [Lua API](lua-api.md). Any other engine table raises an error. `math.random` is seeded from the
  arguments: the same arguments give the same values.
- **Modules**: `require` works in a job for the modules named as text (`require("scripts.game.costs")`), not for a
  computed name. The export packs the modules started with a literal name.
- **Limits**: twice the memory of a script and 240 times the time of a call (128 MiB and 60 s by default). A few jobs run
  at a time, the others wait their turn; a script holds at most 64 jobs whose outcome it did not take.
- **End**: `jobs.cancel(id)` stops a job. The jobs of a script stop with it: entity destroyed, scene left, game closed.

> [!IMPORTANT]
> The frame a job ends at depends on the machine. A game that must play the same everywhere (replay, lockstep) never acts
> at the frame `jobs.poll` gives the result: either one machine sends it as a game input, applied by all at the same
> tick, or every machine applies it at a tick fixed at the start and holds the simulation there while it is missing. The
> result itself is the same on every run when the module iterates with `ipairs` or `table.sorted_keys`.

### Quotas

Each script instance has its own `ScriptQuotas`, taken from
`ScriptEngine::setDefaultQuotas()` when the instance is created and adjustable per
instance with `ScriptInstance::setQuotas()`. A value of zero disables the limit.

| Quota           | Default | Enforcement                                                             |
|-----------------|---------|-------------------------------------------------------------------------|
| `memoryBytes`   | 64 MiB  | Custom allocator: an allocation that would cross the ceiling is refused |
| `timePerCallMs` | 250 ms  | Watchdog thread: a call that ran longer than its budget is interrupted  |

The time budget covers one host call: one `on_create`, `on_update`, `on_destroy`, the
execution of the chunk when the script loads, or the property extraction done by the
editor. It counts the processor time of the script's thread, not the wall clock: a machine busy with other
programs does not cut a call (in a browser, which gives no processor time per thread, the wall clock). A call blocked in the engine (a binding waiting on the disk) is cut after four budgets. The watchdog costs nothing while scripts behave (each call only bumps a counter);
when a call overruns, it installs the Luau `interrupt` callback, which raises
`time budget exceeded` at the next loop iteration, call or return, in whichever coroutine is running.
The callback keeps firing until the call returns, so a script cannot swallow the error with
`pcall` and loop on.

The environment variable `OWL_SCRIPT_TIME_SCALE` (a whole factor) multiplies the default time budget of the
process; the scenario and export tests set it from the CMake option of the same name: 8 on the arm64 preset (tests under QEMU),
4 on the sanitizer presets, where every call runs many times slower than natively.

### What happens on failure

| Failure                                              | Effect                                                       |
|------------------------------------------------------|--------------------------------------------------------------|
| `error()`, bad argument, runtime error in a callback | Logged with a stack trace; the callback runs again next time |
| C++ exception thrown inside an engine binding        | Converted to a Lua error (`C++ exception: ...`), as above    |
| Memory or time quota exceeded                        | Logged; the instance is **disabled**, no callback runs again |
| Syntax error, bytecode chunk                         | Logged; the script is not loaded                             |

`ScriptInstance::isDisabled()` tells whether an instance was stopped by a quota.

### What is guaranteed, and what is not

- Every call from the engine into Lua is protected: a script error never unwinds through
  engine code. Luau raises its errors as C++ exceptions, so an error raised inside an engine
  binding (a bad argument, `error()` in a function it calls) runs the destructors of the
  binding's objects on its way to the protected call; a binding's own C++ exception becomes
  a Lua error (`C++ exception: ...`) at the trampoline every binding runs behind.
- The engine reads and writes globals with raw accesses, so a metatable the script puts
  on `_G` or on its `properties` table never runs outside a protected call.
- A script cannot reach the filesystem, the OS, the debug library or other scripts' states.
- **Not covered:** a single long call into a C library function (for example a
  pathological `string.find` pattern on a large string) is only interrupted when it
  returns to Lua code; the memory ceiling bounds the size of such strings. Engine bindings
  run with the memory ceiling lifted (they allocate a bounded amount). The quotas protect
  the game from a runaway or buggy script, not from the work a script asks of the engine.
- **Scripts of extension packs:** a script a mod serves gets a Lua error from the bindings that reach the network, the
  user folder, the game store or the host functions of the game, unless the manifest of the pack asks for their
  permission and the game grants it. That is the boundary for a mod shared by other players, with its limits (a module
  of the game replaced by a pack, the game state read by the game's own scripts):
  [What a mod can reach](mods.md#mods-sandbox).

### Native code and garbage collection {#scripting-native}

A script whose first line is `--!native` is compiled to native code by Luau's code generation when it is loaded, on
x64 and arm64: a tight loop of arithmetic (a planner, a survey of the ground) runs several times faster. The other
scripts stay interpreted, and every script is interpreted on the Web and while the script debugger is on (its
breakpoints need the interpreter). Native code keeps the sandbox and the time quota: the watchdog interrupts it at
its loops as it does the interpreter. `ScriptEngine::isNativeCodeSupported()` tells whether it is available.

The incremental garbage collector of every Lua state follows the project, never a script: `scripting:` in
`owl_project.yml`, edited in Owl Nest under *Project Settings > Scripting*:

| Key          | Default | Range     | Effect                                                                                 |
|--------------|---------|-----------|----------------------------------------------------------------------------------------|
| `gcGoal`     | `200`   | 100–1000  | Heap size, in percent of the live data after a cycle, at which the next cycle starts   |
| `gcStepSize` | `1`     | 1–1024    | Kilobytes a script allocates between two incremental steps                             |

A higher goal runs the collector less often and keeps more memory; a larger step makes fewer, longer steps. The
export carries them to the game (`GcGoal`, `GcStepSize` of `runner.yml`).

## Hot reload {#scripting-hot-reload}

In Play (editor) and in the development runner, saving a `.lua` file replaces every running instance of that script
(`Scene::onAssetFileChanged`):

1. a fresh instance compiles the new file; if it fails, the error is logged and **the previous instance keeps
   running**;
2. it receives the current value of each property of the component (`speed` changed by the script itself is kept,
   a property the old instance lost falls back to the scene's value);
3. `on_create` runs, then the old instance is dropped **without** `on_destroy`.

A suspended scene reloads its scripts when it resumes, before `on_scene_resume`.

Other globals start from the new file: keep the state that must survive in properties. See
[Editor](editor_assets.md#editor-hot-reload).

## Debugging {#scripting-debugging}

Breakpoints stop a script in Play, in a `.lua` file and in a [visual script](visual-scripts.md#visual-scripts-debugging).

- In the code editor of a `.lua` file, click the gutter of a line or press **F9** on it to set or clear a breakpoint.
- A breakpoint does not stop the script in the middle of its call: the call finishes, the game pauses, and the
  **Script Debug** panel (docked with the Console) shows the hit: the script, the line, the entity and the locals at that
  line. **Continue** resumes the game, **Open** shows the script at the line.
- The panel also lists the variables of the scene script, of the HUD script and of every entity script, with a filter,
  the selected entity first.

## In-game editing {#scripting-edit}

A game that lets its player build or arrange the world (a level editor, a base builder) uses the `edit` table: an undo
and redo history of its own, snapping helpers, and the triangle of a mesh under the cursor. The history belongs to the
game and is not the undo stack of Owl Nest.

```lua
local function move(entity, to)
    local from = {transform.get_position(entity)}
    edit.apply("Move", function() transform.set_position(entity, to[1], to[2], to[3]) end,
                       function() transform.set_position(entity, from[1], from[2], from[3]) end)
end

local hit = edit.pick_mesh()                       -- the pixel under the mouse
if hit then
    local x, y, z = edit.snap_grid(hit.x, hit.y, hit.z, 0.5)
    x, y, z = edit.snap_surface(x, y, z, hit.x, hit.y, hit.z, hit.nx, hit.ny, hit.nz, 0.0)
    move(my_entity, {x, y, z})
end
if input.is_key_pressed(90) then edit.undo() end   -- Z
```

`edit.apply(name, redo, undo)` runs `redo` and records the edit; `edit.record` records one already made. A new edit empties
the redo stack. `edit.begin_group(name)` and `edit.end_group()` make the edits between them one entry. `edit.set_depth`
bounds the entries kept (100 by default). The actions are functions of the script that records them, so the history
lives as long as that script. In C++ the same stack is `scene::EditHistory`.

`edit.snap_grid`, `edit.snap_angle` and `edit.snap_surface` are `math::snapToGrid`, `snapAngle` and `snapToSurface`.
`edit.pick_mesh(x, y)` is `scene::pickMesh` on the view ray of a pixel: the nearest triangle of a visible `MeshRenderer`
(both faces), with its entity, point, normal, triangle index and distance.

## Host functions {#scripting-host-functions}

A game made with the SDK gives its scripts functions of its own C++ code. `script::ScriptEngine::registerHostFunction`
takes a dotted path and a `script::HostFunction`; every Lua state created afterwards (scene, HUD, entity scripts, after a
scene reload too) gets it, inside the sandbox and under the quotas of the script:

```c++
script::ScriptEngine::registerHostFunction(
        "game.economy.price", [](const std::map<std::string, script::HostValue>& iArgs) -> script::HostResult {
            const auto count = std::get<int64_t>(iArgs.at("count"));
            return {.ok = true, .error = {}, .fields = {{"total", count * 3}}};
        });
```

```lua
local price = game.economy.price{count = 4}   -- {total = 12}
```

The function takes the fields of the table passed by the script and returns the fields of a table, as booleans,
integers, numbers, strings, and lists of numbers or strings (an entity crosses as its integer handle). A result with
`ok = false` or an exception raises a Lua error with its message. The tables of the path are created as needed;
registering a path again replaces the function; `clearHostFunctions` forgets them all. Register the functions before
the first scene loads; a state already created keeps what it had.
The scripts of an extension pack get an error from them instead, unless the pack holds the `hostFunctions` permission
([What a mod can reach](mods.md#mods-sandbox)).

### Buffers

A Luau `buffer` crosses as a view over its memory, not as a copy: the function receives a `script::HostBuffer`, the
address and the size in bytes. It reads and writes the memory in place, so a host function works on thousands of
values without copying them. `script::asBufferSpan<T>(value)` gives the elements as a `std::span<T>`, for `T` being
`std::byte`, `uint8_t`, `float` or `double`; it returns nothing when the value is not a buffer, when its size is not a
whole number of `T`, or when its address is not aligned for `T`, and the function then returns an error, which raises a
Lua error.

The span is valid only during the call that receives it: the host does not keep the pointer after the function returns.
The script keeps its buffer and may read it again afterwards. A buffer in a returned field is copied into a new buffer.

```c++
script::ScriptEngine::registerHostFunction(
        "game.physics.damp", [](const std::map<std::string, script::HostValue>& iArgs) -> script::HostResult {
            const auto speeds = script::asBufferSpan<double>(iArgs.at("speeds"));
            if (!speeds)
                return {.ok = false, .error = "speeds: a buffer of doubles expected", .fields = {}};
            for (auto& speed: *speeds) speed *= 0.99;
            return {.ok = true, .error = {}, .fields = {}};
        });
```

```lua
local speeds = buffer.create(10000 * 8)
for i = 0, 9999 do buffer.writef64(speeds, i * 8, 1.0) end
game.physics.damp{speeds = speeds}   -- the 10 000 values are damped in place, nothing is copied
```

### Declared signatures

`registerHostFunction` also takes a `script::HostSignature`: the description of the function, its parameters and its
returned fields, each with a name, a `script::HostType`, whether it is optional, and a description. A declared function
has its arguments checked before it runs. A missing required parameter, a value of another type, or a name the
signature does not declare raises a Lua error that names the function and the parameter:

```c++
script::ScriptEngine::registerHostFunction(
        "game.economy.price",
        [](const std::map<std::string, script::HostValue>& iArgs) -> script::HostResult {
            return {.ok = true, .error = {}, .fields = {{"total", std::get<int64_t>(iArgs.at("count")) * 3}}};
        },
        {.description = "Price of some items.",
         .params = {{.name = "count",
                     .type = script::HostType::Integer,
                     .optional = false,
                     .description = "How many."}},
         .returns = {{.name = "total",
                      .type = script::HostType::Integer,
                      .optional = false,
                      .description = "The price."}}});
```

```lua
local price = game.economy.price{count = 4}   -- {total = 12}
local ok, err = pcall(game.economy.price, {count = "4"})
-- err: game.economy.price: parameter 'count' has type string, expected integer
```

The types are `boolean`, `integer`, `number`, `string`, `table` (a list of numbers or of strings), `entity`, `any` (any
value but nil), `buffer`, `buffer<float>` and `buffer<double>` (a buffer whose size is a whole number of the elements).
`ScriptEngine::generateHostReference()` returns the Markdown table of the declared functions, in the format of the Lua
reference: the signature, the returned fields, and the description with the parameter descriptions. An undeclared
function is not checked and is not in that table; its arguments are passed as before.

## Storefront {#scripting-storefront}

The `store` table talks to the game store the game runs under: achievements, statistics, cloud files, rich presence and
the store overlay. The engine knows no store: without one every call does nothing and answers `false` or `nil`, so a
script calls them without a test, and a game built for a store and one built without it share their scripts.

```lua
if store.is_available() then
    store.unlock_achievement("FIRST_LEVEL")
    store.set_stat("kills", (store.get_stat("kills") or 0) + 1)
    store.set_presence("status", "In level 3")
end
if store.is_overlay_active() then return end   -- the player is in the store overlay: pause the game
```

`store.write_cloud(name, text)` and `store.read_cloud(name)` keep a file, the text of a Lua string, in the cloud of the player.
A store is the C++ of the [game executable](game_executable.md#game-executable-storefront): it derives from
`platform::Storefront` over the SDK of its store, which stays game code, and installs the object with
`app::EngineContext::setStorefront`. Its overlay callback tells the game through `Storefront::setOverlayListener`.

## Editor scripts

Lua also scripts Owl Nest itself: a `.lua` file under an `editor/` folder of the project runs in a separate Lua state
that calls the editor commands (`editor.entity.create{name = "Tree"}`), never inside Play. See
[Console](editor_console.md#editor-lua).

## Asset Packing

Lua scripts referenced by `LuaScript` components are automatically discovered by the
`AssetScanner` during game export (**Project > Pack Game** in Owl Nest).

The scanner parses scene YAML files, reads the `LuaScript.scriptPath` field, and
resolves the file path through the project's asset directories. Discovered scripts are
included in the `.owlpack` binary archive with `AssetType::Script`.

The scanner then follows what a script names: the scene paths (ending in `.owl`), the sound files (`.wav`, `.ogg`,
`.mp3`, `.flac`, or any argument of `sound.play`) and the serialized textures (`nam:` / `pat:`) quoted in the script,
the modules it requires (scanned in turn), and the same values given as `string` properties in the scene. A level can thus name the next one in a property
(`next_scene: scenes/level_2.owl`) edited in the inspector: the export packs it and scans it in turn. A path built at
run time (`"scenes/level_" .. n .. ".owl"`) is not seen; write it out or give it as a property.

At runtime, the game runner loads scripts transparently from the pack file, falling
back to the filesystem if not found in the pack.

## Example: Moving Platform

```lua
properties = {
    { name = "speed",    type = "float", default = 2.0 },
    { name = "distance", type = "float", default = 5.0 },
}

local startY = 0
local direction = 1

function on_create()
    local x, y, z = transform.get_position(entity_id)
    startY = y
end

function on_update(dt)
    local x, y, z = transform.get_position(entity_id)
    y = y + speed * direction * dt
    if y > startY + distance then direction = -1 end
    if y < startY then direction = 1 end
    transform.set_position(entity_id, x, y, z)
end
```

## Example: Collectible Item

```lua
properties = {
    { name = "points", type = "int", default = 10 },
}

function on_collision(other_id)
    local name = entity.get_name(other_id)
    if name == "Player" then
        log.info("Collected! +" .. points .. " points")
        scene.destroy_entity(entity_id)
    end
end
```
