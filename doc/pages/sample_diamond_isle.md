# Sample: Diamond Isle {#page-sample-diamond-isle}

[TOC]

**Level:** Beginner. **Read first:** [Sample Games](samples.md).

| Title screen                                                     | In game                                                 |
|------------------------------------------------------------------|---------------------------------------------------------|
| ![Diamond Isle title](../images/showcase/diamond_isle_title.png) | ![The isle by day](../images/showcase/diamond_isle.png) |

A block-building game after Minecraft: a small island in a voxel world, explored on foot in the first person. The
player breaks blocks into a hotbar of nine slots, lays them back, crafts planks, lanterns and glass, lives through
the days and the nights, and brings the three diamonds of the isle to the altar on the central hill: one on top of a
stone spire, one at the end of a dark cave, one buried under a cross of gravel on the beach. The project is
`samples/diamond_isle`; play `scenes/title.owl`.

## What it brings

A first-person voxel game written in Lua, authored in Owl Nest from its first file.

- **An authored voxel world:** the isle is a `VoxelWorld` of 96 by 96 blocks with a palette of nineteen blocks on the
  `isle_blocks` tileset (colour, normal and roughness atlases), written by `voxel.fill` and `voxel.set_blocks`; the
  edited chunks travel with the saves, see [Voxel](voxel.md).
- **Blocks that resist:** the bedrock under the isle, the water and the altar sockets are not `breakable`; the diamond,
  the ore and the lantern glow (`emissive`).
- **A player on foot:** the `VoxelPlayer` captures the cursor, cannot fly (`canFly` off) and stands still while the
  pause or the crafting window shows; an empty slot places nothing (`placeBlock` 0).
- **Hotbar and crafting:** `scripts/isle.lua` turns the broken blocks into items (grass gives dirt, stone
  cobblestone, the ores coal and diamonds), picks the placed block with `voxel.set_place_block`, and crafts three
  recipes in its crafting window.
- **Day and night:** a `DayNightCycle` of eight minutes turns the sun and the moon and darkens the sky; each lantern
  laid spawns a point light (`prefabs/lantern_light.owlprefab`), its music follows the hour.
- **Menus and saves:** the title circles the isle, **Continue** loads slot 1 written by **Save** in the pause window,
  the settings window sets the volumes of the mixer buses, the end screen counts the time, the days and the blocks,
  and the best time is kept in the settings.

## Files

| Path                              | Content                                              |
|-----------------------------------|------------------------------------------------------|
| `scenes/main.owl`                 | The isle, the player, the sun and the sky            |
| `scenes/title.owl`                | The title, the same isle seen from a circling camera |
| `scripts/isle.lua`                | The hotbar, crafting, lanterns, altar, pause and end |
| `scripts/title.lua`               | The title menu and the settings window               |
| `huds/gameplay.owlhud`            | The hotbar, the clock, the windows of the game       |
| `huds/title.owlhud`               | The title menu                                       |
| `tilesets/isle_blocks.owltileset` | The block faces                                      |
| `prefabs/lantern_light.owlprefab` | The light of a lantern                               |
| `textures/`, `sounds/`            | The atlases and icons, the effects and the music     |
