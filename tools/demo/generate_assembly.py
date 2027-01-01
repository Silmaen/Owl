#!/usr/bin/env python3
"""Generate the large assembly of the Engine Demo: the part meshes (``engine_demo/meshes/assembly/*.glb``) and the scene
``engine_demo/scenes/large_assembly.owl``, a craft of 500 parts (a hull and 499 merged parts in a 10 x 10 x 5 block)
flying through the air of a large world, its aerodynamics written in Lua over every part at once and its static parts
drawn as one merged mesh per material, with sixteen small craft far away drawn as impostors. A small capsule flies
beside it behind its heat shield, pushed by the engine (``AeroSurface``), warmed by the air (``ThermalPart``) and
glowing with it (``PartLook``), the air itself glowing around it (``PlasmaGlow``). A mast of ten tanks on a hull, shaken
by its engine, bends in its drawing alone (``AssemblyDrawing.flexibility``)."""

import math
from pathlib import Path

from generate_meshes import MeshBuilder, box, write_glb

ROOT = Path(__file__).resolve().parents[2] / "engine_demo"
MESHES = ROOT / "meshes" / "assembly"
SCENE = ROOT / "scenes" / "large_assembly.owl"

# Asset ids of the generated files (fixed, so a regeneration keeps the references of the scene).
GUIDS = {
    "hull": "5a1e0b7c2d9f4e01",
    "plate": "5a1e0b7c2d9f4e02",
    "tank": "5a1e0b7c2d9f4e03",
    "fin": "5a1e0b7c2d9f4e04",
    "dish": "5a1e0b7c2d9f4e05",
}
SCRIPT = "gid:5a1e0b7c2d9f4e10:scripts/world/large_assembly.lua"
CAPSULE_SCRIPT = "gid:5a1e0b7c2d9f4e11:scripts/world/heat_shield.lua"
MAST_SCRIPT = "gid:5a1e0b7c2d9f4e12:scripts/world/shaken_mast.lua"
PARTS = 500
FAR_CRAFTS = 16
FIRST_ID = 4600000000000000000
CAPSULE_ID = 3000
MAST_ID = 4000
MAST_TANKS = 10


def hull() -> MeshBuilder:
    """The core block of the craft, 2 m wide."""
    return box((0.0, 0.0, 0.0), (2.0, 2.0, 2.0))


def plate() -> MeshBuilder:
    """A hull plate with a rib, 0.9 m square."""
    return box((0.0, 0.0, 0.0), (0.9, 0.9, 0.9)).extend(box((0.0, 0.5, 0.0), (0.2, 0.1, 0.9)))


def tank() -> MeshBuilder:
    """A fuel tank: a stack of boxes narrowing at both ends."""
    m = box((0.0, 0.0, 0.0), (0.8, 0.9, 0.8))
    return m.extend(box((0.0, 0.0, 0.0), (0.9, 0.6, 0.9)))


def fin() -> MeshBuilder:
    """A thin fin standing on a foot."""
    return box((0.0, 0.0, 0.0), (0.9, 0.3, 0.9)).extend(box((0.0, 0.4, 0.0), (0.1, 0.6, 0.8)))


def dish() -> MeshBuilder:
    """The sensor dish turning on top of the craft: a mast and a wide plate."""
    return box((0.0, 0.0, 0.0), (0.2, 1.0, 0.2)).extend(box((0.0, 0.55, 0.0), (1.6, 0.08, 0.6)))


def mesh_ref(name: str) -> str:
    """Reference of a generated mesh in a scene."""
    return f"gid:{GUIDS[name]}:meshes/assembly/{name}.glb"


def write_meta(path: Path, guid: str, importer: str) -> None:
    """Write the asset metadata of a generated file."""
    path.with_name(path.name + ".owlmeta").write_text(f"FormatVersion: 1\nGuid: {guid}\nImporter: {importer}\n")


