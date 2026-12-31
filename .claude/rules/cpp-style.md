---
paths:
  - "**/*.cpp"
  - "**/*.h"
  - "**/*.hpp"
---

# C++ Code Style (C++23)

Layout (tabs, 120 columns, attached braces, left-bound pointers) belongs to `.clang-format`: run
`./docker_run.sh clang-format -i <files>` instead of aligning by hand. `CodeStyle` checks most of what follows.

## Blank lines

- One between consecutive function declarations (`= delete` / `= default` members included).
- One after `OWL_PROFILE_FUNCTION()`; one before `OWL_DIAG_PUSH` and one after `OWL_DIAG_POP`, none inside the block:
  ```c++
  OWL_DIAG_PUSH
  OWL_DIAG_DISABLE_CLANG("-Wshadow")
  #include <external_header.h>
  OWL_DIAG_POP
  ```
- None between `template<...>` or `[[attribute]]` and its declaration, nor between an access specifier and the first
  member. Closing namespace comment: `}// namespace owl::module`.

## File header

Every file, `#pragma once` next in a header:
```c++
/**
 * @file FileName.h
 * @author Silmaen
 * @date DD/MM/YYYY
 * Copyright (c) YYYY All rights reserved.
 * All modification must get authorization from the author.
 */
```

## Includes

Order: `"owlpch.h"` first (engine library `.cpp` only), project headers (`"..."`), third-party (`<...>`), standard.

**Include what you use**: the header of each standard symbol named (`<cstdint>` for `uint32_t`, `<cstddef>` for
`size_t`, `<utility>` for `std::forward`, …) and the project header of each macro or type (`core/Macros.h` for
`OWL_DIAG_PUSH`, `core/Core.h` for `OWL_API`). Never count on a transitive include: the PCH hides the gap, another
libstdc++ shows it. A `.cpp` may rely on its own header and on `owlpch.h`. Gates: `CodeStyle` (`std-includes`) and
`ci_action.py IncludeCheck linux-include-check`.

## Naming

| Element                    | Convention       | Example                            |
|----------------------------|------------------|------------------------------------|
| Types, enum values         | PascalCase       | `EditorLayer`, `State::Play`       |
| Functions, local variables | camelCase        | `onUpdate`, `levelPath`            |
| Members / pointer members  | `m_` / `mp_`     | `m_activeScene`, `mp_appWindow`    |
| Static members / globals   | `s_` / `g_`      | `s_instance`, `g_DefaultFrequency` |
| Parameters in / out / both | `i` / `o` / `io` | `iTimeStep`, `oResult`, `ioEvent`  |

Same verb for the same intent:

- `getX` / `setX`: a property; never `updateX` for a setter (`update*` is for time-stepped updates)
- `isX` state, `hasX` presence, `canX` capability, `wasX` past or consume-once
- `onX`: event handler or lifecycle callback
- `createX` / `destroyX`: owned instance; `release`: GPU or OS resource; `clear`: empty a container
- `init` / `shutdown`: one-shot bring-up and tear-down of a subsystem

Class suffixes: `*Manager` (stateful owner of a list), `*Handler` (single-method dispatcher), `*Controller` (input →
state), `*Layer` (engine layer stack), `*Command` (undo-aware action), `*Document` (tab-bound artifact). Never
`*Service`, `*Helper`, `*Util`: write a free function in a `utils` namespace.

Acronyms are words: `UiPanel`, `EntityId`, `GpuFramebuffer`, `YamlSerializer`, `HttpClient`, `m_uiLayer`. Two
exceptions: `OWL_API` and the `core::UUID` type with the names built on it (`findEntityByUUID`; a member is `m_uuid`).

## Functions and parameters

- **Trailing return type** on every non-void function, lambdas included (`[]() -> void { … }`);
  `void onUpdate(const core::Timestep& iTimeStep);` otherwise.
- Non-trivial types by `const T&`, trivial ones by value, `Type&&` only for an intended ownership transfer.
- Event handlers take `const Event&`; `Event&` only when the handler may flag the event as handled.

## Failure handling

| Case                                           | Convention                                                      |
|------------------------------------------------|-----------------------------------------------------------------|
| Lookup that may miss                           | `std::optional<T>`                                              |
| Failure whose **cause** matters to the caller  | `owl::expected<T, XxxError>` (`enum struct XxxError : uint8_t`) |
| Side effect where success or failure is enough | `bool`                                                          |
| Engine init that must succeed                  | throw / `assert` / `OWL_CORE_CRITICAL`                          |

- Prefer `owl::expected` over `bool` when the caller can act on the cause, retry or fall back.
- No sentinel value (`-1`, empty string, `nullptr`) as a silent error on the public API.
- Every error return (`false`, `std::nullopt`, `owl::unexpected{…}`) is preceded by an `OWL_CORE_WARN` or
  `OWL_CORE_ERROR` giving the cause.

## Types and ownership

