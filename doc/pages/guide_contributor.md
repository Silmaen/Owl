# Contributing to Owl {#page-guide-contributor}

[TOC]

**Level:** Expert. **Read first:** [Building from Source](building.md).

The pages for people who build Owl, change it or follow where it goes. The rules are in
[Contributing](contributing.md); the plans live in the design pages.

## Working on the code

| Page                                                | What you learn                                                          |
|-----------------------------------------------------|-------------------------------------------------------------------------|
| [Building from Source](building.md)                 | Build image, presets, options, tests, packaging, Wayland and X11        |
| [Contributing](contributing.md)                     | Conventions, tests, dependencies, logging, checks before a pull request |
| [Continuous Integration](continuous_integration.md) | The GitLab pipeline, the build matrix, the Python CI actions          |
| [CI Cache Servers](ci_cache_servers.md)             | The two servers the CI runners share their caches through             |
| [Profiling](profiling.md)                           | Profiler scopes, Tracy, benchmarks and budgets                          |
| [Architecture Overview](architecture.md)            | Modules, backends and the project system                                |

## Where the project goes

| Page                      | What you learn                                   |
|---------------------------|--------------------------------------------------|
| [Roadmap](roadmap.md)     | Planned and released versions, one line per item |
| [Changelog](changelog.md) | What changed in each version                     |

Each roadmap item with a detailed plan links to a design page; the root `ROADMAP.md` and `CHANGELOG.md` are the
one-glance versions.

## Design pages

The plan of each roadmap item, its decisions and its status, is a design page: the list is in
[Design pages](design/plans.md). They belong to the documentation site, not to the help of the editor.

The guides for the other audiences: [game makers](guide_game_maker.md), [C++ engine developers](guide_engine_developer.md).

<!-- subpage: design/plans.md -->