def part_entity(index: int, place: tuple[float, float, float], mesh: str, color: tuple[float, ...]) -> str:
    """One part of the craft: a merged collider and a mesh, child of the hull."""
    x, y, z = place
    r, g, b = color
    return (f"  - Entity: {FIRST_ID + 10 + index}\n"
            f"    Tag: {{tag: Part{index:03d}}}\n"
            f"    Transform: {{translation: [{x:g}, {y:g}, {z:g}], rotation: [0, 0, 0], scale: [1, 1, 1]}}\n"
            f"    MeshRenderer: {{mesh: '{mesh_ref(mesh)}', color: [{r:g}, {g:g}, {b:g}, 1], transparent: false}}\n"
            "    PhysicBody: {type: Dynamic, dimension: Space, shape: Box, fixedRotation: false,"
            " colliderSize: [0.9, 0.9, 0.9], density: 1, restitution: 0, friction: 0.5, part: true}\n"
            f"    Hierarchy: {{parentId: {FIRST_ID + 3}}}\n"
            "    Visibility: {gameVisible: true}\n")


def scene() -> str:
    """The scene: camera, sun, the air of a large world and the craft of 500 parts."""
    text = f"""Scene: Large Assembly
FormatVersion: 7
EnabledRenderers:
  - Name: world
    Enabled: false
  - Name: mesh_world
    Enabled: true
  - Name: ui
    Enabled: false
Physics:
  gravity: [0, 0, 0]
Entities:
  - Entity: {FIRST_ID + 1}
    Tag: {{tag: AssemblyCamera}}
    Transform: {{translation: [4.5, 9, 24], rotation: [-0.32, 0, 0], scale: [1, 1, 1]}}
    Camera:
      camera: {{projectionType: Perspective, perspectiveFOV: 0.8, perspectiveNear: 0.1, perspectiveFar: 4000,
        orthographicSize: 8, orthographicNear: -1, orthographicFar: 10, toneMapping: Aces}}
      primary: true
      fixedAspectRatio: false
    Visibility: {{gameVisible: true}}
  - Entity: {FIRST_ID + 2}
    Tag: {{tag: AssemblySun}}
    Transform: {{translation: [0, 0, 0], rotation: [-0.7, 0.5, 0], scale: [1, 1, 1]}}
    Light: {{type: Directional, enabled: true, color: [1, 0.97, 0.92], intensity: 4, castShadows: false}}
    Visibility: {{gameVisible: true}}
  - Entity: {FIRST_ID + 4}
    Tag: {{tag: AssemblyWorld}}
    Transform: {{translation: [0, 0, 0], rotation: [0, 0, 0], scale: [1, 1, 1]}}
    WorldPosition: {{position: [0, -100000, 0]}}
    GravitySource: {{enabled: true, type: Spherical, strength: 0, radius: 100000, range: 0}}
    Atmosphere: {{enabled: true, surfaceDensity: 1.2, scaleHeight: 8000, height: 50000, wind: [0, 0, -3]}}
    Visibility: {{gameVisible: true}}
  - Entity: {FIRST_ID + 3}
    Tag: {{tag: Assembly}}
    Transform: {{translation: [0, 0, 0], rotation: [0, 0, 0], scale: [1, 1, 1]}}
    MeshRenderer: {{mesh: '{mesh_ref("hull")}', color: [0.85, 0.85, 0.9, 1], transparent: false}}
    PhysicBody: {{type: Dynamic, dimension: Space, shape: Box, fixedRotation: false, colliderSize: [2, 2, 2],
      density: 1, restitution: 0, friction: 0.5}}
    LuaScript: {{scriptPath: '{SCRIPT}'}}
    AssemblyDrawing: {{merge: true, impostor: true}}
    Visibility: {{gameVisible: true}}
"""
    meshes = [("plate", (0.75, 0.78, 0.82)), ("tank", (0.9, 0.55, 0.2)), ("fin", (0.25, 0.35, 0.7))]
    index = 0
    for y in range(5):
        for z in range(10):
            for x in range(10):
                if index == PARTS - 2:
                    break
                place = (x - 4.5, 1.5 + y, z - 4.5)
                name, color = meshes[2 if y == 4 else (1 if (x + z) % 3 == 0 else 0)]
                text += part_entity(index, place, name, color)
                index += 1
    text += (f"  - Entity: {FIRST_ID + 5}\n"
             "    Tag: {tag: AssemblyDish}\n"
             "    Transform: {translation: [0, 6.8, 0], rotation: [0, 0, 0], scale: [1, 1, 1]}\n"
             f"    MeshRenderer: {{mesh: '{mesh_ref('dish')}', color: [0.95, 0.9, 0.35, 1], transparent: false}}\n"
             "    PhysicBody: {type: Dynamic, dimension: Space, shape: Box, fixedRotation: false,"
             " colliderSize: [0.6, 1, 0.6], density: 1, restitution: 0, friction: 0.5, part: true}\n"
             f"    Hierarchy: {{parentId: {FIRST_ID + 3}}}\n"
             "    Visibility: {gameVisible: true}\n")
    return text + capsule() + mast() + far_crafts()


