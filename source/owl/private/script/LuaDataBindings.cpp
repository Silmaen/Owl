/**
 * @file LuaDataBindings.cpp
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
#include "data/sequence/SequenceLibrary.h"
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
auto tableOf(lua_State* iState, const char* iPath) -> shared<const data::table::DataTable> {
	auto* context = contextOf(iState);
	return context != nullptr ? context->getDataTables().get(iPath) : nullptr;
}

void pushCell(lua_State* iState, const data::table::CellValue& iValue) {
	if (const auto* integer = std::get_if<int64_t>(&iValue); integer != nullptr)
		pushInteger(iState, static_cast<int64_t>(*integer));
	else if (const auto* number = std::get_if<double>(&iValue); number != nullptr)
		lua_pushnumber(iState, static_cast<lua_Number>(*number));
	else if (const auto* flag = std::get_if<bool>(&iValue); flag != nullptr)
		lua_pushboolean(iState, *flag ? 1 : 0);
	else
		lua_pushstring(iState, std::get<std::string>(iValue).c_str());
}

auto luaDataTableGet(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const char* row = luaL_checkstring(iState, 2);
	const char* column = luaL_checkstring(iState, 3);
	const auto table = tableOf(iState, path);
	const auto* cell = table ? table->getCell(row, column) : nullptr;
	if (cell == nullptr)
		return 0;
	pushCell(iState, *cell);
	return 1;
}

auto luaDataTableGetRow(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const char* key = luaL_checkstring(iState, 2);
	const auto table = tableOf(iState, path);
	const auto row = table ? table->findRow(key) : std::nullopt;
	if (!row)
		return 0;
	lua_newtable(iState);
	for (size_t column = 0; column < table->columns.size(); ++column) {
		pushCell(iState, table->rows[*row].cells[column]);
		lua_setfield(iState, -2, table->columns[column].name.c_str());
	}
	return 1;
}

auto luaDataTableGetKeys(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const auto table = tableOf(iState, path);
	if (!table)
		return 0;
	lua_newtable(iState);
	for (size_t index = 0; index < table->rows.size(); ++index) {
		lua_pushstring(iState, table->rows[index].key.c_str());
		lua_rawseti(iState, -2, static_cast<int>(index) + 1);
	}
	return 1;
}

auto luaDataTableGetColumns(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const auto table = tableOf(iState, path);
	if (!table)
		return 0;
	lua_newtable(iState);
	for (size_t index = 0; index < table->columns.size(); ++index) {
		lua_pushstring(iState, table->columns[index].name.c_str());
		lua_rawseti(iState, -2, static_cast<int>(index) + 1);
	}
	return 1;
}

auto luaDataTableGetCount(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const auto table = tableOf(iState, path);
	if (!table)
		return 0;
	pushInteger(iState, static_cast<int64_t>(table->rows.size()));
	return 1;
}

auto luaDataTableHasRow(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const char* key = luaL_checkstring(iState, 2);
	const auto table = tableOf(iState, path);
	lua_pushboolean(iState, table && table->findRow(key) ? 1 : 0);
	return 1;
}

auto luaDataTableResolve(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const char* row = luaL_checkstring(iState, 2);
	const char* column = luaL_checkstring(iState, 3);
	const auto table = tableOf(iState, path);
	const auto index = table ? table->findColumn(column) : std::nullopt;
	const auto* cell = table ? table->getCell(row, column) : nullptr;
	if (!index || cell == nullptr || table->columns[*index].type != data::table::ColumnType::Reference)
		return 0;
	const auto& target = table->columns[*index].table;
	lua_pushstring(iState, target.empty() ? path : target.c_str());
	lua_pushstring(iState, std::get<std::string>(*cell).c_str());
	return 2;
}

auto readLuaCell(lua_State* iState, const int iIndex) -> data::table::CellValue {
	if (lua_isboolean(iState, iIndex))
		return lua_toboolean(iState, iIndex) != 0;
	if (isInteger(iState, iIndex))
		return static_cast<int64_t>(toInteger(iState, iIndex));
	if (lua_isnumber(iState, iIndex) != 0)
		return static_cast<double>(lua_tonumber(iState, iIndex));
	const char* text = lua_tostring(iState, iIndex);
	return std::string{text != nullptr ? text : ""};
}

auto luaDataTableFind(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const char* column = luaL_checkstring(iState, 2);
	luaL_checkany(iState, 3);
	const auto value = readLuaCell(iState, 3);
	const auto table = tableOf(iState, path);
	const auto index = table ? table->findColumn(column) : std::nullopt;
	if (!index)
		return 0;
	const auto wanted = data::table::convertValue(value, table->columns[*index]);
	for (const auto& row: table->rows) {
		const bool same = data::table::isSameValue(row.cells[*index], wanted);
		if (same) {
			lua_pushstring(iState, row.key.c_str());
			return 1;
		}
	}
	return 0;
}

// A condition or an action of a dialogue: a global function of the script driving the conversation.
auto callDialogueHook(lua_State* iState, const std::string_view iName) -> bool {
	const std::string name{iName};
	lua_getglobal(iState, name.c_str());
	if (!lua_isfunction(iState, -1)) {
		lua_pop(iState, 1);
		OWL_CORE_WARN("Lua: Dialogue function '{}' is not defined by the script.", name)
		return false;
	}
	if (lua_pcall(iState, 0, 1, 0) != LUA_OK) {
		OWL_CORE_WARN("Lua: Dialogue function '{}' failed: {}.", name, lua_tostring(iState, -1))
		lua_pop(iState, 1);
		return false;
	}
	const bool result = lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
	return result;
}

auto dialogueHooksOf(lua_State* iState) -> data::dialogue::ConversationHooks {
	return {.condition = [iState](const std::string_view iName) -> bool { return callDialogueHook(iState, iName); },
			.action = [iState](const std::string_view iName) -> void {
				std::ignore = callDialogueHook(iState, iName);
			}};
}

auto dialoguesOf(lua_State* iState) -> data::dialogue::DialogueLibrary* {
	auto* context = contextOf(iState);
	return context != nullptr ? &context->getDialogues() : nullptr;
}

// A text in the language of the game: the translation of its key, else its own value.
void pushDialogueText(lua_State* iState, const data::dialogue::DialogueText& iText) {
	const auto* context = contextOf(iState);
	std::string_view value = iText.text;
	if (!iText.key.empty() && context != nullptr) {
		if (const auto translated = context->translate(iText.key); translated != iText.key || iText.text.empty())
			value = translated;
	}
	lua_pushlstring(iState, value.data(), value.size());
}

auto luaDialogueStart(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	auto* dialogues = dialoguesOf(iState);
	const auto id = dialogues != nullptr ? dialogues->start(path, dialogueHooksOf(iState)) : std::nullopt;
	if (!id)
		return 0;
	pushInteger(iState, static_cast<int64_t>(*id));
	return 1;
}

auto luaDialogueGetLine(lua_State* iState) -> int {
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	auto* dialogues = dialoguesOf(iState);
	const auto* conversation = dialogues != nullptr ? dialogues->find(id) : nullptr;
	if (conversation == nullptr)
		return 0;
	const auto& node = *conversation->getCurrent();
	lua_newtable(iState);
	lua_pushstring(iState, std::string{data::dialogue::getNodeKindName(node.kind)}.c_str());
	lua_setfield(iState, -2, "kind");
	pushDialogueText(iState, node.speaker);
	lua_setfield(iState, -2, "speaker");
	pushDialogueText(iState, node.text);
	lua_setfield(iState, -2, "text");
	lua_pushstring(iState, node.sound.c_str());
	lua_setfield(iState, -2, "sound");
	lua_newtable(iState);
	int64_t index = 1;
	for (const size_t option: conversation->getOfferedOptions()) {
		pushDialogueText(iState, node.options[option].text);
		lua_rawseti(iState, -2, static_cast<int>(index++));
	}
	lua_setfield(iState, -2, "choices");
	return 1;
}

auto luaDialogueNext(lua_State* iState) -> int {
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	auto* dialogues = dialoguesOf(iState);
	lua_pushboolean(iState, dialogues != nullptr && dialogues->advance(id, dialogueHooksOf(iState)) ? 1 : 0);
	return 1;
}

auto luaDialogueChoose(lua_State* iState) -> int {
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	const auto choice = checkInteger(iState, 2);
	auto* dialogues = dialoguesOf(iState);
	const bool running = dialogues != nullptr && choice >= 1 &&
						 dialogues->choose(id, static_cast<size_t>(choice - 1), dialogueHooksOf(iState));
	lua_pushboolean(iState, running ? 1 : 0);
	return 1;
}

auto luaDialogueIsRunning(lua_State* iState) -> int {
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	auto* dialogues = dialoguesOf(iState);
	lua_pushboolean(iState, dialogues != nullptr && dialogues->find(id) != nullptr ? 1 : 0);
	return 1;
}

auto luaDialogueStop(lua_State* iState) -> int {
	const auto id = static_cast<uint64_t>(checkInteger(iState, 1));
	if (auto* dialogues = dialoguesOf(iState); dialogues != nullptr)
		dialogues->stop(id);
	return 0;
}

auto sequencePlayerOf(const std::optional<scene::Entity>& iEntity) -> scene::component::SequencePlayer* {
	if (iEntity && iEntity->hasComponent<scene::component::SequencePlayer>())
		return &iEntity->getComponent<scene::component::SequencePlayer>();
	return nullptr;
}

auto luaSequencePlay(lua_State* iState) -> int {
	const auto from = static_cast<float>(luaL_optnumber(iState, 2, 0.0));
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && scene::playSequence(*entity, from) ? 1 : 0);
	return 1;
}

auto luaSequenceStop(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && scene::stopSequence(*entity) ? 1 : 0);
	return 1;
}

auto luaSequenceSeek(lua_State* iState) -> int {
	const auto time = static_cast<float>(luaL_checknumber(iState, 2));
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && scene::seekSequence(*entity, time) ? 1 : 0);
	return 1;
}

auto luaSequenceIsPlaying(lua_State* iState) -> int {
	const auto* player = sequencePlayerOf(findEntity(iState));
	if (player == nullptr)
		return 0;
	lua_pushboolean(iState, player->m_playing ? 1 : 0);
	return 1;
}

auto luaSequenceGetTime(lua_State* iState) -> int {
	const auto* player = sequencePlayerOf(findEntity(iState));
	if (player == nullptr)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(player->m_time));
	return 1;
}

auto luaSequenceGetDuration(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const auto* player = sequencePlayerOf(entity);
	if (player == nullptr)
		return 0;
	auto sequence = player->m_sequence;
	if (!sequence) {
		if (auto* context = contextOf(iState); context != nullptr && !player->sequence.empty())
			sequence = context->getSequences().get(player->sequence);
	}
	if (!sequence)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(sequence->duration));
	return 1;
}

auto luaSequenceSetSpeed(lua_State* iState) -> int {
	const auto speed = static_cast<float>(luaL_checknumber(iState, 2));
	auto* player = sequencePlayerOf(findEntity(iState));
	if (player != nullptr)
		player->speed = std::max(0.f, speed);
	lua_pushboolean(iState, player != nullptr ? 1 : 0);
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendDataBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "datatable", .name = "get", .function = guarded<luaDataTableGet>,
		 .description = "Cell of a `.owltable` by row key and column name: an integer, a number, a boolean or a string (an asset path, the row key of a reference); nothing when absent.",
		 .params = {{"table", String}, {"row", String}, {"column", String}}, .returns = {{"value", Any}}},
		{.table = "datatable", .name = "get_row", .function = guarded<luaDataTableGetRow>,
		 .description = "Every cell of a row of a `.owltable`, by column name; nothing when it has no such row.",
		 .params = {{"table", String}, {"row", String}}, .returns = {{"row", Table}}},
		{.table = "datatable", .name = "get_keys", .function = guarded<luaDataTableGetKeys>,
		 .description = "Keys of the rows of a `.owltable`, in order; nothing when it cannot be read.",
		 .params = {{"table", String}}, .returns = {{"keys", Table}}},
		{.table = "datatable", .name = "get_columns", .function = guarded<luaDataTableGetColumns>,
		 .description = "Names of the columns of a `.owltable`, in order; nothing when it cannot be read.",
		 .params = {{"table", String}}, .returns = {{"columns", Table}}},
		{.table = "datatable", .name = "get_count", .function = guarded<luaDataTableGetCount>,
		 .description = "Number of rows of a `.owltable`; nothing when it cannot be read.",
		 .params = {{"table", String}}, .returns = {{"count", Integer}}},
		{.table = "datatable", .name = "has_row", .function = guarded<luaDataTableHasRow>,
		 .description = "Whether a `.owltable` has a row of this key.",
		 .params = {{"table", String}, {"row", String}}, .returns = {{"found", Boolean}}},
		{.table = "datatable", .name = "resolve", .function = guarded<luaDataTableResolve>,
		 .description = "Follow a reference cell: the table it points into and the key of the row; nothing when the column is not a reference.",
		 .params = {{"table", String}, {"row", String}, {"column", String}}, .returns = {{"table", String}, {"key", String}}},
		{.table = "datatable", .name = "find", .function = guarded<luaDataTableFind>,
		 .description = "Key of the first row of a `.owltable` whose cell in a column equals a value; nothing when none does.",
		 .params = {{"table", String}, {"column", String}, {"value", Any}}, .returns = {{"key", String}}},
		{.table = "dialogue", .name = "start", .function = guarded<luaDialogueStart>,
		 .description = "Start a conversation over a `.owldlg` dialogue and go to its first line; its conditions and actions are global functions of the calling script. Nothing when the dialogue cannot be read or ends at once.",
		 .params = {{"dialogue", String}}, .returns = {{"conversation", Integer}}},
		{.table = "dialogue", .name = "get_line", .function = guarded<luaDialogueGetLine>,
		 .description = "What a conversation shows: `{kind, speaker, text, sound, choices}`, the texts in the language of the game, `choices` the offered answers of a Choice (empty on a Line); nothing once it ended.",
		 .params = {{"conversation", Integer}}, .returns = {{"line", Table}}},
		{.table = "dialogue", .name = "next", .function = guarded<luaDialogueNext>,
		 .description = "Leave the current line for the next one; does nothing on a Choice. False once the conversation ended.",
		 .params = {{"conversation", Integer}}, .returns = {{"running", Boolean}}},
		{.table = "dialogue", .name = "choose", .function = guarded<luaDialogueChoose>,
		 .description = "Pick an offered answer of the current Choice, from 1. False once the conversation ended.",
		 .params = {{"conversation", Integer}, {"choice", Integer}}, .returns = {{"running", Boolean}}},
		{.table = "dialogue", .name = "is_running", .function = guarded<luaDialogueIsRunning>,
		 .description = "Whether a conversation still shows a line.",
		 .params = {{"conversation", Integer}}, .returns = {{"running", Boolean}}},
		{.table = "dialogue", .name = "stop", .function = guarded<luaDialogueStop>,
		 .description = "End a conversation where it is.", .params = {{"conversation", Integer}}, .returns = {}},
		{.table = "sequence", .name = "play", .function = guarded<luaSequencePlay>,
		 .description = "Play the `.owlseq` of the entity's `SequencePlayer` from a time (0 by default), its camera made primary; false when it has none or the sequence cannot be read.",
		 .params = {entityId, {"from", Number, true}}, .returns = {{"done", Boolean}}},
		{.table = "sequence", .name = "stop", .function = guarded<luaSequenceStop>,
		 .description = "Stop the sequence of the entity's `SequencePlayer`: the cameras it replaced are primary again and its `onFinished` function is called; false when it does not play.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "sequence", .name = "seek", .function = guarded<luaSequenceSeek>,
		 .description = "Move the playing sequence of the entity to a time, in seconds, without calling the events in between; false when it does not play.",
		 .params = {entityId, {"time", Number}}, .returns = {{"done", Boolean}}},
		{.table = "sequence", .name = "is_playing", .function = guarded<luaSequenceIsPlaying>,
		 .description = "Whether the entity's `SequencePlayer` plays; nothing when it has none.",
		 .params = {entityId}, .returns = {{"playing", Boolean}}},
		{.table = "sequence", .name = "get_time", .function = guarded<luaSequenceGetTime>,
		 .description = "Playback time of the entity's `SequencePlayer`, in seconds; nothing when it has none.",
		 .params = {entityId}, .returns = {{"time", Number}}},
		{.table = "sequence", .name = "get_duration", .function = guarded<luaSequenceGetDuration>,
		 .description = "Length of the sequence of the entity's `SequencePlayer`, in seconds; nothing when it has none or it cannot be read.",
		 .params = {entityId}, .returns = {{"duration", Number}}},
		{.table = "sequence", .name = "set_speed", .function = guarded<luaSequenceSetSpeed>,
		 .description = "Set the playback speed of the entity's `SequencePlayer` (1: real time, 0: paused); false when it has none.",
		 .params = {entityId, {"speed", Number}}, .returns = {{"done", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
