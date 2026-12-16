/**
 * @file LuaAnimationBindings.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "EntityHandle.h"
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
#include "math/RandomStream.h"
#include "math/elementaryFunctions.h"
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
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <format>
#include <iterator>
#include <memory>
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
// `animator.set_float` / `set_bool`: a parameter of the machine of the entity's `Animator`.
auto setAnimatorParameter(lua_State* iState, const std::string_view iName, const float iValue) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Animator>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& animator = entity->getComponent<scene::component::Animator>();
	lua_pushboolean(iState,
					animator.player.isReady() && animator.player.setParameter(animator.machine, iName, iValue) ? 1 : 0);
	return 1;
}

auto luaAnimatorSetFloat(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 2);
	const auto value = static_cast<float>(luaL_checknumber(iState, 3));
	return setAnimatorParameter(iState, name, value);
}

auto luaAnimatorSetBool(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 2);
	const bool value = lua_toboolean(iState, 3) != 0;
	return setAnimatorParameter(iState, name, value ? 1.f : 0.f);
}

auto luaAnimatorTrigger(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 2);
	return setAnimatorParameter(iState, name, 1.f);
}

auto luaAnimatorGetParameter(lua_State* iState) -> int {
	const char* name = luaL_checkstring(iState, 2);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Animator>())
		return 0;
	const auto& animator = entity->getComponent<scene::component::Animator>();
	const auto value = animator.player.isReady() ? animator.player.getParameter(animator.machine, name) : std::nullopt;
	if (!value)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(*value));
	return 1;
}

auto luaAnimatorGetState(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Animator>())
		return 0;
	const auto& animator = entity->getComponent<scene::component::Animator>();
	const auto state = animator.player.getCurrentState();
	if (!state || *state >= animator.machine.states.size())
		return 0;
	const auto& name = animator.machine.states[*state].name;
	lua_pushlstring(iState, name.data(), name.size());
	return 1;
}

auto luaAnimatorPlay(lua_State* iState) -> int {
	const char* state = luaL_checkstring(iState, 2);
	const auto fade = static_cast<float>(luaL_optnumber(iState, 3, 0.2));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Animator>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& animator = entity->getComponent<scene::component::Animator>();
	lua_pushboolean(iState, animator.player.isReady() && animator.player.play(animator.machine, state, fade) ? 1 : 0);
	return 1;
}

auto luaAnimatorSetPlaying(lua_State* iState) -> int {
	const bool playing = lua_toboolean(iState, 2) != 0;
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Animator>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::Animator>().playing = playing;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaSocketAttach(lua_State* iState) -> int {
	const auto owner = entityAt(iState, 2).value_or(scene::Entity{});
	const char* socket = luaL_checkstring(iState, 3);
	auto* activeScene = getBoundScene(iState);
	const auto entity = findEntity(iState);
	if (activeScene == nullptr || !entity) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	lua_pushboolean(iState, activeScene->attachToSocket(*entity, owner, socket) ? 1 : 0);
	return 1;
}

auto luaSocketDetach(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, activeScene != nullptr && entity && activeScene->detachFromSocket(*entity) ? 1 : 0);
	return 1;
}

auto luaSocketGetPosition(lua_State* iState) -> int {
	const char* socket = luaL_checkstring(iState, 2);
	const auto* activeScene = getBoundScene(iState);
	const auto entity = findEntity(iState);
	if (activeScene == nullptr || !entity)
		return 0;
	const auto local = activeScene->getSocketTransform(*entity, socket);
	if (!local)
		return 0;
	const math::mat4 world = activeScene->getWorldTransform(*entity)() * *local;
	lua_pushnumber(iState, static_cast<lua_Number>(world(0, 3)));
	lua_pushnumber(iState, static_cast<lua_Number>(world(1, 3)));
	lua_pushnumber(iState, static_cast<lua_Number>(world(2, 3)));
	return 3;
}

auto splineEntity(lua_State* iState) -> std::optional<scene::Entity> {
	if (auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::Spline>())
		return entity;
	return std::nullopt;
}

auto worldPoint(const math::mat4& iMatrix, const math::vec3& iPoint) -> math::vec3 {
	const math::vec4 point = iMatrix * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	return {point.x(), point.y(), point.z()};
}

auto pushVec3(lua_State* iState, const math::vec3& iVector) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(iVector.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(iVector.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(iVector.z()));
	return 3;
}

auto luaSplineGetLength(lua_State* iState) -> int {
	const auto entity = splineEntity(iState);
	if (!entity)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(entity->getComponent<scene::component::Spline>().curve.getLength()));
	return 1;
}

auto luaSplineSample(lua_State* iState) -> int {
	const auto distance = static_cast<float>(luaL_checknumber(iState, 2));
	const char* lane = luaL_optstring(iState, 3, "");
	const auto entity = splineEntity(iState);
	if (!entity)
		return 0;
	const auto sample = entity->getComponent<scene::component::Spline>().sample(distance, lane);
	return pushVec3(iState, worldPoint(getBoundScene(iState)->getWorldTransform(*entity)(), sample.position));
}

auto luaSplineGetTangent(lua_State* iState) -> int {
	const auto distance = static_cast<float>(luaL_checknumber(iState, 2));
	const auto entity = splineEntity(iState);
	if (!entity)
		return 0;
	const auto sample = entity->getComponent<scene::component::Spline>().curve.sampleAtDistance(distance);
	const math::mat4 world = getBoundScene(iState)->getWorldTransform(*entity)();
	const math::vec4 direction = world * math::vec4{sample.tangent.x(), sample.tangent.y(), sample.tangent.z(), 0.f};
	math::vec3 tangent{direction.x(), direction.y(), direction.z()};
	if (const float length = tangent.norm(); length > 0.f)
		tangent = tangent * (1.f / length);
	return pushVec3(iState, tangent);
}

auto luaSplineGetNearest(lua_State* iState) -> int {
	const math::vec3 position{static_cast<float>(luaL_checknumber(iState, 2)),
							  static_cast<float>(luaL_checknumber(iState, 3)),
							  static_cast<float>(luaL_checknumber(iState, 4))};
	const auto entity = splineEntity(iState);
	if (!entity)
		return 0;
	const math::mat4 toLocal = math::inverse(getBoundScene(iState)->getWorldTransform(*entity)());
	const auto& curve = entity->getComponent<scene::component::Spline>().curve;
	lua_pushnumber(iState, static_cast<lua_Number>(curve.getNearestDistance(worldPoint(toLocal, position))));
	return 1;
}

auto luaSplineGetPointCount(lua_State* iState) -> int {
	const auto entity = splineEntity(iState);
	if (!entity)
		return 0;
	const auto& curve = entity->getComponent<scene::component::Spline>().curve;
	pushInteger(iState, static_cast<int64_t>(curve.getPoints().size()));
	return 1;
}

auto luaSplineGetPoint(lua_State* iState) -> int {
	const auto index = checkInteger(iState, 2);
	const auto entity = splineEntity(iState);
	if (!entity)
		return 0;
	const auto& points = entity->getComponent<scene::component::Spline>().curve.getPoints();
	if (index < 1 || std::cmp_greater(index, points.size()))
		return 0;
	return pushVec3(iState, worldPoint(getBoundScene(iState)->getWorldTransform(*entity)(),
									   points[static_cast<size_t>(index - 1)].position));
}

auto luaSplineSetPoint(lua_State* iState) -> int {
	const auto index = checkInteger(iState, 2);
	const math::vec3 position{static_cast<float>(luaL_checknumber(iState, 3)),
							  static_cast<float>(luaL_checknumber(iState, 4)),
							  static_cast<float>(luaL_checknumber(iState, 5))};
	const auto entity = splineEntity(iState);
	if (!entity) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& curve = entity->getComponent<scene::component::Spline>().curve;
	auto points = curve.getPoints();
	if (index < 1 || std::cmp_greater(index, points.size())) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const math::mat4 toLocal = math::inverse(getBoundScene(iState)->getWorldTransform(*entity)());
	points[static_cast<size_t>(index - 1)].position = worldPoint(toLocal, position);
	curve.setPoints(std::move(points));
	lua_pushboolean(iState, 1);
	return 1;
}

auto followerOf(lua_State* iState) -> scene::component::SplineFollower* {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::SplineFollower>())
		return &entity->getComponent<scene::component::SplineFollower>();
	return nullptr;
}

auto luaSplineGetDistance(lua_State* iState) -> int {
	const auto* follower = followerOf(iState);
	if (follower == nullptr)
		return 0;
	lua_pushnumber(iState,
				   static_cast<lua_Number>(follower->m_started ? follower->m_distance : follower->startDistance));
	return 1;
}

auto luaSplineSetDistance(lua_State* iState) -> int {
	const auto distance = static_cast<float>(luaL_checknumber(iState, 2));
	auto* follower = followerOf(iState);
	if (follower == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	follower->m_distance = distance;
	follower->m_travelled = 0.f;
	follower->m_started = true;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaSplineIsWaiting(lua_State* iState) -> int {
	const auto* follower = followerOf(iState);
	if (follower == nullptr)
		return 0;
	lua_pushboolean(iState, follower->isWaiting() ? 1 : 0);
	return 1;
}

auto luaSplineGetSpeed(lua_State* iState) -> int {
	const auto* follower = followerOf(iState);
	if (follower == nullptr)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(follower->speed));
	return 1;
}

auto luaSplineSetSpeed(lua_State* iState) -> int {
	const auto speed = static_cast<float>(luaL_checknumber(iState, 2));
	auto* follower = followerOf(iState);
	if (follower == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	follower->speed = speed;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaSplineSetLane(lua_State* iState) -> int {
	const char* lane = luaL_checkstring(iState, 2);
	auto* follower = followerOf(iState);
	if (follower == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	follower->lane = lane;
	lua_pushboolean(iState, 1);
	return 1;
}

auto polylineOf(lua_State* iState) -> scene::component::Polyline* {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Polyline>())
		return nullptr;
	return &entity->getComponent<scene::component::Polyline>();
}

// Point count asked by a script, within the limit of a line.
auto checkPointCount(lua_State* iState, const int iArg) -> size_t {
	const auto count = checkInteger(iState, iArg);
	return static_cast<size_t>(std::clamp<int64_t>(count, 0, scene::component::Polyline::g_maxPoints));
}

auto luaPolylineSetPoints(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	auto* line = polylineOf(iState);
	if (line == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const size_t count =
			std::min<size_t>(static_cast<size_t>(lua_objlen(iState, 2)) / 3, scene::component::Polyline::g_maxPoints);
	// The vector keeps its capacity: a line rewritten each frame at the same length allocates nothing.
	line->points.resize(count);
	for (size_t index = 0; index < count; ++index) {
		auto& point = line->points[index];
		for (int axis = 0; axis < 3; ++axis) {
			lua_rawgeti(iState, 2, static_cast<int>(index * 3) + axis + 1);
			point[static_cast<size_t>(axis)] = lua_tonumber(iState, -1);
			lua_pop(iState, 1);
		}
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPolylineSetPoint(lua_State* iState) -> int {
	const auto index = checkInteger(iState, 2);
	const math::vec3d point{luaL_checknumber(iState, 3), luaL_checknumber(iState, 4), luaL_checknumber(iState, 5)};
	auto* line = polylineOf(iState);
	// An index one past the end appends a point.
	if (line == nullptr || index < 1 || static_cast<size_t>(index) > line->points.size() + 1 ||
		static_cast<size_t>(index) > scene::component::Polyline::g_maxPoints) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	if (static_cast<size_t>(index) == line->points.size() + 1)
		line->points.push_back(point);
	else
		line->points[static_cast<size_t>(index) - 1] = point;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPolylineGetPoint(lua_State* iState) -> int {
	const auto index = checkInteger(iState, 2);
	const auto* line = polylineOf(iState);
	if (line == nullptr || index < 1 || static_cast<size_t>(index) > line->points.size())
		return 0;
	const auto& point = line->points[static_cast<size_t>(index) - 1];
	lua_pushnumber(iState, point.x());
	lua_pushnumber(iState, point.y());
	lua_pushnumber(iState, point.z());
	return 3;
}

auto luaPolylineGetCount(lua_State* iState) -> int {
	const auto* line = polylineOf(iState);
	if (line == nullptr)
		return 0;
	pushInteger(iState, static_cast<int64_t>(line->points.size()));
	return 1;
}

auto luaPolylineSetCount(lua_State* iState) -> int {
	const auto count = checkPointCount(iState, 2);
	auto* line = polylineOf(iState);
	if (line == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	// New points repeat the last one (the origin of an empty line) until the script places them.
	const math::vec3d fill = line->points.empty() ? math::vec3d{0.0, 0.0, 0.0} : line->points.back();
	line->points.resize(count, fill);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPolylineSetColor(lua_State* iState) -> int {
	const math::vec4 color{
			static_cast<float>(luaL_checknumber(iState, 2)), static_cast<float>(luaL_checknumber(iState, 3)),
			static_cast<float>(luaL_checknumber(iState, 4)), static_cast<float>(luaL_optnumber(iState, 5, 1.0))};
	auto* line = polylineOf(iState);
	if (line != nullptr)
		line->color = color;
	lua_pushboolean(iState, line != nullptr ? 1 : 0);
	return 1;
}

auto luaPolylineSetWidth(lua_State* iState) -> int {
	const auto width = static_cast<float>(luaL_checknumber(iState, 2));
	const bool screen = lua_toboolean(iState, 3) != 0;
	auto* line = polylineOf(iState);
	if (line != nullptr) {
		line->width = std::max(width, 0.f);
		line->screenWidth = screen;
	}
	lua_pushboolean(iState, line != nullptr ? 1 : 0);
	return 1;
}

auto luaPolylineSetClosed(lua_State* iState) -> int {
	const bool closed = lua_toboolean(iState, 2) != 0;
	auto* line = polylineOf(iState);
	if (line != nullptr)
		line->closed = closed;
	lua_pushboolean(iState, line != nullptr ? 1 : 0);
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendAnimationBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "animator", .name = "set_float", .function = guarded<luaAnimatorSetFloat>,
		 .description = "Set a number parameter of the entity's `Animator` state machine; false when it has no such parameter.",
		 .params = {entityId, {"name", String}, {"value", Number}}, .returns = {{"done", Boolean}}},
		{.table = "animator", .name = "set_bool", .function = guarded<luaAnimatorSetBool>,
		 .description = "Set a flag parameter of the entity's `Animator` state machine; false when it has no such parameter.",
		 .params = {entityId, {"name", String}, {"value", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "animator", .name = "trigger", .function = guarded<luaAnimatorTrigger>,
		 .description = "Fire a trigger parameter of the entity's `Animator`: it stays set until a transition uses it.",
		 .params = {entityId, {"name", String}}, .returns = {{"done", Boolean}}},
		{.table = "animator", .name = "get_parameter", .function = guarded<luaAnimatorGetParameter>,
		 .description = "Value of a parameter of the entity's `Animator` (1 or 0 for a flag); nothing when it has none.",
		 .params = {entityId, {"name", String}}, .returns = {{"value", Number}}},
		{.table = "animator", .name = "get_state", .function = guarded<luaAnimatorGetState>,
		 .description = "Name of the current state of the entity's `Animator`; nothing before its first frame.",
		 .params = {entityId}, .returns = {{"state", String}}},
		{.table = "animator", .name = "play", .function = guarded<luaAnimatorPlay>,
		 .description = "Cross-fade the entity's `Animator` to a state, whatever the transitions, in `fade` seconds (0.2 by default).",
		 .params = {entityId, {"state", String}, {"fade", Number, true}}, .returns = {{"done", Boolean}}},
		{.table = "animator", .name = "set_playing", .function = guarded<luaAnimatorSetPlaying>,
		 .description = "Run or hold the entity's `Animator` (held, the mesh keeps its pose); false when it has none.",
		 .params = {entityId, {"playing", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "socket", .name = "attach", .function = guarded<luaSocketAttach>,
		 .description = "Snap the entity on a socket of `owner`: it becomes its child and follows the socket (and its bone); false when the owner has no such socket.",
		 .params = {entityId, {"owner", Entity}, {"socket", String}}, .returns = {{"done", Boolean}}},
		{.table = "socket", .name = "detach", .function = guarded<luaSocketDetach>,
		 .description = "Release the entity from its socket: it keeps its parent and stays where it is; false when it was attached to none.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "socket", .name = "get_position", .function = guarded<luaSocketGetPosition>,
		 .description = "World position of a socket of the entity, following its bone; nothing when it has no such socket.",
		 .params = {entityId, {"socket", String}}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "polyline", .name = "set_points", .function = guarded<luaPolylineSetPoints>,
		 .description = "Replace the points of the entity's `Polyline` by a flat list `{x1, y1, z1, x2, ...}` (world "
						"positions in double precision, or local ones in `Local` space); a list reused each frame "
						"allocates nothing. False when the entity has no polyline.",
		 .params = {entityId, {"coordinates", Table}}, .returns = {{"done", Boolean}}, .experimental = true},
		{.table = "polyline", .name = "set_point", .function = guarded<luaPolylineSetPoint>,
		 .description = "Move point `index` (from 1) of the entity's `Polyline`; one past the last appends it. False "
						"for an index out of the line or an entity without polyline.",
		 .params = {entityId, {"index", Integer}, {"x", Number}, {"y", Number}, {"z", Number}},
		 .returns = {{"done", Boolean}}, .experimental = true},
		{.table = "polyline", .name = "get_point", .function = guarded<luaPolylineGetPoint>,
		 .description = "Position of point `index` (from 1) of the entity's `Polyline`; nothing out of the line.",
		 .params = {entityId, {"index", Integer}}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}, .experimental = true},
		{.table = "polyline", .name = "get_count", .function = guarded<luaPolylineGetCount>,
		 .description = "Number of points of the entity's `Polyline`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"count", Integer}}, .experimental = true},
		{.table = "polyline", .name = "set_count", .function = guarded<luaPolylineSetCount>,
		 .description = "Cut or extend the entity's `Polyline` to `count` points (new ones repeat the last point), "
						"to fill it with `set_point`; false when it has none.",
		 .params = {entityId, {"count", Integer}}, .returns = {{"done", Boolean}}, .experimental = true},
		{.table = "polyline", .name = "set_color", .function = guarded<luaPolylineSetColor>,
		 .description = "Colour of the entity's `Polyline`, sRGB, alpha 1 by default; false when it has none.",
		 .params = {entityId, {"r", Number}, {"g", Number}, {"b", Number}, {"a", Number, true}},
		 .returns = {{"done", Boolean}}, .experimental = true},
		{.table = "polyline", .name = "set_width", .function = guarded<luaPolylineSetWidth>,
		 .description = "Width of the entity's `Polyline`: world units, or pixels kept on screen when `screen` is "
						"true; false when it has none.",
		 .params = {entityId, {"width", Number}, {"screen", Boolean, true}}, .returns = {{"done", Boolean}}, .experimental = true},
		{.table = "polyline", .name = "set_closed", .function = guarded<luaPolylineSetClosed>,
		 .description = "Whether the last point of the entity's `Polyline` joins the first one; false when it has none.",
		 .params = {entityId, {"closed", Boolean}}, .returns = {{"done", Boolean}}, .experimental = true},
		{.table = "spline", .name = "get_length", .function = guarded<luaSplineGetLength>,
		 .description = "Length of the entity's `Spline`, in the units of the entity; nothing when it has none.",
		 .params = {entityId}, .returns = {{"length", Number}}},
		{.table = "spline", .name = "sample", .function = guarded<luaSplineSample>,
		 .description = "World position at a distance along the entity's `Spline` (clamped when open, wrapped when closed), in a lane when named; nothing when it has none.",
		 .params = {entityId, {"distance", Number}, {"lane", String, true}}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "spline", .name = "get_tangent", .function = guarded<luaSplineGetTangent>,
		 .description = "World unit direction of the entity's `Spline` at a distance along it; nothing when it has none.",
		 .params = {entityId, {"distance", Number}}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "spline", .name = "get_nearest", .function = guarded<luaSplineGetNearest>,
		 .description = "Distance along the entity's `Spline` of its point nearest to a world position; nothing when it has none.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}}, .returns = {{"distance", Number}}},
		{.table = "spline", .name = "get_point_count", .function = guarded<luaSplineGetPointCount>,
		 .description = "Number of control points of the entity's `Spline`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"count", Integer}}},
		{.table = "spline", .name = "get_point", .function = guarded<luaSplineGetPoint>,
		 .description = "World position of a control point of the entity's `Spline`, from 1; nothing when it has no such point.",
		 .params = {entityId, {"index", Integer}}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "spline", .name = "set_point", .function = guarded<luaSplineSetPoint>,
		 .description = "Move a control point of the entity's `Spline` (from 1) to a world position; false when it has no such point.",
		 .params = {entityId, {"index", Integer}, {"x", Number}, {"y", Number}, {"z", Number}}, .returns = {{"done", Boolean}}},
		{.table = "spline", .name = "get_distance", .function = guarded<luaSplineGetDistance>,
		 .description = "Distance along its spline of the entity's `SplineFollower`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"distance", Number}}},
		{.table = "spline", .name = "set_distance", .function = guarded<luaSplineSetDistance>,
		 .description = "Put the entity's `SplineFollower` at a distance along its spline (placed at the next frame); false when it has none.",
		 .params = {entityId, {"distance", Number}}, .returns = {{"done", Boolean}}},
		{.table = "spline", .name = "get_speed", .function = guarded<luaSplineGetSpeed>,
		 .description = "Speed of the entity's `SplineFollower`, in units of the spline per second; nothing when it has none.",
		 .params = {entityId}, .returns = {{"speed", Number}}},
		{.table = "spline", .name = "set_speed", .function = guarded<luaSplineSetSpeed>,
		 .description = "Set the speed of the entity's `SplineFollower` (negative goes backwards); false when it has none.",
		 .params = {entityId, {"speed", Number}}, .returns = {{"done", Boolean}}},
		{.table = "spline", .name = "is_waiting", .function = guarded<luaSplineIsWaiting>,
		 .description = "Whether the entity's `SplineFollower` waits at one of its stops; nothing when it has none.",
		 .params = {entityId}, .returns = {{"waiting", Boolean}}},
		{.table = "spline", .name = "set_lane", .function = guarded<luaSplineSetLane>,
		 .description = "Move the entity's `SplineFollower` to a lane of its spline (empty: the curve itself); false when it has none.",
		 .params = {entityId, {"lane", String}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_spline_follower_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::SplineFollower>>,
		 .description = "Switch the entity's `SplineFollower` on or off (it stays where it is while off); false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_spline_follower_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::SplineFollower>>,
		 .description = "Whether the entity's `SplineFollower` moves it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