def capsule_part(index: int, tag: str, pose: str, mesh: str, body: str, extra: str) -> str:
    """One part of the capsule: a merged collider, a mesh and what the air does to it."""
    return (f"  - Entity: {FIRST_ID + CAPSULE_ID + index}\n"
            f"    Tag: {{tag: {tag}}}\n"
            f"    Transform: {{{pose}}}\n"
            f"    MeshRenderer: {{mesh: '{mesh_ref(mesh)}', color: [1, 1, 1, 1], transparent: false}}\n"
            f"    PhysicBody: {{type: Dynamic, dimension: Space, shape: Box, fixedRotation: false, {body},"
            " restitution: 0, friction: 0.5, part: true}\n"
            f"{extra}"
            f"    Hierarchy: {{parentId: {FIRST_ID + CAPSULE_ID}}}\n"
            "    Visibility: {gameVisible: true}\n")


def capsule() -> str:
    """A cold capsule behind a wide heat shield, with four fins that reach out of its wake."""
    text = (f"  - Entity: {FIRST_ID + CAPSULE_ID}\n"
            "    Tag: {tag: Capsule}\n"
            "    Transform: {translation: [-6, 8, 9], rotation: [0, 0, 0], scale: [1, 1, 1]}\n"
            f"    MeshRenderer: {{mesh: '{mesh_ref('tank')}', color: [1, 1, 1, 1], transparent: false}}\n"
            "    PhysicBody: {type: Dynamic, dimension: Space, shape: Box, fixedRotation: false,"
            " colliderSize: [0.9, 0.9, 0.9], density: 300, restitution: 0, friction: 0.5}\n"
            "    AeroSurface: {enabled: true, drag: 1}\n"
            "    ThermalPart: {enabled: true, temperature: 150, capacity: 2000, conductance: 0}\n"
            "    AssemblyDrawing: {merge: true, impostor: false}\n"
            "    PlasmaGlow: {strength: 0.35, heading: [1, 0, 0], startHeating: 0.02, fullHeating: 0.6,"
            " wakeLength: 3}\n"
            f"    LuaScript: {{scriptPath: '{CAPSULE_SCRIPT}'}}\n"
            "    Visibility: {gameVisible: true}\n")
    text += capsule_part(1, "CapsuleShield", "translation: [0.7, 0, 0], rotation: [0, 0, 0], scale: [0.1, 1, 1]",
                         "hull", "colliderSize: [2, 2, 2], density: 300",
                         "    AeroSurface: {enabled: true, drag: 1}\n"
                         "    ThermalPart: {enabled: true, temperature: 150, capacity: 400, conductance: 5}\n"
                         "    PartLook: {heatGlow: true, glowStart: 150, glowFull: 290}\n")
    quarter = math.pi / 2
    fins = [("Top", (1.1, 0.0), (0.0, quarter, 0.0)), ("Bottom", (-1.1, 0.0), (math.pi, quarter, 0.0)),
            ("Left", (0.0, -1.1), (-quarter, 0.0, -quarter)), ("Right", (0.0, 1.1), (quarter, 0.0, quarter))]
    for index, (name, (y, z), (rx, ry, rz)) in enumerate(fins):
        text += capsule_part(2 + index, f"CapsuleFin{name}",
                             f"translation: [-1, {y:g}, {z:g}], rotation: [{rx:.6g}, {ry:.6g}, {rz:.6g}],"
                             " scale: [1, 1, 1]",
                             "fin", "colliderSize: [0.9, 0.3, 0.9], density: 50",
                             "    AeroSurface: {enabled: true, drag: 0.1, lift: 1, liftArea: 1, normal: [1, 0, 0]}\n")
    return text


