/**
 * @file LuaEventBindings.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "LuaBindingHelpers.h"
#include "LuaEvents.h"
#include "core/Macros.h"
#include "core/external/lua.h"
#include "scene/Scene.h"
#include "script/EventBus.h"
#include "script/LuaEngine.h"
#include "script/LuaValues.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::script {

using namespace detail;

namespace {

// Registry table of the message handlers of a state: token to function.
constexpr const char* g_EventHandlersKey = "__owl_events";
// Deepest nesting of tables in a payload.
constexpr int g_MaxPayloadDepth = 32;

// The registry table of the handlers, created on first use, pushed on the stack.
void pushHandlerTable(lua_State* iState) {
	if (lua_getfield(iState, LUA_REGISTRYINDEX, g_EventHandlersKey) == LUA_TTABLE)
		return;
	lua_pop(iState, 1);
	lua_newtable(iState);
	lua_pushvalue(iState, -1);
	lua_setfield(iState, LUA_REGISTRYINDEX, g_EventHandlersKey);
}

void forgetHandler(lua_State* iState, const uint64_t iToken) {
	pushHandlerTable(iState);
	lua_pushnumber(iState, static_cast<lua_Number>(iToken));
	lua_pushnil(iState);
	lua_rawset(iState, -3);
	lua_pop(iState, 1);
}

// Copier of a Lua value into a payload, refusing what a plain message cannot carry.
class PayloadReader final {
public:
	explicit PayloadReader(lua_State* iState) : m_state{iState} {}

	// NOLINTNEXTLINE(misc-no-recursion) a table reads its values: bounded by g_MaxPayloadDepth
	auto read(const int iIndex, const int iDepth, std::string& oError) -> std::optional<EventValue> {
		if (++m_count > EventBus::maxPayloadValues) {
			oError = std::format("the payload holds more than {} values", EventBus::maxPayloadValues);
			return std::nullopt;
		}
		switch (lua_type(m_state, iIndex)) {
			case LUA_TNIL:
				return EventValue{};
			case LUA_TBOOLEAN:
				return EventValue::makeBoolean(lua_toboolean(m_state, iIndex) != 0);
			case LUA_TNUMBER:
				return EventValue::makeNumber(lua_tonumber(m_state, iIndex));
			case LUA_TSTRING:
				{
					size_t size = 0;
					const char* text = lua_tolstring(m_state, iIndex, &size);
					return EventValue::makeString({text, size});
				}
			case LUA_TTABLE:
				return readTable(iIndex, iDepth, oError);
			default:
				oError = std::format("a {} cannot be sent", luaL_typename(m_state, iIndex));
				return std::nullopt;
		}
	}

private:
	// NOLINTNEXTLINE(misc-no-recursion) bounded by g_MaxPayloadDepth
	auto readTable(const int iIndex, const int iDepth, std::string& oError) -> std::optional<EventValue> {
		if (iDepth >= g_MaxPayloadDepth) {
			oError = std::format("the payload nests more than {} tables", g_MaxPayloadDepth);
			return std::nullopt;
		}
		const void* table = lua_topointer(m_state, iIndex);
		if (std::ranges::find(m_open, table) != m_open.end()) {
			oError = "a table holds itself";
			return std::nullopt;
		}
		m_open.push_back(table);
		lua_checkstack(m_state, 3);
		const int index = lua_absindex(m_state, iIndex);
		EventValue value = EventValue::makeTable();
		lua_pushnil(m_state);
		while (lua_next(m_state, index) != 0) {
			const int keyType = lua_type(m_state, -2);
			if (keyType != LUA_TSTRING && keyType != LUA_TNUMBER && keyType != LUA_TBOOLEAN) {
				oError = std::format("a {} key cannot be sent", luaL_typename(m_state, -2));
				lua_pop(m_state, 2);
				return std::nullopt;
			}
			auto key = read(-2, iDepth + 1, oError);
			auto field = key ? read(-1, iDepth + 1, oError) : std::nullopt;
			if (!field) {
				if (key && key->kind == EventValue::Kind::String)
					oError = std::format("field '{}': {}", key->text, oError);
				lua_pop(m_state, 2);
				return std::nullopt;
			}
			value.keys.push_back(std::move(*key));
			value.values.push_back(std::move(*field));
			lua_pop(m_state, 1);
		}
		m_open.pop_back();
		return value;
	}

	lua_State* m_state;
	std::vector<const void*> m_open;
	size_t m_count{0};
};

// The bus of the state: the one of its bound scene, else one of its own.
auto busOf(lua_State* iState) -> EventBus& {
	const auto* engine = LuaEngine::fromState(iState);
	if (auto* scene = getBoundScene(iState); scene != nullptr)
		engine->setEventBus(scene->getEvents());
	else if (engine->getEventBus() == nullptr)
		engine->setEventBus(mkShared<EventBus>());
	return *engine->getEventBus();
}

auto luaEventsOn(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	luaL_checktype(iState, 2, LUA_TFUNCTION);
	auto& bus = busOf(iState);
	const auto* engine = LuaEngine::fromState(iState);
	const uint64_t token = bus.on(
			name,
			[engine](const uint64_t iToken, const std::string& iName, const EventValue& iPayload) -> void {
				std::ignore = engine->deliverEvent(iToken, iName, iPayload);
			},
			engine);
	pushHandlerTable(iState);
	lua_pushnumber(iState, static_cast<lua_Number>(token));
	lua_pushvalue(iState, 2);
	lua_rawset(iState, -3);
	lua_pop(iState, 1);
	pushInteger(iState, static_cast<int64_t>(token));
	return 1;
}

auto luaEventsOff(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	auto& bus = busOf(iState);
	const auto* engine = LuaEngine::fromState(iState);
	size_t removed = 0;
	if (lua_type(iState, 2) == LUA_TNUMBER) {
		const auto token = static_cast<uint64_t>(toInteger(iState, 2));
		const auto tokens = bus.getTokens(engine, name);
		if (std::ranges::find(tokens, token) != tokens.end() && bus.off(token)) {
			forgetHandler(iState, token);
			removed = 1;
		}
	} else {
		luaL_checktype(iState, 2, LUA_TFUNCTION);
		for (const auto token: bus.getTokens(engine, name)) {
			if (!pushEventHandler(iState, token))
				continue;
			const bool same = lua_rawequal(iState, -1, 2) != 0;
			lua_pop(iState, 1);
			if (same && bus.off(token)) {
				forgetHandler(iState, token);
				++removed;
			}
		}
	}
	lua_pushboolean(iState, removed > 0 ? 1 : 0);
	return 1;
}

auto luaEventsEmit(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	std::string error;
	std::optional<EventValue> payload;
	if (lua_isnoneornil(iState, 2))
		payload = EventValue::makeTable();
	else
		payload = readEventValue(iState, 2, error);
	if (!payload) {
		OWL_CORE_WARN("Events: Message '{}' not sent, {}. Fix: send plain data, an entity by its id.", name, error)
		lua_pushboolean(iState, 0);
		return 1;
	}
	lua_pushboolean(iState, busOf(iState).emit(name, std::move(*payload)) ? 1 : 0);
	return 1;
}

auto luaEventsCount(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	pushInteger(iState, static_cast<int64_t>(busOf(iState).getHandlerCount(name)));
	return 1;
}

}// namespace

// NOLINTNEXTLINE(misc-no-recursion) as deep as the payload tables, bounded by their depth
void pushEventValue(lua_State* iState, const EventValue& iValue) {
	lua_checkstack(iState, 3);
	switch (iValue.kind) {
		case EventValue::Kind::Nil:
			lua_pushnil(iState);
			return;
		case EventValue::Kind::Boolean:
			lua_pushboolean(iState, iValue.boolean ? 1 : 0);
			return;
		case EventValue::Kind::Number:
			lua_pushnumber(iState, iValue.number);
			return;
		case EventValue::Kind::String:
			lua_pushlstring(iState, iValue.text.data(), iValue.text.size());
			return;
		case EventValue::Kind::Table:
			lua_createtable(iState, 0, static_cast<int>(iValue.keys.size()));
			for (size_t index = 0; index < iValue.keys.size() && index < iValue.values.size(); ++index) {
				if (iValue.keys[index].kind == EventValue::Kind::Nil ||
					iValue.keys[index].kind == EventValue::Kind::Table)
					continue;
				pushEventValue(iState, iValue.keys[index]);
				pushEventValue(iState, iValue.values[index]);
				lua_rawset(iState, -3);
			}
			return;
	}
}

auto readEventValue(lua_State* iState, const int iIndex, std::string& oError) -> std::optional<EventValue> {
	PayloadReader reader{iState};
	return reader.read(lua_absindex(iState, iIndex), 0, oError);
}

auto pushEventHandler(lua_State* iState, const uint64_t iToken) -> bool {
	pushHandlerTable(iState);
	lua_pushnumber(iState, static_cast<lua_Number>(iToken));
	lua_rawget(iState, -2);
	lua_remove(iState, -2);
	if (lua_isfunction(iState, -1))
		return true;
	lua_pop(iState, 1);
	return false;
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendEventBindings(std::vector<LuaBinding>& ioBindings) {
	using enum LuaType;
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "events", .name = "on", .function = guarded<luaEventsOn>,
		 .description = "Call a function for each message of a name any script of the scene sends: "
						"`handler(payload, name)`, the payload a copy. Handlers run in the order they were added.",
		 .params = {{"name", String}, {"handler", Any}}, .returns = {{"token", Integer}}},
		{.table = "events", .name = "off", .function = guarded<luaEventsOff>,
		 .description = "Remove the handlers of a name this script added, by the function given to `events.on` or "
						"by its token; false when none was removed.",
		 .params = {{"name", String}, {"handler_or_token", Any}}, .returns = {{"removed", Boolean}}},
		{.table = "events", .name = "emit", .function = blocking<luaEventsEmit>,
		 .description = "Send a message to the handlers of its name in every script of the scene, its own included. "
						"The payload (nil, a boolean, a number, a string or a table of them, nested) is copied to each "
						"script; a function or a userdata in it refuses the message with a warning. Sent from a "
						"handler, the message is queued until the current one is delivered; false when refused or "
						"dropped.",
		 .params = {{"name", String}, {"payload", Any, true}}, .returns = {{"sent", Boolean}}},
		{.table = "events", .name = "count", .function = guarded<luaEventsCount>,
		 .description = "Number of handlers of a name in every script of the scene.",
		 .params = {{"name", String}}, .returns = {{"count", Integer}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
