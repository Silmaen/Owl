# Release protocols {#page-design-release-protocols}

[TOC]

The manual test protocols of the hardening phase and the checklist of a release
([Stable release](stable-release.md#stable-release-hardening)). The CI proves what a machine can see: builds, tests,
images, exports, smoke runs. These protocols cover what it cannot: a person playing, reading and clicking through the
editor on each platform.

## How to run them

- A release candidate is a commit of `main` with a green pipeline and a green nightly; its packages come from that
  nightly (Owl Nest and the runners of every host, the SDK archives, the sample catalog).
- The maintainer copies the checklists below into one issue per candidate and ticks each item, on a clean user
  profile: no settings, no cache, no recent project (`OWL_USER_DIR` pointed to an empty folder).
- A failed item is an issue of its own, linked from the candidate; a crash or a data loss blocks the release, a
  cosmetic defect is fixed or listed in the release notes.
- Every protocol runs again on the candidate that fixes its failures, not only the failed items.

## Export per target {#release-protocols-export}

Owl Nest exports from each host to each target; each pair runs once.

| Host \ target | Linux x64 | Linux arm64 | Windows x64 | Android arm64 | Web |
|---------------|-----------|-------------|-------------|---------------|-----|
| Linux x64     | ☐         | ☐           | ☐           | ☐             | ☐   |
| Linux arm64   | ☐         | ☐           | ☐           | ☐             | ☐   |
| Windows x64   | ☐         | ☐           | ☐           | ☐             | ☐   |

For each pair, export the Engine Demo and one sample game, then on the target device:

- [ ] The game starts without a warning but the Windows SmartScreen one of an unsigned build, shows its icon and its
  name, and reaches its first scene.
- [ ] Keyboard, mouse, gamepad and, on Android, touch drive it; sound plays; fullscreen and windowed both work.
- [ ] A save written in the game loads after a restart; the settings of the game are kept.
- [ ] Quitting leaves nothing behind but the files of the user directory the game documents.
- [ ] The export report of Owl Nest lists no error; the archive opens with the system tool of the target.

## Editor tour {#release-protocols-editor}

On each host, from the downloaded package:

- [ ] The start page lists the templates, the online sample games and an empty recent list; Getting started opens.
- [ ] A project made from each template opens, plays, stops and saves; reopening it restores its tabs.
- [ ] Every panel of the ribbon opens and closes; the layout reset restores the default.
- [ ] In one scene: add, move, duplicate, group and delete entities; every gesture undoes and redoes.
- [ ] Each document kind opens from the Content Browser, is edited and saved: scene, prefab, HUD, tilemap, tileset,
  material, material graph, visual script, Lua script, behaviour tree, dialogue, sequence, PCG graph, data table.
- [ ] Play, pause, step and stop in the viewport; a Lua error shows in the console with its line; a breakpoint stops.
- [ ] A crash of an earlier run (kill the process from the system during Play) leaves no crash prompt; a crash of the
  engine (a fatal signal or an unhandled exception) offers the report at the next start.
- [ ] Owl Nest closes with unsaved changes only after asking.

## Sample games {#release-protocols-samples}

Every game of the sample catalog, downloaded from Owl Nest on one host:

- [ ] It opens without an upgrade prompt and without a warning in the console.
- [ ] It plays from its menu to its end (or a full level for an endless game): winning, losing and restarting work.
- [ ] Its scenario tests describe what it does: nothing the player meets is left out of its page.
- [ ] Its Web export plays in a desktop browser and, for the touch-ready ones, on a phone.

## Upgrade from a previous version {#release-protocols-upgrade}

With the projects of the previous release (its sample games and one project of each template, made with it):

- [ ] Opening a project offers **Back Up and Upgrade**; the backup folder is written and opens with the previous
  version.
- [ ] The upgraded project plays as it did; its saves of the previous version load.
- [ ] The settings of the previous version are offered for import at the first start.
- [ ] A project made with this release opened in the previous one is refused with a message, nothing rewritten.

## Documentation {#release-protocols-documentation}

- [ ] Each tutorial is followed from the start on a clean profile, step by step, without reading anything else; a
  step that does not match the editor is a defect of the page.
- [ ] Every page of the help panel opens; its images and diagrams render; its links land on a page.
- [ ] The labels, menus and screenshots of the editor pages match Owl Nest (the CodeStyle `ui-labels` check covers
  the labels, the screenshots are compared by eye).
- [ ] The SDK guide builds the consumer project of `test/package` against each SDK archive by hand once.

## Release checklist {#release-protocols-release}

- [ ] Every protocol above passed on the candidate.
- [ ] CI green everywhere: the merge request and `main` pipelines, the nightly with every configuration and every
  target smoke test.
- [ ] Version set in `CMakeLists.txt`; `[Unreleased]` of `doc/pages/changelog.md` renamed to the version and date; the
  roadmap section of the version dated and the previous one removed; the root `CHANGELOG.md` and `ROADMAP.md` rows
  added.
- [ ] The tag `X.Y.Z` (the version of `CMakeLists.txt`) pushed on the candidate; its pipeline (quick nightly scope)
  green: it publishes the packages, the SDK archives, the runners, the sample catalog and the documentation.
- [ ] The version marked **stable** in the admin of the delivery site, after the tag pipeline: from then on the site
  refuses any other commit and any documentation for that version.
- [ ] A package of each host downloaded from the published release starts.
- [ ] The kickoff merge request of the next version bumps `CMakeLists.txt`: until it lands, the nightlies of `main`
  skip the publication of the released version.
