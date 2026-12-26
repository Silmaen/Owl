# Sample games

Small but complete games made with Owl Engine, one project folder each, beside the [Engine Demo](../engine_demo/README.md).
Breakout, Sokoban, Wolfenstein mini, Tower defence, Ring Runner (a rail shooter), The Moon Lantern (a
point-and-click fairy tale), Lunar Lander, Bridge Builder, Asteroid Field, The Sunken Shrine (a Zelda-like) and Diamond Isle (a voxel
building game).
Open one with **Open project**, or download it from **Online sample games** on the Owl Nest File screen. The plan and the rules
of the samples are in [Sample games](../doc/pages/design/sample-games.md).

- One self-contained project per folder (`owl_project.yml`, its own `name` and a title scene as `firstScene`): what a
  sample reuses from the Engine Demo is copied, never pointed at.
- Game rules in Lua or in visual scripts; CC0 or home-made art and sounds, the generators in `tools/samples/<game>/`, except for the games
Owl Nest alone authors (The Sunken Shrine, Wolfenstein mini, Diamond Isle: its art and sounds come from
`tools/samples/diamond_isle/` and go in through `asset.copy_in`).
- At least one scenario test per game in `test/unit/scenarios/`, playing a scene of `samples/<game>/scenes/`; every
  sample is exported and played headless by `GameExportEndToEnd.PlaysFromItsExportFolder` (one case per project).
