---
paths:
  - "source/owl/*/core/task/**"
  - "source/owl/private/core/external/**"
  - "test/unit/core_tests/**"
---

# Task system (Taskflow 4.1)

- Public API (`core/task/`): `Task`, `Scheduler`, `Timer` — no Taskflow type ever appears in a public
  header. Taskflow is a PRIVATE, header-only dependency.
- `SchedulerImpl` (pimpl) owns a `tf::Executor` sized to `hardware_concurrency()`.
- `Scheduler` is main-thread only (no mutex); worker tasks run on the pool; termination callbacks run on
  the main thread during `poll()`.
- Task results cross the boundary through a `std::promise` / `std::future` bridge, not `tf::Future`; an exception of
  the action travels in the promise and makes the task `Failed` (failure callback, never the termination).
- `Scheduler::parallelFor(count, minChunk, body)` runs a body over `[0, count)` in chunks on the pool and on the calling
  thread, and waits for the end; the body must not throw and writes only its own range. Call `tf::Taskflow::for_each`
  directly only for a need the helper does not cover (GCC quirk: it needs a `std::function`, not a raw lambda, when
  called from a non-inline context).
- Third-party headers go through a wrapper in `private/core/external/` (`taskflow.h`, `lua.h`, `slang.h`,
  `ryml.h`, `imgui.h`, `glfw3.h`, …) that suppresses their warnings; add one for any new noisy header.
- An application that needs Taskflow directly links it in its own `CMakeLists.txt`.
