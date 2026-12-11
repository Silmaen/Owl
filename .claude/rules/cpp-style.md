---
paths:
  - "**/*.cpp"
  - "**/*.h"
  - "**/*.hpp"
---

# C++ Code Style (C++23)

## Formatting

- **Tabs** for indentation (width 4), continuation indent 8
- **120-character** column limit
- Braces attach to previous line (Allman not used)
- No indentation inside namespaces
- Closing namespace comment: `}// namespace owl::module`
- Pointer/reference binds left: `int* ptr`, `const std::string& ref`
- `#pragma once` (no include guards)
- Insert newline at end of file

## Spacing

- **One blank line between consecutive function/method declarations** (including `= delete` / `= default` rule-of-five members).
- **One blank line after `OWL_PROFILE_FUNCTION()`** before the function body proper.
- **Blank line BEFORE `OWL_DIAG_PUSH`** and **AFTER `OWL_DIAG_POP`** — but **no blank** immediately after `PUSH` or before `POP`. Treat the `PUSH ... POP` block as a contiguous unit:
  ```c++
  // ...code above...

  OWL_DIAG_PUSH
  OWL_DIAG_DISABLE_CLANG("-Wshadow")
  #include <external_header.h>
  OWL_DIAG_POP

  // ...code below...
  ```
- **No blank line between `template<...>` (or `[[attribute]]`) and the declaration that follows** — they form a single declaration.
- **No blank line between an access specifier (`public:` / `private:` / `protected:`) and the first member** that follows.

## File Header

Every file starts with a Doxygen header:
```c++
/**
 * @file FileName.h
 * @author Silmaen
 * @date DD/MM/YYYY
 * Copyright (c) YYYY All rights reserved.
 * All modification must get authorization from the author.
 */
```

## Include Order

1. `"owlpch.h"` first in `.cpp` files (precompiled header, engine library only)
2. Local project headers (quoted `"..."`)
3. External/third-party headers (angle brackets `<...>`)
4. Standard library headers (angle brackets `<...>`)

**Include what you use.** Every file includes the header of each standard symbol it names (`<cstdint>` for
`uint32_t`, `<cstddef>` for `size_t`, `<mutex>`, `<string>`, `<vector>`, `<utility>` for `std::forward`, …) and
the project header of each macro or type it uses (`core/Macros.h` for `OWL_DIAG_PUSH`, `core/Core.h` for
`OWL_API`). Never count on a transitive include of the standard library: a recent libstdc++ (MSYS2) drops them and
`owlpch.h` hides the gap everywhere else. A `.cpp` may rely on its own header and on `owlpch.h`. Two gates:
`CodeStyle` (`std-includes` sub-check) and `./docker_run.sh poetry run python ci_action.py IncludeCheck
linux-include-check` (every header and source compiled alone, no PCH, strict libc++).

## Naming Conventions

### Identifier shape

| Element           | Convention              | Example                             |
|-------------------|-------------------------|-------------------------------------|
| Classes/Types     | PascalCase              | `EditorLayer`, `WindowResizeEvent`  |
| Member variables  | `m_` prefix + camelCase | `m_activeScene`, `m_state`          |
| Pointer members   | `mp_` prefix            | `mp_appWindow`                      |
| Static members    | `s_` prefix             | `s_instance`                        |
| Global statics    | `g_` prefix             | `g_DefaultFrequency`                |
| Input parameters  | `i` prefix              | `iTimeStep`, `iScenePath`           |
| Output parameters | `o` prefix              | `oResult`                           |
| In/out parameters | `io` prefix             | `ioEvent`, `ioEntity`               |
| Local variables   | camelCase               | `eventDispatcher`, `levelPath`      |
| Enum values       | PascalCase              | `State::Play`, `Type::Vulkan`       |
| Functions/Methods | camelCase               | `onUpdate`, `handleTeleportRequest` |

### Verb conventions

Use the same verb for the same intent everywhere:

