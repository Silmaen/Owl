# Roadmap {#page-roadmap}

[TOC]

**Owl Engine is the engine that mixes rendering styles** — 2D, raycast, voxel, isometric and 3D in one game, through the
renderer stack. Each upcoming version below, and the last released one, has a short goal and one line per item; the
detail lives in the design pages under `doc/pages/design/`. A one-glance summary is in the root `ROADMAP.md`; shipped
changes are in the [Changelog](changelog.md).

Development uses Claude Code as a supervised tool: every change is reviewed and owned by the maintainer, behind a
strict CI, hence the cadence below. **Exit criteria take precedence over dates**: a version ships when its criteria
hold.

**Ongoing across all releases** ([details](design/ongoing-quality.md)):

- ![Ongoing][ongoing] Render-style mixing — every new mode is a renderer-stack layer that composes with the others
- ![Ongoing][ongoing] Code quality — clang-tidy / clang-format clean, conventions of `.claude/rules/cpp-style.md`
- ![Ongoing][ongoing] Test coverage — no public API without tests, every bug fix with its regression test
- ![Ongoing][ongoing] Performance — measure first (Tracy, frame bench, `test/bench/`), no per-frame allocations
- ![Ongoing][ongoing] Performance budgets enforced in CI — benchmark regression threshold fails the build
- ![Ongoing][ongoing] Documentation quality — public API documented, `doc/pages` updated in the same PR
- ![Ongoing][ongoing] Editor coverage for every authored object — selection, inspection, editing, bulk ops, discovery;
  every script and Lua function visible where it is bound ([Editor reach](design/editor-reach.md))
- ![Ongoing][ongoing] Every edit gesture is a named editor command — recorded, replayable, reachable through MCP

## After 1.0 -- To evaluate

