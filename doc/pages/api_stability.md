# API Stability {#page-api-stability}

[TOC]

**Level:** Expert. **Read first:** [Engine for C++ Developers](guide_engine_developer.md).

What a game or a tool written for Owl 1.0 can rely on across the 1.x versions, and how a change reaches it.

## Versions

Owl follows [semantic versioning](https://semver.org) from 1.0.0 on:

| Version | May change                                                                        |
|---------|-----------------------------------------------------------------------------------|
| Patch   | Fixes only: no public symbol, binding, command or format version added or removed |
| Minor   | Additions; a deprecated element keeps working; the experimental API may change    |
| Major   | Anything: what was deprecated in the previous major versions goes                 |

## What the promise covers

| Surface                                                 | Promise in 1.x                                               |
|---------------------------------------------------------|--------------------------------------------------------------|
| C++ public headers (`source/owl/public/`)               | Source compatibility: a game builds against every later 1.x  |
| Lua bindings ([Lua API reference](lua-api.md))          | A binding keeps its name, its parameters and its returns     |
| Visual script nodes                                     | They follow the bindings and the engine nodes they come from |
| Editor commands ([MCP](mcp.md), macros, editor scripts) | A command keeps its name and its arguments                   |
| Documents (`FormatVersion`)                             | Every later 1.x reads them, migrating an older version       |

The binary interface is not promised: a game built in C++ against a 1.x engine is rebuilt against the next one. The
`abi-report` job lists the ABI changes of `libOwlEngine` for review, the experimental API left out, and never blocks
([ABI report](continuous_integration.md#ci-abi-report)).

Outside the promise: everything under `source/owl/private/`, the editor and runner sources, the files Owl writes for
itself (cook cache, `runner.yml`, `game_info.yml`, the export report) and the experimental API below.

## Deprecation

A public element is replaced in a minor version, never removed there:

- C++: the old symbol gets `[[deprecated("Use <replacement>.")]]`, naming its replacement, and stays until the next
  major version;
- Lua: the binding gets a `deprecated` text in the registry naming its replacement (`` use `table.name`. ``); the
  reference shows it, and a script calling it logs a warning once when it loads;
- commands: the old command stays and runs the new one until the next major version;
- formats: a layout change is a new version with its migration step; older files keep loading, and the
  [upgrade of a project](editor_projects.md#editor-projects-upgrade) rewrites them.

## Experimental API

The modules that have not yet served a full release cycle stay outside the promise: they may change in a minor
version, and the changelog says how. In the reference, their types and functions belong to the *Experimental API*
group (Doxygen `@ingroup experimental`), their members carry an *Experimental* note, and their Lua bindings the
*Experimental.* note.

| Set               | C++                                                                                                                                                                                                                                                                                                                          | Lua                                                                                                                                                                                                                                                                                         |
|-------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Celestial bodies  | `Orbit`, `Spin`, `Atmosphere`, `math/Orbit.h`, `GravityModel::Patched`, the orbit and rails queries of `PhysicCommand`, `RailsOrbit`, `setRailsOrbit`, `Fluid`, `getFluidAt`, `PhysicsRegion`, `Subspace`, `Scene::setSubspaceRate`, `PhysicCommand::stepSubspace`, `GameSession::requestSubspace`, `Frame`, `Scene::setActiveFrame`, `WorldPosition::frame`, `PhysicsSettings::regionRadius`, `getRegion`, `SceneBody::buoyancy` | `physics.get_orbit`, `get_orbit_path`, `is_on_rails`, `get_atmosphere`, `set_drag_area`, `get_fluid`, `set_buoyancy`, `get_region`, `set_region`, `net.request_subspace`, `net.get_subspace`, `net.set_subspace_rate`, `set_active_frame`, `get_active_frame`, `convert_position`, `get_frame`, `set_frame`, the rails orbit calls, `scene.get_carried_velocity` |
| Vehicles          | `WheeledVehicle`, `CharacterController`, `SceneJoint::Type::SixDof`                                                                                                                                                                                                                                                          | `physics.set_vehicle_input`, `get_vehicle_speed`, `get_wheel_count`, `get_wheel`, `set_joint_axis`, `set_joint_spring`, `get_joint_pose`, `set_character_input`, `is_character_grounded`, `get_character_velocity`, `get_character_up`                                                      |
| Planets           | `Planet`, `renderer/PlanetTerrain.h`, `RendererPlanet`, `physics/PlanetCollision.h`, `PhysicCommand::getPlanetPatches`                                                                                                                                                                                                       | `scene.get_planet_ground`, `get_planet_altitude`                                                                                                                                                                                                                                            |
| Low-level drawing | `Polyline`, `MeshDrawParams::program` and `programValues`                                                                                                                                                                                                                                                                    | the `polyline` table                                                                                                                                                                                                                                                                        |

A set leaves this table in the minor version that freezes it.