def mast() -> str:
    """A hull shaken from side to side with a mast of ten tanks, each hanging from the one below: the mast sways."""
    text = (f"  - Entity: {FIRST_ID + MAST_ID}\n"
            "    Tag: {tag: Mast}\n"
            "    Transform: {translation: [-10, -3, -3], rotation: [0, 0, 0], scale: [1, 1, 1]}\n"
            f"    MeshRenderer: {{mesh: '{mesh_ref('hull')}', color: [0.85, 0.85, 0.9, 1], transparent: false}}\n"
            "    PhysicBody: {type: Dynamic, dimension: Space, shape: Box, fixedRotation: false,"
            " colliderSize: [2, 2, 2], density: 300, restitution: 0, friction: 0.5}\n"
            "    AssemblyDrawing: {merge: true, impostor: false, flexibility: 0.2, maxBend: 20}\n"
            f"    LuaScript: {{scriptPath: '{MAST_SCRIPT}'}}\n"
            "    Visibility: {gameVisible: true}\n")
    for index in range(MAST_TANKS):
        text += (f"  - Entity: {FIRST_ID + MAST_ID + 1 + index}\n"
                 f"    Tag: {{tag: MastTank{index}}}\n"
                 f"    Transform: {{translation: [0, {1.45 if index == 0 else 0.9:g}, 0], rotation: [0, 0, 0],"
                 " scale: [1, 1, 1]}\n"
                 f"    MeshRenderer: {{mesh: '{mesh_ref('tank')}', color: [0.9, 0.9, 0.95, 1], transparent: false}}\n"
                 "    PhysicBody: {type: Dynamic, dimension: Space, shape: Box, fixedRotation: false,"
                 " colliderSize: [0.9, 0.9, 0.9], density: 100, restitution: 0, friction: 0.5, part: true}\n"
                 f"    Hierarchy: {{parentId: {FIRST_ID + MAST_ID + index}}}\n"
                 "    Visibility: {gameVisible: true}\n")
    return text


def far_crafts() -> str:
    """Sixteen small craft of three parts in an arc 1.5 km ahead of the camera: far enough to be drawn as impostors."""
    text = ""
    for craft in range(FAR_CRAFTS):
        angle = (craft + 0.5) / FAR_CRAFTS - 0.5
        root = FIRST_ID + 2000 + craft * 10
        x, z = 1500.0 * math.sin(angle), -1500.0 * math.cos(angle)
        text += (f"  - Entity: {root}\n"
                 f"    Tag: {{tag: FarCraft{craft:02d}}}\n"
                 f"    Transform: {{translation: [{x:.1f}, {40 + 15 * (craft % 4)}, {z:.1f}], rotation: [0, {angle:.3f}, 0],"
                 " scale: [4, 4, 4]}\n"
                 f"    MeshRenderer: {{mesh: '{mesh_ref('hull')}', color: [0.85, 0.85, 0.9, 1], transparent: false}}\n"
                 "    AssemblyDrawing: {merge: true, impostor: true}\n"
                 "    Visibility: {gameVisible: true}\n")
        for part, name in enumerate(("tank", "fin")):
            text += (f"  - Entity: {root + 1 + part}\n"
                     f"    Tag: {{tag: FarCraft{craft:02d}Part{part}}}\n"
                     f"    Transform: {{translation: [{part - 0.5:g}, 1.5, 0], rotation: [0, 0, 0], scale: [1, 1, 1]}}\n"
                     f"    MeshRenderer: {{mesh: '{mesh_ref(name)}', color: [1, 1, 1, 1], transparent: false}}\n"
                     f"    Hierarchy: {{parentId: {root}}}\n"
                     "    Visibility: {gameVisible: true}\n")
    return text


def main() -> None:
    """Write the part meshes and the scene of the large assembly."""
    MESHES.mkdir(parents=True, exist_ok=True)
    for name, builder, color in (("hull", hull, (0.8, 0.8, 0.85, 1.0)), ("plate", plate, (0.8, 0.82, 0.86, 1.0)),
                                 ("tank", tank, (0.95, 0.6, 0.25, 1.0)), ("fin", fin, (0.3, 0.4, 0.75, 1.0)),
                                 ("dish", dish, (0.95, 0.9, 0.4, 1.0))):
        path = MESHES / f"{name}.glb"
        write_glb(path, builder(), name.capitalize(), color, metallic=0.4, roughness=0.5)
        write_meta(path, GUIDS[name], "Mesh")
    SCENE.write_text(scene())
    write_meta(SCENE, "5a1e0b7c2d9f4e20", "Document")


if __name__ == "__main__":
    main()
