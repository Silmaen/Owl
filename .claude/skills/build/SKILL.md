---
name: build
description: Configure and build the Owl project with a CMake preset inside the Docker build image
---

# Build the project

1. Preset: the argument if given, else `linux-clang-release`. Reuse the existing build directories, never add one.
2. Configure when `output/build/<preset>/CMakeCache.txt` is missing or the user asks (a new source file is picked up by
   the build itself):
   ```bash
   ./docker_run.sh cmake --preset <preset> -S .
   ```
   Web and Android presets need their image (`OWL_DOCKER_IMAGE`, see `CLAUDE.md`).
3. Build the touched targets, in the background when long:
   ```bash
   ./docker_run.sh taskset -c 0-7 nice -n 19 cmake --build output/build/<preset> --target <name>
   ```
   A test category is `owl_<cat>_tests_unit_test`. Ask before a full build of another preset or worktree.
4. On failure, quote the first real error (not the cascade), fix or propose a fix.
5. Report success/failure and the number of steps built.
