# Stable release criteria {#page-design-stable-release}

[TOC]

Criteria of the 1.0.0 release: it ships when every one holds, each verified by CI or by a shipped artefact.

## Criteria

- Public API frozen
    - Semantic versioning from 1.0.0 on; breaking changes only in a major version
    - Deprecation policy: a deprecated symbol stays for at least one minor release with a `[[deprecated]]` message
      pointing to its replacement
- Versioned scene and save formats with migrations
    - Every `.owl`, `.owlprefab`, `.owltilemap`, `.owltileset`, `.owl_save` file carries a format version; older files
      load through tested migration steps
- Consumable SDK ([Packaging](../building.md#packaging))
    - `find_package(OwlEngine)` with EnTT as its one public dependency, imgui through `Owl::Gui` only, both carried by
      the archive
    - The `OwlEngine` archive of every target (Linux x64 and arm64, Windows, Android, the Web) checked by each package
      job as a third party uses it (`SdkCheck`); the Conan package created and tested at night (`ConanPackage`)
- Two showcase games authored only in the editor
    - One 2D game and one 3D game, built in Owl Nest without engine-side C++ (Lua and visual scripting only), each
      mixing at least two rendering styles
- Platforms: Linux and Windows flawless (build, editor, runner, packaging), Android and the Web, each exported from every Owl Nest host
    - Windows executables signed by the `Package` action when a certificate is configured (`ci/utils/signing.py`);
      the Certum open-source code-signing certificate comes after 1.0
    - An exported Windows game carries its project icon in its executable (resource rewritten at export)
    - Settings, logs and caches stay in the application folder on every OS (nothing scattered in the user
      profile); a new version can import the settings of a previous one
- Crash reporter in Owl Nest and exported games ([Crash reporter](../editor_projects.md#editor-projects-crash-reports))
- Localisation ([Localisation](localisation.md)) and accessibility
  ([Accessibility](../scripting.md#scripting-accessibility))
- Zero known crash: no open crash or data-loss bug; fuzzers on every file loader run in CI
- Performance budgets verified in CI on Linux: the benchmarks run on one reference machine, the other targets are
  not measured
- Complete user documentation
    - Tutorials from an empty project to a packaged game, for each rendering style
    - Complete Lua API reference and visual-scripting node reference, generated from the binding registry

## Hardening phase {#stable-release-hardening}

- Test protocols and release checklists: export per target, editor tour, sample games, upgrade from a previous
  version, documentation; the maintainer runs them ([Release protocols](release-protocols.md)).
- Before 1.0.0 is tagged, once the criteria above are implemented: CI green everywhere (every configuration, every
  target smoke test) and the test protocols pass.

## Project upgrade assistant {#stable-release-upgrade}

Opening a project of an earlier version, Owl Nest offers the tested migration, after a backup of the project
([Upgrading a project](../editor_projects.md#editor-projects-upgrade)).