- ![Planned][planned] Owl Nest and the runners signed for Windows with a Certum open-source code-signing certificate
  ([Game export](design/game-export.md#game-export-signing))
- ![To evaluate][evaluate] WASM game modules and compiled mods: C++, Rust or Zig built once, run by the runner on every
  target ([Modding and platforms](design/modding-platforms.md))
- ![To evaluate][evaluate] Owl Nest in several languages, on the string tables of the games
  ([Localisation](design/localisation.md))
- ![To evaluate][evaluate] Hot reload of a C++ game module ([Content pipeline](design/content-pipeline.md#hot-reload))
- ![To evaluate][evaluate] macOS (Metal) ([Modding and platforms](design/modding-platforms.md))
- ![To evaluate][evaluate] Open backends: a game registers its own GPU, sound, window or input backend, or its own
  physics step ([Engine extension](design/engine-extension.md#engine-extension-backends))
- ![To evaluate][evaluate] The engine split into one library per module
  ([Engine extension](design/engine-extension.md#engine-extension-split))
- ![To evaluate][evaluate] Linux Flatpak of a game: it needs the Flatpak toolchain and downloaded runtimes on the host,
  unlike the C++-native tar.gz, AppImage and APK, so it waits past 1.0 ([Game export](design/game-export.md#game-export-targets))
- ![To evaluate][evaluate] Android window lifecycle: the game pauses when the system takes its window (background,
  screen off) and resumes on the new one ([Platforms](design/modding-platforms.md#platforms-android))
- ![To evaluate][evaluate] Gamepads on Android ([Platforms](design/modding-platforms.md#platforms-android))
- ![To evaluate][evaluate] The exported Android game played at night on a device of the CI, as soon as one runs Android
  13 and Vulkan 1.3 (the tablet of the CI has Android 12L and Vulkan 1.1) ([Game export](design/game-export.md#game-export-smoke-tests))
- ![To evaluate][evaluate] Windows SDK compatible with MSVC (clang-cl), next to MinGW, very low priority
  ([Platforms](design/modding-platforms.md#platforms-msvc))
- ![To evaluate][evaluate] The OwlEngine Conan package published on a public remote ([Packaging](building.md#packaging))

## v1.0.0 -- Expected 2026-12-31

**Goal:** A stable engine a third party can rely on: the freeze of the API and of the formats, the SDK and everything
a third party needs, on an engine whose every public module served a full cycle, validated and proven through the
hardening phase ([stable release](design/stable-release.md)). The known technical debt is fixed first, before the
freezes ([Changelog](changelog.md)). Critical path: the debt, the freezes, the SDK.

- ![Done][done] Debt: `Scene` split, its rendering passes to a private scene renderer, a generic play outcome in place
  of the demo statuses, a private registry, a `Core.h` without the logger ([Changelog](changelog.md))
- ![Done][done] Debt: one declaration per component, entity references remapped by the registry, the bindings,
  inspector and editor aggregators split per module ([Changelog](changelog.md))
- ![Done][done] Debt: renderer, sound and input in an injected `EngineContext`, one asset cache template, no
  Vulkan notion in the public API ([Changelog](changelog.md))
- ![Done][done] Debt: one YAML library, a fast writer, saves without a re-parse, a binary world hash
  ([Changelog](changelog.md))
- ![Done][done] Debt: checksummed packs, versioned prefabs, links without a name fallback, one level loader
  ([Changelog](changelog.md))
- ![Done][done] Debt: multi-selection and copy and paste of entities, per-component undo, every gesture a command
  ([Changelog](changelog.md))
- ![Done][done] Debt: one snapshot command, one atomic document save, one node canvas for the graph editors
  ([Changelog](changelog.md))
- ![Done][done] Debt: per-resource Vulkan barriers, indirect raycast draw, swapchain recreation, OpenGL count draws
  ([Changelog](changelog.md))
- ![Done][done] Debt: flock grid, dense 2D physics, `Trigger` as a sensor, shared executor, task errors, Luau
  state size ([Changelog](changelog.md))
- ![Done][done] Debt: network messages checked against the session state, declared remote calls, ENet and
  WebSocket defaults ([Changelog](changelog.md))
- ![Done][done] Debt: export errors reported, zip64 and 64-bit SquashFS, streamed Android packaging, hostile
  archive tests ([Game export](design/game-export.md#game-export-targets))
- ![Done][done] Debt: pooled OpenAL sources and streamed sounds ([Sound](sound.md))
- ![Done][done] Debt: compact voxel chunks and vertices, uniform chunks meshed at once ([Voxel](voxel.md))
- ![Done][done] Debt: memory tracker and `chrome` profiler replaced or fixed, profiling tools in the build image
  ([Changelog](changelog.md))
- ![Done][done] Debt: backend and editor coverage published, gates that fail on a tool error, faster merge
  requests, pinned image, nightly triage, CI seen from GitHub ([Changelog](changelog.md))
- ![Done][done] Debt: Windows runtime DLLs through `$<TARGET_RUNTIME_DLLS>` alone ([Changelog](changelog.md))
- ![Done][done] Debt: the labels of Owl Nest the help pages name checked against the editor, a generated node reference
  ([Changelog](changelog.md))
- ![Done][done] Sample games out of the Owl Nest package, published on the site and browsed from Owl Nest
  ([Sample catalog](design/sample-catalog.md))
- ![Done][done] Public API frozen under semantic versioning, with its deprecation policy and an ABI check in CI
- ![Done][done] Versioned scene and save formats with tested migrations
- ![Done][done] Project upgrade assistant: a project of an earlier version migrated after a backup
  ([Stable release](design/stable-release.md#stable-release-upgrade))
- ![Done][done] Consumable SDK: OwlEngine Conan package, `find_package(OwlEngine)` with 1–2 public dependencies,
  consumer test in CI ([Packaging](building.md#packaging))
- ![Done][done] Engine SDK for Android and the Web, published next to the desktop ones once a consumer test
  builds against each with the NDK and Emscripten; the Android archive slimmed down
  ([Stable release](design/stable-release.md))
- ![Done][done] Crash reporter: a local report to attach to a GitHub issue, nothing sent
  ([Crash reporter](editor_projects.md#editor-projects-crash-reports))
- ![Done][done] Linux, Windows, Android and the Web flawless, each exported from every Owl Nest host
  ([Game export](design/game-export.md#game-export-smoke-tests))
- ![Done][done] CI green everywhere: every configuration and the smoke test of every exported target
- ![Done][done] Zero known crash; fuzzers on every file loader
- ![Done][done] Performance budgets verified in CI on Linux, on the reference bench machine
  ([Ongoing quality](design/ongoing-quality.md))
- ![Done][done] Complete user documentation: tutorials, Lua and visual-scripting references
- ![Done][done] Test protocols and release checklists written for the hardening phase, then passed
  ([Release protocols](design/release-protocols.md))
- ![In Progress][progress] Two showcase games (2D and 3D) authored only in the editor, each mixing rendering styles,
  picked from the sample games ([Showcase games](design/showcase-games.md))
- ![Done][done] Every game of the sample-game pool possible with the engine, built or not
  ([Pool](design/sample-games.md#sample-games-pool))
- ![Done][done] Physics for games on the SDK: variable part mass, orbits off the scene, character controller,
  fluids, position servos, moving a dynamic body from a script
  ([Game capabilities](design/game-capabilities.md#game-capabilities-physics))
- ![Done][done] Scale for games on the SDK: physics regions, time-rate subspaces, interstellar frames
  ([Game capabilities](design/game-capabilities.md#game-capabilities-physics))
- ![Done][done] Rendering for games on the SDK: quality presets with MSAA, editable meshes, isolated views, planet
  surroundings, oceans and maps, decals, cascade splits, sky and exposure from a script, turned widgets
  ([Game capabilities](design/game-capabilities.md#game-capabilities-rendering))
- ![Done][done] Modding for games on the SDK: messages between scripts, unknown components kept, render
  layers from packs, sandbox and time per mod
  ([Game capabilities](design/game-capabilities.md#game-capabilities-modding))
- ![Done][done] Planet worlds: liquid profiles, waves, under the surface, rivers, free ground layers and
  biomes, free-form small bodies
  ([Game capabilities](design/game-capabilities.md#game-capabilities-worlds))
- ![Done][done] A game with its own C++: host functions in Lua, its executable exported, a public build image
  ([Game capabilities](design/game-capabilities.md#game-capabilities-sdk))
- ![Done][done] Tools for games on the SDK: in-game editing, editor-like HUD, persistent worlds, storefront,
  patching mods, Owl Nest archive, user folder and command line
  ([Game capabilities](design/game-capabilities.md#game-capabilities-sdk))
- ![Done][done] Assemblies, terrain and settings for games on the SDK: part mass without a rebuild, several releases
  in one call, steady terrain under a moving eye, planets under MSAA, planet detail in the quality settings, frame
  rate from the settings, widget colours from Lua, terrain detail finer than the height map, text typed from Lua,
  lines at map distances, blended layers at a render scale, an `Orbit` placed from Lua, planets in order in scaled space,
  sunlight of stars on planets far apart, binary stars, render targets far from the floating origin, landing on a
  body the game moves, undocking from Lua, planets from data, craters and baked heights, no flare from an eclipsed
  star, lines at every quality
  ([Game capabilities](design/game-capabilities.md#game-capabilities-assemblies))
- ![Done][done] Craft in flight for games on the SDK: transfers and predicted paths, thrust on rails, resources and
  events on rails, loads, air and heat by part, soot and reentry glow, a drawing that bends, landed craft at rest,
  scenes kept in memory, script jobs
  ([Physics](physics.md#assembly-loads))
- ![Done][done] Weather and volumes: shadows and light of particles, wind, ray-marched volumes, smoke written
  at run time, shadows of volumes, volumetric planet clouds
  ([Game capabilities](design/game-capabilities.md#game-capabilities-weather))
- ![Done][done] Native plugins from a pack: versioned C interface, loaded by the runner and a game executable,
  adding render layers, components, Lua functions and physics steps
  ([Engine extension](design/engine-extension.md#engine-extension-plugins))
- ![Done][done] Sound control from Lua: pitch, position with its Doppler and filter of a playback, `SoundSource`
  of an entity started and stopped, a click sound on buttons and sliders
  ([Game capabilities](design/game-capabilities.md#game-capabilities-sound))
- ![In Progress][progress] Frame budget: steady far children, planets in budget, runtime safety on modest hardware,
  depth read once, temporal anti-aliasing and upscaling with a dynamic resolution, cached far shadows, unloaded far
  bodies, merged assemblies and impostors, Lua calls per assembly, frame-budget guards
  ([Game capabilities](design/game-capabilities.md#game-capabilities-budget))
- ![Done][done] Celestial bodies, vehicles, planets and low-level drawing frozen with the rest of the API
  ([Game capabilities](design/game-capabilities.md#game-capabilities-freeze))

## v0.8.0 -- 2026-12-04

**Goal:** Ship a game everywhere and play it together: every target exported from every Owl Nest host, Android and
the Web as new platforms, networked multiplayer on the v0.7.0 deterministic simulation, mods and plugins on one
extension mechanism, the gaps of the sample-game pool closed
([game export](design/game-export.md), [modding and platforms](design/modding-platforms.md),
[networking](design/simulation-networking.md)). Critical path: the build image, the network transport, the shaders
per target, Android and the Web.

- ![Done][done] Build images, made by the maintainer: an Android image with the NDK, a Web image with emsdk and a
  headless browser ([Game export](design/game-export.md#game-export-templates))
- ![Done][done] Release pipeline: each runner built once and published as an archive, the Android, Web and arm64
  runners at night and at release, `runners.json` and the Web runner in each Owl Nest package ([Game export](design/game-export.md#game-export-templates))
- ![Done][done] Every target exported from every host: the host and Web runners in each Owl Nest, the others
  downloaded from the runner server or imported, checked against the Nest's version
  ([Game export](design/game-export.md#game-export-targets))
- ![Done][done] Shaders baked by the host for each target, a runner without shader compiler: desktop, Android and the
  Web ([Game export](design/game-export.md#game-export-shaders))
- ![Done][done] The APK of a game generated by Owl Nest on a Linux or Windows workstation, without the Android
  SDK nor a JDK: the Android runner libraries, the binary manifest and the icon written by the Nest, aligned and
  signed ([Game export](design/game-export.md#game-export-targets))
- ![Done][done] Signing at export: Authenticode from a `.pfx` or a custom command, APK v2 / v3, debug and
  release keystores ([Game export](design/game-export.md#game-export-signing))
- ![Done][done] Exported Windows games carry their project icon in the executable, not only on the window
  ([Game export](design/game-export.md#game-export-targets))
- ![Done][done] Linux AppImage beside the portable tar.gz, and the Android App Bundle (AAB) for Google Play, all written
  in C++ from any host, without an external tool ([Game export](design/game-export.md#game-export-targets))
- ![Done][done] Export report: size per target, baked shaders, unused assets, warnings
  ([Game export](design/game-export.md#game-export-report))
- ![Done][done] Smoke test of every exported target in CI: the desktop ones, the AppImage, the Web game in a headless
  browser and the Android packages through the SDK tools ([Game export](design/game-export.md#game-export-smoke-tests))
- ![Done][done] Android: window and input backend, Vulkan, signed APK; played on a phone
  ([Platforms](design/modding-platforms.md#platforms-android))
- ![Done][done] Touch screen input: taps and drags as pointer events, pinch and two-finger pan, the HUD usable by touch,
  `touch_drag` bindings; played on a phone ([Input](design/windowing-input.md#input-touch))
- ![Done][done] Web export through a WebGPU Owl RHI backend, run in the browser from Owl Nest: the build, the tests,
  the runner, 2D and 3D rendering, the export and its local server ([Platforms](design/modding-platforms.md#platforms-web))
- ![Done][done] Gamepad improvements: rebinding by the player, haptics (Android), joysticks and throttles with many axes
  ([Input](design/windowing-input.md#input-gamepad-extras))
- ![Done][done] Network transport layer (reliable UDP, authoritative server, connection management), desktop and Android
  ([Networking](networking.md))
- ![Done][done] Network transport in the browser: WebSocket to a native server, a Web client in every networked
  game, a desktop server taking ENet and WebSocket clients at once ([Networking](design/simulation-networking.md#networking-multiplayer))
- ![Done][done] Entity replication (replicated components, interpolation, prediction, authority)
  ([Replication](networking.md#networking-replication))
- ![Done][done] Lockstep network model on the bit-exact simulation, desync detection by world hash
  ([Lockstep](networking.md#networking-lockstep))
- ![Done][done] Fair matches: input type in the lobby, server-side lag compensation, minimum hardware profile
  ([Fair play](networking.md#networking-fair-play))
- ![Done][done] RPC system (Lua `rpc_server` / `rpc_client` / `rpc_all`, reliable and unreliable)
  ([Remote calls](networking.md#networking-rpc))
- ![Done][done] Lobby and session management ([Game session](networking.md#networking-game-session))
- ![Done][done] Network debugging tools (latency / loss simulation, stats overlay)
  ([Debugging](networking.md#networking-debugging))
- ![Done][done] Interest management: relevance areas and priorities, a client receives only what is near it
  ([Interest management](networking.md#networking-interest))
- ![Done][done] Extension packs: one format and one loader for game mods and for data and script plugins
  ([Mods and extension packs](mods.md))
- ![Done][done] Mod loading system (`.owlmod` packs, manifest, load order, asset overrides)
  ([Mods and extension packs](mods.md))
- ![Done][done] Lua mod API (custom components, game event hooks, sandboxed) ([Mods and extension packs](mods.md))
- ![Done][done] In-game mod manager (enable / disable / reorder, conflict detection) ([Mods and extension packs](mods.md))
- ![Done][done] Data and script plugins: material and script nodes, templates, game rules, shared by a project
  on every target ([Mods and extension packs](mods.md))
- ![Done][done] Owl Nest plugins: panels, commands, inspector drawers, document types, importers
  ([Owl Nest plugins](mods.md#mods-nest-plugins))
- ![Done][done] Every engine gap of the sample games closed (Lua voxel table, saved procedural chunks, voxel edits without
  a captured cursor, tilemap switch, saved raycast walls, isometric zoom, camera size and field of view, PCG graphs at
  run time), Sokoban on one scene, and the pool audited against the engine ([Gaps](design/sample-games.md#sample-games-gaps))

## Earlier versions

What the earlier versions shipped is in the [Changelog](changelog.md).

## Badge Legend

- ![Done][done] Completed features
- ![In Progress][progress] Features currently being implemented
- ![Planned][planned] Features that are planned but not yet being worked on
- ![To evaluate][evaluate] Options to study before committing to them; they may be dropped
- ![Ongoing][ongoing] Permanent commitments maintained across every release

[done]: https://img.shields.io/badge/-Done-2ea043?style=flat-square

[progress]: https://img.shields.io/badge/-In_Progress-d29922?style=flat-square

[planned]: https://img.shields.io/badge/-Planned-1f6feb?style=flat-square

[evaluate]: https://img.shields.io/badge/-To_evaluate-8250df?style=flat-square

[ongoing]: https://img.shields.io/badge/-Ongoing-6e7781?style=flat-square
