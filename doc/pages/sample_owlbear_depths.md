# Sample: Owlbear Depths {#page-sample-owlbear-depths}

[TOC]

**Level:** Intermediate. **Read first:** [Sample Games](samples.md).

| Title screen                                                         | In game                                                         |
|----------------------------------------------------------------------|-----------------------------------------------------------------|
| ![Owlbear Depths title](../images/showcase/owlbear_depths_title.png) | ![A floor of the depths](../images/showcase/owlbear_depths.png) |

A turn-based roguelike seen from above, after Rogue: a hero goes down five floors of a dungeon, each drawn at play time
from a seed, fights rats, bats, goblins, slimes and skeletons, picks up gold, healing potions, a sword and a shield, and
meets the Owlbear in its lair on the fifth floor. The project is `samples/owlbear_depths`; play `scenes/title.owl`.

## What it brings

A turn-based game on a tilemap written in Lua, authored in Owl Nest through its commands.

- **Floors from PCG graphs:** `tilemap.generate` draws each floor from a graph and a seed, see
  [PCG Graphs](pcg_graphs.md): `pcg/halls.owlpcg` (floors 1, 2 and 4) joins rooms by corridors with the `Rooms` node and
  adds worn floor, moss and bones; `pcg/caves.owlpcg` (floor 3) smooths a random mask with a cellular automaton and
  keeps the `Largest Region`; `pcg/lair.owlpcg` (floor 5) has few wide rooms and broad corridors. Each graph writes
  marker tiles (monsters, items, room centres) that the script turns into monsters, items and the start cell; the stairs
  are the floor cell farthest from the start, and the same seed gives the same floor.
- **Data tables:** `tables/monsters.owltable` holds the frame, life, attack, defence, first and last floor, sight and
  erratic flag of each monster, `tables/floors.owltable` the name, graph, floor tile, monster count, boss and music of
  each floor, both read with `datatable.get_row`, see [Data Tables](data_tables.md).
- **Turns:** `scripts/depths.lua` moves and attacks by bumping (WASD, arrows, stick or D-pad), waits (Space or X),
  drinks a potion (Q or Y) and pauses (Escape or Start). Monsters wake when they see the hero and close in along the
  shortest path, bats move erratically, and a blow hits nine times in ten for the attack minus the defence.
- **Growth:** each floor down gives the hero more life, and more attack and defence every two floors (script
  properties); the sword adds 1 attack and the shield 1 defence.
- **Fog of war:** the second layer of the tilemap hides what the hero has not seen, shades what it saw but cannot see
  at the moment, and shows the line of sight in a radius.
- **HUD:** `huds/gameplay.owlhud` shows the life bar, the potions, the gold, the attack, the defence, the name of the
  floor and a log of the last three events, with the pause and the end windows; the end window counts the deepest
  floor, the turns, the monsters slain, the gold and the potions.
- **Saves:** the best results (deepest floor, wins, fewest turns) are kept in the settings; the run is saved at each
  stair in slot 1, **Save and quit** in the pause window keeps the run as the floor began, and **Continue** on the
  title resumes it.
- **A title that plays:** `scripts/title.lua` shows the menu (**New run**, **Continue**, grey without a save,
  **Settings** with the volumes of the mixer buses, **Quit**) over a run the hero plays alone: the same `depths.lua`
  with its `autoplay` property on, which drinks when hurt, fights what it sees, takes what it saw, explores and takes
  the stairs.

## Files

| Path                             | Content                                                                |
|----------------------------------|------------------------------------------------------------------------|
| `scenes/title.owl`               | The title, over a run played by the hero alone                         |
| `scenes/main.owl`                | The game: the tilemap, the hero, the HUD                               |
| `scripts/depths.lua`             | The turns, the monsters, the items, the fog, the saves, the end        |
| `scripts/title.lua`              | The title menu and the settings window                                 |
| `pcg/*.owlpcg`                   | The graphs of the floors: `halls`, `caves`, `lair`                     |
| `tables/monsters.owltable`       | The monsters and their numbers                                         |
| `tables/floors.owltable`         | The floors: graph, floor tile, monster count, boss, music              |
| `tilemaps/depths.owltilemap`     | The map, 48 by 32 cells, layers ground and fog                         |
| `tilesets/depths.owltileset`     | The sixteen tiles                                                      |
| `prefabs/*.owlprefab`            | `monster`, `item` and `strike`                                         |
| `huds/gameplay.owlhud`           | The status, the floor name, the log, the pause and end windows         |
| `huds/title.owlhud`              | The title menu                                                         |
| `textures/`, `sounds/`           | The pixel art and the effects and music                                |

The art and the sounds come from `tools/samples/owlbear_depths/` (`make_art.py`, `make_sounds.py`) and go in through
`asset.copy_in`. The scenarios `depths_wait`, `depths_move`, `depths_pause`, `depths_title` and `depths_demo` (a whole
run to the victory) are in `test/unit/scenarios/`.
