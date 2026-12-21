# The Game Executable {#page-game-executable}

[TOC]

**Level:** Advanced. **Read first:** [Scripting](scripting.md#scripting-host-functions), [Projects and Export](editor_projects.md#exporting-a-game).

A game made with Owl Nest runs on `OwlGameRunner`, the program every export copies. A game with C++ of its own (functions
its Lua scripts call, a store SDK, its own layers) is a program of its own, built against the Engine SDK, and the export
ships it in place of the runner. This page describes that program: its entry point, how it finds its assets, what of the runner
it has to do itself, and how the export ships it.

## The example {#game-executable-example}

The SDK carries a complete example in `share/owl/examples/game_executable/` (`examples/game_executable/` in the sources):

| File                   | Content                                                                             |
|------------------------|-------------------------------------------------------------------------------------|
| `CMakeLists.txt`       | A CMake project: `find_package(OwlEngine)`, one executable linking `Owl::OwlEngine` |
| `main.cpp`             | The entry point, the host function `game.greet`, the reading of `runner.yml`        |
| `GameLayer.h` / `.cpp` | The layer that loads the first scene and plays it                                   |
| `project/`             | An Owl project: a scene, a Lua script calling `game.greet`, `owl_project.yml`       |

```bash
cmake -S share/owl/examples/game_executable -B build -DCMAKE_PREFIX_PATH=<unpacked SDK>
cmake --build build
build/example_game --assets share/owl/examples/game_executable/project
```

`--headless` runs on the Null window, renderer and sound backends, and `--expect-quit N` fails the run when the scene has
not asked to quit within `N` frames. `SdkCheck` builds and plays the example this way against every packaged SDK, so it
stays a working template. The build copies the engine libraries next to the executable: an export ships the folder
of the executable.

## Entry point {#game-executable-entry}

`app/EntryPoint.h` defines `main`; the program defines `owl::app::createApplication(argc, argv)` and returns the
application. Everything the game does before the window exists goes there:

```c++
auto owl::app::createApplication(int iArgc, char** iArgv) -> shared<Application> {
    script::ScriptEngine::registerHostFunction("game.greet", greet);   // before any scene loads
    AppParams params{.args = iArgv, .name = "My Game", .argCount = iArgc, .packFile = packFile};
    return mkShared<MyGame>(params);                                   // pushes its layers in its constructor
}
```

The [host functions](scripting.md#scripting-host-functions) must be registered before the first scene loads: a Lua state keeps
what it was given when created. A store SDK, a module or a custom layer is created here too
(a store SDK stays a game module).

## Packages and mounting {#game-executable-mounting}

An exported game folder holds the executable, its libraries, `<GameName>.owlpack` and `runner.yml`. The runner opens the
pack from the folder of its executable; the game executable does the same:

1. Make the folder of the executable the working directory (the example does it first thing in `createApplication`).
2. Read `runner.yml` (`RunnerConfig`: `PackFile`, `GameName`, `FirstScene`, window size, renderer stack, ...) with
   `core::YamlDocument`.
3. Give `PackFile` to `AppParams::packFile`: the application opens the pack before the renderer starts, and
   `Application::loadFromPack` reads its entries in memory, scenes, scripts, textures, sounds and shaders. Nothing is extracted.
4. Without a pack (development), add the project folder with `Application::addAssetDirectory`: scenes and scripts load
   from the disk, and the hot reload is available.

The mods of the game are `.owlmod` files of the `mods/` folder, mounted through `Application::getModManager`
and `Application::applyMods`; a game executable that wants them does what the runner does.

## What the runner does, and what the game takes over {#game-executable-runner-role}

The runner is `OwlGameRunner` (a window, the runner layer) plus its options (`--headless`, `--smoke-test`, `--scenario`, `--record` and
`--replay`, the frame bench). A game executable keeps its own command line and replaces the runner layer by its own layer. The runner layer
does these jobs; a game executable chooses which it needs:

| Job                                               | In the game executable                                                                                        |
|---------------------------------------------------|---------------------------------------------------------------------------------------------------------------|
| Read `runner.yml`, open the pack, size the window | `createApplication`: `AppParams`                                                                              |
| Load the first scene, install the renderer stack  | `SceneSerializer::deserializeFromBuffer`, `Renderer::setRenderStack` with `RenderStack::buildFromConfig`      |
| Play the scene                                    | `Scene::onStartRuntime`, `onUpdateRuntime` each frame, `onEndRuntime` at the end                              |
| Quit request of `scene.quit()`                    | `Scene::quitRequested`, then `Application::close`                                                             |
| Settings, input actions, localisation, mods       | `EngineContext` (`getSettings`, `setDefaultHud`, ...) and the managers of the application, as the runner does |
| Level changes, autosave, saves                    | `scene::LevelLoader`, `scene::Autosave`, `scene::SaveManager`                                                 |

The example does the first four rows, which is what a game made of one scene and its scripts needs. The source of the
runner layer (`source/owlnest/runner/RunnerLayer.cpp`) is the reference for the others.

## Shipping it with the export {#game-executable-export}

In **Project Settings > General**, the **Game Executable** fields (one per desktop target: `linux-x64`, `linux-arm64`,
`windows-x64`) name the program, relative to the project. The key is `gameExecutables` of `owl_project.yml`:

```yaml
OwlProject:
  gameExecutables:
    linux-x64: ../build/example_game
    windows-x64: ../build/example_game.exe
```

For a target with an executable, the export copies it in place of `OwlGameRunner` (named after the game, with the project icon on
Windows), copies the shared libraries of its folder, writes the pack, `runner.yml` and the launcher as usual, and needs no
runner download. A target without one keeps the runner. The Android and Web targets always use their runner. The export
dialog shows the executable in place of the runner state, and a missing file is listed before the export.

From the command line:

```bash
OwlNest --export <project> <output> --target linux-x64                              # the executable of the project
OwlNest --export <project> <output> --target linux-x64 --game-executable build/game  # or the one named here
```

The libraries beside the executable must be those of the engine version the game was built with: the SDK's
`lib/` folder, copied by the CMake project of the example.

## Storefront {#game-executable-storefront}

A store SDK (Steamworks and the like) is game code: the game executable links it, derives a class from `platform::Storefront`
(achievements, statistics, cloud files, presence, overlay) and gives it to the engine in `createApplication`:

```c++
auto app = mkShared<MyGame>(params);
app->getEngineContext().setStorefront(mkUniq<SteamStorefront>());
```

The Lua `store` table calls it ([Scripting](scripting.md#scripting-storefront)). Without one, the default
implementation does nothing. The implementation pumps the callbacks of its SDK from a layer of the game and tells the
engine when the store overlay opens or closes with `notifyOverlay`.