| Verb                | Meaning                                                      | Examples                                     |
|---------------------|--------------------------------------------------------------|----------------------------------------------|
| `getX` / `setX`     | Read / write of a property; **never** `updateX` for a setter | `getWindowTitle()`, `setWindowTitle()`       |
| `isX`               | State predicate ("is in state X")                            | `isOpen()`, `isValid()`, `isEmpty()`         |
| `hasX`              | Containment / presence predicate                             | `hasComponent()`, `hasOpenPack()`            |
| `canX`              | Capability predicate                                         | `canPlay()`, `canShowPreview()`              |
| `wasX`              | Past-tense / consume-once predicate                          | `wasDirty`, `wasSwapped`                     |
| `onX`               | Event handler / lifecycle callback                           | `onUpdate`, `onAttach`, `onKeyPressed`       |
| `createX`           | Factory creating a new owned instance                        | `createEntity`, `createApplication`          |
| `destroyX`          | Tear down a previously-created instance                      | `destroyEntity`, `destroyEntityWithChildren` |
| `release`           | GPU/OS resource cleanup (lower-level than `destroy`)         | `Texture::release`, `Buffer::release`        |
| `clear`             | Empty a container without destroying the holder              | `Scene::clear`, `LogBuffer::clear`           |
| `init` / `shutdown` | One-shot bring-up / tear-down of a subsystem                 | `Log::init`, `Log::invalidate`               |

`update*` is reserved for time-stepped updates (e.g. `onUpdate`, `updateDescriptor`); never use it as a synonym for "set".

### Class suffixes

| Suffix        | Use for                                                       |
|---------------|---------------------------------------------------------------|
| `*Manager`    | Stateful coordinator owning a list/map of subordinate objects |
| `*Handler`    | Single-method event/callback dispatcher                       |
| `*Controller` | User-input → object-state translator                          |
| `*Layer`      | A registered `Layer` in the engine layer stack                |
| `*Command`    | An undo-aware action object                                   |
| `*Document`   | A tab-bound editable artifact                                 |

Do **not** introduce `*Service`, `*Helper`, `*Util` — fold those helpers into a free function in a `utils` namespace.

### Abbreviations

Treat acronyms as words (PascalCase capitalises only the first letter); the first letter is the only one in caps:

| Abbreviation | Class form                     | Member form     |
|--------------|--------------------------------|-----------------|
| UI           | `UiPanel`, `UiText`, `UiLayer` | `m_uiLayer`     |
| ID           | `EntityId`, `LinkId`           | `m_entityId`    |
| API          | `RenderApi`, `SoundApi`        | `m_renderApi`   |
| GLFW / GPU   | `GpuFramebuffer`, `GlfwInput`  | `m_gpuContext`  |
| YAML         | `YamlSerializer`               | `m_yamlNode`    |
| HTTP / URL   | `HttpClient`, `UrlBuilder`     | `m_httpHeaders` |

Two exceptions keep the all-caps spelling: `OWL_API` (macros use SCREAMING_SNAKE_CASE) and the `core::UUID` type with
the names built on it (`findEntityByUUID`); a UUID member or parameter is still `m_uuid` / `iUuid`.

## Return Types

Always use **trailing return type** syntax for non-void functions:
```c++
auto getValue() const -> int { return m_value; }
auto onKeyPressed(const event::KeyPressedEvent& ioEvent) -> bool;
```
Void functions use normal syntax: `void onUpdate(const core::Timestep& iTimeStep);`

## Parameters

- **Non-trivial types** (`std::string`, `std::vector<...>`, `std::filesystem::path`, `math::mat*`, `shared<...>`) are passed by `const T&`.
- **Trivial types** (`int`, `float`, `bool`, `size_t`, small enums) are passed by value.
- Use `Type&&` for sink parameters where ownership transfer is intentional (rare; document the reason).
- **Event handlers receive `const Event&`** by default. Use `Event&` only when the handler is allowed to flag the event as handled.

## Result / failure handling

Pick the kind based on what the caller needs to recover from:

| Operation kind                                            | Convention                             | Example                                                                 |
|-----------------------------------------------------------|----------------------------------------|-------------------------------------------------------------------------|
| Lookup that may legitimately miss                         | `std::optional<T>`                     | `Application::loadFromPack(...) -> std::optional<std::vector<uint8_t>>` |
| Operation that produces a value but may fail with context | **`owl::expected<T, ErrorEnum>`**      | `PackReader::open(...) -> owl::expected<void, PackError>`               |
| Side-effect call where success/failure is enough          | `bool` (true on success)               | `Window::setIcon(path) -> bool`                                         |
| Engine init that must succeed                             | Throw / `assert` / `OWL_CORE_CRITICAL` | `Vulkan::createInstance`                                                |

