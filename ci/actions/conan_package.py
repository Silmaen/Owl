"""
Action creating the OwlEngine Conan package and testing it, as a Conan consumer gets it.

`conan create` builds the engine through the recipe (`conanfile.py`: no editor, no tests), packages it, then builds and
runs `test/package` against the package, the same consumer project `SdkCheck` builds against the archive. The local
recipes (`conan/recipes/`) are registered first, as `cmake/Conan.cmake` does.

Options (after `--`): `--profile=<path>` (default `conan/profiles/linux-clang`), `--option=<name=value>` (one engine
option, `-o &:<name>=<value>`, e.g. `--option=physics=False`).
"""

from __future__ import annotations

from ci import log, root
from ci.actions.base.action import BaseAction, PresetConfig
from ci.utils.run import run_command


def create_command(profile: str, option: str | None = None) -> list[str]:
    """
    The `conan create` command of the engine package.

    :param profile: The Conan profile of host and build.
    :param option: One engine option, `name=value`, or None.
    :return: The command.
    """
    command = ["conan", "create", str(root), "--profile:all", profile]
    command += ["--lockfile", str(root / "conan.lock"), "--lockfile-partial", "--build=missing"]
    command += ["-r", "owl-local", "-r", "conancenter"]
    if option:
        command += ["-o", f"&:{option}"]
    return command


class ConanPackage(BaseAction):
    """
    Create the OwlEngine Conan package and run its `test_package`.
    """

    def run(self, preset: PresetConfig, extra_args=None) -> int:
        """
        Register the local recipes, then `conan create`.
        :param preset: Unused: the profile says what is built.
        :param extra_args: Optional extra arguments, see the module docstring.
        :return: The exit code of `conan create`, 1 when the local recipes cannot be registered.
        """
        args = self.parse_extra_args(extra_args)
        profile = args.get("profile", str(root / "conan" / "profiles" / "linux-clang"))
        local = ["conan", "remote", "add", "owl-local", str(root / "conan"), "--type=local-recipes-index", "--force"]
        if run_command(local + ["--index", "0"]) != 0:
            log.error("ConanPackage: cannot register the owl-local remote.")
            return 1
        result = run_command(create_command(profile, args.get("option")))
        if result != 0:
            log.error("ConanPackage: conan create failed (recipe, build or test_package).")
            return result
        log.info("ConanPackage: the OwlEngine package is created and its test_package passed.")
        return 0
