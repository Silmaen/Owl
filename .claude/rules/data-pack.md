---
paths:
  - "source/owl/*/data/**"
  - "test/unit/io_tests/**"
  - "test/unit/mesh_tests/**"
  - "test/unit/font_tests/**"
  - "test/unit/voxel_tests/**"
---

# Data, assets & `.owlpack`

User-facing reference: `doc/pages/architecture.md`, `doc/pages/voxel.md`.

- `data::assets::pack` (`PackFormat`, `PackWriter`, `PackReader`, `PackExtractor`, `AssetScanner`) — not `io/`.
- A pack is untrusted input: `tryOpen` bounds offsets/sizes by the file size and `g_maxTocSize` /
  `g_maxEntrySize`, rejects unsafe paths (`isSafeEntryPath`), never throws; extraction goes through
  `extractPack` / `writeEntryFile` (confined, write failures reported). Fuzz target: `test/fuzz/` (`OWL_FUZZING`).
- Format 2: 40-byte header (magic `OWLP`), zstd-compressed blocks, XOR-obfuscated TOC at the end; each TOC entry
  carries the XXH3-64 of its stored bytes (`hashEntryData`), checked by `readEntry`. `extractPack` is private.
- `AssetScanner` walks scene YAML for `nam:` / `pat:` textures, fonts and teleport scene references
  (recursive).
- `SceneSerializer::deserializeFromBuffer()` loads a scene from memory (pack or network).
- `Application::openPack()` / `loadFromPack()` / `packContains()`; loaders read through `data::assets::readAssetBytes`
  (open pack first, then the asset directories) and never extract nor write a file: a game writes nothing beside
  itself. `PackReader::readEntry` is thread-safe.
- The runner opens the pack named by `PackFile` in `runner.yml`; Owl Nest *Project → Pack Game* writes one.
- Extension packs (`ExtensionManifest`, `ExtensionPack`, `ExtensionRegistry`; `.owlmod` or a folder with
  `extension.yml`) are mounted by `Application::getExtensions()`: `loadFromPack` / `packContains` ask them before the
  pack, so a loader gates on `hasPackedAssets()`, never on `hasOpenPack()` alone (`doc/pages/mods.md`).
- `GameExporter` is the only export path (*Pack Game*, `OwlNest --export`, `export_tests`). Any asset reference a
  component adds must be followed by `AssetScanner`, or the end-to-end export test fails.
- A loader that produces an engine data type lives next to that type (`MeshLoader` in `data/geometry`).
