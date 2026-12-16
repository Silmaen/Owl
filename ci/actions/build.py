"""
Action to build the project using CMake and Ninja for a given preset.
"""

from pathlib import Path

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.preset import get_build_dir
from ci.utils.run import MODE_BY_COLOR, MODE_FOR_NINJA, run_command, run_command_capture_output


def compiler_launcher(build_dir: Path) -> str | None:
    """Return the C++ compiler launcher a configured tree uses.

    :param build_dir: The configured build directory.
    :return: The program of `CMAKE_CXX_COMPILER_LAUNCHER`, or None when the tree has none.
    """
    cache = build_dir / "CMakeCache.txt"
    if not cache.is_file():
        return None
    for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("CMAKE_CXX_COMPILER_LAUNCHER:"):
            # A launcher with arguments is a CMake list: the program comes first.
            return line.partition("=")[2].split(";")[0].strip() or None
    return None


class Build(BaseAction):
    """Build the project using CMake and Ninja for a given preset.

    Extra arguments (after ``--``):
      * ``--configure_only`` — configure the tree and stop, for the steps that need no compiled file (Doxygen).
      * ``--target=<name>`` — build that target alone (`OwlEngine` for the ABI report).
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """Compile the project for the given preset.

        :param preset: The preset to check.
        :param extra_args: Optional extra arguments, see the class docstring.
        :return: Exit code indicating success or failure.
        """
        args = self.parse_extra_args(extra_args)
        configure_only = args.get("configure_only") == "true"
        log.info(f"{'Configuring' if configure_only else 'Building'} project with preset: {preset}")
        # run cmake configure, capture output in real-time, and print it using logging
        cmd = ["cmake", "--preset", preset.cmake_preset, "-S", str(root)]
        if preset.cmake_generator not in [None, ""]:
            cmd += ["-G", preset.cmake_generator]
        configure = run_command(cmd, detection_mode=MODE_BY_COLOR)
        if configure != 0:
            log.error("CMake configuration failed.")
            return configure
        build_dir = get_build_dir(preset.cmake_preset)
        if not build_dir.exists():
            log.error(f"Build directory does not exist: {build_dir}")
            return 1
        if configure_only:
            return 0
        build_detection_mode = MODE_BY_COLOR
        if preset.cmake_generator and "Ninja" in preset.cmake_generator:
            build_detection_mode = MODE_FOR_NINJA
        # The ccache statistics of this build alone, in the log: the hit rate is what decides whether a cache pays.
        launcher = compiler_launcher(build_dir)
        if launcher is not None and Path(launcher).stem == "ccache":
            run_command([launcher, "--zero-stats"])
        cmd = ["cmake", "--build", str(build_dir)]
        if target := args.get("target"):
            cmd += ["--target", target]
        build_result = 0
        if len(preset.cmake_build_types) > 0:
            for config in preset.cmake_build_types:
                cmd_d = cmd + ["--config", config]
                build_result = run_command(cmd_d, detection_mode=build_detection_mode)
        else:
            build_result = run_command(cmd, detection_mode=build_detection_mode)
        if launcher is not None and Path(launcher).stem == "ccache":
            run_command([launcher, "--show-stats"])
            # The detailed counters name the reason of each miss (a moved precompiled header, an uncacheable call…).
            status, counters = run_command_capture_output([launcher, "--print-stats"])
            if status == 0:
                for line in counters.splitlines():
                    name, _, value = line.partition("\t")
                    if value.strip() not in ("", "0") and not name.endswith("timestamp"):
                        log.info(f"ccache {name}: {value.strip()}")
        if build_result != 0:
            log.error("CMake build failed.")
            return build_result
        return 0
