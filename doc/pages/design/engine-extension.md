# Engine extension {#page-design-engine-extension}

[TOC]

How a game adds to Owl Engine or replaces a part of it without changing the sources of the engine: one library with
open registries first, native plugins on top of them, a split into several libraries only when a need calls for it.
Every item of this page is an addition under the [API freeze](../api_stability.md).

```mermaid
flowchart LR
    Game[Game executable] -->|registers before start| Reg[Registries]
    Plugin[Native plugin] -->|entry point fills| Reg
    Reg --> Ctx[EngineContext]
    Ctx --> Backends[GPU, sound, window, input backends]
    Ctx --> Layers[Render layers, components, Lua functions]
```

## What a game extends {#engine-extension-today}

| Area           | Extension point                                         | What a game adds                                   |
|----------------|---------------------------------------------------------|----------------------------------------------------|
| Components     | `scene::ComponentRegistry`, components declared in Lua  | Its own components, saved and inspected            |
| Rendering      | `renderer::RenderLayerFactory` (string key)             | A rendering style of its own in the renderer stack |
| Lua            | `script::ScriptEngine::registerHostFunction`            | C++ functions of the game called from its scripts  |
| Store          | `platform::Storefront`                                  | Achievements, cloud saves and presence of a store  |
| Data, scripts  | Extension packs ([Mods](../mods.md))                    | Assets, rules, nodes, patches                      |
| Owl Nest       | `CommandRegistry`, `session::PluginHost`                | Commands, panels, drawers, document types          |

A game with its own executable ([game capabilities](game-capabilities.md#game-capabilities-sdk)) fills these
registries before it creates its `EngineContext`.

## Closed points {#engine-extension-closed}

| Area          | Public type                                  | What closes it                                                                                       |
|---------------|----------------------------------------------|------------------------------------------------------------------------------------------------------|
| GPU backend   | `renderer::gpu::RenderAPI` (abstract)        | `RenderAPI::Type` lists Null, OpenGL, Vulkan, WebGpu; the `create` of every GPU object switches on it |
| Shaders       | Slang targets of `OwlShaderBake`             | One target per built-in backend: an outside backend has no shader target to declare                 |
| Sound         | `sound::SoundAPI` (abstract)                 | `SoundAPI::Type` lists Null, OpenAl; `SoundAPI::create` switches on it                               |
| Window        | `window::Window` (abstract)                  | `window::Type` lists Null, Glfw, Android                                                             |
| Input devices | `InputDevice` (private)                      | Not in the public API                                                                                |
| Physics       | `physics::PhysicCommand` (final, static)     | Jolt is the API: assemblies, joints, characters, regions; no backend interface                       |

No public header switches over one of these enums, so each point opens by additions alone.

## Open backends {#engine-extension-backends}

- One registry per backend family (GPU, sound, window, input devices), keyed by name. The built-in backends register
  themselves in it the way an outside backend does.
- A GPU backend registers one factory for its `RenderAPI` and every GPU object the [Owl RHI](owl-rhi.md) lists
  (textures, shaders, buffers, framebuffers, draw data, compute), and the Slang target its shaders are baked to.
- Each `Type` enum gains an `External` value; `getBackendName()` names the backend, and the settings, `runner.yml` and
  the command line pick a backend by name.
- `InputDevice` becomes public, with its `*_impl` functions as the interface of an input backend.
- A game registers its backends from its executable, linked statically: it works on every target, the Web included.
- Physics is not a backend: a `PhysicsSettings` option leaves the Jolt world out, and a step callback lets a game run
  its own simulation on the transforms of the scene.
- A user interface of the game is a render layer reading the input frame: no further point is needed.

Rules for every interface an outside code implements:

- A new virtual function has a default body, never a pure one: a pure virtual breaks every outside implementation.
- A new virtual function changes the vtable: the ABI report shows it, the next minor version carries it.
- An enum of backends gains values, never loses or renumbers one.

## Native plugins {#engine-extension-plugins}

- A native plugin is a shared library whose entry point fills the registries above: backends, render layers,
  components, Lua functions.
- It talks to the engine over a versioned C interface with a thin C++ header on top
  ([plugins](modding-platforms.md#modding-plugins)); a plugin built for Owl x.y loads in any x.z with z ≥ y, checked at
  load.
- Desktop and Android load plugins; the Web has no runtime loading, a Web game links its extensions.
- Native code runs with the rights of the game: a game chooses whether its mods may carry native plugins, off by
  default.
- A pack names its plugins in its manifest, one binary per platform; the runner and a game executable load them with
  the pack, and a plugin adds render layers, components, Lua functions and physics steps.

## Library split {#engine-extension-split}

- `OwlEngine` is one library, shared or static, its optional modules chosen at build time
  ([engine modules](../building.md#engine-modules)).
- A split gives `OwlCore`, `OwlRender`, `OwlAudio`, `OwlPhysics`, `OwlNetwork`, `OwlScript` and `OwlGui`, with
  `Owl::OwlEngine` kept as an interface target linking them all: a consumer of `find_package(OwlEngine COMPONENTS …)`
  builds unchanged.
- It brings a game the libraries it uses only, and a module developed and versioned apart.
- It costs an exported symbol set and an ABI report per library, the registries kept in `OwlCore` alone (a static
  defined in a header is duplicated per shared library), the MinGW export rules on every boundary, no link-time
  optimisation across libraries, and Conan components; the Web and Android link statically anyway.
- It waits for a module developed outside this repository or a game whose size calls for it: open backends give the
  replacement without it.

## Order {#engine-extension-order}

1. Native plugins on the registries that exist (render layers, components, Lua functions) and the physics step
   callback, in 1.0.
2. Open backends, a plugin then registering backends too.
3. The library split, when one of its conditions holds.
