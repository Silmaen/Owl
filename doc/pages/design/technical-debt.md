# Technical debt {#page-design-technical-debt}

[TOC]

The known defects of the engine, the editor and the CI, fixed first in [v1.0.0](../roadmap.md): each section is one
roadmap line. An item leaves this page in the pull request that fixes it.

## Debugging tools {#technical-debt-tools}

- The build image lacks `heaptrack`, `renderdoccmd`, `hyperfine`, `tracy-profiler` and `tracy-capture`: added by the
  maintainer.

## Documentation {#technical-debt-docs}

- CodeStyle checks the identifiers cited in the pages, not the prose (menus, ribbon) nor the design pages: the help
  pages are checked against screenshots of Owl Nest.
