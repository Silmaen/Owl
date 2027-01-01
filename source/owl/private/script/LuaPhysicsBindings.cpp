/**
 * @file LuaPhysicsBindings.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "EntityHandle.h"
#include "LuaArrays.h"
#include "LuaBindingHelpers.h"
#include "LuaNetBindings.h"
#include "app/Application.h"
#include "app/EngineContext.h"
#include "core/Core.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "core/utils/LookupTable.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/assets/pack/ExtensionRegistry.h"
#include "data/assets/pack/ModManager.h"
#include "data/dialogue/DialogueLibrary.h"
#include "data/table/DataTableLibrary.h"
#include "input/ActionFrame.h"
#include "input/Gamepad.h"
#include "input/Input.h"
#include "input/InputFrame.h"
#include "math/Orbit.h"
#include "math/OrbitTransfer.h"
#include "math/RandomStream.h"
#include "math/Segment.h"
#include "math/elementaryFunctions.h"
#include "math/quaternion.h"
#include "physics/OrbitPlanning.h"
#include "physics/PhysicCommand.h"
#include "renderer/MeshCache.h"
#include "renderer/Renderer.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererParticles.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/PrefabSerializer.h"
#include "scene/SaveManager.h"
#include "scene/Scene.h"
#include "scene/ScenePicking.h"
#include "scene/ScreenTransition.h"
#include "scene/ScriptedComponents.h"
#include "scene/SequencePlayback.h"
#include "scene/SettingsManager.h"
#include "scene/TilemapTerrain.h"
#include "scene/UiInputSystem.h"
#include "scene/WorldStreamer.h"
#include "scene/ai/BehaviourTreeInstance.h"
#include "scene/component/components.h"
#include "scene/nav/NavBake.h"
#include "scene/nav/NavWorld.h"
#include "scene/nav/Pathfinder.h"
#include "scene/nav/WalkQueries.h"
#include "scene/pcg/PcgTilemap.h"
#include "scene/ui/HudLayout.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"
#include "script/ScriptEngine.h"
#include "sound/Bus.h"
#include "sound/SoundHelper.h"
#include "sound/SoundSystem.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {
auto luaTransformGetPosition(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Transform>()) {
		const auto& t = entity->getComponent<scene::component::Transform>().transform;
		lua_pushnumber(iState, static_cast<lua_Number>(t.translation().x()));
		lua_pushnumber(iState, static_cast<lua_Number>(t.translation().y()));
		lua_pushnumber(iState, static_cast<lua_Number>(t.translation().z()));
		return 3;
	}
	lua_pushnumber(iState, 0);
	lua_pushnumber(iState, 0);
	lua_pushnumber(iState, 0);
	return 3;
}

auto luaTransformSetPosition(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Transform>()) {
		auto& t = entity->getComponent<scene::component::Transform>().transform;
		t.translation().x() = static_cast<float>(luaL_checknumber(iState, 2));
		t.translation().y() = static_cast<float>(luaL_checknumber(iState, 3));
		t.translation().z() = static_cast<float>(luaL_checknumber(iState, 4));
	}
	return 0;
}

// World position in double, `WorldPosition` of a root, else carried by the parents; zeros without a transform.
auto worldPositionOf(const scene::Entity& iEntity) -> math::vec3d {
	if (!iEntity || !iEntity.hasComponent<scene::component::Transform>())
		return {0.0, 0.0, 0.0};
	const bool child = iEntity.hasComponent<scene::component::Hierarchy>() &&
					   iEntity.getComponent<scene::component::Hierarchy>().parentId != core::UUID{0};
	// The `WorldPosition` of a child is not kept up to date: its root carries it.
	if (!child && iEntity.hasComponent<scene::component::WorldPosition>())
		return iEntity.getComponent<scene::component::WorldPosition>().position;
	return iEntity.getScene()->getEntityWorldPosition(iEntity);
}

// World rotation of an entity as a quaternion, the identity without a transform.
auto worldRotationOf(const scene::Entity& iEntity) -> math::quat {
	if (!iEntity || !iEntity.hasComponent<scene::component::Transform>())
		return {1.f, 0.f, 0.f, 0.f};
	return math::quat{iEntity.getScene()->getWorldTransform(iEntity).rotation()};
}

auto luaTransformGetWorldPosition(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Transform>())
		return pushVector(iState, {0.0, 0.0, 0.0});
	entity->getScene()->syncWorldPositions();
	return pushVector(iState, worldPositionOf(*entity));
}

// An entity of a handle of the bound scene, nothing for a handle that is not a whole number or names no entity.
auto entityOfHandle(scene::Scene& iScene, const double iHandle) -> std::optional<scene::Entity> {
	if (iHandle < 1.0 || std::floor(iHandle) < iHandle)
		return std::nullopt;
	return resolveEntityHandle(iScene, static_cast<uint64_t>(iHandle));
}

// Pose of one entity of a batch read: its world position and its world rotation.
struct WorldPose {
	math::vec3d position{0.0, 0.0, 0.0};
	math::quat rotation{1.f, 0.f, 0.f, 0.f};
};

auto luaTransformReadWorld(lua_State* iState) -> int {
	thread_local std::vector<double> handles;
	thread_local std::vector<WorldPose> poses;
	readNumberArray(iState, 1, handles);
	const bool rotations = lua_toboolean(iState, 3) != 0;
	auto* boundScene = getBoundScene(iState);
	poses.assign(handles.size(), WorldPose{});
	if (boundScene != nullptr) {
		boundScene->syncWorldPositions();
		for (size_t index = 0; index < handles.size(); ++index) {
			const auto entity = entityOfHandle(*boundScene, handles[index]);
			if (!entity)
				continue;
			poses[index].position = worldPositionOf(*entity);
			if (rotations)
				poses[index].rotation = worldRotationOf(*entity);
		}
	}
	const int table = prepareOutTable(iState, 2, rotations ? 7 : 3);
	lua_pushstring(iState, "count");
	lua_pushnumber(iState, static_cast<lua_Number>(poses.size()));
	lua_rawset(iState, table);
	fillArray(iState, table, "x", poses, [](const WorldPose& iPose) -> double { return iPose.position.x(); });
	fillArray(iState, table, "y", poses, [](const WorldPose& iPose) -> double { return iPose.position.y(); });
	fillArray(iState, table, "z", poses, [](const WorldPose& iPose) -> double { return iPose.position.z(); });
	if (!rotations) {
		for (const char* field: {"qx", "qy", "qz", "qw"}) clearField(iState, table, field);
		return 1;
	}
	fillArray(iState, table, "qx", poses, [](const WorldPose& iPose) -> float { return iPose.rotation.x(); });
	fillArray(iState, table, "qy", poses, [](const WorldPose& iPose) -> float { return iPose.rotation.y(); });
	fillArray(iState, table, "qz", poses, [](const WorldPose& iPose) -> float { return iPose.rotation.z(); });
	fillArray(iState, table, "qw", poses, [](const WorldPose& iPose) -> float { return iPose.rotation.w(); });
	return 1;
}

auto luaTransformGetFrame(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::WorldPosition>() ||
		entity->getComponent<scene::component::WorldPosition>().frame == core::UUID{0}) {
		lua_pushnil(iState);
		return 1;
	}
	pushEntity(iState, entity->getComponent<scene::component::WorldPosition>().frame);
	return 1;
}

auto luaTransformSetFrame(lua_State* iState) -> int {
	auto entity = findEntity(iState);
	const auto frame = lua_isnoneornil(iState, 2) ? std::optional<scene::Entity>{} : entityAt(iState, 2);
	if (!entity || !entity->hasComponent<scene::component::Transform>() ||
		(frame && !frame->hasComponent<scene::component::Frame>())) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const core::UUID target = frame ? frame->getUUID() : core::UUID{0};
	auto& activeScene = *entity->getScene();
	if (!entity->hasComponent<scene::component::WorldPosition>())
		entity->addComponent<scene::component::WorldPosition>();
	activeScene.syncWorldPositions();
	auto& world = entity->getComponent<scene::component::WorldPosition>();
	world.position = activeScene.convertPosition(world.position, world.frame, target);
	world.frame = target;
	activeScene.syncWorldPositions();
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaSceneSetActiveFrame(lua_State* iState) -> int {
	auto* const activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto frame = lua_isnoneornil(iState, 1) ? std::optional<scene::Entity>{} : entityAt(iState, 1);
	if (frame && !frame->hasComponent<scene::component::Frame>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	std::optional<math::vec3d> focus;
	if (!lua_isnoneornil(iState, 2))
		focus = math::vec3d{luaL_checknumber(iState, 2), luaL_checknumber(iState, 3), luaL_checknumber(iState, 4)};
	activeScene->setActiveFrame(frame ? frame->getUUID() : core::UUID{0}, focus);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaSceneGetActiveFrame(lua_State* iState) -> int {
	const auto* const activeScene = getBoundScene(iState);
	if (activeScene == nullptr || activeScene->getActiveFrame() == core::UUID{0}) {
		lua_pushnil(iState);
		return 1;
	}
	pushEntity(iState, activeScene->getActiveFrame());
	return 1;
}

auto luaSceneConvertPosition(lua_State* iState) -> int {
	const auto* const activeScene = getBoundScene(iState);
	const math::vec3d position{luaL_checknumber(iState, 1), luaL_checknumber(iState, 2), luaL_checknumber(iState, 3)};
	if (activeScene == nullptr)
		return pushVector(iState, position);
	const auto from = lua_isnoneornil(iState, 4) ? std::optional<scene::Entity>{} : entityAt(iState, 4);
	const auto to = lua_isnoneornil(iState, 5) ? std::optional<scene::Entity>{} : entityAt(iState, 5);
	return pushVector(iState, activeScene->convertPosition(position, from ? from->getUUID() : core::UUID{0},
														   to ? to->getUUID() : core::UUID{0}));
}

auto luaTransformSetWorldPosition(lua_State* iState) -> int {
	const math::vec3d position{luaL_checknumber(iState, 2), luaL_checknumber(iState, 3), luaL_checknumber(iState, 4)};
	auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Transform>())
		return 0;
	if (entity->hasComponent<scene::component::Hierarchy>() &&
		entity->getComponent<scene::component::Hierarchy>().parentId != core::UUID{0}) {
		OWL_CORE_WARN_ONCE("Lua: transform.set_world_position ignores the child entity {}, a child follows its parent.",
						   static_cast<uint64_t>(entity->getUUID()))
		return 0;
	}
	if (!entity->hasComponent<scene::component::WorldPosition>())
		entity->addComponent<scene::component::WorldPosition>();
	entity->getComponent<scene::component::WorldPosition>().position = position;
	entity->getScene()->syncWorldPositions();
	if (entity->hasComponent<scene::component::PhysicBody>() &&
		entity->getComponent<scene::component::PhysicBody>().body.type == scene::SceneBody::BodyType::Dynamic &&
		physics::PhysicCommand::isInitialized(*entity->getScene())) {
		const auto& placed = entity->getComponent<scene::component::Transform>().transform;
		physics::PhysicCommand::setTransform3D(*entity, placed.translation(), placed.rotation());
	}
	return 0;
}

auto luaTransformGetRotation(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Transform>()) {
		const auto& t = entity->getComponent<scene::component::Transform>().transform;
		lua_pushnumber(iState, static_cast<lua_Number>(t.rotation().x()));
		lua_pushnumber(iState, static_cast<lua_Number>(t.rotation().y()));
		lua_pushnumber(iState, static_cast<lua_Number>(t.rotation().z()));
		return 3;
	}
	lua_pushnumber(iState, 0);
	lua_pushnumber(iState, 0);
	lua_pushnumber(iState, 0);
	return 3;
}

auto luaTransformSetRotation(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Transform>()) {
		auto& t = entity->getComponent<scene::component::Transform>().transform;
		t.rotation().x() = static_cast<float>(luaL_checknumber(iState, 2));
		t.rotation().y() = static_cast<float>(luaL_checknumber(iState, 3));
		t.rotation().z() = static_cast<float>(luaL_checknumber(iState, 4));
	}
	return 0;
}

auto luaTransformGetScale(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Transform>()) {
		const auto& t = entity->getComponent<scene::component::Transform>().transform;
		lua_pushnumber(iState, static_cast<lua_Number>(t.scale().x()));
		lua_pushnumber(iState, static_cast<lua_Number>(t.scale().y()));
		lua_pushnumber(iState, static_cast<lua_Number>(t.scale().z()));
		return 3;
	}
	lua_pushnumber(iState, 1);
	lua_pushnumber(iState, 1);
	lua_pushnumber(iState, 1);
	return 3;
}

auto luaTransformSetScale(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Transform>()) {
		auto& t = entity->getComponent<scene::component::Transform>().transform;
		t.scale().x() = static_cast<float>(luaL_checknumber(iState, 2));
		t.scale().y() = static_cast<float>(luaL_checknumber(iState, 3));
		t.scale().z() = static_cast<float>(luaL_checknumber(iState, 4));
	}
	return 0;
}

// A 3D PhysicBody: its velocity has three components.
auto isSpaceBody(const scene::Entity& iEntity) -> bool {
	return iEntity.hasComponent<scene::component::PhysicBody>() &&
		   iEntity.getComponent<scene::component::PhysicBody>().body.dimension == scene::SceneBody::Dimension::Space;
}

auto luaPhysicsImpulse(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		const auto fx = static_cast<float>(luaL_checknumber(iState, 2));
		const auto fy = static_cast<float>(luaL_checknumber(iState, 3));
		if (lua_isnoneornil(iState, 4))
			physics::PhysicCommand::impulse(*entity, {fx, fy});
		else
			physics::PhysicCommand::impulse3D(*entity, {fx, fy, static_cast<float>(luaL_checknumber(iState, 4))});
	}
	return 0;
}

auto luaPhysicsGetVelocity(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		const auto vel = physics::PhysicCommand::getVelocity3D(*entity);
		lua_pushnumber(iState, static_cast<lua_Number>(vel.x()));
		lua_pushnumber(iState, static_cast<lua_Number>(vel.y()));
		if (!isSpaceBody(*entity))
			return 2;
		lua_pushnumber(iState, static_cast<lua_Number>(vel.z()));
		return 3;
	}
	lua_pushnumber(iState, 0);
	lua_pushnumber(iState, 0);
	return 2;
}

auto luaPhysicsSetVelocity(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		const auto vx = static_cast<float>(luaL_checknumber(iState, 2));
		const auto vy = static_cast<float>(luaL_checknumber(iState, 3));
		if (lua_isnoneornil(iState, 4))
			physics::PhysicCommand::setVelocity(*entity, {vx, vy});
		else
			physics::PhysicCommand::setVelocity3D(*entity, {vx, vy, static_cast<float>(luaL_checknumber(iState, 4))});
	}
	return 0;
}

auto luaPhysicsSetTransform(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		const auto px = static_cast<float>(luaL_checknumber(iState, 2));
		const auto py = static_cast<float>(luaL_checknumber(iState, 3));
		const auto third = static_cast<float>(luaL_checknumber(iState, 4));
		if (lua_isnoneornil(iState, 5)) {
			physics::PhysicCommand::setTransform(*entity, {px, py}, third);
			return 0;
		}
		const math::vec3f rotation{static_cast<float>(luaL_checknumber(iState, 5)),
								   static_cast<float>(luaL_checknumber(iState, 6)),
								   static_cast<float>(luaL_checknumber(iState, 7))};
		physics::PhysicCommand::setTransform3D(*entity, {px, py, third}, rotation);
	}
	return 0;
}

auto luaPhysicsSetIslandTransform(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto number = [iState](const int iIndex) -> float {
		return static_cast<float>(luaL_checknumber(iState, iIndex));
	};
	const math::vec3f position{number(2), number(3), number(4)};
	const math::vec3f rotation{number(5), number(6), number(7)};
	const auto optional = [iState](const int iIndex) -> float {
		return lua_isnoneornil(iState, iIndex) ? 0.f : static_cast<float>(luaL_checknumber(iState, iIndex));
	};
	const math::vec3f velocity{optional(8), optional(9), optional(10)};
	pushInteger(iState, entity ? static_cast<int64_t>(physics::PhysicCommand::setIslandTransform(*entity, position,
																								 rotation, velocity))
							   : 0);
	return 1;
}

auto luaPhysicsSetGravityScale(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		const auto scale = static_cast<float>(luaL_checknumber(iState, 2));
		physics::PhysicCommand::setGravityScale(*entity, scale);
	}
	return 0;
}

auto luaPhysicsGetGravity(lua_State* iState) -> int {
	const bool space = !lua_isnoneornil(iState, 3);
	const math::vec3f point{static_cast<float>(luaL_checknumber(iState, 1)),
							static_cast<float>(luaL_checknumber(iState, 2)),
							space ? static_cast<float>(luaL_checknumber(iState, 3)) : 0.f};
	const auto* boundScene = getBoundScene(iState);
	const math::vec3f gravity = boundScene != nullptr ? physics::PhysicCommand::getGravityAt(*boundScene, point)
													  : math::vec3f{0.f, 0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(gravity.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(gravity.y()));
	if (!space)
		return 2;
	lua_pushnumber(iState, static_cast<lua_Number>(gravity.z()));
	return 3;
}

auto luaPhysicsPredictTrajectory(lua_State* iState) -> int {
	const auto steps = static_cast<uint32_t>(std::clamp<int64_t>(
			checkInteger(iState, 2), 0, static_cast<int64_t>(physics::PhysicCommand::maxPredictionSteps)));
	const auto entity = findEntity(iState);
	const auto path = entity ? physics::PhysicCommand::predictTrajectory(*entity, steps) : std::vector<math::vec3f>{};
	const bool space = entity && isSpaceBody(*entity);
	lua_createtable(iState, static_cast<int>(path.size()), 0);
	for (size_t i = 0; i < path.size(); ++i) {
		lua_createtable(iState, 0, space ? 3 : 2);
		lua_pushnumber(iState, static_cast<lua_Number>(path[i].x()));
		lua_setfield(iState, -2, "x");
		lua_pushnumber(iState, static_cast<lua_Number>(path[i].y()));
		lua_setfield(iState, -2, "y");
		if (space) {
			lua_pushnumber(iState, static_cast<lua_Number>(path[i].z()));
			lua_setfield(iState, -2, "z");
		}
		lua_rawseti(iState, -2, static_cast<int>(i) + 1);
	}
	return 1;
}

void setNumberField(lua_State* iState, const char* iName, const double iValue) {
	lua_pushnumber(iState, static_cast<lua_Number>(iValue));
	lua_setfield(iState, -2, iName);
}

auto luaPhysicsGetOrbit(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto orbit = entity ? physics::PhysicCommand::getOrbit(*entity) : std::nullopt;
	if (!orbit) {
		lua_pushnil(iState);
		return 1;
	}
	constexpr double degrees = 180.0 / std::numbers::pi;
	const auto& elements = orbit->elements;
	lua_createtable(iState, 0, 13);
	pushEntity(iState, orbit->source);
	lua_setfield(iState, -2, "source");
	setNumberField(iState, "semi_major_axis", elements.semiMajorAxis);
	setNumberField(iState, "eccentricity", elements.eccentricity);
	setNumberField(iState, "inclination", elements.inclination * degrees);
	setNumberField(iState, "ascending_node", elements.ascendingNode * degrees);
	setNumberField(iState, "periapsis_argument", elements.periapsisArgument * degrees);
	setNumberField(iState, "mean_anomaly", elements.meanAnomaly * degrees);
	setNumberField(iState, "true_anomaly", elements.getTrueAnomaly() * degrees);
	setNumberField(iState, "periapsis", elements.getPeriapsis());
	setNumberField(iState, "apoapsis", elements.getApoapsis());
	setNumberField(iState, "period", elements.getPeriod(orbit->gravitationalParameter));
	setNumberField(iState, "sphere_of_influence", orbit->sphereOfInfluence);
	setNumberField(iState, "distance", orbit->state.position.norm());
	setNumberField(iState, "speed", orbit->state.velocity.norm());
	return 1;
}

auto luaPhysicsGetOrbitPath(lua_State* iState) -> int {
	const auto points = static_cast<uint32_t>(std::clamp<int64_t>(
			checkInteger(iState, 2), 0, static_cast<int64_t>(physics::PhysicCommand::maxOrbitPathPoints)));
	const auto entity = findEntity(iState);
	const auto path = entity ? physics::PhysicCommand::getOrbitPath(*entity, points) : std::vector<math::vec3d>{};
	lua_createtable(iState, static_cast<int>(path.size()), 0);
	for (size_t i = 0; i < path.size(); ++i) {
		lua_createtable(iState, 0, 3);
		setNumberField(iState, "x", path[i].x());
		setNumberField(iState, "y", path[i].y());
		setNumberField(iState, "z", path[i].z());
		lua_rawseti(iState, -2, static_cast<int>(i) + 1);
	}
	return 1;
}

void pushVec3Table(lua_State* iState, const math::vec3d& iVector) {
	lua_createtable(iState, 0, 3);
	setNumberField(iState, "x", iVector.x());
	setNumberField(iState, "y", iVector.y());
	setNumberField(iState, "z", iVector.z());
}

// Orbit of the setters: the elements from the arguments 3 to 9, the epoch defaulting to the rails time of the scene.
auto readOrbitArguments(lua_State* iState, scene::Scene& iScene, const scene::Entity& iReference) -> scene::RailsOrbit {
	constexpr double radians = std::numbers::pi / 180.0;
	const auto optional = [iState](const int iIndex) -> double {
		return lua_isnoneornil(iState, iIndex) ? 0.0 : luaL_checknumber(iState, iIndex);
	};
	return {.reference = iReference.getUUID(),
			.elements = {.semiMajorAxis = luaL_checknumber(iState, 3),
						 .eccentricity = luaL_checknumber(iState, 4),
						 .inclination = optional(5) * radians,
						 .ascendingNode = optional(6) * radians,
						 .periapsisArgument = optional(7) * radians,
						 .meanAnomaly = optional(8) * radians},
			.epoch = lua_isnoneornil(iState, 9) ? iScene.getRailsTime() : luaL_checknumber(iState, 9)};
}

auto luaPhysicsSetRailsOrbit(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto reference = entityAt(iState, 2);
	if (boundScene == nullptr || !reference) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const scene::RailsOrbit orbit = readOrbitArguments(iState, *boundScene, *reference);
	lua_pushboolean(iState, physics::PhysicCommand::setRailsOrbit(*boundScene,
																  static_cast<uint64_t>(checkInteger(iState, 1)), orbit)
									? 1
									: 0);
	return 1;
}

auto luaPhysicsSetOrbit(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto reference = entityAt(iState, 2);
	auto* const boundScene = getBoundScene(iState);
	if (!entity || !reference || boundScene == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const scene::RailsOrbit orbit = readOrbitArguments(iState, *boundScene, *reference);
	lua_pushboolean(iState, physics::PhysicCommand::setOrbit(*entity, orbit) ? 1 : 0);
	return 1;
}

auto luaPhysicsGetRailsOrbit(lua_State* iState) -> int {
	const auto* const boundScene = getBoundScene(iState);
	const auto state =
			boundScene != nullptr
					? physics::PhysicCommand::getRailsOrbit(*boundScene, static_cast<uint64_t>(checkInteger(iState, 1)))
					: std::nullopt;
	if (!state) {
		lua_pushnil(iState);
		return 1;
	}
	constexpr double degrees = 180.0 / std::numbers::pi;
	const auto& elements = state->elements;
	lua_createtable(iState, 0, 10);
	pushEntity(iState, state->reference);
	lua_setfield(iState, -2, "reference");
	setNumberField(iState, "semi_major_axis", elements.semiMajorAxis);
	setNumberField(iState, "eccentricity", elements.eccentricity);
	setNumberField(iState, "inclination", elements.inclination * degrees);
	setNumberField(iState, "ascending_node", elements.ascendingNode * degrees);
	setNumberField(iState, "periapsis_argument", elements.periapsisArgument * degrees);
	setNumberField(iState, "mean_anomaly", elements.meanAnomaly * degrees);
	pushVec3Table(iState, state->position);
	lua_setfield(iState, -2, "position");
	pushVec3Table(iState, state->velocity);
	lua_setfield(iState, -2, "velocity");
	if (const auto& record = boundScene->getRailsOrbits().at(static_cast<uint64_t>(checkInteger(iState, 1)));
		record.isThrusting() && record.thrustEnd > boundScene->getRailsTime()) {
		lua_createtable(iState, 0, 4);
		setNumberField(iState, "prograde", record.thrust.x());
		setNumberField(iState, "normal", record.thrust.y());
		setNumberField(iState, "radial", record.thrust.z());
		setNumberField(iState, "stop", record.thrustEnd);
		lua_setfield(iState, -2, "thrust");
	}
	return 1;
}

auto luaPhysicsGetRailsTime(lua_State* iState) -> int {
	const auto* const boundScene = getBoundScene(iState);
	lua_pushnumber(iState, static_cast<lua_Number>(boundScene != nullptr ? boundScene->getRailsTime() : 0.0));
	return 1;
}

auto luaPhysicsSetRailsThrust(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const math::vec3d thrust{luaL_checknumber(iState, 2), luaL_optnumber(iState, 3, 0.0),
							 luaL_optnumber(iState, 4, 0.0)};
	const std::optional<double> stop =
			lua_isnoneornil(iState, 5) ? std::nullopt : std::optional<double>{luaL_checknumber(iState, 5)};
	const bool done = boundScene != nullptr && physics::PhysicCommand::setRailsThrust(*boundScene, id, thrust, stop);
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto luaPhysicsRemoveRailsOrbit(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	lua_pushboolean(iState,
					boundScene != nullptr && physics::PhysicCommand::removeRailsOrbit(
													 *boundScene, static_cast<uint64_t>(checkInteger(iState, 1)))
							? 1
							: 0);
	return 1;
}

// Time of the rails clock at a stack index, none when absent.
auto optionalTime(lua_State* iState, const int iIndex) -> std::optional<double> {
	return lua_isnoneornil(iState, iIndex) ? std::nullopt : std::optional<double>{luaL_checknumber(iState, iIndex)};
}

auto luaPhysicsSetRailsResource(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const char* const name = luaL_checkstring(iState, 2);
	const double amount = luaL_checknumber(iState, 3);
	const double capacity = luaL_checknumber(iState, 4);
	const double rate = luaL_optnumber(iState, 5, 0.0);
	const auto time = optionalTime(iState, 6);
	const bool done = boundScene != nullptr &&
					  physics::PhysicCommand::setRailsResource(*boundScene, id, name,
															   {.amount = amount,
																.capacity = capacity,
																.rate = rate,
																.epoch = time.value_or(boundScene->getRailsTime())});
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto luaPhysicsSetRailsResourceRate(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const char* const name = luaL_checkstring(iState, 2);
	const double rate = luaL_checknumber(iState, 3);
	const auto time = optionalTime(iState, 4);
	const bool done =
			boundScene != nullptr && physics::PhysicCommand::setRailsResourceRate(*boundScene, id, name, rate, time);
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto luaPhysicsRemoveRailsResource(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const char* const name = luaL_checkstring(iState, 2);
	const bool done = boundScene != nullptr && physics::PhysicCommand::removeRailsResource(*boundScene, id, name);
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto luaPhysicsGetRailsResource(lua_State* iState) -> int {
	thread_local std::vector<std::optional<scene::RailsResource>> read;
	const auto* const boundScene = getBoundScene(iState);
	const std::array<uint64_t, 1> ids{static_cast<uint64_t>(checkInteger(iState, 1))};
	const char* const name = luaL_checkstring(iState, 2);
	const auto time = optionalTime(iState, 3);
	read.clear();
	if (boundScene != nullptr)
		physics::PhysicCommand::readRailsResources(*boundScene, ids, name, time, read);
	if (read.empty() || !read.front()) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushnumber(iState, static_cast<lua_Number>(read.front()->amount));
	lua_pushnumber(iState, static_cast<lua_Number>(read.front()->capacity));
	lua_pushnumber(iState, static_cast<lua_Number>(read.front()->rate));
	return 3;
}

auto luaPhysicsSetRailsAlarm(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const auto time = optionalTime(iState, 2);
	const bool done = boundScene != nullptr && physics::PhysicCommand::setRailsAlarm(*boundScene, id, time);
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto luaPhysicsWatchRailsShadow(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const bool stop = lua_isnoneornil(iState, 2);
	const auto body = stop ? std::nullopt : entityAt(iState, 2);
	const auto sun = lua_isnoneornil(iState, 3) ? std::nullopt : entityAt(iState, 3);
	const bool done = boundScene != nullptr && (stop || body) &&
					  physics::PhysicCommand::watchRailsShadow(*boundScene, id, body ? body->getUUID() : core::UUID{0},
															   sun ? sun->getUUID() : core::UUID{0});
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto luaPhysicsWatchRailsInfluence(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const bool watched = lua_toboolean(iState, 2) != 0;
	const bool done = boundScene != nullptr && physics::PhysicCommand::watchRailsInfluence(*boundScene, id, watched);
	lua_pushboolean(iState, done ? 1 : 0);
	return 1;
}

auto nameOf(const scene::RailsEvent::Type iType) -> const char* {
	using Type = scene::RailsEvent::Type;
	switch (iType) {
		case Type::ResourceEmpty:
			return "empty";
		case Type::ResourceFull:
			return "full";
		case Type::Alarm:
			return "alarm";
		case Type::EnterShadow:
			return "enter_shadow";
		case Type::LeaveShadow:
			return "leave_shadow";
		case Type::EnterInfluence:
			return "enter_influence";
		case Type::LeaveInfluence:
			return "leave_influence";
	}
	return "";
}

auto pushRailsEvent(lua_State* iState, const std::optional<scene::RailsEvent>& iEvent) -> int {
	if (!iEvent) {
		lua_pushnil(iState);
		return 1;
	}
	lua_createtable(iState, 0, 4);
	setNumberField(iState, "id", static_cast<double>(iEvent->id));
	lua_pushstring(iState, nameOf(iEvent->type));
	lua_setfield(iState, -2, "type");
	setNumberField(iState, "time", iEvent->time);
	if (!iEvent->resource.empty()) {
		lua_pushstring(iState, iEvent->resource.c_str());
		lua_setfield(iState, -2, "resource");
	}
	if (iEvent->body != core::UUID{0}) {
		pushEntity(iState, iEvent->body);
		lua_setfield(iState, -2, "body");
	}
	return 1;
}

auto luaPhysicsTakeRailsEvent(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	return pushRailsEvent(iState,
						  boundScene != nullptr ? physics::PhysicCommand::takeRailsEvent(*boundScene) : std::nullopt);
}

auto luaPhysicsGetNextRailsEvent(lua_State* iState) -> int {
	auto* const boundScene = getBoundScene(iState);
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	return pushRailsEvent(iState, boundScene != nullptr ? physics::PhysicCommand::getNextRailsEvent(*boundScene, id)
														: std::nullopt);
}

auto luaPhysicsSaveToRails(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(
			iState,
			entity && physics::PhysicCommand::saveToRails(*entity, static_cast<uint64_t>(checkInteger(iState, 2))) ? 1
																												   : 0);
	return 1;
}

auto luaPhysicsSpawnFromRails(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && physics::PhysicCommand::spawnFromRails(
											  *entity, static_cast<uint64_t>(checkInteger(iState, 2)))
									? 1
									: 0);
	return 1;
}

auto luaPhysicsGetAtmosphere(lua_State* iState) -> int {
	const math::vec3d point{luaL_checknumber(iState, 1), luaL_checknumber(iState, 2), luaL_checknumber(iState, 3)};
	const auto* boundScene = getBoundScene(iState);
	const auto air = boundScene != nullptr ? physics::PhysicCommand::getAtmosphereAt(*boundScene, point) : std::nullopt;
	if (!air) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushnumber(iState, static_cast<lua_Number>(air->density));
	lua_pushnumber(iState, static_cast<lua_Number>(air->pressure));
	lua_pushnumber(iState, static_cast<lua_Number>(air->altitude));
	lua_pushnumber(iState, static_cast<lua_Number>(air->temperature));
	lua_pushnumber(iState, static_cast<lua_Number>(air->speedOfSound));
	return 5;
}

auto luaPhysicsGetWind(lua_State* iState) -> int {
	const math::vec3d point{luaL_checknumber(iState, 1), luaL_checknumber(iState, 2), luaL_checknumber(iState, 3)};
	const auto* boundScene = getBoundScene(iState);
	const math::vec3d wind =
			boundScene != nullptr ? physics::PhysicCommand::getWindAt(*boundScene, point) : math::vec3d{0.0, 0.0, 0.0};
	lua_pushnumber(iState, static_cast<lua_Number>(wind.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(wind.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(wind.z()));
	return 3;
}

auto luaPhysicsGetRegion(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushnumber(iState, entity ? static_cast<lua_Number>(physics::PhysicCommand::getRegion(*entity)) : 0.);
	return 1;
}

auto luaPhysicsSetRegion(lua_State* iState) -> int {
	auto entity = findEntity(iState);
	const auto region = static_cast<uint32_t>(
			std::clamp<int64_t>(checkInteger(iState, 2), 0, scene::component::PhysicsRegion::maxAuthoredRegion));
	if (!entity || !entity->hasComponent<scene::component::PhysicBody>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	if (!entity->hasComponent<scene::component::PhysicsRegion>())
		entity->addComponent<scene::component::PhysicsRegion>();
	entity->getComponent<scene::component::PhysicsRegion>().region = region;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsGetFluid(lua_State* iState) -> int {
	const math::vec3d point{luaL_checknumber(iState, 1), luaL_checknumber(iState, 2), luaL_checknumber(iState, 3)};
	const auto* boundScene = getBoundScene(iState);
	const auto fluid = boundScene != nullptr ? physics::PhysicCommand::getFluidAt(*boundScene, point) : std::nullopt;
	if (!fluid) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushnumber(iState, static_cast<lua_Number>(fluid->density));
	lua_pushnumber(iState, static_cast<lua_Number>(fluid->depth));
	lua_pushnumber(iState, static_cast<lua_Number>(fluid->surfaceHeight));
	return 3;
}

auto luaPhysicsSetBuoyancy(lua_State* iState) -> int {
	const auto scale = static_cast<float>(std::max(luaL_checknumber(iState, 2), 0.0));
	if (auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::PhysicBody>())
		entity->getComponent<scene::component::PhysicBody>().body.buoyancy = scale;
	return 0;
}

auto luaPhysicsSetDragArea(lua_State* iState) -> int {
	const auto area = static_cast<float>(std::max(luaL_checknumber(iState, 2), 0.0));
	if (auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::PhysicBody>())
		entity->getComponent<scene::component::PhysicBody>().body.dragArea = area;
	return 0;
}

auto luaPhysicsIsOnRails(lua_State* iState) -> int {
	const auto* boundScene = getBoundScene(iState);
	lua_pushboolean(iState, boundScene != nullptr && physics::PhysicCommand::isOnRails(*boundScene) ? 1 : 0);
	return 1;
}

auto luaPhysicsIsFrozen(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && physics::PhysicCommand::isFrozen(*entity) ? 1 : 0);
	return 1;
}

auto luaArg(lua_State* iState, const int iIndex) -> float {
	return static_cast<float>(luaL_checknumber(iState, iIndex));
}

auto luaMask(lua_State* iState, const int iIndex) -> uint8_t {
	return lua_isnoneornil(iState, iIndex) ? scene::SceneBody::allLayers
										   : static_cast<uint8_t>(checkInteger(iState, iIndex) & 0xff);
}

// A hit as `{entity, x, y, nx, ny, distance}`, with z and nz for a 3D query; nil without one.
auto pushHit(lua_State* iState, const std::optional<physics::PhysicCommand::QueryHit>& iHit, const bool iSpace) -> int {
	if (!iHit) {
		lua_pushnil(iState);
		return 1;
	}
	lua_newtable(iState);
	pushEntity(iState, core::UUID{static_cast<uint64_t>(iHit->entity)});
	lua_setfield(iState, -2, "entity");
	const auto field = [iState](const char* iName, const float iValue) -> void {
		lua_pushnumber(iState, static_cast<lua_Number>(iValue));
		lua_setfield(iState, -2, iName);
	};
	field("x", iHit->point.x());
	field("y", iHit->point.y());
	field("nx", iHit->normal.x());
	field("ny", iHit->normal.y());
	if (iSpace) {
		field("z", iHit->point.z());
		field("nz", iHit->normal.z());
	}
	field("distance", iHit->distance);
	return 1;
}

auto pushEntities(lua_State* iState, const std::vector<core::UUID>& iEntities) -> int {
	lua_createtable(iState, static_cast<int>(iEntities.size()), 0);
	for (size_t i = 0; i < iEntities.size(); ++i) {
		pushEntity(iState, core::UUID{static_cast<uint64_t>(iEntities[i])});
		lua_rawseti(iState, -2, static_cast<int>(i) + 1);
	}
	return 1;
}

auto luaPhysicsRaycastWorld(lua_State* iState) -> int {
	const math::vec3d origin{luaL_checknumber(iState, 1), luaL_checknumber(iState, 2), luaL_checknumber(iState, 3)};
	const math::vec3f direction{luaArg(iState, 4), luaArg(iState, 5), luaArg(iState, 6)};
	const float distance = luaArg(iState, 7);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr) {
		lua_pushnil(iState);
		return 1;
	}
	const auto region = lua_isnoneornil(iState, 9)
								? physics::PhysicCommand::getRegionAt(*boundScene, origin)
								: static_cast<uint32_t>(std::max<int64_t>(checkInteger(iState, 9), 0));
	const auto hit = physics::PhysicCommand::raycastInRegion(*boundScene, region, origin, direction, distance,
															 luaMask(iState, 8));
	if (!hit) {
		lua_pushnil(iState);
		return 1;
	}
	lua_createtable(iState, 0, 9);
	pushEntity(iState, hit->entity);
	lua_setfield(iState, -2, "entity");
	const std::array<std::pair<const char*, double>, 7> fields{{{"x", hit->point.x()},
																{"y", hit->point.y()},
																{"z", hit->point.z()},
																{"nx", static_cast<double>(hit->normal.x())},
																{"ny", static_cast<double>(hit->normal.y())},
																{"nz", static_cast<double>(hit->normal.z())},
																{"distance", static_cast<double>(hit->distance)}}};
	for (const auto& [name, value]: fields) {
		lua_pushnumber(iState, value);
		lua_setfield(iState, -2, name);
	}
	pushInteger(iState, region);
	lua_setfield(iState, -2, "region");
	return 1;
}

auto luaPhysicsRaycast(lua_State* iState) -> int {
	const math::vec3f origin{luaArg(iState, 1), luaArg(iState, 2), 0.f};
	const math::vec3f direction{luaArg(iState, 3), luaArg(iState, 4), 0.f};
	const float distance = luaArg(iState, 5);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushHit(iState, std::nullopt, false);
	return pushHit(iState,
				   physics::PhysicCommand::raycast(*boundScene, origin, direction, distance, luaMask(iState, 6)),
				   false);
}

auto luaPhysicsRaycast3D(lua_State* iState) -> int {
	const math::vec3f origin{luaArg(iState, 1), luaArg(iState, 2), luaArg(iState, 3)};
	const math::vec3f direction{luaArg(iState, 4), luaArg(iState, 5), luaArg(iState, 6)};
	const float distance = luaArg(iState, 7);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushHit(iState, std::nullopt, true);
	return pushHit(iState,
				   physics::PhysicCommand::raycast(*boundScene, origin, direction, distance, luaMask(iState, 8)), true);
}

auto luaPhysicsCircleCast(lua_State* iState) -> int {
	const math::vec3f origin{luaArg(iState, 1), luaArg(iState, 2), 0.f};
	const float radius = luaArg(iState, 3);
	const math::vec3f direction{luaArg(iState, 4), luaArg(iState, 5), 0.f};
	const float distance = luaArg(iState, 6);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushHit(iState, std::nullopt, false);
	const physics::PhysicCommand::QueryShape shape{.sphere = true, .halfExtents = {radius, radius, radius}};
	return pushHit(
			iState,
			physics::PhysicCommand::shapeCast(*boundScene, shape, origin, direction, distance, luaMask(iState, 7)),
			false);
}

auto luaPhysicsBoxCast(lua_State* iState) -> int {
	const math::vec3f origin{luaArg(iState, 1), luaArg(iState, 2), 0.f};
	const physics::PhysicCommand::QueryShape shape{.sphere = false,
												   .halfExtents = {luaArg(iState, 3), luaArg(iState, 4), 0.5f},
												   .rotation = {0.f, 0.f, luaArg(iState, 5)}};
	const math::vec3f direction{luaArg(iState, 6), luaArg(iState, 7), 0.f};
	const float distance = luaArg(iState, 8);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushHit(iState, std::nullopt, false);
	return pushHit(
			iState,
			physics::PhysicCommand::shapeCast(*boundScene, shape, origin, direction, distance, luaMask(iState, 9)),
			false);
}

auto luaPhysicsSphereCast(lua_State* iState) -> int {
	const math::vec3f origin{luaArg(iState, 1), luaArg(iState, 2), luaArg(iState, 3)};
	const float radius = luaArg(iState, 4);
	const math::vec3f direction{luaArg(iState, 5), luaArg(iState, 6), luaArg(iState, 7)};
	const float distance = luaArg(iState, 8);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushHit(iState, std::nullopt, true);
	const physics::PhysicCommand::QueryShape shape{.sphere = true, .halfExtents = {radius, radius, radius}};
	return pushHit(
			iState,
			physics::PhysicCommand::shapeCast(*boundScene, shape, origin, direction, distance, luaMask(iState, 9)),
			true);
}

auto luaPhysicsOverlapCircle(lua_State* iState) -> int {
	const math::vec3f centre{luaArg(iState, 1), luaArg(iState, 2), 0.f};
	const float radius = luaArg(iState, 3);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushEntities(iState, {});
	const physics::PhysicCommand::QueryShape shape{.sphere = true, .halfExtents = {radius, radius, radius}};
	return pushEntities(iState, physics::PhysicCommand::overlap(*boundScene, shape, centre, luaMask(iState, 4)));
}

auto luaPhysicsOverlapBox(lua_State* iState) -> int {
	const math::vec3f centre{luaArg(iState, 1), luaArg(iState, 2), 0.f};
	const physics::PhysicCommand::QueryShape shape{.sphere = false,
												   .halfExtents = {luaArg(iState, 3), luaArg(iState, 4), 0.5f},
												   .rotation = {0.f, 0.f, luaArg(iState, 5)}};
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushEntities(iState, {});
	return pushEntities(iState, physics::PhysicCommand::overlap(*boundScene, shape, centre, luaMask(iState, 6)));
}

auto luaPhysicsOverlapSphere(lua_State* iState) -> int {
	const math::vec3f centre{luaArg(iState, 1), luaArg(iState, 2), luaArg(iState, 3)};
	const float radius = luaArg(iState, 4);
	const auto* boundScene = getBoundScene(iState);
	if (boundScene == nullptr)
		return pushEntities(iState, {});
	const physics::PhysicCommand::QueryShape shape{.sphere = true, .halfExtents = {radius, radius, radius}};
	return pushEntities(iState, physics::PhysicCommand::overlap(*boundScene, shape, centre, luaMask(iState, 5)));
}

auto luaPhysicsSetJointMotor(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		const float speed = luaArg(iState, 2);
		const bool enabled = lua_isnoneornil(iState, 3) || lua_toboolean(iState, 3) != 0;
		physics::PhysicCommand::setJointMotor(*entity, enabled, speed);
	}
	return 0;
}

auto luaPhysicsSetJointTarget(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		const float target = luaArg(iState, 2);
		const float gain = lua_isnoneornil(iState, 3) ? 2.f : luaArg(iState, 3);
		physics::PhysicCommand::setJointTarget(*entity, target, gain);
	}
	return 0;
}

auto luaPhysicsGetJointPosition(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushnumber(iState, entity ? static_cast<lua_Number>(physics::PhysicCommand::getJointPosition(*entity)) : 0.);
	return 1;
}

auto luaPhysicsGetJointLoad(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto [force, torque] = entity ? physics::PhysicCommand::getJointLoad(*entity) : std::pair{0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(force));
	lua_pushnumber(iState, static_cast<lua_Number>(torque));
	return 2;
}

auto parseJointType(const std::string_view iKind) -> std::optional<scene::SceneJoint::Type> {
	using Type = scene::SceneJoint::Type;
	static constexpr std::array<std::pair<std::string_view, Type>, 5> kinds{{{"fixed", Type::Fixed},
																			 {"distance", Type::Distance},
																			 {"hinge", Type::Hinge},
																			 {"slider", Type::Slider},
																			 {"sixdof", Type::SixDof}}};
	const auto* found = core::utils::findEntry(kinds, iKind, &std::pair<std::string_view, Type>::first);
	if (found == nullptr)
		return std::nullopt;
	return found->second;
}

// Joint of the add and create commands: the type, the connected entity, the anchor and the break limits.
auto readJointArguments(lua_State* iState, const scene::SceneJoint::Type iKind,
						const std::optional<scene::Entity>& iOther) -> scene::SceneJoint {
	scene::SceneJoint joint;
	joint.type = iKind;
	joint.connected = iOther ? iOther->getUUID() : core::UUID{0};
	joint.anchor = {luaArg(iState, 4), luaArg(iState, 5), luaArg(iState, 6)};
	joint.breakForce = lua_isnoneornil(iState, 7) ? 0.f : std::max(luaArg(iState, 7), 0.f);
	joint.breakTorque = lua_isnoneornil(iState, 8) ? 0.f : std::max(luaArg(iState, 8), 0.f);
	return joint;
}

// A joint made in Play replaces the entity's one; it is built at the next physics step, like an authored joint.
auto luaPhysicsAddJoint(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto kind = parseJointType(luaL_checkstring(iState, 3));
	if (!entity || !kind || !entity->hasComponent<scene::component::PhysicBody>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto other = lua_isnoneornil(iState, 2) ? std::nullopt : entityAt(iState, 2);
	const auto joint = readJointArguments(iState, *kind, other);
	scene::Entity target = *entity;
	if (target.hasComponent<scene::component::PhysicJoint>())
		target.removeComponent<scene::component::PhysicJoint>();
	target.addComponent<scene::component::PhysicJoint>().joint = joint;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsCreateJoint(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto kind = parseJointType(luaL_checkstring(iState, 3));
	auto* scene = getBoundScene(iState);
	if (!entity || !kind || scene == nullptr || !entity->hasComponent<scene::component::PhysicBody>()) {
		pushInteger(iState, 0);
		return 1;
	}
	const auto other = lua_isnoneornil(iState, 2) ? std::nullopt : entityAt(iState, 2);
	auto holder = scene->createEntity(std::format("{} joint", entity->getName()));
	scene->setParent(holder, *entity);
	holder.getComponent<scene::component::Transform>().transform = {};
	const auto joint = readJointArguments(iState, *kind, other);
	holder.addComponent<scene::component::PhysicJoint>().joint = joint;
	pushEntity(iState, holder);
	return 1;
}

auto luaPhysicsRemoveJoint(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::PhysicJoint>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const scene::Entity target = *entity;
	target.removeComponent<scene::component::PhysicJoint>();
	// A joint holder of `physics.create_joint` goes with its joint.
	if (auto* scene = getBoundScene(iState);
		scene != nullptr && !target.hasComponent<scene::component::PhysicBody>() && scene->getChildren(target).empty())
		scene->destroyEntityDeferred(target);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsGetJointPose(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto pose = entity ? physics::PhysicCommand::getJointPose(*entity) : std::array<float, 6>{};
	for (const float value: pose) lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 6;
}

// Changes a six-degree-of-freedom joint of the entity in Play: it is built again, at the next physics step.
template<typename Change>
auto changeSixDof(lua_State* iState, Change&& iChange) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::PhysicJoint>() ||
		entity->getComponent<scene::component::PhysicJoint>().joint.type != scene::SceneJoint::Type::SixDof) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	scene::Entity target = *entity;
	scene::SceneJoint joint = target.getComponent<scene::component::PhysicJoint>().joint;
	if (!iChange(joint)) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	target.removeComponent<scene::component::PhysicJoint>();
	target.addComponent<scene::component::PhysicJoint>().joint = joint;
	lua_pushboolean(iState, 1);
	return 1;
}

// Reads `free`, `limited` or `locked` in any case (`Free` as the reference writes it).
auto parseAxisMode(const std::string_view iMode) -> std::optional<scene::SceneJoint::AxisMode> {
	std::string lower{iMode};
	std::ranges::transform(lower, lower.begin(),
						   [](const char iChar) -> char { return static_cast<char>(std::tolower(iChar)); });
	using Mode = scene::SceneJoint::AxisMode;
	if (lower == "free")
		return Mode::Free;
	if (lower == "limited")
		return Mode::Limited;
	if (lower == "locked")
		return Mode::Locked;
	return std::nullopt;
}

auto luaPhysicsSetJointAxis(lua_State* iState) -> int {
	const std::string_view axisName = luaL_checkstring(iState, 2);
	const auto mode = parseAxisMode(luaL_checkstring(iState, 3));
	const std::optional<float> lower = lua_isnoneornil(iState, 4) ? std::nullopt : std::optional{luaArg(iState, 4)};
	const std::optional<float> upper = lua_isnoneornil(iState, 5) ? std::nullopt : std::optional{luaArg(iState, 5)};
	return changeSixDof(iState, [&](scene::SceneJoint& ioJoint) -> bool {
		static constexpr std::array<std::string_view, 6> names{"x", "y", "z", "rx", "ry", "rz"};
		const auto index =
				static_cast<std::size_t>(std::ranges::distance(names.begin(), std::ranges::find(names, axisName)));
		if (!mode || index >= names.size())
			return false;
		const bool angular = index >= 3;
		const std::size_t axis = index % 3;
		(angular ? ioJoint.angularMode : ioJoint.linearMode)[axis] = *mode;
		// A bound left out keeps the one the axis has.
		if (lower)
			(angular ? ioJoint.angularLower : ioJoint.linearLower)[axis] = *lower;
		if (upper)
			(angular ? ioJoint.angularUpper : ioJoint.linearUpper)[axis] = *upper;
		return true;
	});
}

auto luaPhysicsSetJointSpring(lua_State* iState) -> int {
	const float frequency = std::max(luaArg(iState, 2), 0.f);
	const float damping = std::max(luaArg(iState, 3), 0.f);
	return changeSixDof(iState, [&](scene::SceneJoint& ioJoint) -> bool {
		ioJoint.springFrequency = frequency;
		ioJoint.springDamping = damping;
		return true;
	});
}

auto luaPhysicsSetCharacterInput(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::CharacterController>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& character = entity->getComponent<scene::component::CharacterController>();
	character.m_moveInput = {std::clamp(luaArg(iState, 2), -1.f, 1.f), std::clamp(luaArg(iState, 3), -1.f, 1.f)};
	if (!lua_isnoneornil(iState, 4) && lua_toboolean(iState, 4) != 0)
		character.m_jump = true;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsIsCharacterGrounded(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const bool has = entity && entity->hasComponent<scene::component::CharacterController>();
	lua_pushboolean(iState, has && entity->getComponent<scene::component::CharacterController>().m_grounded ? 1 : 0);
	return 1;
}

// The character of an entity for a change in Play, or nothing.
auto characterOf(lua_State* iState) -> scene::component::CharacterController* {
	const auto entity = findEntity(iState);
	return entity && entity->hasComponent<scene::component::CharacterController>()
				   ? &entity->getComponent<scene::component::CharacterController>()
				   : nullptr;
}

auto luaPhysicsSetCharacterVelocity(lua_State* iState) -> int {
	auto* character = characterOf(iState);
	if (character != nullptr) {
		character->m_newVelocity = {static_cast<float>(luaL_checknumber(iState, 2)),
									static_cast<float>(luaL_checknumber(iState, 3)),
									static_cast<float>(luaL_checknumber(iState, 4))};
		character->m_setVelocity = true;
	}
	lua_pushboolean(iState, character != nullptr ? 1 : 0);
	return 1;
}

auto luaPhysicsAddCharacterImpulse(lua_State* iState) -> int {
	auto* character = characterOf(iState);
	if (character != nullptr)
		character->m_impulse += math::vec3f{static_cast<float>(luaL_checknumber(iState, 2)),
											static_cast<float>(luaL_checknumber(iState, 3)),
											static_cast<float>(luaL_checknumber(iState, 4))};
	lua_pushboolean(iState, character != nullptr ? 1 : 0);
	return 1;
}

auto luaPhysicsSetCharacterThrust(lua_State* iState) -> int {
	auto* character = characterOf(iState);
	if (character != nullptr)
		character->m_thrust = {static_cast<float>(luaL_checknumber(iState, 2)),
							   static_cast<float>(luaL_checknumber(iState, 3)),
							   static_cast<float>(luaL_checknumber(iState, 4))};
	lua_pushboolean(iState, character != nullptr ? 1 : 0);
	return 1;
}

auto luaPhysicsSetCharacterFreeFloat(lua_State* iState) -> int {
	auto* character = characterOf(iState);
	if (character != nullptr)
		character->freeFloat = lua_toboolean(iState, 2) != 0;
	lua_pushboolean(iState, character != nullptr ? 1 : 0);
	return 1;
}

auto luaPhysicsCharacterGrab(lua_State* iState) -> int {
	auto* character = characterOf(iState);
	const auto held = entityAt(iState, 2);
	if (character == nullptr || !held) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	character->m_grab = held->getUUID();
	character->m_grabPoint = {static_cast<float>(luaL_optnumber(iState, 3, 0.0)),
							  static_cast<float>(luaL_optnumber(iState, 4, 0.0)),
							  static_cast<float>(luaL_optnumber(iState, 5, 0.0))};
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsCharacterRelease(lua_State* iState) -> int {
	auto* character = characterOf(iState);
	if (character != nullptr)
		character->m_grab = core::UUID{0};
	lua_pushboolean(iState, character != nullptr ? 1 : 0);
	return 1;
}

auto luaPhysicsGetCharacterVelocity(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	math::vec3f velocity{0.f, 0.f, 0.f};
	if (entity && entity->hasComponent<scene::component::CharacterController>())
		velocity = entity->getComponent<scene::component::CharacterController>().m_velocity;
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.z()));
	return 3;
}

auto luaPhysicsGetCharacterUp(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	math::vec3f up{0.f, 1.f, 0.f};
	if (entity && entity->hasComponent<scene::component::CharacterController>())
		up = entity->getComponent<scene::component::CharacterController>().m_up;
	lua_pushnumber(iState, static_cast<lua_Number>(up.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(up.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(up.z()));
	return 3;
}

auto luaPhysicsSetVehicleInput(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::WheeledVehicle>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& vehicle = entity->getComponent<scene::component::WheeledVehicle>();
	vehicle.throttle = std::clamp(luaArg(iState, 2), -1.f, 1.f);
	vehicle.steering = std::clamp(luaArg(iState, 3), -1.f, 1.f);
	vehicle.brake = lua_isnoneornil(iState, 4) ? 0.f : std::clamp(luaArg(iState, 4), 0.f, 1.f);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsGetVehicleSpeed(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const bool has = entity && entity->hasComponent<scene::component::WheeledVehicle>();
	lua_pushnumber(iState,
				   has ? static_cast<lua_Number>(entity->getComponent<scene::component::WheeledVehicle>().m_speed)
					   : 0.);
	return 1;
}

auto luaPhysicsGetWheelCount(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const bool has = entity && entity->hasComponent<scene::component::WheeledVehicle>();
	lua_pushnumber(iState,
				   has ? static_cast<lua_Number>(entity->getComponent<scene::component::WheeledVehicle>().wheels.size())
					   : 0.);
	return 1;
}

auto luaPhysicsGetWheel(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto index = luaL_checknumber(iState, 2);
	const scene::component::WheeledVehicle::Wheel* wheel = nullptr;
	if (entity && entity->hasComponent<scene::component::WheeledVehicle>()) {
		const auto& wheels = entity->getComponent<scene::component::WheeledVehicle>().wheels;
		if (index >= 1. && index <= static_cast<lua_Number>(wheels.size()))
			wheel = &wheels[static_cast<std::size_t>(index) - 1];
	}
	lua_pushboolean(iState, wheel != nullptr && wheel->m_contact ? 1 : 0);
	lua_pushnumber(iState, wheel != nullptr ? static_cast<lua_Number>(wheel->m_suspensionLength) : 0.);
	lua_pushnumber(iState, wheel != nullptr ? static_cast<lua_Number>(wheel->m_steerAngle) : 0.);
	lua_pushnumber(iState, wheel != nullptr ? static_cast<lua_Number>(wheel->m_spinSpeed) : 0.);
	return 4;
}

// A number field of the table at a stack index, kept as is when absent.
void readNumberField(lua_State* iState, const int iIndex, const char* iKey, float& ioValue) {
	lua_getfield(iState, iIndex, iKey);
	if (lua_isnumber(iState, -1) != 0)
		ioValue = static_cast<float>(lua_tonumber(iState, -1));
	lua_pop(iState, 1);
}

// A boolean field of the table at a stack index, kept as is when absent.
void readBoolField(lua_State* iState, const int iIndex, const char* iKey, bool& ioValue) {
	lua_getfield(iState, iIndex, iKey);
	if (!lua_isnil(iState, -1))
		ioValue = lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
}

// A `{x, y, z}` field of the table at a stack index, kept as is when absent.
void readVectorField(lua_State* iState, const int iIndex, const char* iKey, math::vec3f& ioValue) {
	lua_getfield(iState, iIndex, iKey);
	if (lua_istable(iState, -1) != 0) {
		for (int axis = 0; axis < 3; ++axis) {
			lua_rawgeti(iState, -1, axis + 1);
			if (lua_isnumber(iState, -1) != 0)
				ioValue[static_cast<size_t>(axis)] = static_cast<float>(lua_tonumber(iState, -1));
			lua_pop(iState, 1);
		}
	}
	lua_pop(iState, 1);
}

auto luaPhysicsSetVehicleWheels(lua_State* iState) -> int {
	auto entity = findEntity(iState);
	luaL_checktype(iState, 2, LUA_TTABLE);
	if (!entity) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	scene::component::WheeledVehicle vehicle;
	if (entity->hasComponent<scene::component::WheeledVehicle>())
		vehicle = entity->getComponent<scene::component::WheeledVehicle>();
	if (lua_istable(iState, 3) != 0) {
		readVectorField(iState, 3, "up", vehicle.up);
		readVectorField(iState, 3, "forward", vehicle.forward);
		readNumberField(iState, 3, "engineTorque", vehicle.engineTorque);
		readNumberField(iState, 3, "brakeTorque", vehicle.brakeTorque);
		readNumberField(iState, 3, "maxSteerAngle", vehicle.maxSteerAngle);
		vehicle.engineTorque = std::max(vehicle.engineTorque, 0.f);
		vehicle.brakeTorque = std::max(vehicle.brakeTorque, 0.f);
		vehicle.maxSteerAngle = std::clamp(vehicle.maxSteerAngle, 0.f, 89.f);
	}
	vehicle.wheels.clear();
	const auto count = static_cast<int>(lua_objlen(iState, 2));
	for (int index = 1; index <= count; ++index) {
		lua_rawgeti(iState, 2, index);
		if (lua_istable(iState, -1) != 0) {
			const int item = lua_gettop(iState);
			scene::component::WheeledVehicle::Wheel wheel;
			readVectorField(iState, item, "attachment", wheel.attachment);
			readNumberField(iState, item, "radius", wheel.radius);
			readNumberField(iState, item, "width", wheel.width);
			readNumberField(iState, item, "suspensionLength", wheel.suspensionLength);
			readNumberField(iState, item, "suspensionTravel", wheel.suspensionTravel);
			readNumberField(iState, item, "suspensionFrequency", wheel.suspensionFrequency);
			readNumberField(iState, item, "suspensionDamping", wheel.suspensionDamping);
			readBoolField(iState, item, "steerable", wheel.steerable);
			readBoolField(iState, item, "driven", wheel.driven);
			readBoolField(iState, item, "braked", wheel.braked);
			wheel.radius = std::max(wheel.radius, 0.01f);
			wheel.width = std::max(wheel.width, 0.01f);
			wheel.suspensionLength = std::max(wheel.suspensionLength, 0.02f);
			wheel.suspensionTravel = std::max(wheel.suspensionTravel, 0.01f);
			wheel.suspensionFrequency = std::max(wheel.suspensionFrequency, 0.1f);
			wheel.suspensionDamping = std::max(wheel.suspensionDamping, 0.f);
			vehicle.wheels.push_back(wheel);
		}
		lua_pop(iState, 1);
	}
	// A new component rebuilds the vehicle on the next step: the physics builds it when the component is added.
	if (entity->hasComponent<scene::component::WheeledVehicle>())
		entity->removeComponent<scene::component::WheeledVehicle>();
	vehicle.vehicleId = 0;
	entity->addComponent<scene::component::WheeledVehicle>() = vehicle;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsGetContacts(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto* scene = getBoundScene(iState);
	const auto contacts = entity && scene != nullptr ? physics::PhysicCommand::getContacts(*scene, *entity)
													 : std::vector<physics::PhysicCommand::Contact>{};
	lua_createtable(iState, static_cast<int>(contacts.size()), 0);
	int index = 0;
	for (const auto& contact: contacts) {
		lua_createtable(iState, 0, 10);
		const auto field = [iState](const char* iKey, const double iValue) -> void {
			lua_pushnumber(iState, iValue);
			lua_setfield(iState, -2, iKey);
		};
		pushEntity(iState, contact.part);
		lua_setfield(iState, -2, "part");
		pushEntity(iState, contact.other);
		lua_setfield(iState, -2, "other");
		field("x", static_cast<double>(contact.point.x()));
		field("y", static_cast<double>(contact.point.y()));
		field("z", static_cast<double>(contact.point.z()));
		field("nx", static_cast<double>(contact.normal.x()));
		field("ny", static_cast<double>(contact.normal.y()));
		field("nz", static_cast<double>(contact.normal.z()));
		field("speed", static_cast<double>(contact.speed));
		field("impulse", static_cast<double>(contact.impulse));
		lua_rawseti(iState, -2, ++index);
	}
	return 1;
}

auto luaPhysicsSetWheel(lua_State* iState) -> int {
	auto entity = findEntity(iState);
	const auto index = static_cast<int64_t>(checkInteger(iState, 2));
	luaL_checktype(iState, 3, LUA_TTABLE);
	if (!entity || !entity->hasComponent<scene::component::WheeledVehicle>() || index < 1 ||
		static_cast<size_t>(index) > entity->getComponent<scene::component::WheeledVehicle>().wheels.size()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& vehicle = entity->getComponent<scene::component::WheeledVehicle>();
	auto& wheel = vehicle.wheels[static_cast<size_t>(index) - 1];
	const auto before = std::tuple{wheel.enabled, wheel.driven, wheel.friction};
	readBoolField(iState, 3, "enabled", wheel.enabled);
	readBoolField(iState, 3, "drive", wheel.driven);
	readNumberField(iState, 3, "friction", wheel.friction);
	readNumberField(iState, 3, "brake", wheel.brakeShare);
	readNumberField(iState, 3, "steer", wheel.steerShare);
	wheel.friction = std::max(wheel.friction, 0.f);
	wheel.brakeShare = std::clamp(wheel.brakeShare, 0.f, 1.f);
	wheel.steerShare = std::clamp(wheel.steerShare, -1.f, 1.f);
	// The shares act at the next step; the wheels the vehicle is built with change with a new vehicle.
	if (before != std::tuple{wheel.enabled, wheel.driven, wheel.friction}) {
		auto rebuilt = vehicle;
		rebuilt.vehicleId = 0;
		entity->removeComponent<scene::component::WheeledVehicle>();
		entity->addComponent<scene::component::WheeledVehicle>() = rebuilt;
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPhysicsGetInterpolationAlpha(lua_State* iState) -> int {
	const auto* scene = getBoundScene(iState);
	lua_pushnumber(iState, scene != nullptr
								   ? static_cast<lua_Number>(physics::PhysicCommand::getInterpolationAlpha(*scene))
								   : 1.);
	return 1;
}

auto luaPhysicsGetAngularVelocity(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto velocity = entity ? physics::PhysicCommand::getAngularVelocity3D(*entity) : math::vec3f{0.f, 0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.z()));
	return 3;
}

auto luaPhysicsSetAngularVelocity(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::setAngularVelocity3D(*entity,
													 {luaArg(iState, 2), luaArg(iState, 3), luaArg(iState, 4)});
	return 0;
}

auto luaPhysicsAddForce(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::addForce(
				*entity, {luaArg(iState, 2), luaArg(iState, 3), lua_isnoneornil(iState, 4) ? 0.f : luaArg(iState, 4)});
	return 0;
}

auto luaPhysicsAddForceAt(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::addForceAtPoint(*entity, {luaArg(iState, 2), luaArg(iState, 3), 0.f},
												{luaArg(iState, 4), luaArg(iState, 5), 0.f});
	return 0;
}

auto luaPhysicsAddForceAt3d(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::addForceAtPoint(*entity, {luaArg(iState, 2), luaArg(iState, 3), luaArg(iState, 4)},
												{luaArg(iState, 5), luaArg(iState, 6), luaArg(iState, 7)});
	return 0;
}

auto luaPhysicsAddForceAtWorld(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::addForceAtWorldPoint(
				*entity, {luaArg(iState, 2), luaArg(iState, 3), luaArg(iState, 4)},
				{luaL_checknumber(iState, 5), luaL_checknumber(iState, 6), luaL_checknumber(iState, 7)});
	return 0;
}

auto luaPhysicsAddTorque(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::addTorque(*entity, {0.f, 0.f, luaArg(iState, 2)});
	return 0;
}

auto luaPhysicsAddTorque3d(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::addTorque(*entity, {luaArg(iState, 2), luaArg(iState, 3), luaArg(iState, 4)});
	return 0;
}

auto luaPhysicsAttach(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && physics::PhysicCommand::attach(*entity) ? 1 : 0);
	return 1;
}

// The `subtree` field of the options table at a stack index, `iDefault` without one.
auto readDetachOptions(lua_State* iState, const int iIndex, const physics::DetachOptions& iDefault)
		-> physics::DetachOptions {
	physics::DetachOptions options = iDefault;
	if (lua_istable(iState, iIndex) == 0)
		return options;
	lua_getfield(iState, iIndex, "subtree");
	if (!lua_isnil(iState, -1))
		options.subtree = lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
	return options;
}

// A list of parts, each an entity or `{entity, subtree = true}`, released in one call.
void detachList(lua_State* iState, const physics::DetachOptions& iDefault) {
	std::vector<physics::DetachRequest> requests;
	const auto count = static_cast<int>(lua_objlen(iState, 1));
	for (int index = 1; index <= count; ++index) {
		lua_rawgeti(iState, 1, index);
		if (lua_istable(iState, -1) != 0) {
			const auto options = readDetachOptions(iState, lua_gettop(iState), iDefault);
			lua_rawgeti(iState, -1, 1);
			if (const auto entity = lua_isnumber(iState, -1) != 0 ? entityAt(iState, -1) : std::nullopt; entity)
				requests.push_back({.part = *entity, .options = options});
			lua_pop(iState, 1);
		} else if (lua_isnumber(iState, -1) != 0) {
			if (const auto entity = entityAt(iState, -1); entity)
				requests.push_back({.part = *entity, .options = iDefault});
		}
		lua_pop(iState, 1);
	}
	physics::PhysicCommand::detach(requests);
}

auto luaPhysicsDetach(lua_State* iState) -> int {
	const auto options = readDetachOptions(iState, 2, {});
	if (lua_istable(iState, 1) != 0) {
		detachList(iState, options);
		return 0;
	}
	if (const auto entity = findEntity(iState))
		physics::PhysicCommand::detach(*entity, options);
	return 0;
}

auto luaPhysicsGetAssembly(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const core::UUID root = entity ? physics::PhysicCommand::getAssemblyRoot(*entity) : core::UUID{0};
	if (root == core::UUID{0})
		lua_pushnil(iState);
	else
		pushEntity(iState, root);
	return 1;
}

auto luaPhysicsGetMass(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushnumber(iState, entity ? static_cast<lua_Number>(physics::PhysicCommand::getMass(*entity)) : 0.);
	return 1;
}

auto luaPhysicsSetPartMass(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto mass = static_cast<float>(luaL_checknumber(iState, 2));
	lua_pushboolean(iState, entity && physics::PhysicCommand::setPartMass(*entity, mass) ? 1 : 0);
	return 1;
}

auto luaPhysicsGetCenterOfMass(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const math::vec3f centre = entity ? physics::PhysicCommand::getCenterOfMass(*entity) : math::vec3f{0.f, 0.f, 0.f};
	lua_pushnumber(iState, static_cast<lua_Number>(centre.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(centre.y()));
	if (!entity || !isSpaceBody(*entity))
		return 2;
	lua_pushnumber(iState, static_cast<lua_Number>(centre.z()));
	return 3;
}

auto luaPhysicsGetWorldCenterOfMass(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	return pushVector(iState,
					  entity ? physics::PhysicCommand::getWorldCenterOfMass(*entity) : math::vec3d{0.0, 0.0, 0.0});
}

auto luaPhysicsGetParts(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto parts = entity ? physics::PhysicCommand::getAssemblyParts(*entity) : std::vector<scene::Entity>{};
	lua_createtable(iState, static_cast<int>(parts.size()), 0);
	for (size_t index = 0; index < parts.size(); ++index) {
		pushEntity(iState, parts[index]);
		lua_rawseti(iState, -2, static_cast<int>(index) + 1);
	}
	return 1;
}

auto luaPhysicsReadParts(lua_State* iState) -> int {
	using State = physics::PhysicCommand::PartState;
	thread_local std::vector<State> states;
	const auto entity = findEntity(iState);
	const bool air = lua_toboolean(iState, 3) != 0;
	if (entity)
		physics::PhysicCommand::readAssembly(*entity, air, states);
	else
		states.clear();
	const int table = prepareOutTable(iState, 2, air ? 19 : 15);
	setNumberField(iState, "count", static_cast<double>(states.size()));
	const math::vec3f rootVelocity = states.empty() ? math::vec3f{0.f, 0.f, 0.f} : states.front().placeVelocity;
	setNumberField(iState, "root_vx", static_cast<double>(rootVelocity.x()));
	setNumberField(iState, "root_vy", static_cast<double>(rootVelocity.y()));
	setNumberField(iState, "root_vz", static_cast<double>(rootVelocity.z()));
	const auto* boundScene = getBoundScene(iState);
	fillArray(iState, table, "part", states, [boundScene](const State& iPart) -> double {
		return boundScene != nullptr ? static_cast<double>(getEntityHandle(*boundScene, iPart.part)) : 0.0;
	});
	fillArray(iState, table, "x", states, [](const State& iPart) -> double { return iPart.position.x(); });
	fillArray(iState, table, "y", states, [](const State& iPart) -> double { return iPart.position.y(); });
	fillArray(iState, table, "z", states, [](const State& iPart) -> double { return iPart.position.z(); });
	fillArray(iState, table, "qx", states, [](const State& iPart) -> float { return iPart.orientation.x(); });
	fillArray(iState, table, "qy", states, [](const State& iPart) -> float { return iPart.orientation.y(); });
	fillArray(iState, table, "qz", states, [](const State& iPart) -> float { return iPart.orientation.z(); });
	fillArray(iState, table, "qw", states, [](const State& iPart) -> float { return iPart.orientation.w(); });
	fillArray(iState, table, "vx", states, [](const State& iPart) -> float { return iPart.velocity.x(); });
	fillArray(iState, table, "vy", states, [](const State& iPart) -> float { return iPart.velocity.y(); });
	fillArray(iState, table, "vz", states, [](const State& iPart) -> float { return iPart.velocity.z(); });
	if (air) {
		fillArray(iState, table, "density", states, [](const State& iPart) -> double { return iPart.airDensity; });
		fillArray(iState, table, "wind_x", states, [](const State& iPart) -> double { return iPart.wind.x(); });
		fillArray(iState, table, "wind_y", states, [](const State& iPart) -> double { return iPart.wind.y(); });
		fillArray(iState, table, "wind_z", states, [](const State& iPart) -> double { return iPart.wind.z(); });
	}
	return 1;
}

// One orbit of a batch read, none for an unknown id.
using RailsEntry = std::optional<physics::PhysicCommand::RailsState>;

// Whole numbers of an array table, each entry checked (a missing or fractional entry is a Lua error).
void readIdArray(lua_State* iState, const int iIndex, std::vector<uint64_t>& oIds) {
	oIds.clear();
	if (lua_istable(iState, iIndex) == 0)
		return;
	const auto count = static_cast<int>(lua_objlen(iState, iIndex));
	for (int index = 1; index <= count; ++index) {
		lua_rawgeti(iState, iIndex, index);
		oIds.push_back(static_cast<uint64_t>(checkInteger(iState, -1)));
		lua_pop(iState, 1);
	}
}

auto luaPhysicsReadRailsOrbits(lua_State* iState) -> int {
	thread_local std::vector<uint64_t> ids;
	thread_local std::vector<RailsEntry> states;
	readIdArray(iState, 1, ids);
	const std::optional<double> time =
			lua_isnoneornil(iState, 3) ? std::nullopt : std::optional<double>{luaL_checknumber(iState, 3)};
	if (const auto* boundScene = getBoundScene(iState); boundScene != nullptr)
		physics::PhysicCommand::readRailsOrbits(*boundScene, ids, time, states);
	else
		states.assign(ids.size(), std::nullopt);
	const int table = prepareOutTable(iState, 2, 8);
	lua_pushstring(iState, "count");
	lua_pushnumber(iState, static_cast<lua_Number>(states.size()));
	lua_rawset(iState, table);
	fillArray(iState, table, "x", states,
			  [](const RailsEntry& iEntry) -> double { return iEntry ? iEntry->position.x() : 0.0; });
	fillArray(iState, table, "y", states,
			  [](const RailsEntry& iEntry) -> double { return iEntry ? iEntry->position.y() : 0.0; });
	fillArray(iState, table, "z", states,
			  [](const RailsEntry& iEntry) -> double { return iEntry ? iEntry->position.z() : 0.0; });
	fillArray(iState, table, "vx", states,
			  [](const RailsEntry& iEntry) -> double { return iEntry ? iEntry->velocity.x() : 0.0; });
	fillArray(iState, table, "vy", states,
			  [](const RailsEntry& iEntry) -> double { return iEntry ? iEntry->velocity.y() : 0.0; });
	fillArray(iState, table, "vz", states,
			  [](const RailsEntry& iEntry) -> double { return iEntry ? iEntry->velocity.z() : 0.0; });
	fillArray(iState, table, "valid", states, [](const RailsEntry& iEntry) -> double { return iEntry ? 1.0 : 0.0; });
	return 1;
}

auto luaPhysicsReadRailsResources(lua_State* iState) -> int {
	using Entry = std::optional<scene::RailsResource>;
	thread_local std::vector<uint64_t> ids;
	thread_local std::vector<Entry> resources;
	readIdArray(iState, 1, ids);
	const std::string name = luaL_checkstring(iState, 2);
	const auto time = optionalTime(iState, 4);
	if (const auto* boundScene = getBoundScene(iState); boundScene != nullptr)
		physics::PhysicCommand::readRailsResources(*boundScene, ids, name, time, resources);
	else
		resources.assign(ids.size(), std::nullopt);
	const int table = prepareOutTable(iState, 3, 5);
	setNumberField(iState, "count", static_cast<double>(resources.size()));
	fillArray(iState, table, "amount", resources,
			  [](const Entry& iEntry) -> double { return iEntry ? iEntry->amount : 0.0; });
	fillArray(iState, table, "capacity", resources,
			  [](const Entry& iEntry) -> double { return iEntry ? iEntry->capacity : 0.0; });
	fillArray(iState, table, "rate", resources,
			  [](const Entry& iEntry) -> double { return iEntry ? iEntry->rate : 0.0; });
	fillArray(iState, table, "valid", resources, [](const Entry& iEntry) -> double { return iEntry ? 1.0 : 0.0; });
	return 1;
}

auto luaPhysicsReadRailsPath(lua_State* iState) -> int {
	thread_local std::vector<double> times;
	thread_local std::vector<math::OrbitState> states;
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	readNumberArray(iState, 2, times);
	if (const auto* boundScene = getBoundScene(iState); boundScene != nullptr)
		physics::PhysicCommand::readRailsPath(*boundScene, id, times, states);
	else
		states.assign(times.size(), math::OrbitState{});
	const int table = prepareOutTable(iState, 3, 7);
	lua_pushstring(iState, "count");
	lua_pushnumber(iState, static_cast<lua_Number>(states.size()));
	lua_rawset(iState, table);
	fillArray(iState, table, "x", states, [](const math::OrbitState& iOrbit) -> double { return iOrbit.position.x(); });
	fillArray(iState, table, "y", states, [](const math::OrbitState& iOrbit) -> double { return iOrbit.position.y(); });
	fillArray(iState, table, "z", states, [](const math::OrbitState& iOrbit) -> double { return iOrbit.position.z(); });
	fillArray(iState, table, "vx", states,
			  [](const math::OrbitState& iOrbit) -> double { return iOrbit.velocity.x(); });
	fillArray(iState, table, "vy", states,
			  [](const math::OrbitState& iOrbit) -> double { return iOrbit.velocity.y(); });
	fillArray(iState, table, "vz", states,
			  [](const math::OrbitState& iOrbit) -> double { return iOrbit.velocity.z(); });
	return 1;
}

// A number field of the table at a positive stack index, none when absent.
auto numberField(lua_State* iState, const int iTable, const char* iKey) -> std::optional<double> {
	lua_getfield(iState, iTable, iKey);
	const auto value = lua_isnumber(iState, -1) != 0 ? std::optional<double>{lua_tonumber(iState, -1)} : std::nullopt;
	lua_pop(iState, 1);
	return value;
}

// The point of the table at a positive stack index: `{x = , y = , z = }` or `{x, y, z}`, a missing part is 0.
auto readPoint(lua_State* iState, const int iTable) -> math::vec3d {
	constexpr std::array<const char*, 3> names{"x", "y", "z"};
	math::vec3d point{0.0, 0.0, 0.0};
	for (size_t axis = 0; axis < names.size(); ++axis) {
		const auto named = numberField(iState, iTable, names[axis]);
		lua_rawgeti(iState, iTable, static_cast<int>(axis) + 1);
		point[axis] = named.value_or(static_cast<double>(lua_tonumber(iState, -1)));
		lua_pop(iState, 1);
	}
	return point;
}

// A point field of the table at a positive stack index, none when absent.
auto pointField(lua_State* iState, const int iTable, const char* iKey) -> std::optional<math::vec3d> {
	lua_getfield(iState, iTable, iKey);
	const auto point =
			lua_istable(iState, -1) != 0 ? std::optional{readPoint(iState, lua_gettop(iState))} : std::nullopt;
	lua_pop(iState, 1);
	return point;
}

// Gravitational parameter of the central field of an entity, 0 without one.
auto centralParameterOf(const std::optional<scene::Entity>& iEntity) -> double {
	using Type = scene::component::GravitySource::Type;
	if (!iEntity || !iEntity->hasComponent<scene::component::GravitySource>())
		return 0.0;
	const auto& source = iEntity->getComponent<scene::component::GravitySource>();
	const bool central = source.type == Type::Point || source.type == Type::Spherical;
	return source.enabled && central ? source.getGravitationalParameter() : 0.0;
}

// An orbit given by the table of `physics.get_orbit` or `physics.get_rails_orbit`.
struct OrbitArgument {
	double centre = 0.0;
	double gravitationalParameter = 0.0;
	math::OrbitState state;
};

// None without a reference that has a central field, or for elements that make no conic.
auto readOrbitTable(lua_State* iState, const int iIndex) -> std::optional<OrbitArgument> {
	luaL_checktype(iState, iIndex, LUA_TTABLE);
	auto* const boundScene = getBoundScene(iState);
	const auto centre = numberField(iState, iIndex, "reference").or_else([iState, iIndex]() -> std::optional<double> {
		return numberField(iState, iIndex, "source");
	});
	if (boundScene == nullptr || !centre || *centre < 1.0)
		return std::nullopt;
	const double mu = centralParameterOf(resolveEntityHandle(*boundScene, static_cast<uint64_t>(*centre)));
	constexpr double radians = std::numbers::pi / 180.0;
	const auto angle = [iState, iIndex](const char* iKey) -> double {
		return numberField(iState, iIndex, iKey).value_or(0.0) * radians;
	};
	const math::OrbitElements elements{.semiMajorAxis = numberField(iState, iIndex, "semi_major_axis").value_or(0.0),
									   .eccentricity = numberField(iState, iIndex, "eccentricity").value_or(0.0),
									   .inclination = angle("inclination"),
									   .ascendingNode = angle("ascending_node"),
									   .periapsisArgument = angle("periapsis_argument"),
									   .meanAnomaly = angle("mean_anomaly")};
	if (mu <= 0.0 || elements.eccentricity < 0.0 || elements.semiMajorAxis * (1.0 - elements.eccentricity) <= 0.0)
		return std::nullopt;
	return OrbitArgument{.centre = *centre, .gravitationalParameter = mu, .state = math::toOrbitState(elements, mu)};
}

// Steps of the search along two orbits, 1000 by default.
auto readSearchSteps(lua_State* iState, const int iIndex) -> int {
	return static_cast<int>(std::clamp<int64_t>(optInteger(iState, iIndex, 1000), 2, 1'000'000));
}

auto luaPhysicsSolveLambert(lua_State* iState) -> int {
	const double mu = centralParameterOf(entityAt(iState, 1));
	luaL_checktype(iState, 2, LUA_TTABLE);
	luaL_checktype(iState, 3, LUA_TTABLE);
	const double seconds = luaL_checknumber(iState, 4);
	const auto solution =
			math::solveLambert(readPoint(iState, 2), readPoint(iState, 3), seconds, mu, lua_toboolean(iState, 5) != 0);
	if (!solution) {
		lua_pushnil(iState);
		return 1;
	}
	lua_createtable(iState, 0, 2);
	pushVec3Table(iState, solution->departureVelocity);
	lua_setfield(iState, -2, "departure");
	pushVec3Table(iState, solution->arrivalVelocity);
	lua_setfield(iState, -2, "arrival");
	return 1;
}

auto luaPhysicsFindClosestApproach(lua_State* iState) -> int {
	const auto first = readOrbitTable(iState, 1);
	const auto second = readOrbitTable(iState, 2);
	const double seconds = luaL_checknumber(iState, 3);
	const int steps = readSearchSteps(iState, 4);
	if (!first || !second || std::abs(first->centre - second->centre) > 0.0) {
		lua_pushnil(iState);
		return 1;
	}
	const auto approach =
			math::findClosestApproach(first->state, second->state, first->gravitationalParameter, seconds, steps);
	lua_pushnumber(iState, static_cast<lua_Number>(approach.seconds));
	lua_pushnumber(iState, static_cast<lua_Number>(approach.distance));
	return 2;
}

auto luaPhysicsFindSphereCrossing(lua_State* iState) -> int {
	const auto orbit = readOrbitTable(iState, 1);
	const auto body = readOrbitTable(iState, 2);
	const double radius = luaL_checknumber(iState, 3);
	const double seconds = luaL_checknumber(iState, 4);
	const int steps = readSearchSteps(iState, 5);
	const auto crossing = orbit && body && std::abs(orbit->centre - body->centre) <= 0.0
								  ? math::findSphereCrossing(orbit->state, orbit->gravitationalParameter, body->state,
															 radius, seconds, steps)
								  : std::nullopt;
	if (crossing)
		lua_pushnumber(iState, static_cast<lua_Number>(*crossing));
	else
		lua_pushnil(iState);
	return 1;
}

auto luaPhysicsSolveTransferGrid(lua_State* iState) -> int {
	thread_local std::vector<double> departures;
	thread_local std::vector<double> durations;
	const auto from = static_cast<uint64_t>(checkInteger(iState, 1));
	const auto to = static_cast<uint64_t>(checkInteger(iState, 2));
	readNumberArray(iState, 3, departures);
	readNumberArray(iState, 4, durations);
	const auto* const boundScene = getBoundScene(iState);
	const auto grid = boundScene != nullptr
							  ? physics::PhysicCommand::solveTransferGrid(*boundScene, from, to, departures, durations)
							  : std::nullopt;
	if (!grid) {
		lua_pushnil(iState);
		return 1;
	}
	const auto same = [](const auto iValue) -> double { return static_cast<double>(iValue); };
	const int table = prepareOutTable(iState, 5, 4);
	setNumberField(iState, "count", static_cast<double>(grid->valid.size()));
	fillArray(iState, table, "departure_dv", grid->departureSpeed, same);
	fillArray(iState, table, "arrival_dv", grid->arrivalSpeed, same);
	fillArray(iState, table, "valid", grid->valid, same);
	return 1;
}

// A burn of the options of `physics.request_trajectory`, in the table at the top of the stack.
auto readThrust(lua_State* iState) -> physics::TrajectoryThrust {
	const int table = lua_gettop(iState);
	physics::TrajectoryThrust thrust;
	thrust.start = numberField(iState, table, "start").value_or(0.0);
	thrust.end = numberField(iState, table, "stop").value_or(std::numeric_limits<double>::infinity());
	thrust.direction = pointField(iState, table, "direction").value_or(thrust.direction);
	thrust.acceleration = numberField(iState, table, "acceleration").value_or(0.0);
	thrust.force = numberField(iState, table, "force").value_or(0.0);
	thrust.massFlow = numberField(iState, table, "mass_flow").value_or(0.0);
	lua_getfield(iState, table, "frame");
	if (const char* frame = lua_tostring(iState, -1); frame != nullptr && std::string_view{frame} == "inertial")
		thrust.frame = physics::TrajectoryThrust::Frame::Inertial;
	lua_pop(iState, 1);
	return thrust;
}

// Calls a function with each table of the array field of the table at a stack index, at the top of the stack.
template<typename Visit>
void visitTables(lua_State* iState, const int iTable, const char* iKey, Visit&& iVisit) {
	lua_getfield(iState, iTable, iKey);
	if (lua_istable(iState, -1) != 0) {
		const auto count = static_cast<int>(lua_objlen(iState, -1));
		for (int index = 1; index <= count; ++index) {
			lua_rawgeti(iState, -1, index);
			if (lua_istable(iState, -1) != 0)
				iVisit();
			lua_pop(iState, 1);
		}
	}
	lua_pop(iState, 1);
}

// The options of `physics.request_trajectory`, in the table at a stack index.
auto readTrajectorySettings(lua_State* iState, const int iTable) -> physics::TrajectorySettings {
	physics::TrajectorySettings settings;
	settings.duration = numberField(iState, iTable, "duration").value_or(settings.duration);
	settings.samples = static_cast<uint32_t>(
			std::clamp(numberField(iState, iTable, "samples").value_or(static_cast<double>(settings.samples)), 2.0,
					   static_cast<double>(physics::TrajectorySettings::maxSamples)));
	settings.tolerance = numberField(iState, iTable, "tolerance").value_or(settings.tolerance);
	settings.mass = numberField(iState, iTable, "mass").value_or(0.0);
	settings.dragArea = numberField(iState, iTable, "drag_area");
	if (const auto position = pointField(iState, iTable, "position"); position)
		settings.start = math::OrbitState{
				.position = *position,
				.velocity = pointField(iState, iTable, "velocity").value_or(math::vec3d{0.0, 0.0, 0.0})};
	visitTables(iState, iTable, "drag_by_mach", [iState, &settings]() -> void {
		const math::vec3d entry = readPoint(iState, lua_gettop(iState));
		settings.dragByMach.emplace_back(entry.x(), entry.y());
	});
	visitTables(iState, iTable, "thrusts",
				[iState, &settings]() -> void { settings.thrusts.push_back(readThrust(iState)); });
	if (auto* const boundScene = getBoundScene(iState); boundScene != nullptr)
		if (const auto handle = numberField(iState, iTable, "reference"); handle && *handle >= 1.0)
			settings.reference = getEntityHandleUuid(*boundScene, static_cast<uint64_t>(*handle));
	return settings;
}

auto luaPhysicsRequestTrajectory(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	auto* const boundScene = getBoundScene(iState);
	const auto entity = entityAt(iState, 1);
	const auto request =
			boundScene != nullptr
					? physics::PhysicCommand::requestTrajectory(*boundScene, entity.value_or(scene::Entity{}),
																readTrajectorySettings(iState, 2))
					: 0;
	if (request == 0)
		lua_pushnil(iState);
	else
		pushInteger(iState, static_cast<int64_t>(request));
	return 1;
}

auto eventName(const physics::TrajectoryEvent::Type iType) -> const char* {
	using Type = physics::TrajectoryEvent::Type;
	switch (iType) {
		case Type::Periapsis:
			return "periapsis";
		case Type::Apoapsis:
			return "apoapsis";
		case Type::EnterInfluence:
			return "enter_influence";
		case Type::LeaveInfluence:
			return "leave_influence";
		case Type::EnterAir:
			return "enter_air";
		case Type::LeaveAir:
			return "leave_air";
		case Type::GroundHit:
			return "ground";
	}
	return "";
}

void pushTrajectoryEvents(lua_State* iState, const std::vector<physics::TrajectoryEvent>& iEvents) {
	lua_createtable(iState, static_cast<int>(iEvents.size()), 0);
	for (size_t index = 0; index < iEvents.size(); ++index) {
		const auto& event = iEvents[index];
		lua_createtable(iState, 0, 7);
		lua_pushstring(iState, eventName(event.type));
		lua_setfield(iState, -2, "type");
		setNumberField(iState, "time", event.time);
		pushEntity(iState, event.body);
		lua_setfield(iState, -2, "body");
		pushVec3Table(iState, event.state.position);
		lua_setfield(iState, -2, "position");
		pushVec3Table(iState, event.state.velocity);
		lua_setfield(iState, -2, "velocity");
		setNumberField(iState, "distance", event.state.position.norm());
		setNumberField(iState, "speed", event.state.velocity.norm());
		lua_rawseti(iState, -2, static_cast<int>(index) + 1);
	}
}

auto luaPhysicsPollTrajectory(lua_State* iState) -> int {
	const auto request = static_cast<uint64_t>(checkInteger(iState, 1));
	auto* const boundScene = getBoundScene(iState);
	physics::Trajectory trajectory;
	const auto status = boundScene != nullptr ? physics::PhysicCommand::takeTrajectory(*boundScene, request, trajectory)
											  : physics::TrajectoryStatus::Unknown;
	if (status != physics::TrajectoryStatus::Ready) {
		lua_pushstring(iState, status == physics::TrajectoryStatus::Pending ? "pending" : "unknown");
		lua_pushnil(iState);
		return 2;
	}
	using Sample = physics::TrajectorySample;
	const auto& samples = trajectory.samples;
	const int table = prepareOutTable(iState, 2, 11);
	setNumberField(iState, "count", static_cast<double>(samples.size()));
	fillArray(iState, table, "time", samples, [](const Sample& iSample) -> double { return iSample.time; });
	fillArray(iState, table, "x", samples, [](const Sample& iSample) -> double { return iSample.state.position.x(); });
	fillArray(iState, table, "y", samples, [](const Sample& iSample) -> double { return iSample.state.position.y(); });
	fillArray(iState, table, "z", samples, [](const Sample& iSample) -> double { return iSample.state.position.z(); });
	fillArray(iState, table, "vx", samples, [](const Sample& iSample) -> double { return iSample.state.velocity.x(); });
	fillArray(iState, table, "vy", samples, [](const Sample& iSample) -> double { return iSample.state.velocity.y(); });
	fillArray(iState, table, "vz", samples, [](const Sample& iSample) -> double { return iSample.state.velocity.z(); });
	fillArray(iState, table, "mass", samples, [](const Sample& iSample) -> double { return iSample.mass; });
	pushTrajectoryEvents(iState, trajectory.events);
	lua_setfield(iState, table, "events");
	lua_pushboolean(iState, trajectory.complete ? 1 : 0);
	lua_setfield(iState, table, "complete");
	lua_pushstring(iState, "ready");
	lua_pushvalue(iState, table);
	return 2;
}

auto luaPhysicsCancelTrajectory(lua_State* iState) -> int {
	const auto request = static_cast<uint64_t>(checkInteger(iState, 1));
	auto* const boundScene = getBoundScene(iState);
	lua_pushboolean(iState,
					boundScene != nullptr && physics::PhysicCommand::cancelTrajectory(*boundScene, request) ? 1 : 0);
	return 1;
}

// A sphere of the line-of-sight test: the handle of its entity, its centre and its radius.
struct SightSphere {
	double handle = 0.0;
	math::vec3d centre{0.0, 0.0, 0.0};
	double radius = 0.0;
};

// Radius of the sight sphere: the planet's, else that of a central gravity field pulling to a point or a ball.
auto sightRadiusOf(const scene::Entity& iEntity) -> std::optional<double> {
	if (iEntity.hasComponent<scene::component::Planet>())
		return static_cast<double>(iEntity.getComponent<scene::component::Planet>().settings.clamped().radius);
	if (iEntity.hasComponent<scene::component::GravitySource>()) {
		const auto& gravity = iEntity.getComponent<scene::component::GravitySource>();
		if (gravity.type == scene::component::GravitySource::Type::Point ||
			gravity.type == scene::component::GravitySource::Type::Spherical)
			return static_cast<double>(gravity.radius);
	}
	return std::nullopt;
}

// Outcome of one segment of the line-of-sight test.
struct SightResult {
	bool clear = true;
	double blocker = 0.0;
};

auto luaPhysicsReadLinesOfSight(lua_State* iState) -> int {
	thread_local std::vector<double> ax;
	thread_local std::vector<double> ay;
	thread_local std::vector<double> az;
	thread_local std::vector<double> bx;
	thread_local std::vector<double> by;
	thread_local std::vector<double> bz;
	thread_local std::vector<double> handles;
	thread_local std::vector<SightSphere> spheres;
	thread_local std::vector<SightResult> results;
	readNumberArray(iState, 1, ax);
	readNumberArray(iState, 2, ay);
	readNumberArray(iState, 3, az);
	readNumberArray(iState, 4, bx);
	readNumberArray(iState, 5, by);
	readNumberArray(iState, 6, bz);
	readNumberArray(iState, 7, handles);
	auto* boundScene = getBoundScene(iState);
	spheres.clear();
	if (boundScene != nullptr) {
		boundScene->syncWorldPositions();
		for (const double handle: handles) {
			const auto entity = entityOfHandle(*boundScene, handle);
			const auto radius = entity ? sightRadiusOf(*entity) : std::nullopt;
			if (!radius)
				continue;
			spheres.push_back({.handle = static_cast<double>(getEntityHandle(*boundScene, *entity)),
							   .centre = worldPositionOf(*entity),
							   .radius = *radius});
		}
	}
	results.assign(ax.size(), SightResult{});
	for (size_t index = 0; index < results.size(); ++index) {
		const math::vec3d start{valueAt(ax, index), valueAt(ay, index), valueAt(az, index)};
		const math::vec3d finish{valueAt(bx, index), valueAt(by, index), valueAt(bz, index)};
		std::optional<double> nearest;
		for (const auto& sphere: spheres) {
			const auto entry = math::segmentSphereEntry(start, finish, sphere.centre, sphere.radius);
			if (entry && (!nearest || *entry < *nearest)) {
				nearest = entry;
				results[index] = {.clear = false, .blocker = sphere.handle};
			}
		}
	}
	const int table = prepareOutTable(iState, 8, 3);
	lua_pushstring(iState, "count");
	lua_pushnumber(iState, static_cast<lua_Number>(results.size()));
	lua_rawset(iState, table);
	fillArray(iState, table, "clear", results,
			  [](const SightResult& iResult) -> double { return iResult.clear ? 1.0 : 0.0; });
	fillArray(iState, table, "blocker", results, [](const SightResult& iResult) -> double { return iResult.blocker; });
	return 1;
}

// The vectors of three parallel arrays at stack indices (a missing entry or array reads 0).
void readVectorArrays(lua_State* iState, const int iFirst, std::vector<math::vec3f>& oVectors) {
	oVectors.clear();
	if (lua_istable(iState, iFirst) == 0)
		return;
	const auto count = static_cast<int>(lua_objlen(iState, iFirst));
	oVectors.assign(static_cast<size_t>(count), math::vec3f{0.f, 0.f, 0.f});
	for (int axis = 0; axis < 3; ++axis) {
		if (lua_istable(iState, iFirst + axis) == 0)
			continue;
		for (int index = 0; index < count; ++index) {
			lua_rawgeti(iState, iFirst + axis, index + 1);
			oVectors[static_cast<size_t>(index)][static_cast<size_t>(axis)] =
					static_cast<float>(lua_tonumber(iState, -1));
			lua_pop(iState, 1);
		}
	}
}

auto luaPhysicsAddPartForces(lua_State* iState) -> int {
	thread_local std::vector<math::vec3f> forces;
	thread_local std::vector<math::vec3f> torques;
	const auto entity = findEntity(iState);
	if (!entity)
		return 0;
	readVectorArrays(iState, 2, forces);
	readVectorArrays(iState, 5, torques);
	physics::PhysicCommand::addAssemblyForces(*entity, forces, torques);
	return 0;
}

auto luaPhysicsReadExposedAreas(lua_State* iState) -> int {
	using Exposure = physics::PhysicCommand::PartExposure;
	thread_local std::vector<Exposure> exposures;
	exposures.clear();
	const auto entity = findEntity(iState);
	const math::vec3f direction{static_cast<float>(luaL_checknumber(iState, 2)),
								static_cast<float>(luaL_checknumber(iState, 3)),
								static_cast<float>(luaL_checknumber(iState, 4))};
	if (entity)
		physics::PhysicCommand::readExposedAreas(*entity, direction, exposures);
	const int table = prepareOutTable(iState, 5, 3);
	setNumberField(iState, "count", static_cast<double>(exposures.size()));
	fillArray(iState, table, "area", exposures, [](const Exposure& iPart) -> float { return iPart.area; });
	fillArray(iState, table, "silhouette", exposures, [](const Exposure& iPart) -> float { return iPart.silhouette; });
	return 1;
}

auto luaPhysicsReadTemperatures(lua_State* iState) -> int {
	using Heat = physics::PhysicCommand::PartHeat;
	thread_local std::vector<Heat> heats;
	heats.clear();
	if (const auto entity = findEntity(iState); entity)
		physics::PhysicCommand::readHeat(*entity, heats);
	const int table = prepareOutTable(iState, 2, 3);
	setNumberField(iState, "count", static_cast<double>(heats.size()));
	fillArray(iState, table, "temperature", heats, [](const Heat& iPart) -> double { return iPart.temperature; });
	fillArray(iState, table, "power", heats, [](const Heat& iPart) -> double { return iPart.power; });
	return 1;
}

auto luaPhysicsReadPartLoads(lua_State* iState) -> int {
	using Load = physics::PhysicCommand::PartLoad;
	thread_local std::vector<Load> loads;
	loads.clear();
	bool measured = false;
	if (const auto entity = findEntity(iState); entity)
		measured = physics::PhysicCommand::readLoads(*entity, loads);
	const int table = prepareOutTable(iState, 2, 11);
	setNumberField(iState, "count", static_cast<double>(loads.size()));
	lua_pushboolean(iState, measured ? 1 : 0);
	lua_setfield(iState, -2, "measured");
	// Lua counts from 1: the root, linked to nothing, has 0.
	size_t index = 0;
	fillArray(iState, table, "parent", loads, [&index](const Load& iLoad) -> double {
		return index++ == 0 ? 0.0 : static_cast<double>(iLoad.parent + 1);
	});
	fillArray(iState, table, "fx", loads, [](const Load& iLoad) -> float { return iLoad.force.x(); });
	fillArray(iState, table, "fy", loads, [](const Load& iLoad) -> float { return iLoad.force.y(); });
	fillArray(iState, table, "fz", loads, [](const Load& iLoad) -> float { return iLoad.force.z(); });
	fillArray(iState, table, "tx", loads, [](const Load& iLoad) -> float { return iLoad.torque.x(); });
	fillArray(iState, table, "ty", loads, [](const Load& iLoad) -> float { return iLoad.torque.y(); });
	fillArray(iState, table, "tz", loads, [](const Load& iLoad) -> float { return iLoad.torque.z(); });
	fillArray(iState, table, "force", loads, [](const Load& iLoad) -> float { return iLoad.force.norm(); });
	fillArray(iState, table, "torque", loads, [](const Load& iLoad) -> float { return iLoad.torque.norm(); });
	return 1;
}

auto luaPhysicsSetTemperatures(lua_State* iState) -> int {
	thread_local std::vector<double> temperatures;
	readNumberArray(iState, 2, temperatures);
	if (const auto entity = findEntity(iState); entity)
		physics::PhysicCommand::setTemperatures(*entity, temperatures);
	return 0;
}

auto luaPhysicsSetHeatPowers(lua_State* iState) -> int {
	thread_local std::vector<double> powers;
	readNumberArray(iState, 2, powers);
	if (const auto entity = findEntity(iState); entity)
		physics::PhysicCommand::setHeatPowers(*entity, powers);
	return 0;
}

auto luaPhysicsSetPartLooks(lua_State* iState) -> int {
	thread_local std::vector<float> glows;
	thread_local std::vector<float> soots;
	thread_local std::vector<float> frosts;
	readNumberArray(iState, 2, glows);
	readNumberArray(iState, 3, soots);
	readNumberArray(iState, 4, frosts);
	if (const auto entity = findEntity(iState); entity)
		physics::PhysicCommand::setPartLooks(*entity, glows, soots, frosts);
	return 0;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendPhysicsBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "transform", .name = "get_position", .function = guarded<luaTransformGetPosition>,
		 .description = "Local position of the entity, relative to its parent (in scene coordinates for a root: relative to "
						"`scene.get_world_origin`); zeros when it has no transform.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "transform", .name = "set_position", .function = guarded<luaTransformSetPosition>,
		 .description = "Set the local position, relative to the parent (scene coordinates for a root).",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "transform", .name = "get_frame", .function = guarded<luaTransformGetFrame>,
		 .description = "Frame (the entity of a `Frame` component) the world position of the entity is measured "
						"from; nil for the universe.",
		 .params = {entityId}, .returns = {{"frame_id", Entity, true}}},
		{.table = "transform", .name = "set_frame", .function = guarded<luaTransformSetFrame>,
		 .description = "Measure the world position of the entity from another frame (nil for the universe): the "
						"position is converted, the entity stays where it is.",
		 .params = {entityId, {"frame_id", Entity, true}}, .returns = {{"done", Boolean}}},
		{.table = "scene", .name = "set_active_frame", .function = guarded<luaSceneSetActiveFrame>,
		 .description = "Make a frame the active one: the world origin, the floating origin and the physics are "
						"expressed in it, every position is placed again relative to it; `x, y, z` is the new world "
						"origin in that frame (the same physical point by default). The bodies of the other frames "
						"are not simulated.",
		 .params = {{"frame_id", Entity, true}, {"x", Number, true}, {"y", Number, true}, {"z", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "scene", .name = "get_active_frame", .function = guarded<luaSceneGetActiveFrame>,
		 .description = "The active frame, nil for the universe.", .returns = {{"frame_id", Entity, true}}},
		{.table = "scene", .name = "convert_position", .function = guarded<luaSceneConvertPosition>,
		 .description = "Express a position of one frame in another (nil is the universe), in double: the "
						"precision is that of the distance between the frames.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"from_frame_id", Entity, true},
					{"to_frame_id", Entity, true}},
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "transform", .name = "get_world_position", .function = guarded<luaTransformGetWorldPosition>,
		 .description = "Position of the entity in the world, in double precision: its `WorldPosition` for a root "
						"that has one, else its place in the world, carried by its parents for a child.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "transform", .name = "read_world", .function = guarded<luaTransformReadWorld>,
		 .description = "World position of each entity of the list `ids` in one call, the values of "
						"`transform.get_world_position`: flat arrays `count`, `x` `y` `z` in the order of `ids`; with "
						"`rotations`, also the world rotation as quaternions `qx` `qy` `qz` `qw` "
						"(the identity when not set). An unknown entity gives zeros and the identity. Pass the table "
						"of the last call as `out` to reuse its arrays.",
		 .params = {{"ids", Table}, {"out", Table, true}, {"rotations", Boolean, true}}, .returns = {{"out", Table}}},
		{.table = "transform", .name = "set_world_position", .function = guarded<luaTransformSetWorldPosition>,
		 .description = "Place a root entity in the world, in double precision (adds a `WorldPosition` when it has "
						"none); its local position is written around the world origin. A dynamic physics body is teleported "
						"with it, so the next step does not put it back. Ignored on a child.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "transform", .name = "get_rotation", .function = guarded<luaTransformGetRotation>,
		 .description = "Local rotation, in radians.",
		 .params = {entityId}, .returns = {{"rx", Number}, {"ry", Number}, {"rz", Number}}},
		{.table = "transform", .name = "set_rotation", .function = guarded<luaTransformSetRotation>,
		 .description = "Set the local rotation, in radians.",
		 .params = {entityId, {"rx", Number}, {"ry", Number}, {"rz", Number}}},
		{.table = "transform", .name = "get_scale", .function = guarded<luaTransformGetScale>,
		 .description = "Local scale.",
		 .params = {entityId}, .returns = {{"sx", Number}, {"sy", Number}, {"sz", Number}}},
		{.table = "transform", .name = "set_scale", .function = guarded<luaTransformSetScale>,
		 .description = "Set the local scale.",
		 .params = {entityId, {"sx", Number}, {"sy", Number}, {"sz", Number}}},
		{.table = "physics", .name = "impulse", .function = guarded<luaPhysicsImpulse>,
		 .description = "Apply a linear impulse to the body; fz for a 3D body.",
		 .params = {entityId, {"fx", Number}, {"fy", Number}, {"fz", Number, true}}},
		{.table = "physics", .name = "get_velocity", .function = guarded<luaPhysicsGetVelocity>,
		 .description = "Linear velocity of the body along the world axes (zeros without a body); vz for a 3D body. On a "
						"part of an assembly, the velocity of the assembly at the place of the part.",
		 .params = {entityId},
		 .returns = {{"vx", Number}, {"vy", Number}, {"vz", Number, true}}},
		{.table = "physics", .name = "set_velocity", .function = guarded<luaPhysicsSetVelocity>,
		 .description = "Set the linear velocity of the body; vz for a 3D body.",
		 .params = {entityId, {"vx", Number}, {"vy", Number}, {"vz", Number, true}}},
		{.table = "physics", .name = "set_island_transform", .function = guarded<luaPhysicsSetIslandTransform>,
		 .description = "Move the entity's 3D body and every body joined to it (through its joints and theirs) as one, "
						"in scene coordinates: the entity's body to (x, y, z) with Euler angles (rx, ry, rz), the others "
						"keeping their poses relative to it, joints and servos as they are; every body takes the "
						"velocity (vx, vy, vz), their spins turned with the group. Returns the number of bodies moved.",
		 .params = {entityId,
					{"x", Number},
					{"y", Number},
					{"z", Number},
					{"rx", Number},
					{"ry", Number},
					{"rz", Number},
					{"vx", Number, true},
					{"vy", Number, true},
					{"vz", Number, true}},
		 .returns = {{"count", Integer}}},
		{.table = "physics", .name = "set_transform", .function = guarded<luaPhysicsSetTransform>,
		 .description = "Move the body, in scene coordinates (relative to `scene.get_world_origin`): x, y and its rotation (radians) in 2D; x, y, z "
						"and Euler angles rx, ry, rz in 3D.",
		 .params = {entityId,
					{"x", Number},
					{"y", Number},
					{"rotation_or_z", Number},
					{"rx", Number, true},
					{"ry", Number, true},
					{"rz", Number, true}}},
		{.table = "physics", .name = "set_gravity_scale", .function = guarded<luaPhysicsSetGravityScale>,
		 .description = "Scale the world gravity for this body (0 = none).",
		 .params = {entityId, {"scale", Number}}},
		{.table = "physics", .name = "get_gravity", .function = guarded<luaPhysicsGetGravity>,
		 .description = "Gravity at a point in scene coordinates (relative to `scene.get_world_origin`): the world gravity plus the "
						"`GravitySource` fields; gz with z for a 3D point.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number, true}},
		 .returns = {{"gx", Number}, {"gy", Number}, {"gz", Number, true}}},
		{.table = "physics", .name = "predict_trajectory", .function = guarded<luaPhysicsPredictTrajectory>,
		 .description = "Future positions `{x, y}` (with z for a 3D body) of the body under the gravity, in scene "
						"coordinates (relative to `scene.get_world_origin`), one per fixed step, collisions ignored.",
		 .params = {entityId, {"steps", Integer}}, .returns = {{"points", Table}}},
		{.table = "physics", .name = "request_trajectory", .function = guarded<luaPhysicsRequestTrajectory>,
		 .description = "Predict the trajectory of the entity on a worker, from its present state: the gravity of the "
						"sources moving along their `Orbit`, burns, the drag of the `Atmosphere`s, and what is met. "
						"Options: `duration` (s), `samples` (positions given back), `tolerance` (1e-9), `position` and "
						"`velocity` `{x, y, z}` in world coordinates to start elsewhere (the entity may then be 0), "
						"`mass` (kg), `drag_area` (m2) or `drag_by_mach` (`{{mach, area}, ...}`), `reference` (a gravity "
						"source the samples are relative to), `thrusts`: a list of `{start, stop, direction, frame, "
						"acceleration, force, mass_flow}`, `start` and `stop` times of the rails clock, `direction` "
						"`{prograde, normal, radial}`, or a world direction with `frame = \"inertial\"`, "
						"`acceleration` in m/s2, `force` in N with `mass_flow` in kg/s. Gives the id for "
						"`poll_trajectory`; nil when refused.",
		 .params = {entityId, {"options", Table}}, .returns = {{"request_id", Integer, true}}},
		{.table = "physics", .name = "poll_trajectory", .function = guarded<luaPhysicsPollTrajectory>,
		 .description = "State of a request of `request_trajectory`: `\"pending\"`, `\"ready\"` with the trajectory (the "
						"request is then forgotten) or `\"unknown\"`. The trajectory holds flat arrays `time` (rails "
						"clock), `x` `y` `z`, `vx` `vy` `vz` and `mass` with `count`, `complete` (false when its steps "
						"ran out), and `events`, a list of `{type, time, body, position, velocity, distance, speed}` "
						"relative to `body`, `type` among `periapsis`, `apoapsis`, `enter_influence`, `leave_influence`, "
						"`enter_air`, `leave_air` and `ground` (the end). The frame it is ready at depends on the "
						"machine: show it, do not simulate from it. Pass the table of the last call as `out` to reuse "
						"its arrays.",
		 .params = {{"request_id", Integer}, {"out", Table, true}},
		 .returns = {{"status", String}, {"trajectory", Table, true}}},
		{.table = "physics", .name = "cancel_trajectory", .function = guarded<luaPhysicsCancelTrajectory>,
		 .description = "Give up a request of `request_trajectory`; false when it is unknown.",
		 .params = {{"request_id", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "solve_lambert", .function = guarded<luaPhysicsSolveLambert>,
		 .description = "Velocities `{departure, arrival}`, each `{x, y, z}`, of the arc of less than one revolution "
						"joining two positions in a time around the reference entity (with a central `GravitySource`); "
						"positions `{x, y, z}` and velocities relative to it. `long_way` takes the arc over 180 degrees. "
						"nil without a solution.",
		 .params = {{"reference", Entity}, {"first", Table}, {"second", Table}, {"seconds", Number},
					{"long_way", Boolean, true}},
		 .returns = {{"velocities", Table, true}}},
		{.table = "physics", .name = "find_closest_approach", .function = guarded<luaPhysicsFindClosestApproach>,
		 .description = "Closest approach of two orbits around the same entity over the next `seconds`: the time from now "
						"and the distance. The orbits are tables of `get_orbit` or `get_rails_orbit`, read at the same "
						"time; `steps` samples the span (1000 by default). nil for two references.",
		 .params = {{"first", Table}, {"second", Table}, {"seconds", Number}, {"steps", Integer, true}},
		 .returns = {{"time", Number, true}, {"distance", Number, true}}},
		{.table = "physics", .name = "find_sphere_crossing", .function = guarded<luaPhysicsFindSphereCrossing>,
		 .description = "First time from now, within `seconds`, at which an orbit enters or leaves a sphere around a "
						"second orbiting body (its sphere of influence); orbits and `steps` as `find_closest_approach`. "
						"nil without a crossing.",
		 .params = {{"orbit", Table}, {"body_orbit", Table}, {"radius", Number}, {"seconds", Number},
					{"steps", Integer, true}},
		 .returns = {{"time", Number, true}}},
		{.table = "physics", .name = "solve_transfer_grid", .function = guarded<luaPhysicsSolveTransferGrid>,
		 .description = "Transfers from one rails orbit to another around the same reference, for every departure (times "
						"of the rails clock) and every duration (s), solved on the workers: flat arrays `departure_dv` "
						"and `arrival_dv`, the changes of speed at both ends, and `valid` (1, or 0 with zeros without a "
						"transfer), with `count`. The entry of departure `i` and duration `j` is at "
						"`(i - 1) * #durations + j`. nil for an unknown id or two references. Pass the table of the last "
						"call as `out` to reuse its arrays.",
		 .params = {{"from_id", Integer}, {"to_id", Integer}, {"departures", Table}, {"durations", Table},
					{"out", Table, true}},
		 .returns = {{"grid", Table, true}}},
		{.table = "physics", .name = "get_orbit", .function = guarded<luaPhysicsGetOrbit>,
		 .description = "Orbit of the entity around the source whose sphere of influence holds it (its parent for an "
						"`Orbit`): `{source, semi_major_axis, eccentricity, inclination, ascending_node, "
						"periapsis_argument, mean_anomaly, true_anomaly, periapsis, apoapsis, period, "
						"sphere_of_influence, distance, speed}`, angles in degrees, distances from the centre of the "
						"source; nil without a source.",
		 .params = {entityId}, .returns = {{"orbit", Table, true}}},
		{.table = "physics", .name = "get_orbit_path", .function = guarded<luaPhysicsGetOrbitPath>,
		 .description = "Positions `{x, y, z}` in world coordinates along the orbit of the entity from where it is: the whole ellipse, "
						"or the arc until it leaves the sphere of influence of its source (an entity moved by its "
						"`Orbit` never leaves).",
		 .params = {entityId, {"points", Integer}}, .returns = {{"points", Table}}},
		{.table = "physics", .name = "set_rails_orbit", .function = guarded<luaPhysicsSetRailsOrbit>,
		 .description = "Keep an orbit without a body under an id, around the reference entity (with a central "
						"`GravitySource`): elements in degrees, `epoch` a time of the rails clock (now by default). "
						"The orbit is carried along its arc by the clock of the scene and saved with it.",
		 .params = {{"id", Integer}, {"reference", Entity}, {"semi_major_axis", Number}, {"eccentricity", Number},
					{"inclination", Number, true}, {"ascending_node", Number, true},
					{"periapsis_argument", Number, true}, {"mean_anomaly", Number, true}, {"epoch", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "set_orbit", .function = guarded<luaPhysicsSetOrbit>,
		 .description = "Put a root entity on an `Orbit` around the reference entity (with a central `GravitySource`): "
						"elements in degrees at `epoch`, a time of the rails clock (now by default), carried to the "
						"present time; the entity is placed at once and its `Orbit` moves it from there.",
		 .params = {entityId, {"reference", Entity}, {"semi_major_axis", Number}, {"eccentricity", Number},
					{"inclination", Number, true}, {"ascending_node", Number, true},
					{"periapsis_argument", Number, true}, {"mean_anomaly", Number, true}, {"epoch", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_rails_orbit", .function = guarded<luaPhysicsGetRailsOrbit>,
		 .description = "A rails orbit at the present time: `{reference, semi_major_axis, eccentricity, inclination, "
						"ascending_node, periapsis_argument, mean_anomaly, position, velocity}`, angles in degrees, "
						"`position` (world coordinates) and `velocity` `{x, y, z}`; with `thrust` `{prograde, normal, "
						"radial, stop}` while an engine burns; nil for an unknown id.",
		 .params = {{"id", Integer}}, .returns = {{"orbit", Table, true}}},
		{.table = "physics", .name = "get_rails_time", .function = guarded<luaPhysicsGetRailsTime>,
		 .description = "The rails clock of the scene, in seconds: the time its orbits have advanced, time warps "
						"included, saved with it. The epochs, the burns and the departures of the orbit functions are "
						"times of this clock.",
		 .returns = {{"seconds", Number}}},
		{.table = "physics", .name = "set_rails_thrust", .function = guarded<luaPhysicsSetRailsThrust>,
		 .description = "Burn an engine on a rails orbit, during the time warps too: a constant acceleration along its "
						"velocity, along the normal of the orbit and away from the centre, from now until the rails time "
						"`stop` (until the next call by default); zero stops it. Saved with the orbit.",
		 .params = {{"id", Integer}, {"prograde", Number}, {"normal", Number, true}, {"radial", Number, true},
					{"stop", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "read_rails_orbits", .function = guarded<luaPhysicsReadRailsOrbits>,
		 .description = "Several rails orbits in one call: for each id of `ids`, the position `x` `y` `z` and the "
						"velocity `vx` `vy` `vz` in world coordinates (as `get_rails_orbit`), and `valid` 1 when the "
						"orbit is read, else 0 with zeros (unknown id, or reference without a central field); flat "
						"arrays with `count`. `time` is the rails time to read at, the "
						"present time of the scene by default: the orbit is carried to it, but the place and the "
						"velocity of its reference stay those of the present time. Pass the table of the last call as "
						"`out` to reuse its arrays.",
		 .params = {{"ids", Table}, {"out", Table, true}, {"time", Number, true}}, .returns = {{"out", Table}}},
		{.table = "physics", .name = "read_rails_path", .function = guarded<luaPhysicsReadRailsPath>,
		 .description = "One rails orbit at many rails times in one call: flat arrays `count`, `x` `y` `z` and "
						"`vx` `vy` `vz` in the order of `times`, relative to the reference of the orbit (not world "
						"coordinates); zeros for an unknown id. Pass the table of the last call as `out` to reuse its "
						"arrays.",
		 .params = {{"id", Integer}, {"times", Table}, {"out", Table, true}}, .returns = {{"out", Table}}},
		{.table = "physics", .name = "read_lines_of_sight", .function = guarded<luaPhysicsReadLinesOfSight>,
		 .description = "Line of sight between many pairs of world points in one call: the segment from `ax` `ay` `az` "
						"to `bx` `by` `bz`, index by index (`count` is the length of `ax`, a missing entry is zero), "
						"against the spheres of the entities of `bodies`: centre at their world position, radius of "
						"their `Planet`, else the radius of their central `GravitySource` when it pulls toward a point "
						"or a ball. Flat arrays `clear` (1 when the segment crosses no sphere, else 0) and `blocker` "
						"(the handle of the first sphere met, 0 for none). An end standing on a sphere does not block "
						"it. Pass the table of the last call as `out` to reuse its arrays.",
		 .params = {{"ax", Table}, {"ay", Table}, {"az", Table}, {"bx", Table}, {"by", Table}, {"bz", Table},
					{"bodies", Table}, {"out", Table, true}},
		 .returns = {{"out", Table}}},
		{.table = "physics", .name = "remove_rails_orbit", .function = guarded<luaPhysicsRemoveRailsOrbit>,
		 .description = "Forget a rails orbit, its resources and its events; false when the id is unknown.",
		 .params = {{"id", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "set_rails_resource", .function = guarded<luaPhysicsSetRailsResource>,
		 .description = "Give a rails orbit a resource, or replace the one of the same name: an amount from 0 to its "
						"capacity (`math.huge` never fills), changing by `rate` per second of the rails clock from "
						"`time` on (now by default). Nothing runs on each tick: `take_rails_event` tells when it gets "
						"empty or full. Saved with the orbit.",
		 .params = {{"id", Integer}, {"name", String}, {"amount", Number}, {"capacity", Number},
					{"rate", Number, true}, {"time", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "set_rails_resource_rate", .function = guarded<luaPhysicsSetRailsResourceRate>,
		 .description = "Change the rate of a resource of a rails orbit from a rails time on (now by default), its "
						"amount going on from there. Give the `time` of the event answered: the change is then exact "
						"whatever the time warp.",
		 .params = {{"id", Integer}, {"name", String}, {"rate", Number}, {"time", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "remove_rails_resource", .function = guarded<luaPhysicsRemoveRailsResource>,
		 .description = "Take a resource off a rails orbit; false when it has none of this name.",
		 .params = {{"id", Integer}, {"name", String}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_rails_resource", .function = guarded<luaPhysicsGetRailsResource>,
		 .description = "Amount of a resource of a rails orbit at a rails time (now by default), its capacity and its "
						"rate; nil for an unknown orbit or resource.",
		 .params = {{"id", Integer}, {"name", String}, {"time", Number, true}},
		 .returns = {{"amount", Number, true}, {"capacity", Number, true}, {"rate", Number, true}}},
		{.table = "physics", .name = "read_rails_resources", .function = guarded<luaPhysicsReadRailsResources>,
		 .description = "A resource of several rails orbits in one call: for each id of `ids`, the `amount` at the "
						"rails time `time` (now by default), the `capacity`, the `rate`, and `valid` 1 when the orbit "
						"has it, else 0 with zeros; flat arrays with `count`. Pass the table of the last call as `out` "
						"to reuse its arrays.",
		 .params = {{"ids", Table}, {"name", String}, {"out", Table, true}, {"time", Number, true}},
		 .returns = {{"out", Table}}},
		{.table = "physics", .name = "set_rails_alarm", .function = guarded<luaPhysicsSetRailsAlarm>,
		 .description = "Set the alarm of a rails orbit at a rails time, replacing the one it had; no time forgets it. "
						"`take_rails_event` gives it once.",
		 .params = {{"id", Integer}, {"time", Number, true}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "watch_rails_shadow", .function = guarded<luaPhysicsWatchRailsShadow>,
		 .description = "Watch a rails orbit enter and leave the shadow of a body (the radius of its `Planet`, else of "
						"its central `GravitySource`): where the body hides the centre of `sun`, the entity of a "
						"directional light, the sun of the body by default. No `body` stops the watch. False without a "
						"sun, a sphere or an orbit.",
		 .params = {{"id", Integer}, {"body", Entity, true}, {"sun", Entity, true}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "watch_rails_influence", .function = guarded<luaPhysicsWatchRailsInfluence>,
		 .description = "Watch a rails orbit enter and leave spheres of influence: the one of its reference, and those "
						"of the bodies around the reference; false as `watched` stops it. The orbit stays around its "
						"reference: set another one with the `time` of the event as epoch.",
		 .params = {{"id", Integer}, {"watched", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "take_rails_event", .function = guarded<luaPhysicsTakeRailsEvent>,
		 .description = "Take the next event due on the rails orbits, in the order of the dates, each one once: `{id, "
						"type, time, resource, body}`, `time` its exact rails time, `type` one of `empty`, `full` "
						"(with `resource`), `alarm`, `enter_shadow`, `leave_shadow`, `enter_influence`, `leave_influence` "
						"(with `body`). Call it on each update until it gives nil, in one script of the scene. After "
						"many events the others wait for the next advance of the clock, their dates kept.",
		 .returns = {{"event", Table, true}}},
		{.table = "physics", .name = "get_next_rails_event", .function = guarded<luaPhysicsGetNextRailsEvent>,
		 .description = "The next event of a rails orbit, due or to come, as `take_rails_event` gives it, without "
						"taking it; nil when none is found as far as the search goes.",
		 .params = {{"id", Integer}}, .returns = {{"event", Table, true}}},
		{.table = "physics", .name = "save_to_rails", .function = guarded<luaPhysicsSaveToRails>,
		 .description = "Keep the orbit the entity follows now as a rails orbit under an id; the entity is left as it "
						"is, destroy or hold it afterwards.",
		 .params = {entityId, {"id", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "spawn_from_rails", .function = guarded<luaPhysicsSpawnFromRails>,
		 .description = "Hand a rails orbit back to a root entity: it is placed where the orbit is now, with its "
						"velocity, and the record is forgotten.",
		 .params = {entityId, {"id", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_atmosphere", .function = guarded<luaPhysicsGetAtmosphere>,
		 .description = "Air at a point in world coordinates (as `transform.get_world_position`), of the `Atmosphere` of lowest altitude reaching it: density in kg/m3, "
						"pressure in Pa, altitude over its surface in m, temperature in K and speed of sound in m/s "
						"(for a Mach number); nil outside every atmosphere.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}},
		 .returns = {{"density", Number, true},
					 {"pressure", Number, true},
					 {"altitude", Number, true},
					 {"temperature", Number, true},
					 {"speed_of_sound", Number, true}}},
		{.table = "physics", .name = "get_wind", .function = guarded<luaPhysicsGetWind>,
		 .description = "Velocity of the air at a point in world coordinates, in m/s, of the `Atmosphere` of "
						"`get_atmosphere`: its wind and gusts plus the motion of its entity; zero outside every "
						"atmosphere.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}},
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "physics", .name = "get_region", .function = guarded<luaPhysicsGetRegion>,
		 .description = "Physics region holding the body of the entity: 0 for the main world, the id of its region "
						"otherwise (the scene's region radius, or a `PhysicsRegion`).",
		 .params = {entityId}, .returns = {{"region", Integer}}},
		{.table = "physics", .name = "set_region", .function = guarded<luaPhysicsSetRegion>,
		 .description = "Put the body of the entity in an authored physics region (1 to 1023, 0 for the automatic "
						"choice by distance); it moves there at the next step.",
		 .params = {entityId, {"region", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_fluid", .function = guarded<luaPhysicsGetFluid>,
		 .description = "Liquid at a point in world coordinates, of the first `Fluid` holding it: density in kg/m3, depth under its "
						"surface in m, height of the surface (the world Y of a box's top face, the radius of a "
						"sphere's sea); nil outside every fluid.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}},
		 .returns = {{"density", Number, true}, {"depth", Number, true}, {"surface_height", Number, true}}},
		{.table = "physics", .name = "set_buoyancy", .function = guarded<luaPhysicsSetBuoyancy>,
		 .description = "Share of the weight of the displaced fluid that pushes the body up inside a `Fluid`: 1 is "
						"physical, 0 none.",
		 .params = {entityId, {"scale", Number}}},
		{.table = "physics", .name = "set_drag_area", .function = guarded<luaPhysicsSetDragArea>,
		 .description = "Drag coefficient times the area facing the flow, in m2: how hard an `Atmosphere` slows the "
						"body (an open parachute raises it); 0 for none.",
		 .params = {entityId, {"area", Number}}},
		{.table = "physics", .name = "is_on_rails", .function = guarded<luaPhysicsIsOnRails>,
		 .description = "Whether the last physics step ran on rails: a time warp beyond the scene's rails time scale.",
		 .returns = {{"on_rails", Boolean}}},
		{.table = "physics", .name = "is_frozen", .function = guarded<luaPhysicsIsFrozen>,
		 .description = "Whether the body of the entity (or of its assembly) rests out of the solver, with *Freeze at "
						"Rest*: it rides on the turning ground it stands on, or sleeps on a still one, until it is "
						"touched, pushed, moved or driven.",
		 .params = {entityId}, .returns = {{"frozen", Boolean}}},
		{.table = "physics", .name = "raycast", .function = guarded<luaPhysicsRaycast>,
		 .description = "First body a 2D ray meets, sensors ignored: `{entity, x, y, nx, ny, distance}`, nil for none; "
						"the ray and the hit in scene coordinates (relative to `scene.get_world_origin`).",
		 .params = {{"x", Number}, {"y", Number}, {"dx", Number}, {"dy", Number}, {"distance", Number},
					{"mask", Integer, true}},
		 .returns = {{"hit", Table, true}}},
		{.table = "physics", .name = "raycast_world", .function = guarded<luaPhysicsRaycastWorld>,
		 .description = "First body or planet ground a 3D ray from a world point meets, in the physics region of that "
						"point (or the one given): `{entity, x, y, z, nx, ny, nz, distance, region}` in world "
						"coordinates, exact far from the scene origin; nil for none.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"dx", Number}, {"dy", Number}, {"dz", Number},
					{"distance", Number}, {"mask", Integer, true}, {"region", Integer, true}},
		 .returns = {{"hit", Table, true}}},
		{.table = "physics", .name = "raycast_3d", .function = guarded<luaPhysicsRaycast3D>,
		 .description = "First body a 3D ray meets: `{entity, x, y, z, nx, ny, nz, distance}`, nil for none; the ray and "
						"the hit in scene coordinates (relative to `scene.get_world_origin`).",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"dx", Number}, {"dy", Number}, {"dz", Number},
					{"distance", Number}, {"mask", Integer, true}},
		 .returns = {{"hit", Table, true}}},
		{.table = "physics", .name = "circle_cast", .function = guarded<luaPhysicsCircleCast>,
		 .description = "First body a disc meets moving along (dx, dy), in scene coordinates; the hit as for `raycast`.",
		 .params = {{"x", Number}, {"y", Number}, {"radius", Number}, {"dx", Number}, {"dy", Number},
					{"distance", Number}, {"mask", Integer, true}},
		 .returns = {{"hit", Table, true}}},
		{.table = "physics", .name = "box_cast", .function = guarded<luaPhysicsBoxCast>,
		 .description = "First body a box (half sizes, rotation in radians) meets moving along (dx, dy), in scene "
						"coordinates; the hit as for `raycast`.",
		 .params = {{"x", Number}, {"y", Number}, {"half_width", Number}, {"half_height", Number},
					{"rotation", Number}, {"dx", Number}, {"dy", Number}, {"distance", Number},
					{"mask", Integer, true}},
		 .returns = {{"hit", Table, true}}},
		{.table = "physics", .name = "sphere_cast", .function = guarded<luaPhysicsSphereCast>,
		 .description = "First body a sphere meets moving along (dx, dy, dz), in scene coordinates; the hit as for "
						"`raycast_3d`.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"radius", Number}, {"dx", Number},
					{"dy", Number}, {"dz", Number}, {"distance", Number}, {"mask", Integer, true}},
		 .returns = {{"hit", Table, true}}},
		{.table = "physics", .name = "overlap_circle", .function = guarded<luaPhysicsOverlapCircle>,
		 .description = "Entities whose bodies overlap a disc (centre in scene coordinates), sensors ignored, in a fixed "
						"order.",
		 .params = {{"x", Number}, {"y", Number}, {"radius", Number}, {"mask", Integer, true}},
		 .returns = {{"entity_ids", Table}}},
		{.table = "physics", .name = "overlap_box", .function = guarded<luaPhysicsOverlapBox>,
		 .description = "Entities whose bodies overlap a box (centre in scene coordinates, half sizes, rotation in "
						"radians).",
		 .params = {{"x", Number}, {"y", Number}, {"half_width", Number}, {"half_height", Number},
					{"rotation", Number}, {"mask", Integer, true}},
		 .returns = {{"entity_ids", Table}}},
		{.table = "physics", .name = "overlap_sphere", .function = guarded<luaPhysicsOverlapSphere>,
		 .description = "Entities whose bodies overlap a sphere (centre in scene coordinates).",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"radius", Number}, {"mask", Integer, true}},
		 .returns = {{"entity_ids", Table}}},
		{.table = "physics", .name = "set_joint_motor", .function = guarded<luaPhysicsSetJointMotor>,
		 .description = "Drive the hinge or slider joint of the entity at a speed (radians or units per second); "
						"enabled false stops the motor.",
		 .params = {entityId, {"speed", Number}, {"enabled", Boolean, true}}},
		{.table = "physics", .name = "set_joint_target", .function = guarded<luaPhysicsSetJointTarget>,
		 .description = "Hold the hinge or slider joint of the entity at a position, as a servo: a spring of `gain` Hz "
						"(2 by default) pulls it to the target angle (radians) or position, within the motor force.",
		 .params = {entityId, {"target", Number}, {"gain", Number, true}}},
		{.table = "physics", .name = "get_joint_position", .function = guarded<luaPhysicsGetJointPosition>,
		 .description = "Angle of the entity's hinge joint (radians) or position of its slider; 0 otherwise.",
		 .params = {entityId}, .returns = {{"position", Number}}},
		{.table = "physics", .name = "get_joint_load", .function = guarded<luaPhysicsGetJointLoad>,
		 .description = "Load the entity's joint held in the last physics step, as its break force and torque measure "
						"it; zeros without a joint.",
		 .params = {entityId}, .returns = {{"force", Number}, {"torque", Number}}},
		{.table = "physics", .name = "get_joint_pose", .function = guarded<luaPhysicsGetJointPose>,
		 .description = "Offset of the entity's `sixdof` joint from the pose it was built in, in the frame of the "
						"joint: three translations then three rotation angles (radians); zeros for another joint.",
		 .params = {entityId},
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}, {"rx", Number}, {"ry", Number}, {"rz", Number}}},
		{.table = "physics", .name = "set_joint_axis", .function = guarded<luaPhysicsSetJointAxis>,
		 .description = "Set one axis (`x`, `y`, `z`, `rx`, `ry`, `rz`) of the entity's `sixdof` joint to `free`, "
						"`limited` (between lower and upper, radians for a rotation) or `locked`, in any case; a bound "
						"left out keeps the axis's own; the joint is built again at the next step.",
		 .params = {entityId, {"axis", String}, {"mode", String}, {"lower", Number, true}, {"upper", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "set_joint_spring", .function = guarded<luaPhysicsSetJointSpring>,
		 .description = "Set the spring (frequency in Hz, damping ratio) that brings the limited axes of the entity's "
						"`sixdof` joint back to rest; the joint is built again at the next step.",
		 .params = {entityId, {"frequency", Number}, {"damping", Number}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "set_character_input", .function = guarded<luaPhysicsSetCharacterInput>,
		 .description = "Walk the entity's `CharacterController`: `right` and `forward` from -1 to 1 along the facing of "
						"the entity flattened on the ground, `jump` asks for a jump while it stands on the ground.",
		 .params = {entityId, {"right", Number}, {"forward", Number}, {"jump", Boolean, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "is_character_grounded", .function = guarded<luaPhysicsIsCharacterGrounded>,
		 .description = "Whether the entity's `CharacterController` stands on the ground after the last step.",
		 .params = {entityId}, .returns = {{"grounded", Boolean}}},
		{.table = "physics", .name = "set_character_velocity", .function = guarded<luaPhysicsSetCharacterVelocity>,
		 .description = "Give the entity's `CharacterController` a velocity in world space at the next step (a push "
						"off a hull, a knock back); false without a character.",
		 .params = {entityId, {"vx", Number}, {"vy", Number}, {"vz", Number}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "add_character_impulse", .function = guarded<luaPhysicsAddCharacterImpulse>,
		 .description = "Add a change of velocity to the entity's `CharacterController` at the next step, in world "
						"units per second; false without a character.",
		 .params = {entityId, {"dvx", Number}, {"dvy", Number}, {"dvz", Number}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "set_character_thrust", .function = guarded<luaPhysicsSetCharacterThrust>,
		 .description = "Set the acceleration a jetpack gives the entity's floating `CharacterController`, in world "
						"space (0, 0, 0 to stop); false without a character.",
		 .params = {entityId, {"ax", Number}, {"ay", Number}, {"az", Number}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "set_character_free_float", .function = guarded<luaPhysicsSetCharacterFreeFloat>,
		 .description = "Let the entity's `CharacterController` float (an EVA: its velocity carries on, changed by the "
						"gravity, the thrust and the impulses) or walk again; false without a character.",
		 .params = {entityId, {"float", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "character_grab", .function = guarded<luaPhysicsCharacterGrab>,
		 .description = "Hold the entity's `CharacterController` on to a point (x, y, z in the frame of `target`) of "
						"an entity: a ladder, a hull, a moving station; it stays there and moves at the velocity of "
						"that point, which it keeps when released. False without a character or target.",
		 .params = {entityId, {"target", Entity}, {"x", Number, true}, {"y", Number, true}, {"z", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "character_release", .function = guarded<luaPhysicsCharacterRelease>,
		 .description = "Let go of what the entity's `CharacterController` holds; false without a character.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_character_velocity", .function = guarded<luaPhysicsGetCharacterVelocity>,
		 .description = "Velocity of the entity's `CharacterController` along the world axes, units per second.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "physics", .name = "get_character_up", .function = guarded<luaPhysicsGetCharacterUp>,
		 .description = "Up of the entity's `CharacterController`: the opposite of the gravity at its position.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "physics", .name = "set_vehicle_input", .function = guarded<luaPhysicsSetVehicleInput>,
		 .description = "Drive the entity's `WheeledVehicle`: throttle -1 (reverse) to 1, steering -1 (left) to 1 "
						"(right), brake 0 to 1.",
		 .params = {entityId, {"throttle", Number}, {"steering", Number}, {"brake", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_vehicle_speed", .function = guarded<luaPhysicsGetVehicleSpeed>,
		 .description = "Speed of the entity's `WheeledVehicle` along its forward direction, units per second.",
		 .params = {entityId}, .returns = {{"speed", Number}}},
		{.table = "physics", .name = "get_contacts", .function = guarded<luaPhysicsGetContacts>,
		 .description = "The contacts the entity, or a part of its assembly, began during the steps of the last frame "
						"(sensors aside): a list of tables with `part` (the part that touched), `other` (what it "
						"touched, a part of another assembly included), the point `x`, `y`, `z`, the normal `nx`, "
						"`ny`, `nz` from the part toward the other, `speed` (closing speed along the normal) and "
						"`impulse` (what stops it for the two masses, rotation aside).",
		 .params = {entityId}, .returns = {{"contacts", Table}}},
		{.table = "physics", .name = "set_wheel", .function = guarded<luaPhysicsSetWheel>,
		 .description = "Change one wheel (1 is the first) of the entity's `WheeledVehicle` with a table: `brake` (its "
						"share of the brake torque, 0 to 1: differential braking) and `steer` (its share of the "
						"steering, -1 to 1) at the next step; `enabled` (false: retracted or lost), `drive` (the "
						"engine turns it) and `friction` (grip of its tyre) build the vehicle again. False without "
						"such a wheel.",
		 .params = {entityId, {"index", Integer}, {"wheel", Table}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_interpolation_alpha", .function = guarded<luaPhysicsGetInterpolationAlpha>,
		 .description = "Blend between the last two physics steps of the poses the frame draws, 0 to 1 (1 when the "
						"physics does not interpolate); in `on_late_update` the transforms hold those drawn poses.",
		 .returns = {{"alpha", Number}}},
		{.table = "physics", .name = "get_wheel_count", .function = guarded<luaPhysicsGetWheelCount>,
		 .description = "Number of wheels of the entity's `WheeledVehicle`.",
		 .params = {entityId}, .returns = {{"count", Number}}},
		{.table = "physics", .name = "set_vehicle_wheels", .function = guarded<luaPhysicsSetVehicleWheels>,
		 .description = "Give the entity a `WheeledVehicle` with these wheels, each a table of the YAML keys of a wheel "
						"(`attachment = {x, y, z}`, `radius`, `steerable`...), and the vehicle keys of the optional "
						"third table (`up`, `forward`, `engineTorque`, `brakeTorque`, `maxSteerAngle`); the vehicle is "
						"built again on the next step. Returns false without an entity.",
		 .params = {entityId, {"wheels", Table}, {"vehicle", Table, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_wheel", .function = guarded<luaPhysicsGetWheel>,
		 .description = "State of a wheel (1 is the first) of the entity's `WheeledVehicle` after the last step: "
						"whether it touches the ground, its suspension length, its steering angle (radians) and its "
						"speed about the axle (radians per second).",
		 .params = {entityId, {"index", Integer}},
		 .returns = {{"contact", Boolean}, {"suspension", Number}, {"steer", Number}, {"spin", Number}}},
		{.table = "physics", .name = "remove_joint", .function = guarded<luaPhysicsRemoveJoint>,
		 .description = "Remove the entity's joint in Play, or the joint a holder of `create_joint` holds (the holder "
						"goes with it): its bodies move apart at the next step; false without a joint.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "create_joint", .function = guarded<luaPhysicsCreateJoint>,
		 .description = "Add one more joint to the entity's body in Play, as `add_joint` takes it, held by a new child "
						"entity: an entity keeps as many joints as it has holders (a ring docked at three ports, a "
						"four-bar linkage). Returns the holder, the handle of the joint for `remove_joint`, "
						"`set_joint_motor` and the other joint calls; 0 when the entity has no body.",
		 .params = {entityId,
					{"other_id", Entity, true},
					{"kind", String},
					{"x", Number},
					{"y", Number},
					{"z", Number},
					{"break_force", Number, true},
					{"break_torque", Number, true}},
		 .returns = {{"joint_id", Entity}}},
		{.table = "physics", .name = "add_joint", .function = guarded<luaPhysicsAddJoint>,
		 .description = "Join the entity's body to another body (nil: the world) in Play: kind `fixed`, `distance`, "
						"`hinge`, `slider` or `sixdof` (every axis locked until `set_joint_axis`), anchored at (x, y, z) in the entity's frame, breaking beyond the force "
						"and the torque given (0: never); it replaces the entity's joint and is built at the next step.",
		 .params = {entityId,
					{"other_id", Entity, true},
					{"kind", String},
					{"x", Number},
					{"y", Number},
					{"z", Number},
					{"break_force", Number, true},
					{"break_torque", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_angular_velocity", .function = guarded<luaPhysicsGetAngularVelocity>,
		 .description = "Angular velocity of the body, radians per second around the world axes (only wz for a 2D "
						"body), the assembly's for a part; zeros without a body.",
		 .params = {entityId}, .returns = {{"wx", Number}, {"wy", Number}, {"wz", Number}}},
		{.table = "physics", .name = "set_angular_velocity", .function = guarded<luaPhysicsSetAngularVelocity>,
		 .description = "Set the angular velocity of the body, radians per second around the world axes; a 2D body "
						"takes wz only.",
		 .params = {entityId, {"wx", Number}, {"wy", Number}, {"wz", Number}}},
		{.table = "physics", .name = "add_force", .function = guarded<luaPhysicsAddForce>,
		 .description = "Push the body with a force (newtons) over the next step, at its centre of mass or at a part; "
						"call it in `on_tick` for a steady thrust; fz for a 3D body.",
		 .params = {entityId, {"fx", Number}, {"fy", Number}, {"fz", Number, true}}},
		{.table = "physics", .name = "add_force_at", .function = guarded<luaPhysicsAddForceAt>,
		 .description = "Push a 2D body with a force applied at a point (px, py) in scene coordinates (relative to "
						"`scene.get_world_origin`): off the centre, it turns.",
		 .params = {entityId, {"fx", Number}, {"fy", Number}, {"px", Number}, {"py", Number}}},
		{.table = "physics", .name = "add_force_at_3d", .function = guarded<luaPhysicsAddForceAt3d>,
		 .description = "Push a 3D body with a force applied at a point in scene coordinates (relative to "
						"`scene.get_world_origin`); `add_force_at_world` takes world coordinates.",
		 .params = {entityId, {"fx", Number}, {"fy", Number}, {"fz", Number}, {"px", Number}, {"py", Number},
					{"pz", Number}}},
		{.table = "physics", .name = "add_force_at_world", .function = guarded<luaPhysicsAddForceAtWorld>,
		 .description = "Push a body with a force applied at a point in world coordinates (as "
						"`transform.get_world_position`, in double): off the centre of mass, it turns.",
		 .params = {entityId, {"fx", Number}, {"fy", Number}, {"fz", Number}, {"px", Number}, {"py", Number},
					{"pz", Number}}},
		{.table = "physics", .name = "add_torque", .function = guarded<luaPhysicsAddTorque>,
		 .description = "Turn a 2D body with a torque (newton metres) over the next step.",
		 .params = {entityId, {"torque", Number}}},
		{.table = "physics", .name = "add_torque_3d", .function = guarded<luaPhysicsAddTorque3d>,
		 .description = "Turn a 3D body with a torque around each axis over the next step.",
		 .params = {entityId, {"tx", Number}, {"ty", Number}, {"tz", Number}}},
		{.table = "physics", .name = "attach", .function = guarded<luaPhysicsAttach>,
		 .description = "Merge the entity's collider into the body of its nearest ancestor with a body (one rigid "
						"assembly); false without one.",
		 .params = {entityId}, .returns = {{"attached", Boolean}}},
		{.table = "physics", .name = "detach", .function = guarded<luaPhysicsDetach>,
		 .description = "Take a part out of its assembly: it flies on with a body of its own; with "
						"`{subtree = true}`, the parts below it in the hierarchy leave with it as one body. A list of "
						"parts (each an entity or `{entity, subtree = true}`) leaves in one call, each assembly left "
						"behind rebuilt once.",
		 .params = {{"entity_or_list", Any}, {"options", Table, true}}},
		{.table = "physics", .name = "get_assembly", .function = guarded<luaPhysicsGetAssembly>,
		 .description = "Entity whose body carries the part, nil when the entity is not a merged part.",
		 .params = {entityId}, .returns = {{"root_id", Entity, true}}},
		{.table = "physics", .name = "get_parts", .function = guarded<luaPhysicsGetParts>,
		 .description = "Root of the assembly of the entity, then its parts: the order of `read_parts` and "
						"`add_part_forces` (the body alone without parts, empty without a body).",
		 .params = {entityId}, .returns = {{"parts", Table}}},
		{.table = "physics", .name = "read_parts", .function = guarded<luaPhysicsReadParts>,
		 .description = "Every part of the assembly of the entity in one call, as flat arrays in the order of "
						"`get_parts`: `count`, `part`, world position `x` `y` `z` (as `transform.get_world_position`), "
						"world orientation `qx` `qy` `qz` `qw`, velocity at the part `vx` `vy` `vz` (as "
						"`get_velocity`: that of the centre of mass for the root, the first entry) and the velocity at "
						"the place of the root `root_vx` `root_vy` `root_vz` (three numbers); with `air`, also "
						"`density` and `wind_x` `wind_y` `wind_z` (as `get_atmosphere` and `get_wind`). Pass the "
						"table of the last call as `out` to reuse its arrays.",
		 .params = {entityId, {"out", Table, true}, {"air", Boolean, true}}, .returns = {{"state", Table}}},
		{.table = "physics", .name = "add_part_forces", .function = guarded<luaPhysicsAddPartForces>,
		 .description = "Push the parts of an assembly over the next step in one call: arrays of force (newtons, world "
						"axes) at each part and, optionally, of torque (newton metres), in the order of `get_parts`; a "
						"missing entry is zero. The assembly moves as with `add_force` on each part.",
		 .params = {entityId, {"fx", Table}, {"fy", Table}, {"fz", Table}, {"tx", Table, true}, {"ty", Table, true},
					{"tz", Table, true}}},
		{.table = "physics", .name = "read_exposed_areas", .function = guarded<luaPhysicsReadExposedAreas>,
		 .description = "Area each part of the assembly of the entity shows along a direction (world axes: the way the "
						"wind blows, or the light of the sun goes), as flat arrays in the order of `get_parts`: `count`, "
						"`area` in square metres, without what another part hides (0 behind a shield), and "
						"`silhouette`, the whole outline of the part. Pass the table of the last call as `out` to reuse "
						"its arrays.",
		 .params = {entityId, {"dx", Number}, {"dy", Number}, {"dz", Number}, {"out", Table, true}},
		 .returns = {{"areas", Table}}},
		{.table = "physics", .name = "read_temperatures", .function = guarded<luaPhysicsReadTemperatures>,
		 .description = "Temperatures of the parts of the assembly of the entity (`ThermalPart`), as flat arrays in the "
						"order of `get_parts`: `count`, `temperature` in kelvins (0 for a part without the component) and "
						"`power` in watts. Pass the table of the last call as `out` to reuse its arrays.",
		 .params = {entityId, {"out", Table, true}}, .returns = {{"heat", Table}}},
		{.table = "physics", .name = "read_part_loads", .function = guarded<luaPhysicsReadPartLoads>,
		 .description = "What holds each part of the assembly of the entity to the part it hangs from, over the last "
						"step, as flat arrays in the order of `get_parts`: `count`, `measured` (false until the step "
						"after the first call), `parent` (index of that part, 0 for the root), the force on the part "
						"`fx` `fy` `fz` in newtons and the torque at its place `tx` `ty` `tz` in newton metres (world "
						"axes), and their sizes `force` and `torque`. Compare them with what a link can stand and call "
						"`detach` to break it. Pass the table of the last call as `out` to reuse its arrays.",
		 .params = {entityId, {"out", Table, true}}, .returns = {{"loads", Table}}},
		{.table = "physics", .name = "set_temperatures", .function = guarded<luaPhysicsSetTemperatures>,
		 .description = "Write the temperatures of the parts of an assembly, in kelvins, in the order of `get_parts`; an "
						"entry missing or not above 0 and a part without `ThermalPart` are left alone.",
		 .params = {entityId, {"temperatures", Table}}},
		{.table = "physics", .name = "set_heat_powers", .function = guarded<luaPhysicsSetHeatPowers>,
		 .description = "Write the heat given to the parts of an assembly (`ThermalPart` `power`), in watts, in the order "
						"of `get_parts`: an engine, the sun on an area of `read_exposed_areas`, a radiator when negative. "
						"It stays until it is written again; a missing entry inside the list is zero.",
		 .params = {entityId, {"powers", Table}}},
		{.table = "physics", .name = "set_part_looks", .function = guarded<luaPhysicsSetPartLooks>,
		 .description = "Write the look of the parts of an assembly (`PartLook`): arrays of glow (hot metal), soot and "
						"frost, each from 0 to 1, in the order of `get_parts`. Nil in place of an array leaves that "
						"value of every part alone, as does an array shorter than the parts for those past its end; a "
						"missing entry inside a list is zero. Merged parts stay merged.",
		 .params = {entityId, {"glow", Table, true}, {"soot", Table, true}, {"frost", Table, true}}},
		{.table = "physics", .name = "get_mass", .function = guarded<luaPhysicsGetMass>,
		 .description = "Mass of the body the entity moves (its whole assembly for a part), 0 when static.",
		 .params = {entityId}, .returns = {{"mass", Number}}},
		{.table = "physics", .name = "set_part_mass", .function = guarded<luaPhysicsSetPartMass>,
		 .description = "Set the mass of one part of an assembly (or of a lone body) in kilograms; the assembly's mass, "
						"centre of mass and inertia follow and its velocity is kept.",
		 .params = {entityId, {"mass", Number}}, .returns = {{"done", Boolean}}},
		{.table = "physics", .name = "get_center_of_mass", .function = guarded<luaPhysicsGetCenterOfMass>,
		 .description = "Centre of mass of the body the entity moves (its whole assembly for a part), in scene "
						"coordinates (relative to `scene.get_world_origin`); z for a 3D body; `get_world_center_of_mass` "
						"gives world coordinates.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number, true}}},
		{.table = "physics", .name = "get_world_center_of_mass", .function = guarded<luaPhysicsGetWorldCenterOfMass>,
		 .description = "Centre of mass of the body the entity moves (its whole assembly for a part), in world "
						"coordinates (as `transform.get_world_position`, in double); the world position of the entity "
						"without a body.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