`owl::expected<T, E>` is the project's wrapper alias for `std::expected`. Use it whenever the caller needs to **know why** an operation failed, not just that it failed. Define a per-module error enum (`enum struct XxxError : uint8_t { ... }`) and return `owl::unexpected{XxxError::SomeReason}` rather than logging-and-returning-false.

Prefer `owl::expected` over `bool` whenever:
- the caller may want to act differently per failure cause,
- the failure is recoverable (the caller can retry or fall back),
- the function would otherwise need an out-parameter for an error message/code.

Never use sentinel values (`-1`, empty string, `nullptr`) as silent error indicators on the public API — the caller should not have to know the sentinel.

Every `return false;` / `return std::nullopt;` / `return owl::unexpected{...}` on an error path **must** be preceded by an `OWL_CORE_WARN` or `OWL_CORE_ERROR` log explaining the cause. Silent failures are bugs.

## Type usage

- Prefer `owl::math` types (`math::vec2`, `math::vec4`, `math::vec2ui`, …) over third-party ones (`ImVec2`, …)
  everywhere; convert only at the call site (`gui::vec(myVec)` for ImGui).
- `math::vec2ui` for 2D sizes and coordinates, not separate `uint32_t` width/height pairs.
- No raw pointers for data buffers: `std::vector<T>` when owned, `std::span<T>` / `std::span<const T>` for
  views. Wrap C APIs returning raw buffers (`stbi_load`) in a RAII type immediately and copy into a
  `std::vector` as soon as practical.

## Smart Pointers

Use project aliases, never raw `std::shared_ptr` / `std::make_shared`:
```c++
shared<Scene> m_scene;          // not std::shared_ptr<Scene>
uniq<Window> mp_window;         // not std::unique_ptr<Window>
auto s = mkShared<Scene>();     // not std::make_shared<Scene>()
auto w = mkUniq<Window>();      // not std::make_unique<Window>()
```