- `owl::math` types everywhere, converted at the call site (`gui::vec(myVec)` for ImGui); `math::vec2ui` for sizes.
- Buffers: `std::vector<T>` when owned, `std::span<T>` for views; wrap a C API returning a raw buffer in a RAII type.
- Project aliases only: `shared<T>` / `mkShared<T>()`, `uniq<T>` / `mkUniq<T>()`, `weak<T>`.
- `uniq<>` by default (a pimpl too); `shared<>` only for an object shared for real: an asset or GPU resource the caches
  hand out, an object a background task keeps alive, one another module keeps.
- `enum struct State : uint8_t { … }`, always with the underlying type.

## Classes

Rule of five explicit (copy and move deleted when not needed), before the constructors; `explicit` on single-argument
constructors, `final` on leaf classes, `override`, `[[nodiscard]]` on getters and results that matter.

## Doxygen (headers only)

- `/** … */` for functions, types and anything on several lines; `///` or `///<` for **one-line** comments of a member
  or enum value only. Every public element is documented (the `documentation` target fails otherwise); private members
  get a `///` line.
- `@brief` alone on its line, the text on the next one, indented by one extra space, ending with a period. Every
  parameter (`@param[in]`, `[out]`, `[in,out]`, as the `i` / `o` / `io` prefix), `@return` and `@tparam` documented:
  ```c++
  /**
   * @brief
   *  Convert a YAML node into a 3D vector.
   * @tparam T Stored scalar type.
   * @param[in] iNode YAML node expected to be a 3-element sequence.
   * @param[out] oVector Vector to populate on success.
   * @return True on success.
   */
  ```
- A destructor and a defaulted or deleted constructor or assignment take **no** comment: the Doxygen filter
  (`tools/doc/fix_md_links.py`) writes theirs.

## Comments

- They state the current behaviour and the constraint behind it, never its history: no "used to", "no longer",
  "replaced by", "since v0.x", PR numbers, audit ids or dates. Migration code says what it converts.
- A `.cpp` holds no Doxygen beyond its file header. In a function body prefer no comment; when the WHY is not obvious,
  **one single `//` line**: neither `/* … */` nor stacked `//` lines. More than a line means a helper to extract or a
  text for the header.

## Logging

`OWL_CORE_*` in the engine, `OWL_*` in applications; never iostreams nor `printf`. Before the logger exists:
`std::println(stderr, …)`, but inside `OwlEngine` `std::fputs(std::format(…).c_str(), stderr)` (the MinGW libc++
cannot link `println` to a `FILE*`).

| Level    | When                                                                      |
|----------|---------------------------------------------------------------------------|
| TRACE    | per frame or per item                                                     |
| DEBUG    | developer detail of one operation: a choice, a timing, a count            |
| INFO     | a milestone a user follows: a few lines per load, never one per asset     |
| WARN     | recovered or degraded: missing optional asset, fallback, deprecated input |
| ERROR    | the request could not be fulfilled; paired with an early return           |
| CRITICAL | the engine cannot continue                                                |

- Format `Subsystem: Capitalised sentence.`, e.g.
  `OWL_CORE_WARN("AssetLibrary: Texture {} not found, falling back to white.", iName)`; no trailing newline.
- Not in hot loops: `OWL_CORE_FRAME_TRACE` (sampled) for a trace, `OWL_CORE_WARN_ONCE` / `OWL_CORE_ERROR_ONCE`
  (client `OWL_WARN_ONCE`) for a fault a frame loop repeats.
- No side effect in the arguments: below the active level nothing is evaluated.
- Default level `Log::getDefaultLevel()`: `Info` in release, `Debug` in debug, or `OWL_LOG_VERBOSITY`.

## Profiling

`OWL_PROFILE_*` (`debug/Profiler.h`) only; Tracy is included nowhere but `private/core/external/tracy.h` and the GPU
profilers of the backends. `OWL_PROFILE_FUNCTION()` / `OWL_PROFILE_SCOPE("Literal")` at entry; zone a loop, not its
items; `OWL_PROFILE_THREAD_NAME()` at the start of a thread created outside Taskflow. See `doc/pages/profiling.md`.

## clang-tidy habits

- `// NOLINTBEGIN(check)` … `// NOLINTEND(check)`, with the reason; a disabled check named there fails `CodeStyle`.
- Reverse iteration with `std::views::reverse`; `const auto x = static_cast<T>(…)`; no nested ternary.
- `-Wswitch-enum`: list every enumerator, never rely on `default`.
- Cognitive complexity above 40 (a growing `deserialize`, an ImGui panel): extract a free helper.
- Early returns, `if` with init-statement, structured bindings, `if constexpr`, `std::format`, `constexpr` and
  `noexcept` where they apply.

## Windows

MinGW GCC does not export the `static constexpr` members of an `OWL_API` class: a test binding one to a reference
(`EXPECT_EQ(x, Class::max)`) fails to link; pass a copy (`size_t{Class::max}`).
