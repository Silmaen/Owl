"""Packages built on the agent, taken back from the Conan binary cache (`conan/built_list.py`)."""

import importlib.util
import json
from pathlib import Path

import pytest

from ci import root

_spec = importlib.util.spec_from_file_location("owl_built_list", root / "conan" / "built_list.py")
assert _spec is not None and _spec.loader is not None
built_list = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(built_list)


def _node(ref: str, folder: str | None, prev: str | None = "r1") -> dict:
    return {"ref": ref, "package_id": "p1", "prev": prev, "package_folder": folder}


@pytest.mark.parametrize(
    ("folder", "built"),
    [
        ("/ci-cache/conan/slot-0/p/b/slanga4209ca7a77b1/p", True),
        ("C:\\ci-cache\\conan\\slot-0\\p\\b\\glfw0a1b2c3d4e5f6\\p", True),
        ("/ci-cache/conan/slot-0/p/slanga258a1ed2707c/p", False),
        ("/home/b/conan/p/zlib0a1b2c3d4e5f6/p", False),
        (None, False),
    ],
)
def test_a_build_folder_is_told_from_a_downloaded_one(folder: str | None, built: bool) -> None:
    assert built_list.is_build_folder(folder) is built


def test_only_the_binaries_built_here_are_listed() -> None:
    nodes = {
        "0": {"ref": "conanfile", "package_id": None},
        "1": _node("zlib/1.4#aaa%1.0", "/home/c/p/b/zlib01/p"),
        "2": _node("glad/2.0.8#bbb", "/home/c/p/glad02/p"),
        "3": _node("opengl/system#ccc", None, None),
    }

    kept = built_list.built_binaries({"graph": {"nodes": nodes}})

    assert kept == {
        "Local Cache": {"zlib/1.4": {"revisions": {"aaa": {"packages": {"p1": {"revisions": {"r1": {}}}}}}}}
    }


def test_no_list_is_left_when_everything_was_downloaded(tmp_path: Path) -> None:
    install, output = tmp_path / "install.json", tmp_path / "built.json"
    install.write_text(json.dumps({"graph": {"nodes": {"1": _node("glad/2.0.8#bbb", "/home/c/p/glad02/p")}}}))
    output.write_text("stale")

    assert built_list.main(["built_list.py", str(install), str(output)]) == 0
    assert not output.exists()
