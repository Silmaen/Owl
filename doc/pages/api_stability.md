# API Stability {#page-api-stability}

[TOC]

**Level:** Expert. **Read first:** [Engine for C++ Developers](guide_engine_developer.md).

What a game or a tool written for Owl 1.0 can rely on across the 1.x versions, and how a change reaches it.

## Versions

Owl follows [semantic versioning](https://semver.org) from 1.0.0 on:

| Version | May change                                                                        |
|---------|-----------------------------------------------------------------------------------|
| Patch   | Fixes only: no public symbol, binding, command or format version added or removed |
| Minor   | Additions; a deprecated element keeps working                                     |
| Major   | Anything: what was deprecated in the previous major versions goes                 |

## What the promise covers

| Surface                                                 | Promise in 1.x                                               |
|---------------------------------------------------------|--------------------------------------------------------------|
| C++ public headers (`source/owl/public/`)               | Source compatibility: a game builds against every later 1.x  |
| Lua bindings ([Lua API reference](lua-api.md))          | A binding keeps its name, its parameters and its returns     |
| Visual script nodes                                     | They follow the bindings and the engine nodes they come from |
| Editor commands ([MCP](mcp.md), macros, editor scripts) | A command keeps its name and its arguments                   |
| Documents (`FormatVersion`)                             | Every later 1.x reads them, migrating an older version       |

The binary interface is not promised: a game built in C++ against a 1.x engine is rebuilt against the next one. The
`abi-report` job lists the ABI changes of `libOwlEngine` for review and never blocks
([ABI report](continuous_integration.md#ci-abi-report)).

Outside the promise: everything under `source/owl/private/`, the editor and runner sources, the files Owl writes for
itself (cook cache, `runner.yml`, `game_info.yml`, the export report).

## Deprecation

A public element is replaced in a minor version, never removed there:

- C++: the old symbol gets `[[deprecated("Use <replacement>.")]]`, naming its replacement, and stays until the next
  major version;
- Lua: the binding gets a `deprecated` text in the registry naming its replacement (`` use `table.name`. ``); the
  reference shows it, and a script calling it logs a warning once when it loads;
- commands: the old command stays and runs the new one until the next major version;
- formats: a layout change is a new version with its migration step; older files keep loading, and the
  [upgrade of a project](editor_projects.md#editor-projects-upgrade) rewrites them.

## Experimental API

The Experimental API group is empty in 1.0.0: every C++ type, Lua binding and command is under the promise above. A
later minor version may open it again for a new set of modules that has not yet served a full release cycle: such a
set may change in a minor version, and the changelog says how. In the reference, its types and functions then belong
to the *Experimental API* group (Doxygen `@ingroup experimental`), its members carry an *Experimental* note, its Lua
bindings the *Experimental.* note (`experimental` field of the binding registry) and its ABI is left out of the
report (`ci/abi_experimental.abignore`).
