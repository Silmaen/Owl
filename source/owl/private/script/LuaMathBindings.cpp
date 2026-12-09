/**
 * @file LuaMathBindings.cpp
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
// The `lua` stream of the bound scene, else a stream kept in the registry of a state bound to no scene.
auto luaRandomStream(lua_State* iState) -> math::RandomStream& {
	if (auto* activeScene = getBoundScene(iState); activeScene != nullptr)
		return activeScene->getRandomStream("lua");
	static char key = 0;
	if (lua_rawgetp(iState, LUA_REGISTRYINDEX, &key) != LUA_TUSERDATA) {
		lua_pop(iState, 1);
		std::construct_at(static_cast<math::RandomStream*>(lua_newuserdata(iState, sizeof(math::RandomStream))), 0,
						  "lua");
		lua_pushvalue(iState, -1);
		lua_rawsetp(iState, LUA_REGISTRYINDEX, &key);
	}
	auto* stream = static_cast<math::RandomStream*>(lua_touserdata(iState, -1));
	lua_pop(iState, 1);
	return *stream;
}

auto luaMathRandom(lua_State* iState) -> int {
	auto& stream = luaRandomStream(iState);
	int64_t low = 1;
	int64_t high = 0;
	switch (lua_gettop(iState)) {
		case 0:
			lua_pushnumber(iState, static_cast<lua_Number>(stream.nextDouble()));
			return 1;
		case 1:
			high = checkInteger(iState, 1);
			if (high == 0) {
				pushInteger(iState, static_cast<int64_t>(stream.nextU64()));
				return 1;
			}
			break;
		case 2:
			low = checkInteger(iState, 1);
			high = checkInteger(iState, 2);
			break;
		default:
			luaL_error(iState, "wrong number of arguments");
	}
	luaL_argcheck(iState, low <= high, lua_gettop(iState), "interval is empty");
	pushInteger(iState, static_cast<int64_t>(stream.nextInt(low, high)));
	return 1;
}

auto luaMathRandomSeed(lua_State* iState) -> int {
	auto& stream = luaRandomStream(iState);
	if (lua_isnoneornil(iState, 1)) {
		const auto* activeScene = getBoundScene(iState);
		stream = math::RandomStream{activeScene != nullptr ? activeScene->getRandomSeed() : 0, "lua"};
		return 0;
	}
	const auto seed = isInteger(iState, 1) ? toInteger(iState, 1) : static_cast<int64_t>(luaL_checknumber(iState, 1));
	stream.reseed(static_cast<uint64_t>(seed));
	return 0;
}

template<auto Function>
auto luaMathUnary(lua_State* iState) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(Function(static_cast<double>(luaL_checknumber(iState, 1)))));
	return 1;
}

auto luaMathAtan(lua_State* iState) -> int {
	const auto y = static_cast<double>(luaL_checknumber(iState, 1));
	const auto x = static_cast<double>(luaL_optnumber(iState, 2, 1.0));
	lua_pushnumber(iState, static_cast<lua_Number>(math::atan2(y, x)));
	return 1;
}

auto luaMathLog(lua_State* iState) -> int {
	const auto x = static_cast<double>(luaL_checknumber(iState, 1));
	if (lua_isnoneornil(iState, 2)) {
		lua_pushnumber(iState, static_cast<lua_Number>(math::log(x)));
		return 1;
	}
	const auto base = static_cast<double>(luaL_checknumber(iState, 2));
	lua_pushnumber(iState, static_cast<lua_Number>(math::log(x) / math::log(base)));
	return 1;
}

auto luaMathPow(lua_State* iState) -> int {
	const auto x = static_cast<double>(luaL_checknumber(iState, 1));
	const auto y = static_cast<double>(luaL_checknumber(iState, 2));
	lua_pushnumber(iState, static_cast<lua_Number>(math::pow(x, y)));
	return 1;
}

// A table key that sorts the same on every run: a boolean, a number or a string.
struct SortableKey {
	int type = LUA_TNIL;
	bool isInteger = false;
	int64_t integer = 0;
	lua_Number number = 0;
	std::string text;
	bool boolean = false;
};

auto isBefore(const SortableKey& iLeft, const SortableKey& iRight) -> bool {
	if (iLeft.type != iRight.type)
		return iLeft.type < iRight.type;
	switch (iLeft.type) {
		case LUA_TBOOLEAN:
			return !iLeft.boolean && iRight.boolean;
		case LUA_TNUMBER:
			if (iLeft.isInteger && iRight.isInteger)
				return iLeft.integer < iRight.integer;
			if (iLeft.number < iRight.number || iRight.number < iLeft.number)
				return iLeft.number < iRight.number;
			return iLeft.isInteger && !iRight.isInteger;
		default:
			return iLeft.text < iRight.text;
	}
}

auto luaTableSortedKeys(lua_State* iState) -> int {
	luaL_checktype(iState, 1, LUA_TTABLE);
	lua_pushnil(iState);
	while (lua_next(iState, 1) != 0) {
		lua_pop(iState, 1);
		if (const int type = lua_type(iState, -1); type != LUA_TBOOLEAN && type != LUA_TNUMBER && type != LUA_TSTRING)
			luaL_error(iState, "sorted_keys: a %s key has no stable order", luaL_typename(iState, -1));
	}
	std::vector<SortableKey> keys;
	lua_pushnil(iState);
	while (lua_next(iState, 1) != 0) {
		lua_pop(iState, 1);
		SortableKey& key = keys.emplace_back();
		key.type = lua_type(iState, -1);
		if (key.type == LUA_TBOOLEAN) {
			key.boolean = lua_toboolean(iState, -1) != 0;
		} else if (key.type == LUA_TNUMBER) {
			key.isInteger = isInteger(iState, -1);
			key.integer = key.isInteger ? toInteger(iState, -1) : 0;
			key.number = lua_tonumber(iState, -1);
		} else {
			size_t length = 0;
			const char* chars = lua_tolstring(iState, -1, &length);
			key.text.assign(chars, length);
		}
	}
	std::ranges::sort(keys, isBefore);
	lua_createtable(iState, static_cast<int>(keys.size()), 0);
	int64_t index = 0;
	for (const auto& key: keys) {
		if (key.type == LUA_TBOOLEAN)
			lua_pushboolean(iState, key.boolean ? 1 : 0);
		else if (key.type == LUA_TNUMBER && key.isInteger)
			pushInteger(iState, key.integer);
		else if (key.type == LUA_TNUMBER)
			lua_pushnumber(iState, key.number);
		else
			lua_pushlstring(iState, key.text.data(), key.text.size());
		lua_rawseti(iState, -2, static_cast<int>(++index));
	}
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendMathBindings(std::vector<LuaBinding>& ioBindings) {
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "math", .name = "random", .function = guarded<luaMathRandom>,
		 .description = "Random value of the `lua` stream of the scene, the same on every run of the same seed: a "
						"number in [0, 1) without argument, an integer in [1, m] or [m, n], 64 random bits for 0.",
		 .params = {{"m", Integer, true}, {"n", Integer, true}}, .returns = {{"value", Number}}},
		{.table = "math", .name = "randomseed", .function = guarded<luaMathRandomSeed>,
		 .description = "Restart the `lua` stream from a seed, or from the seed of the scene without argument.",
		 .params = {{"seed", Integer, true}}},
		{.table = "math", .name = "sin", .function = guarded<luaMathUnary<static_cast<double (*)(double)>(math::sin)>>,
		 .description = "Sine of an angle in radians, the same bits on every target.", .params = {{"x", Number}},
		 .returns = {{"value", Number}}},
		{.table = "math", .name = "cos", .function = guarded<luaMathUnary<static_cast<double (*)(double)>(math::cos)>>,
		 .description = "Cosine of an angle in radians, the same bits on every target.", .params = {{"x", Number}},
		 .returns = {{"value", Number}}},
		{.table = "math", .name = "tan", .function = guarded<luaMathUnary<static_cast<double (*)(double)>(math::tan)>>,
		 .description = "Tangent of an angle in radians, the same bits on every target.", .params = {{"x", Number}},
		 .returns = {{"value", Number}}},
		{.table = "math", .name = "asin", .function = guarded<luaMathUnary<static_cast<double (*)(double)>(math::asin)>>,
		 .description = "Arc sine in radians, the same bits on every target.", .params = {{"x", Number}},
		 .returns = {{"angle", Number}}},
		{.table = "math", .name = "acos", .function = guarded<luaMathUnary<static_cast<double (*)(double)>(math::acos)>>,
		 .description = "Arc cosine in radians, the same bits on every target.", .params = {{"x", Number}},
		 .returns = {{"angle", Number}}},
		{.table = "math", .name = "atan", .function = guarded<luaMathAtan>,
		 .description = "Arc tangent of y / x in radians, in the quadrant of (x, y) (x is 1 when omitted), the same bits "
						"on every target.",
		 .params = {{"y", Number}, {"x", Number, true}}, .returns = {{"angle", Number}}},
		{.table = "math", .name = "exp", .function = guarded<luaMathUnary<static_cast<double (*)(double)>(math::exp)>>,
		 .description = "e to the power x, the same bits on every target.", .params = {{"x", Number}},
		 .returns = {{"value", Number}}},
		{.table = "math", .name = "log", .function = guarded<luaMathLog>,
		 .description = "Logarithm of x, natural or in a base, the same bits on every target.",
		 .params = {{"x", Number}, {"base", Number, true}}, .returns = {{"value", Number}}},
		{.table = "math", .name = "pow", .function = guarded<luaMathPow>,
		 .description = "x to the power y, the same bits on every target, unlike the `^` operator which uses the "
						"platform's maths.",
		 .params = {{"x", Number}, {"y", Number}}, .returns = {{"value", Number}}},
		{.table = "table", .name = "sorted_keys", .function = guarded<luaTableSortedKeys>,
		 .description = "Keys of a table in a fixed order (booleans, then numbers ascending, then strings bytewise), the "
						"same on every run whatever the insertion history: `for _, k in ipairs(table.sorted_keys(t))`. "
						"A key that is a table, a function or a userdata raises an error.",
		 .params = {{"t", Table}}, .returns = {{"keys", Table}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
