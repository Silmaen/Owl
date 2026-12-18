# Crash reporter {#page-design-crash-reporter}

[TOC]

A crash in Owl Nest or an exported game leaves a report the user can pass on; nothing leaves the machine by itself.

## Design

| Item          | What                                                                                                                                                                                        |
|---------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Report folder | `<user directory>/crash_reports/<time>-<process>/`: `report.txt` (details, reason, stack as module, offset and exported symbol) and `Owl.log`; the 20 newest folders are kept               |
| Handlers      | Fatal signals on Linux and Android (alternate stack, chained to the handlers found), the unhandled exception filter and `SIGABRT` on Windows, `std::terminate`; none on the Web             |
| Crash safety  | The details are formatted outside the crash into a double buffer; the handler only writes fixed buffers through `write` / `WriteFile`, the stack walked by the unwinder or from the context |
| Dialog        | **Owl Nest Crashed** at the next start: the reports not acknowledged, **Open Folder**, **Report on GitHub**, **Close** (acknowledges them)                                                  |
| GitHub issue  | `crashIssueUrl()`: the reason as the title, the report and the folder to attach as the body; the new-issue page is the application's (Owl Nest passes Owl's), the engine has none           |
| Privacy       | Nothing is sent or uploaded automatically; the user attaches the report themselves                                                                                                          |

The API is `debug::installCrashReporter`, `setCrashDetail`, `writeCrashReport`, `pendingCrashReports`,
`acknowledgeCrashReport`, `pruneCrashReports` and `crashIssueUrl` (`debug/CrashReporter.h`). `Application` installs
the reporter outside the test applications, records the application name, the renderer and the GPU, and logs the
reports of an earlier run.
