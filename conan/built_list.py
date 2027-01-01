"""
Package list of the binaries of the graph that were built on this machine.

Called by cmake/Conan.cmake once those binaries are in the Conan binary cache. Conan gives a package it builds a random
folder (`p/b/<name><random>`), and a downloaded one a folder named after its revisions. That folder is in every compile
command, hence in the ccache key: a package built here is removed, then downloaded, so every agent compiles with the
same paths and the agents can share one ccache.

Usage: python built_list.py <install.json> <out.json>
  install.json  `conan install --format=json` of the build
  out.json      package list for `conan remove --list`, written only when a binary was built here
"""

import json
import sys
from pathlib import Path, PurePosixPath


def is_build_folder(folder: str | None) -> bool:
    """
    Tell the folder of a package built here from the one of a downloaded package.

    :param folder: Package folder of a node, in the separators of the machine (`.../p/b/zlib0a1b2c/p`).
    :return: True for a package built here.
    """
    parts = PurePosixPath((folder or "").replace("\\", "/")).parts
    return len(parts) > 4 and parts[-1] == "p" and parts[-4:-2] == ("p", "b")


def built_binaries(install: dict) -> dict:
    """
    Binaries of the graph built on this machine.

    :param install: Parsed `conan install --format=json` output.
    :return: Package list naming their exact revisions, its `Local Cache` empty when there is none.
    """
    kept: dict = {}
    for node in install.get("graph", {}).get("nodes", {}).values():
        ref, package_id, prev = node.get("ref") or "", node.get("package_id"), node.get("prev")
        if "#" not in ref or not package_id or not prev or not is_build_folder(node.get("package_folder")):
            continue
        name, _, rrev = ref.split("%")[0].partition("#")
        revisions = kept.setdefault(name, {"revisions": {}})["revisions"]
        packages = revisions.setdefault(rrev, {"packages": {}})["packages"]
        packages.setdefault(package_id, {"revisions": {}})["revisions"][prev] = {}
    return {"Local Cache": kept}


def main(argv: list[str]) -> int:
    """
    Write the package list.

    :param argv: Command-line arguments (install graph, output).
    :return: 0 on success, 1 on wrong usage.
    """
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 1
    result = built_binaries(json.loads(Path(argv[1]).read_text(encoding="utf-8")))
    output = Path(argv[2])
    output.unlink(missing_ok=True)
    if result["Local Cache"]:
        output.write_text(json.dumps(result, indent=2), encoding="utf-8")
        print(f"Conan binary cache: {', '.join(sorted(result['Local Cache']))} built here, taken back from the cache.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
