# Projects and Export {#page-editor-projects}

[TOC]

**Level:** Beginner. **Read first:** [The Owl Nest window](editor.md).

A project is a folder holding an `owl_project.yml` and its assets: scenes, scripts, textures, sounds, HUDs. Owl Nest
opens one project at a time and exports it as a game folder players can run without the editor.

## Opening and closing

- **New project** (File screen) asks for a [template](#project-templates), a name and a location in the
  [New Project dialog](#new-project-dialog), creates `<location>/<name>` and opens its first scene.
- **Open project** takes the folder or its `owl_project.yml`; the recent projects of the File screen reopen with a
  click. `OwlNest --project <folder or owl_project.yml>` opens one from the command line.
- Opening a project closes the current one first: Play stops, the session is recorded, unsaved changes go to the
  [recovery](#autosave-and-crash-recovery) and every document closes. Two projects using the same asset names never
  see each other's files.
- **Session restore**: reopening a project restores its open tabs, the active tab and the selected entity instead of
  its first scene (a missing file is skipped with a warning). The dock layout is shared by every project.

## Project templates

| Template      | Tags             | Renderer stack                            | Content                                                                              |
|---------------|------------------|-------------------------------------------|--------------------------------------------------------------------------------------|
| Empty 2D      | 2D               | `world` (2D), `ui`                        | Camera, ground, player sprite moved by Lua (WASD), HUD title                         |
| 2D platformer | 2D               | `world` (2D), `ui`                        | Jolt ground and platforms, Lua player (A/D, space), camera on it                     |
| 3D            | 3D               | `mesh_world`, `ui`                        | Ground and crate meshes, sun, procedural sky, `FirstPersonController`                |
| Isometric     | Iso, 2D          | `world`, `iso_world`, `ui`                | Tilemap island, tree and lamp sprites, Lua flag (WASD), camera on it                 |
| Raycast       | Raycast          | `raycast_world`, `ui`                     | Tilemap room, Lua first-person player (W/S, A/D), HUD hint                           |
| Voxel         | Voxel, 3D        | `voxel_world`, `ui`                       | Procedural streamed terrain, sky, sun, voxel player (WASD, space)                    |
| Mixed styles  | Mixed, 3D, 2D... | all of the above, `billboards`, `minimap` | 3D yard, 2D billboards, 2D minimap in one frame; keys 1-3: `room.owl`, `terrain.owl` |

Every template opens on a playable scene moved with the built-in `move` action, ships an `input_actions.yml` with the
built-in [input actions](editor_documents.md#editor-action-map) and has a scenario (`test/unit/scenarios/template_*`).
The templates are the folders of `engine_assets/project_templates/`: a folder there with a `template.yml` and an
`owl_project.yml` is a template too. `template.yml` holds the `name`, the one-line `description`, the `order` in the
dialog, the style `tags` and the `contents` lines shown in the details; `preview.png` beside it (480 x 270, captured
with `OwlRunner --frame-bench <scene> --project <template> --capture preview.png --size 480x270`) is its image. Neither
file is copied into the new project. `tools/demo/generate_templates.py` writes the meshes and the isometric atlas,
tileset and map of the templates.

### New Project dialog

**New project** (File screen) opens a dialog in three parts:

- **Templates**: a card per template with its preview, name, description and tags; the chips above filter the cards by
  tag (**All**, 2D, 3D, Iso, Raycast, Voxel, Mixed). Click a card to select it, double-click to create; the arrow keys
  walk the cards.
- **Details**: the larger preview, the tags, the description and the **Contents** of the selected template.
- **Project**: the **Name** (also the folder name) and the **Location** (typed, or picked with the folder button). The
  dialog checks them as you type: a name holding `/ \ : * ? " < > |` or a leading or trailing space or dot, a location
  that is not a folder and a project folder that already holds files are refused with the reason, and **Create** stays
  disabled; otherwise it shows the folder it creates. A free name (`MyGame`, `MyGame2`...) is proposed.

**Create** (or Enter) copies the template into `<location>/<name>`, renames the project and opens its first scene;
**Cancel** or Escape closes the dialog. Without any template installed, the project starts empty.

## Project Settings

**Home > Project > Settings** edits the project in six tabs, the dialog fitting the screen; **OK** writes `owl_project.yml`, **Cancel** drops
the changes (they are not undo steps).

| Section        | Fields                                                                                                                            |
|----------------|-----------------------------------------------------------------------------------------------------------------------------------|
| General        | Name, first scene, default HUD (for the scenes that name none), default HUD theme, mod screen, version, author, description, icon |
| Window         | Width (320 to 7680), height (240 to 4320), fullscreen, resizable, ImGui overlay                                                   |
| Input          | Gamepad mappings file (SDL_GameControllerDB format), **Edit Input Actions**                                                       |
| Simulation     | Tick rate (1 to 1000 per second, 60 by default), max ticks per frame (1 to 64, 8 by default)                                      |
| Renderer Stack | The layers that draw every scene, in order, with their configuration                                                              |
| Network        | The rules of the matches: model, players, crossplay, minimum machine, lockstep and snapshot rates                                 |
| Mods           | The permissions refused to every mod and plugin, whatever its manifest asks: network, user files, store, host functions             |

The **Network** tab writes the `network:` block ([match rules](networking.md#networking-rules)).
**Mod Screen** (`ModScreen`, forwarded to `runner.yml`) names the scene `mods.open_screen` opens; empty, the game uses the screen of the engine ([Mods](mods.md#mods-manager)).
The **Mods** tab writes `RefusedModPermissions` (forwarded to `runner.yml`): a permission it refuses stays out of reach
of every pack ([What a mod can reach](mods.md#mods-sandbox)). **Allow nativePlugins** (`AllowNativePlugins`, off by default) lets the packs load their [native plugins](mods.md#mods-native).
A **Game Executable** field per desktop target names the game's own C++ program, shipped in place of the runner
([The game executable](game_executable.md)). An empty version follows the engine version and an empty icon gives the Owl logo. **ImGui Overlay** (off by default)
makes the exported game create an ImGui layer and pack its fonts, for a game whose C++ code draws with ImGui; a game
drawing its interface with HUDs leaves it off. The tick rate applies from the next Play
([fixed simulation tick](scene.md#fixed-tick)); the window and simulation settings are what the exported game uses.
`owl_project.yml` and `input_actions.yml` are read again while Owl Nest is open when they change on disk (a text editor,
a version control checkout): the project settings, the renderer stack of the scenes and the input actions apply at once,
without reopening the project. A file that no longer parses is reported in the log and the settings in use are kept.
`game_settings.yml`, beside `owl_project.yml`, holds the default game settings the player can change through the Lua
`settings` API.

## Autosave and crash recovery

Every modified document of the project (scene, script, tilemap, tileset, animation, node graph) is copied aside every
60 seconds (**Settings > General > Autosave Every**, 0 turns it off) and when the editor quits or the project
closes. The copies sit in `OwlNest_recovery/` beside the editor settings and never replace your files.

When a project opens with copies newer than their files (after a crash, or a quit without saving), a prompt offers
them: **Recover** reopens each document with its changes, marked modified; **Discard** deletes the copies. Saving a
document drops its copy.

### Crash reports {#editor-projects-crash-reports}

A crash of Owl Nest, or of a game run from it or exported, leaves a report folder in `crash_reports/` beside the
settings: `report.txt` (the application, the engine version, the system, the renderer and the GPU, what crashed, the
call stack as module and offset) and a copy of the log. Nothing leaves the computer by itself.

The handlers catch fatal signals on Linux and Android (on an alternate stack, chaining the previous handlers), the
unhandled exception filter and `SIGABRT` on Windows, and `std::terminate`; the Web build has none. The details are
formatted before the crash into a double buffer, and the handler writes only fixed buffers. The API is in
`debug/CrashReporter.h`: `installCrashReporter`, `setCrashDetail`, `writeCrashReport`, `pendingCrashReports`,
`acknowledgeCrashReport`, `pruneCrashReports` and `crashIssueUrl`.

At its next start, Owl Nest shows **Owl Nest Crashed** with the reports not seen yet, newest first. **Open Folder**
shows the selected report in the file manager; **Report on GitHub** opens a new issue of Owl in the browser, its title
and body filled from the report: zip the folder and attach it before sending. **Close** marks the reports as seen; the
folders stay, the 20 newest are kept. An exported game writes its reports the same way and names the last one in its
log at the next start. The offsets resolve with the unstripped library of the build:
`llvm-addr2line -f -C -e libOwlEngine.so <offset>`.

## Upgrading a project {#editor-projects-upgrade}

Every document of a project carries the version of its format (`FormatVersion`), and `owl_project.yml` records the
engine version that created or last upgraded the project (`engineVersion`). When a project opens in another version
of Owl Nest, its documents are scanned first (folders whose name starts with a dot excepted); when some are in an earlier
format, the **Upgrade Project?** prompt lists them by format:

- **Back Up and Upgrade** copies the project folder next to it (`<folder>_backup_<version>_<date>`), rewrites each
  older document in the current format and records the engine version;
- **Not Now** opens the project as it is: each document is migrated in memory when it loads and written in the
  current format when it is saved, and the prompt comes back at the next opening.

A document written by a newer Owl blocks the upgrade: the prompt names it and nothing is migrated. A document whose
`FormatVersion` is not a positive integer is listed and left as it is. The `project.upgrade` command runs the same
upgrade (`check=true` only counts the documents, `backup=false` skips the copy), and so does the command line:

```bash
OwlNest --upgrade <project dir> [--no-backup]
```

It also creates the missing `.owlmeta` sidecars and rewrites the asset references of the project documents by GUID, as
the `asset.upgrade_references` command does.

## Exporting a game

Packing copies the scene and every asset it references into one folder, so the game runs without Owl Nest:

1. Press `Ctrl+S` on every tab you changed.
2. Choose **Home > Project > Pack Game** (or **Package the game** in the File screen). Owl Nest lists the missing
   references (textures, sounds, scripts, scenes): cancel to fix them, or pack anyway.
3. Choose the **Output folder** (**Browse...**). Owl Nest writes `<output>/<GameName>/` behind a progress dialog;
   spaces and reserved characters of the name become `_`.
4. Open that folder and run the game from there. Copy the whole folder to give it away.

The folder holds:

| File                                 | Content                                                                                                                                                                           |
|--------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `<GameName>.owlpack`                 | The assets the scenes reference, the shaders of the renderers the game uses (project shaders compiled), the fonts and their atlases, `game_settings.yml`                          |
| `<GameName>` / `.exe`                | The game executable (a copy of `OwlGameRunner`); on Windows it carries the project icon Explorer and the taskbar show                                                             |
| `*.so` / `*.dll`                     | The shared libraries of the engine                                                                                                                                                |
| `runner.yml`                         | First scene, pack, window, renderer stack, renderer families, ImGui, icon                                                                                                         |
| `game_info.yml`                      | Name, version, author, description, engine version, date, platform                                                                                                                |
| `mods/<id>.owlmod`                   | The enabled extension packs of the project, mounted by the game as mods, without their editor side (`editorScript`, `editor/`) ([Mods and extension packs](mods.md))              |
| `launch.sh` (Linux)                  | Starts the game with its libraries                                                                                                                                                |
| `<GameName>.tar.gz` (Linux)          | The game folder as a portable archive, next to it                                                                                                                                 |
| `<GameName>-<arch>.AppImage` (Linux) | The game as one file, `<arch>` being `x86_64` or `aarch64`: it unpacks itself in the user cache and starts, with no FUSE ([Distributable files](#editor-projects-distributables)) |
| `<GameName>.zip` (Windows)           | The game folder as an archive, next to it                                                                                                                                         |
| icon                                 | The project icon, or the Owl logo                                                                                                                                                 |

The game initialises the renderer families of its renderer stack only (`Renderers` in `runner.yml`): raycast,
isometric, and `Renderer3D` for a mesh or voxel layer or a scene with an `Environment`. Owl Nest itself keeps every
renderer. The end of the export lists those families, the number of engine shader files left out and the number of
project shaders compiled. The game reads everything from its pack in memory and writes nothing next to itself.

### Export report {#editor-projects-export-report}

When the export ends, the **Export Report** window replaces the progress dialog: a **Summary** (folder, platform, total
size and the size of the pack, the runner, the libraries and the other files, assets packed and cooked, renderer
families, shaders baked and for which targets, engine files left out, mods), the **Unused Assets** (asset files of the
project the scan did not pack: candidates to delete or to reference) and the **Warnings** (the validation ones and
what the export could not write). The same report is written as `export_report.yml` in the game folder, and
`OwlNest --export` prints its summary ([Game export](design/game-export.md#game-export-report)).

The **Target platform** of the dialog picks the platform of the game: this computer (the table above), another
desktop (**Linux (x64)**, **Linux (arm64)**, **Windows (x64)**), **Android (arm64)** (the APK of the game, signed with the
debug key of Owl Nest, a debug.p12 keystore in the user directory, made at the first Android export; **Also write the App Bundle (.aab) for Google Play** adds the bundle the Play Console takes) or **Web (browser)**: the page of the Web runner as `index.html`, the shaders as WGSL and
the `files.json` the page fetches. With **Run in browser when done**, Owl Nest serves a Web export on `127.0.0.1`
(cross-origin isolated, as the threads of the page need) and opens it in the default browser, until the next Web export
or the end of the session.

Owl Nest ships the runner of its own platform and the Web runner. The runner of another desktop is downloaded once,
with **Download**, from the **Runner Server** of the settings (`https://owl.argawaen.net` by default, or a mirror
answering the same paths), into the runners folder of the user directory, shared by every project. Without network,
**Import Runner...** takes the archive downloaded by hand from the revision page of the site. Only the runners of the
release of this Owl Nest are accepted: their size and SHA-256 come from the `runners.json` next to Owl Nest
([Game export](design/game-export.md#game-export-templates)). An Owl Nest built from the sources has no `runners.json`:
its **Import Runner...** takes any `OwlGameRunner-<version>-<hash>-<target>.tar.gz` of its own version, unchecked, such
as the one `ci_action.py PackageRunner android-arm64` writes in the build tree, or a nightly one. The command line downloads a missing runner the same way:
`OwlNest --export <project> <dir> --target windows-x64 [--runner-server <url>]`; `--target android --aab` also writes the App Bundle. `--game-executable <file>` ships the game's own executable in place of the runner ([The game executable](game_executable.md)). `OwlNest --help` prints every option and exits ([Command line](design/game-export.md#game-export-cli)).

### Distributable files {#editor-projects-distributables}

A Linux export also writes, beside the game folder, what a player downloads: `<GameName>.tar.gz`, the folder as a
portable archive, and `<GameName>-<arch>.AppImage`, the game as one file. Both come from any desktop, whatever the
platform of the game, written by Owl Nest itself without an archiver. The AppImage starts like any other
(`chmod +x`, then run it); it needs no FUSE: it unpacks the game once in `~/.cache/owl-appimage/` (a folder per
version of the game, free to delete) and starts it from there. `--appimage-extract` unpacks it in a folder named squashfs-root,
`--appimage-offset` tells where its image starts. The runtime that does this comes with the runner of each Linux
target, so an export for another architecture needs that runner downloaded first. On the command line,
`--no-archives` writes the game folder alone.

An Android export writes the APK; the **App Bundle** option (`--aab` on the command line) adds `<GameName>.aab`, the
format Google Play takes. Sign it with your upload keystore (**Android Keystore** in the settings): without one it
carries the debug key, which the store refuses. bundletool reads it as it reads any bundle.

### Signing at export {#editor-projects-signing}

Pack Game signs what the Settings name, under **Windows Certificate**, **Windows Sign Command** and **Android
Keystore**. A Windows game is signed with Authenticode (SHA-256, no time stamp) from a PKCS #12 `.pfx`, or by the command
(`{file}` stands for the executable) when no certificate is set, which covers cloud signing services and tokens. The
APK and the App Bundle are releases (not debuggable) signed with the keystore; without one the APK is debuggable and
signed with the debug key. The wizard asks
the password of the certificate or keystore and keeps it for this export only. `OwlNest --export` does not sign.
([Game export](design/game-export.md#game-export-signing)).

The **Android Package** of the project settings is the identity of the game on Android (`com.studio.game`); empty, it
is `org.owlengine.` followed by the project name. The version of the project gives the version code of the APK (`1.2.3`
is 10203).

**Scene > Scene > Pack Scene** packs the active scene alone into an `.owlpack`.

The same export runs without a window, as the CI does; `--headless` plays on the Null backends and
`--smoke-test [frames]` plays every scene of the pack, exiting with 1 on any logged error:

```bash
OwlNest --export <project dir or owl_project.yml> <output dir>
<output dir>/<GameName>/launch.sh --headless --smoke-test 60
<output dir>/<GameName>-x86_64.AppImage --headless --smoke-test 60
```

Cooked assets are cached in `<project>/.owl/cache/cooked/`; `--cook-cache <dir>` puts the cache elsewhere (a CI
workspace shared between builds).

```bash
OwlNest --export <project> <output dir> --cook-cache <cache dir>
```

On Windows the game executable is not signed: SmartScreen may warn the players at the first start (**More info**,
then **Run anyway**).