Ownership: `uniq<>` by default; `shared<>` only when the object is shared for real: an asset or GPU resource the
caches and factories hand out (`Texture2D::create`, `Framebuffer::create`), an object a background task keeps alive
(captured by its lambda), or one another module keeps (the editor's debugger). A pimpl is a `uniq<>`.

## Class Structure

1. Doxygen `@brief` comment
2. Rule of Five explicitly declared (delete copy/move if not needed):
```c++
class MyClass final : public Base {
public:
    MyClass(const MyClass&) = delete;
    MyClass(MyClass&&) = delete;
    auto operator=(const MyClass&) -> MyClass& = delete;
    auto operator=(MyClass&&) -> MyClass& = delete;

    MyClass();
    ~MyClass() override = default;
    // public interface...

private:
    // private members...
};
```
3. Use `explicit` on single-argument constructors
4. Use `final` on leaf classes, `override` on virtual methods
5. Use `[[nodiscard]]` on getters and important return values

## Enumerations

Use `enum struct` with explicit underlying type:
```c++
enum struct State : uint8_t { Edit, Play, Pause };
```

## Doxygen Comments

The Doxygen format used across the codebase:

- **Block style**: always `/** ... */` for any multi-line comment, function, class, struct, or enum.
- **`///`** is reserved for **single-line comments on a member variable or an enum value**, e.g. `bool m_dirty = false;///< True when unsaved changes exist.`
- **Every element of a public header gets a `@brief`** (or `///<` for a field or an enum value): the
  `documentation` target extracts the public API only and fails on a missing one (`EXTRACT_ALL=NO`, `WARN_AS_ERROR`).
  A destructor and a defaulted or deleted constructor or assignment take **no** comment: the Doxygen filter
  (`tools/doc/fix_md_links.py`) gives them their brief; a hand-written constructor is documented as any function.
- `@brief` **must be on its own line**, with the description on the **next line indented by one extra space** after the `*`:
  ```c++
  /**
   * @brief
   *  Short description sentence.
   */
  ```
- For a function/method, document **every parameter** and the **return value** when present:
  ```c++
  /**
   * @brief
   *  Resolve an entity by its UUID.
   * @param[in] iUuid The UUID to search for.
   * @return The entity, or an invalid entity if not found.
   */
  [[nodiscard]] auto findEntityByUUID(core::UUID iUuid) const -> Entity;
  ```
- Parameter direction tags: `@param[in]`, `@param[out]`, `@param[in,out]` matching the `i`/`o`/`io` prefix.
- `@return` describes what the function returns; omit for `void` returns.
- **`@tparam` is mandatory for every template parameter** — even simple ones:
  ```c++
  /**
   * @brief
   *  Convert a YAML node into a 3D vector.
   * @tparam T Stored scalar type.
   * @param[in] iNode YAML node expected to be a 3-element sequence.
   * @param[out] oVector Vector to populate on success.
   * @return True on success.
   */
  template<typename T>
  auto decode(const Node& iNode, math::Vector<T, 3>& oVector) -> bool;
  ```
- Copyright header in every file uses `Copyright (c) YYYY All rights reserved.` (the parenthesised `(c)`, never the `©` glyph).

### Comments describe what exists

- A comment (C++, CMake, Python, Lua, Slang, Kotlin, YAML) states the current behaviour and, when it matters, the
  constraint behind it, never its history: no "used to", "no longer", "now does", "replaced by", "since v0.x", PR
  numbers, audit ids or change dates. Migration code says what it converts ("reads a format-2 file as format 3").

### Comments in `.cpp` files

- **Doxygen lives in headers only** (`.h` — both public and private). Implementation
  files (`.cpp`) must not carry Doxygen blocks (`/** … */`, `///`, `///<`,
  `@brief`, `@param`, `@return`, `@tparam`, etc.) for functions, methods,
  classes or members — the documentation is already in the matching header
  and duplicating it just causes drift.
- The file-header block at the top of every `.cpp` (`@file` / `@author` /
  `@date` / `Copyright …`) is the **only exception** — Doxygen treats that
  block as file-level documentation, not a duplicate of header content.
- Inside function bodies, prefer **no comment**. Only write one when the WHY
  is non-obvious (hidden invariant, subtle workaround, surprising side
  effect). If you would have written the comment, ask first whether a better
  identifier or an extracted helper would carry the meaning instead.
- When a comment is justified inside a function body, keep it to **one
  single `//` line**. Multi-line `/* … */` blocks, `///` / `/** */`
  Doxygen blocks, **and runs of two or more consecutive `//` lines** are
  all forbidden in implementation files — stacking `//` lines is a
  multi-line comment in disguise. If a single line is not enough to
  explain the WHY, the code wants refactoring (extract a helper, rename
  the variable, move the explanation to the header next to the
  declaration) rather than more prose.

## Logging

Use engine macros (never `std::cout`, `printf`, `std::cerr`). Before the logger exists (startup, fatal
paths), use `std::println(stderr, ...)` from `<print>` (in the engine library `std::fputs(std::format(...).c_str(),
stderr)`: the MinGW libc++ cannot link `println` to a `FILE*`):
```
OWL_CORE_TRACE / OWL_TRACE       — per-frame / per-item detail
OWL_CORE_DEBUG / OWL_DEBUG       — developer detail of one operation
OWL_CORE_INFO / OWL_INFO         — milestones a user follows
OWL_CORE_WARN / OWL_WARN         — warnings
OWL_CORE_ERROR / OWL_ERROR       — errors
OWL_CORE_CRITICAL / OWL_CRITICAL — fatal
```
`_CORE` variants are for engine code, non-`_CORE` for application code.

### Level guidance

| Level    | When to use                                                                                                       |
|----------|-------------------------------------------------------------------------------------------------------------------|
| TRACE    | Per-frame or per-item diagnostics (each draw, each entity, each file of a scan). Cheap, no allocation.            |
| DEBUG    | A developer's detail of one operation: a choice made (device, format, cache hit), a timing, a count, a step done. |
| INFO     | A milestone a user follows: engine and renderer up, project or scene opened, pack or export written, server up.   |
| WARN     | Recoverable failure or degraded operation: missing optional asset, fallback path taken, deprecated input.         |
| ERROR    | The caller's request could not be fulfilled. Always paired with an early return or a state transition to `Error`. |
| CRITICAL | The engine cannot continue: GPU init failure, OOM, corrupted state. Followed by abort/exit.                       |

A program starts at `Log::getDefaultLevel()`: `Info` in a release build, `Debug` in a debug build, or the
`OWL_LOG_VERBOSITY` environment variable. A release run must read as a short story: a few INFO lines per load, never
one per asset; what a developer needs to see goes to DEBUG.

### Message format

`Subsystem: action result. [optional context]` — examples:

```
OWL_CORE_INFO("Vulkan: validation layers enabled.")
OWL_CORE_WARN("AssetLibrary: texture {} not found, falling back to white.", iName)
OWL_CORE_ERROR("PackReader: corrupted TOC at offset {} (expected magic {:#x}).", off, kMagic)
```

- First word after the `Subsystem:` prefix is **capitalised**.
- Sentences end with a period (`.`).
- Subsystem prefix mandatory in infrastructure code (Vulkan, IO, script, sound, GPU); optional but encouraged elsewhere.
- No trailing newline (the logger adds it).
- Avoid emitting from hot loops (`onUpdate`, render passes). A trace there goes through `OWL_CORE_FRAME_TRACE` (sampled
  at the configured frame frequency); a fault a frame loop repeats through `OWL_CORE_WARN_ONCE` / `OWL_CORE_ERROR_ONCE`
  (client `OWL_WARN_ONCE`), logged the first time only.
- Never put work with a side effect in the arguments: a message below the active level evaluates none of them.
- A message below the verbosity evaluates neither its format nor its arguments; below `OWL_LOG_LEVEL` (compile
  time) it is not compiled. The macros are expressions: `if (c) OWL_CORE_WARN("…") else …` is safe.

## Diagnostic Suppression

Wrap external headers or unavoidable warnings:
```c++
OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wshadow")
#include <external_header.h>
OWL_DIAG_POP
```
For clang-tidy: `// NOLINTBEGIN(check-name)` ... `// NOLINTEND(check-name)`

## Profiling

`OWL_PROFILE_*` (`debug/Profiler.h`) is the only profiling API; never include Tracy outside
`private/core/external/tracy.h` and the GPU profilers of the backends. Backend picked by `OWL_PROFILER`
(`none` / `tracy` / `chrome`, see `doc/pages/profiling.md`). Zone names are string literals.

```c++
void MyClass::onUpdate() {
    OWL_PROFILE_FUNCTION()

    // ...
    {
        OWL_PROFILE_SCOPE("SubTask")
        // ...
    }
}
```

- `OWL_PROFILE_FUNCTION()` / `OWL_PROFILE_SCOPE()` at function / scope entry, followed by a blank line.
- `OWL_PROFILE_FRAME_MARK()` once per frame (already in `Application::run`); `OWL_PROFILE_THREAD_NAME()` at the
  start of any thread the engine creates outside Taskflow (whose workers are named already).
- No zone in a loop body executed thousands of times per frame: zone the loop, not the item.

## clang-tidy habits

- Lambdas get a trailing return type too (`[]() -> void { … }`, `-> bool` for predicates).
- Reverse iteration: `std::views::reverse`, not `rbegin()`/`rend()`.
- `-Wswitch-enum`: list every enumerator, never rely on `default`.
- Cognitive complexity above the threshold (40, `.clang-tidy`; typically a growing `deserialize` or an ImGui panel):
  extract a free helper.
- `const auto x = static_cast<T>(…)` for cast initializations.

## Patterns

- Early returns to reduce nesting
- `if constexpr` for compile-time branches in templates
- Structured bindings: `auto [mx, my] = ImGui::GetMousePos();`
- Init-statements in `if`: `if (const auto val = compute(); val.has_value())`
- `std::optional` for fallible lookups
- `std::format` for string formatting (C++23)
- `constexpr` and `noexcept` where applicable
