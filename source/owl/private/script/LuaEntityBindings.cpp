/**
 * @file LuaEntityBindings.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "LuaBindingGroups.h"

#include "BoundFields.h"
#include "ComponentYamlFields.h"
#include "EngineFields.h"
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
#include "renderer/ShadowCascades.h"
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
auto luaEntityIsDemoted(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && entity->hasComponent<scene::component::SimulationLod>() &&
											entity->getComponent<scene::component::SimulationLod>().m_demoted
									? 1
									: 0);
	return 1;
}

auto luaEntityHasComponent(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const std::string_view compName = luaL_checkstring(iState, 2);
	bool has = false;
	if (compName == "Transform")
		has = entity->hasComponent<scene::component::Transform>();
	else if (compName == "PhysicBody")
		has = entity->hasComponent<scene::component::PhysicBody>();
	else if (compName == "SpriteRenderer")
		has = entity->hasComponent<scene::component::SpriteRenderer>();
	else if (compName == "MeshRenderer")
		has = entity->hasComponent<scene::component::MeshRenderer>();
	else if (compName == "Light")
		has = entity->hasComponent<scene::component::Light>();
	else if (compName == "Light2D")
		has = entity->hasComponent<scene::component::Light2D>();
	else if (compName == "Camera")
		has = entity->hasComponent<scene::component::Camera>();
	else if (compName == "Text")
		has = entity->hasComponent<scene::component::Text>();
	else if (compName == "SoundSource")
		has = entity->hasComponent<scene::component::SoundSource>();
	else if (compName == "Canvas")
		has = entity->hasComponent<scene::component::Canvas>();
	else if (compName == "UiRect")
		has = entity->hasComponent<scene::component::UiRect>();
	else if (compName == "UiText")
		has = entity->hasComponent<scene::component::UiText>();
	else if (compName == "UiImage")
		has = entity->hasComponent<scene::component::UiImage>();
	else if (compName == "UiPanel")
		has = entity->hasComponent<scene::component::UiPanel>();
	else if (compName == "UiButton")
		has = entity->hasComponent<scene::component::UiButton>();
	else if (compName == "UiSlider")
		has = entity->hasComponent<scene::component::UiSlider>();
	else if (compName == "UiCheckbox")
		has = entity->hasComponent<scene::component::UiCheckbox>();
	else if (compName == "UiTree")
		has = entity->hasComponent<scene::component::UiTree>();
	else if (compName == "UiDropdown")
		has = entity->hasComponent<scene::component::UiDropdown>();
	else if (compName == "UiProgressBar")
		has = entity->hasComponent<scene::component::UiProgressBar>();
	else if (compName == "UiWindow")
		has = entity->hasComponent<scene::component::UiWindow>();
	else if (compName == "UiLayout")
		has = entity->hasComponent<scene::component::UiLayout>();
	else if (compName == "UiTooltip")
		has = entity->hasComponent<scene::component::UiTooltip>();
	else if (compName == "UiToolCursor")
		has = entity->hasComponent<scene::component::UiToolCursor>();
	else if (compName == "HudMarker")
		has = entity->hasComponent<scene::component::HudMarker>();
	else if (compName == "UiFocus")
		has = entity->hasComponent<scene::component::UiFocus>();
	else if (compName == "UiScrollView")
		has = entity->hasComponent<scene::component::UiScrollView>();
	else if (compName == "UiList")
		has = entity->hasComponent<scene::component::UiList>();
	else if (const auto* descriptor = scene::ComponentRegistry::find(std::string{compName}); descriptor != nullptr)
		has = descriptor->has(*entity);
	lua_pushboolean(iState, has ? 1 : 0);
	return 1;
}

auto luaEntityAddComponent(lua_State* iState) -> int {
	const char* key = luaL_checkstring(iState, 2);
	auto entity = findEntity(iState);
	const auto* descriptor = scene::ComponentRegistry::find(key);
	if (!entity || descriptor == nullptr || !descriptor->optional || !descriptor->add) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	if (!descriptor->has(*entity))
		descriptor->add(*entity);
	lua_pushboolean(iState, 1);
	return 1;
}

// A table of named numbers (`{x = 1, y = 2}`) from the components of a vector or a colour.
template<size_t Count>
void pushNamedNumbers(lua_State* iState, const std::array<float, Count>& iValues,
					  const std::array<const char*, Count>& iKeys) {
	lua_createtable(iState, 0, static_cast<int>(Count));
	for (size_t index = 0; index < Count; ++index) {
		lua_pushnumber(iState, static_cast<double>(iValues[index]));
		lua_setfield(iState, -2, iKeys[index]);
	}
}

// Reads each component by its key or, in a list `{a, b, c}`, by its position; false when none is a number.
template<size_t Count>
auto readNamedNumbers(lua_State* iState, const int iIndex, const std::array<const char*, Count>& iKeys,
					  std::array<float, Count>& ioValues) -> bool {
	if (lua_type(iState, iIndex) != LUA_TTABLE)
		return false;
	bool found = false;
	for (size_t index = 0; index < Count; ++index) {
		lua_getfield(iState, iIndex, iKeys[index]);
		if (lua_isnumber(iState, -1) == 0) {
			lua_pop(iState, 1);
			lua_rawgeti(iState, iIndex, static_cast<int>(index) + 1);
		}
		if (lua_isnumber(iState, -1) != 0) {
			ioValues[index] = static_cast<float>(lua_tonumber(iState, -1));
			found = true;
		}
		lua_pop(iState, 1);
	}
	return found;
}

constexpr std::array<const char*, 2> g_vec2Keys{"x", "y"};

constexpr std::array<const char*, 3> g_vec3Keys{"x", "y", "z"};

constexpr std::array<const char*, 4> g_colorKeys{"r", "g", "b", "a"};

void pushScriptValue(lua_State* iState, const script::ScriptPropertyType iType, const script::ScriptValue& iValue) {
	using Type = script::ScriptPropertyType;
	switch (iType) {
		case Type::Float:
			lua_pushnumber(iState, static_cast<double>(std::get<float>(iValue)));
			return;
		case Type::Int:
			pushInteger(iState, std::get<int64_t>(iValue));
			return;
		case Type::String:
			lua_pushstring(iState, std::get<std::string>(iValue).c_str());
			return;
		case Type::Bool:
			lua_pushboolean(iState, std::get<bool>(iValue) ? 1 : 0);
			return;
		case Type::Color:
			pushNamedNumbers(iState, std::get<std::array<float, 4>>(iValue), g_colorKeys);
			return;
		case Type::Vec2:
			pushNamedNumbers(iState, std::get<std::array<float, 2>>(iValue), g_vec2Keys);
			return;
		case Type::Vec3:
			pushNamedNumbers(iState, std::get<std::array<float, 3>>(iValue), g_vec3Keys);
			return;
		case Type::Entity:
			pushEntity(iState, core::UUID{std::get<uint64_t>(iValue)});
			return;
		case Type::Numbers:
			{
				const auto& numbers = std::get<std::vector<double>>(iValue);
				lua_createtable(iState, static_cast<int>(numbers.size()), 0);
				for (size_t index = 0; index < numbers.size(); ++index) {
					lua_pushnumber(iState, numbers[index]);
					lua_rawseti(iState, -2, static_cast<int>(index + 1));
				}
				return;
			}
		case Type::Strings:
			{
				const auto& strings = std::get<std::vector<std::string>>(iValue);
				lua_createtable(iState, static_cast<int>(strings.size()), 0);
				for (size_t index = 0; index < strings.size(); ++index) {
					lua_pushstring(iState, strings[index].c_str());
					lua_rawseti(iState, -2, static_cast<int>(index + 1));
				}
				return;
			}
	}
}

void pushFieldValue(lua_State* iState, const script::ScriptProperty& iField) {
	pushScriptValue(iState, iField.type, iField.value);
}

// The value at a stack index as the type of a field; false when it is of another type.
auto readFieldValue(lua_State* iState, const int iIndex, script::ScriptProperty& ioField) -> bool {
	using Type = script::ScriptPropertyType;
	switch (ioField.type) {
		case Type::Float:
			if (lua_isnumber(iState, iIndex) == 0)
				return false;
			ioField.value = static_cast<float>(lua_tonumber(iState, iIndex));
			return true;
		case Type::Int:
			if (lua_isnumber(iState, iIndex) == 0)
				return false;
			ioField.value = static_cast<int64_t>(lua_tonumber(iState, iIndex));
			return true;
		case Type::String:
			if (lua_type(iState, iIndex) != LUA_TSTRING)
				return false;
			ioField.value = std::string{lua_tostring(iState, iIndex)};
			return true;
		case Type::Bool:
			if (lua_type(iState, iIndex) != LUA_TBOOLEAN)
				return false;
			ioField.value = lua_toboolean(iState, iIndex) != 0;
			return true;
		case Type::Color:
			return readNamedNumbers(iState, iIndex, g_colorKeys, std::get<std::array<float, 4>>(ioField.value));
		case Type::Vec2:
			return readNamedNumbers(iState, iIndex, g_vec2Keys, std::get<std::array<float, 2>>(ioField.value));
		case Type::Vec3:
			return readNamedNumbers(iState, iIndex, g_vec3Keys, std::get<std::array<float, 3>>(ioField.value));
		case Type::Entity:
			{
				auto* activeScene = getBoundScene(iState);
				if (activeScene == nullptr || lua_isnumber(iState, iIndex) == 0)
					return false;
				ioField.value = static_cast<uint64_t>(
						getEntityHandleUuid(*activeScene, static_cast<uint64_t>(lua_tonumber(iState, iIndex))));
				return true;
			}
		case Type::Numbers:
		case Type::Strings:
			{
				if (lua_type(iState, iIndex) != LUA_TTABLE)
					return false;
				std::vector<double> numbers;
				std::vector<std::string> strings;
				for (int index = 1; lua_rawgeti(iState, iIndex, index) != LUA_TNIL; ++index) {
					if (lua_isnumber(iState, -1) != 0)
						numbers.push_back(lua_tonumber(iState, -1));
					if (lua_type(iState, -1) == LUA_TSTRING)
						strings.emplace_back(lua_tostring(iState, -1));
					lua_pop(iState, 1);
				}
				lua_pop(iState, 1);
				if (ioField.type == Type::Numbers)
					ioField.value = std::move(numbers);
				else
					ioField.value = std::move(strings);
				return true;
			}
	}
	return false;
}

auto luaEntityGetField(lua_State* iState) -> int {
	const std::string key = luaL_checkstring(iState, 2);
	const char* name = luaL_checkstring(iState, 3);
	const auto entity = findEntity(iState);
	const auto* values = entity ? scene::ScriptedComponents::get(*entity, key) : nullptr;
	const auto* field = values != nullptr ? values->find(name) : nullptr;
	if (field != nullptr) {
		pushFieldValue(iState, *field);
		return 1;
	}
	if (const auto engineNumber = entity ? getEngineNumber(*entity, key, name) : std::nullopt; engineNumber) {
		lua_pushnumber(iState, *engineNumber);
		return 1;
	}
	if (const auto engineField = entity ? getEngineField(*entity, key, name) : std::nullopt; engineField) {
		pushFieldValue(iState, *engineField);
		return 1;
	}
	if (entity && pushComponentYamlField(iState, *entity, key, name))
		return 1;
	lua_pushnil(iState);
	return 1;
}

auto luaEntitySetField(lua_State* iState) -> int {
	const std::string key = luaL_checkstring(iState, 2);
	const char* name = luaL_checkstring(iState, 3);
	luaL_checkany(iState, 4);
	const auto entity = findEntity(iState);
	auto* values = entity ? scene::ScriptedComponents::get(*entity, key) : nullptr;
	if (auto* field = values != nullptr ? values->find(name) : nullptr; field != nullptr) {
		lua_pushboolean(iState, readFieldValue(iState, 4, *field) ? 1 : 0);
		return 1;
	}
	if (entity && lua_type(iState, 4) == LUA_TNUMBER && setEngineNumber(*entity, key, name, lua_tonumber(iState, 4))) {
		lua_pushboolean(iState, 1);
		return 1;
	}
	if (auto engineField = entity ? getEngineField(*entity, key, name) : std::nullopt; engineField) {
		lua_pushboolean(iState,
						readFieldValue(iState, 4, *engineField) && setEngineField(*entity, key, *engineField) ? 1 : 0);
		return 1;
	}
	lua_pushboolean(iState, entity && setComponentYamlField(iState, 4, *entity, key, name) ? 1 : 0);
	return 1;
}

// The field a `bind_field` names, from the first source `get_field` reads it from; none with a warning.
auto bindableField(const scene::Entity& iEntity, const std::string& iComponent, const std::string& iField)
		-> std::optional<BoundField> {
	const auto* desc = scene::ComponentRegistry::find(iComponent);
	if (desc == nullptr || desc->key != iComponent || !desc->has(iEntity)) {
		OWL_CORE_WARN("Lua: entity.bind_field refused for '{}': the entity has no component '{}'.", iField, iComponent)
		return std::nullopt;
	}
	BoundField field;
	field.component = iComponent;
	field.path = iField;
	if (auto* values = scene::ScriptedComponents::get(iEntity, iComponent); values != nullptr) {
		if (const auto* property = values->find(iField); property != nullptr) {
			field.kind = BoundFieldKind::Scripted;
			field.index = static_cast<size_t>(property - values->fields.data());
			return field;
		}
	}
	if (const auto engine = resolveEngineField(iComponent, iField); engine) {
		field.kind = BoundFieldKind::Engine;
		field.engine = *engine;
		return field;
	}
	if (componentYamlPathExists(iEntity, iComponent, iField)) {
		field.kind = BoundFieldKind::Yaml;
		return field;
	}
	OWL_CORE_WARN("Lua: entity.bind_field refused for '{}' of '{}': no such field.", iField, iComponent)
	return std::nullopt;
}

// The property of a scripted field, found at its bound position when that still names it.
auto boundProperty(scene::component::ScriptedComponent& iValues, const BoundField& iField) -> ScriptProperty* {
	if (iField.index < iValues.fields.size() && iValues.fields[iField.index].name == iField.path)
		return &iValues.fields[iField.index];
	return iValues.find(iField.path);
}

// The bound field of a handle at iIndex and its entity; none when the handle, its entity or its scene is gone.
auto resolveBound(lua_State* iState, const int iIndex) -> std::optional<std::pair<const BoundField*, scene::Entity>> {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr || lua_type(iState, iIndex) != LUA_TNUMBER)
		return std::nullopt;
	const auto* field = LuaEngine::getBoundFields(iState).find(lua_tonumber(iState, iIndex));
	if (field == nullptr)
		return std::nullopt;
	auto entity = resolveEntityHandle(*activeScene, field->entity);
	if (!entity)
		return std::nullopt;
	return std::pair{field, *entity};
}

auto luaEntityBindField(lua_State* iState) -> int {
	const std::string key = luaL_checkstring(iState, 2);
	const std::string name = luaL_checkstring(iState, 3);
	const auto entity = findEntity(iState);
	const auto* activeScene = getBoundScene(iState);
	if (!entity || activeScene == nullptr) {
		OWL_CORE_WARN("Lua: entity.bind_field refused for '{}' of '{}': no such entity.", name, key)
		lua_pushnil(iState);
		return 1;
	}
	auto field = bindableField(*entity, key, name);
	if (!field) {
		lua_pushnil(iState);
		return 1;
	}
	field->entity = getEntityHandle(*activeScene, *entity);
	const auto handle = LuaEngine::getBoundFields(iState).add(std::move(*field));
	if (!handle) {
		OWL_CORE_WARN("Lua: entity.bind_field refused for '{}' of '{}': the scene binds too many fields.", name, key)
		lua_pushnil(iState);
		return 1;
	}
	pushInteger(iState, *handle);
	return 1;
}

auto luaEntityReadBound(lua_State* iState) -> int {
	if (const auto bound = resolveBound(iState, 1)) {
		const auto& [field, entity] = *bound;
		switch (field->kind) {
			case BoundFieldKind::Engine:
				if (const auto number = readEngineNumber(entity, field->engine)) {
					lua_pushnumber(iState, *number);
					return 1;
				}
				if (const auto value = readEngineValue(entity, field->engine)) {
					pushScriptValue(iState, field->engine.type, *value);
					return 1;
				}
				break;
			case BoundFieldKind::Scripted:
				if (auto* values = scene::ScriptedComponents::get(entity, field->component)) {
					if (const auto* property = boundProperty(*values, *field)) {
						pushFieldValue(iState, *property);
						return 1;
					}
				}
				break;
			case BoundFieldKind::Yaml:
				if (pushComponentYamlField(iState, entity, field->component, field->path))
					return 1;
				break;
		}
	}
	lua_pushnil(iState);
	return 1;
}

auto luaEntityWriteBound(lua_State* iState) -> int {
	luaL_checkany(iState, 2);
	bool written = false;
	if (const auto bound = resolveBound(iState, 1)) {
		const auto& [field, entity] = *bound;
		switch (field->kind) {
			case BoundFieldKind::Engine:
				written = lua_type(iState, 2) == LUA_TNUMBER &&
						  writeEngineNumber(entity, field->engine, lua_tonumber(iState, 2));
				if (!written) {
					ScriptProperty value;
					value.type = field->engine.type;
					value.value = defaultValueOf(field->engine.type);
					written = readFieldValue(iState, 2, value) && writeEngineValue(entity, field->engine, value.value);
				}
				break;
			case BoundFieldKind::Scripted:
				if (auto* values = scene::ScriptedComponents::get(entity, field->component)) {
					if (auto* property = boundProperty(*values, *field))
						written = readFieldValue(iState, 2, *property);
				}
				break;
			case BoundFieldKind::Yaml:
				written = setComponentYamlField(iState, 2, entity, field->component, field->path);
				break;
		}
	}
	lua_pushboolean(iState, written ? 1 : 0);
	return 1;
}

auto luaEntitySoundPlay(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (entity)
		sound::SoundHelper::stopEntitySound(*entity);
	pushInteger(iState, static_cast<int64_t>(entity ? sound::SoundHelper::playEntitySound(*entity)
													: sound::invalidSoundHandle));
	return 1;
}

auto luaEntitySoundStop(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState))
		sound::SoundHelper::stopEntitySound(*entity);
	return 0;
}

auto luaEntityGetName(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState)) {
		lua_pushstring(iState, entity->getName().c_str());
		return 1;
	}
	lua_pushstring(iState, "");
	return 1;
}

auto luaEntityGetChildren(lua_State* iState) -> int {
	lua_newtable(iState);
	const auto entity = findEntity(iState);
	if (!entity)
		return 1;
	int index = 0;
	for (const auto& child: entity->getScene()->getChildren(*entity)) {
		pushEntity(iState, child);
		lua_rawseti(iState, -2, ++index);
	}
	return 1;
}

auto luaEntityGetParent(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	const core::UUID parent = entity ? entity->getComponent<scene::component::Hierarchy>().parentId : core::UUID{0};
	if (parent == core::UUID{0} || !entity->getScene()->findEntityByUUID(parent))
		lua_pushnil(iState);
	else
		pushEntity(iState, parent);
	return 1;
}

// Hands the children of an entity to its parent, where they stand; a part of its assembly takes a body of its own.
void releaseChildren(scene::Scene& ioScene, const scene::Entity& iEntity) {
	const auto children = iEntity.getComponent<scene::component::Hierarchy>().childrenIds;
	const scene::Entity parent = ioScene.findEntityByUUID(iEntity.getComponent<scene::component::Hierarchy>().parentId);
	for (const auto childId: children) {
		const scene::Entity child = ioScene.findEntityByUUID(childId);
		if (!child)
			continue;
		if (physics::PhysicCommand::getAssemblyRoot(child) == iEntity.getUUID())
			physics::PhysicCommand::detach(child, {.subtree = true});
		if (parent)
			ioScene.setParent(child, parent);
		else
			ioScene.unparent(child);
	}
}

auto luaEntityDestroy(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity)
		return 0;
	bool keepChildren = false;
	if (lua_istable(iState, 2) != 0) {
		lua_getfield(iState, 2, "keep_children");
		keepChildren = lua_toboolean(iState, -1) != 0;
		lua_pop(iState, 1);
	}
	auto& activeScene = *entity->getScene();
	if (keepChildren)
		releaseChildren(activeScene, *entity);
	activeScene.destroyEntityDeferred(*entity);
	return 0;
}

auto luaEntitySetParent(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto* scene = entity->getScene();
	if (lua_isnoneornil(iState, 2)) {
		scene->unparent(*entity);
		lua_pushboolean(iState, 1);
		return 1;
	}
	const auto parent = entityAt(iState, 2);
	if (!parent || parent->getScene() != scene || *parent == *entity ||
		scene->isInSubtree(static_cast<entt::entity>(*parent), static_cast<entt::entity>(*entity))) {
		OWL_CORE_WARN("Lua: entity.set_parent refused for '{}': no parent in its scene outside its own subtree.",
					  entity->getName())
		lua_pushboolean(iState, 0);
		return 1;
	}
	scene->setParent(*entity, *parent);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityGetLink(lua_State* iState) -> int {
	if (const auto entity = findEntity(iState); entity && entity->hasComponent<scene::component::EntityLink>()) {
		auto& link = entity->getComponent<scene::component::EntityLink>();
		const auto* activeScene = getBoundScene(iState);
		if (activeScene != nullptr && activeScene->resolveEntityLink(link)) {
			pushEntity(iState, link.linkedEntity);
			return 1;
		}
	}
	pushInteger(iState, 0);
	return 1;
}

auto luaEntitySetTint(lua_State* iState) -> int {
	const auto red = static_cast<float>(luaL_checknumber(iState, 2));
	const auto green = static_cast<float>(luaL_checknumber(iState, 3));
	const auto blue = static_cast<float>(luaL_checknumber(iState, 4));
	const auto alpha = static_cast<float>(luaL_optnumber(iState, 5, 1.0));
	const auto entity = findEntity(iState);
	const math::vec4 tint{red, green, blue, alpha};
	if (entity && entity->hasComponent<scene::component::AnimatedSpriteRenderer>())
		entity->getComponent<scene::component::AnimatedSpriteRenderer>().color = tint;
	else if (entity && entity->hasComponent<scene::component::SpriteRenderer>())
		entity->getComponent<scene::component::SpriteRenderer>().color = tint;
	else if (entity && entity->hasComponent<scene::component::MeshRenderer>())
		entity->getComponent<scene::component::MeshRenderer>().color = tint;
	else if (entity && entity->hasComponent<scene::component::ParticleEmitter>())
		entity->getComponent<scene::component::ParticleEmitter>().settings.color = tint;
	else {
		lua_pushboolean(iState, 0);
		return 1;
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityGetTint(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity)
		return 0;
	math::vec4 tint;
	if (entity->hasComponent<scene::component::AnimatedSpriteRenderer>())
		tint = entity->getComponent<scene::component::AnimatedSpriteRenderer>().color;
	else if (entity->hasComponent<scene::component::SpriteRenderer>())
		tint = entity->getComponent<scene::component::SpriteRenderer>().color;
	else if (entity->hasComponent<scene::component::MeshRenderer>())
		tint = entity->getComponent<scene::component::MeshRenderer>().color;
	else if (entity->hasComponent<scene::component::ParticleEmitter>())
		tint = entity->getComponent<scene::component::ParticleEmitter>().settings.color;
	else
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(tint.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(tint.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(tint.z()));
	lua_pushnumber(iState, static_cast<lua_Number>(tint.w()));
	return 4;
}

auto luaEntitySetMesh(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 2);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::MeshRenderer>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::MeshRenderer>().setMeshPath(data::assets::toAssetPath(path));
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetVisible(lua_State* iState) -> int {
	const bool visible = lua_toboolean(iState, 2) != 0;
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Visibility>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getScene()->setVisible(*entity, visible, false);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityIsVisible(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && (!entity->hasComponent<scene::component::Visibility>() ||
									   entity->getComponent<scene::component::Visibility>().gameVisible)
									? 1
									: 0);
	return 1;
}

auto luaEntityGetMesh(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::MeshRenderer>())
		return 0;
	lua_pushstring(iState, entity->getComponent<scene::component::MeshRenderer>().meshPath.generic_string().c_str());
	return 1;
}

// Material slots a call designates: `iSlot` alone, or every known one when negative; the list grown to hold them.
struct MaterialSlots {
	size_t first{0};
	size_t end{0};
};

auto materialSlots(scene::component::MeshRenderer& ioMeshRenderer, const int64_t iSlot) -> MaterialSlots {
	const size_t known = std::max(ioMeshRenderer.materials.size(),
								  ioMeshRenderer.mesh ? ioMeshRenderer.mesh->getSubmeshes().size() : size_t{0});
	const size_t count = iSlot < 0 ? known : static_cast<size_t>(iSlot) + 1;
	if (count == 0)
		return {};
	if (ioMeshRenderer.materials.size() < count)
		ioMeshRenderer.materials.resize(count);
	return {.first = iSlot < 0 ? 0 : static_cast<size_t>(iSlot), .end = count};
}

auto luaEntitySetMaterial(lua_State* iState) -> int {
	const auto slot = static_cast<int64_t>(checkInteger(iState, 2));
	const std::string path = data::assets::toAssetPath(luaL_checkstring(iState, 3));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::MeshRenderer>() || slot < -1) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& meshRenderer = entity->getComponent<scene::component::MeshRenderer>();
	const auto slots = materialSlots(meshRenderer, slot);
	if (slots.end == 0) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	for (size_t index = slots.first; index < slots.end; ++index) {
		meshRenderer.materials[index].material = path;
		meshRenderer.materials[index].invalidate();
	}
	lua_pushboolean(iState, 1);
	return 1;
}

// A value given to a material parameter: its YAML for a field of the material, its text for a graph parameter.
auto materialValueOf(lua_State* iState, const int iIndex) -> std::optional<std::pair<std::string, std::string>> {
	const auto number = [](const double iValue) -> std::string { return std::format("{}", iValue); };
	switch (lua_type(iState, iIndex)) {
		case LUA_TNUMBER:
			{
				auto text = number(lua_tonumber(iState, iIndex));
				return std::pair{text, text};
			}
		case LUA_TBOOLEAN:
			{
				const std::string text = lua_toboolean(iState, iIndex) != 0 ? "true" : "false";
				return std::pair{text, text};
			}
		case LUA_TSTRING:
			{
				std::string text = lua_tostring(iState, iIndex);
				return std::pair{std::format("\"{}\"", text), text};
			}
		case LUA_TTABLE:
			{
				std::string yaml = "[";
				std::string spaced;
				const auto count = static_cast<int>(lua_objlen(iState, iIndex));
				for (int item = 1; item <= count; ++item) {
					lua_rawgeti(iState, iIndex, item);
					const double value = lua_tonumber(iState, -1);
					lua_pop(iState, 1);
					yaml += (item > 1 ? ", " : "") + number(value);
					spaced += (item > 1 ? " " : "") + number(value);
				}
				return std::pair{yaml + "]", spaced};
			}
		default:
			return std::nullopt;
	}
}

auto luaEntitySetMaterialParam(lua_State* iState) -> int {
	const auto slot = static_cast<int64_t>(checkInteger(iState, 2));
	const std::string name = luaL_checkstring(iState, 3);
	luaL_checkany(iState, 4);
	const auto entity = findEntity(iState);
	const auto value = materialValueOf(iState, 4);
	if (!entity || !entity->hasComponent<scene::component::MeshRenderer>() || slot < -1 || !value || name.empty()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& meshRenderer = entity->getComponent<scene::component::MeshRenderer>();
	const auto slots = materialSlots(meshRenderer, slot);
	if (slots.end == 0) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto field = renderer::MaterialOverrides::fromYaml(std::format("{}: {}", name, value->first));
	for (size_t index = slots.first; index < slots.end; ++index) {
		auto& target = meshRenderer.materials[index];
		if (field.isEmpty())
			target.graphValues[name] = value->second;
		else {
			target.overrides.values.copyFields(field.values, field.fields);
			target.overrides.fields |= field.fields;
		}
		target.invalidate();
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityGetMaterial(lua_State* iState) -> int {
	const auto slot = static_cast<int64_t>(checkInteger(iState, 2));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::MeshRenderer>() || slot < 0)
		return 0;
	const auto& materials = entity->getComponent<scene::component::MeshRenderer>().materials;
	const auto index = static_cast<size_t>(slot);
	lua_pushstring(iState, index < materials.size() ? materials[index].material.generic_string().c_str() : "");
	return 1;
}

// The fields the light bindings reach on an entity's `Light`, or else its `Light2D` (range: the radius).
struct LightFields {
	math::vec3* color = nullptr;
	float* intensity = nullptr;
	bool* enabled = nullptr;
	float* range = nullptr;
};

auto lightFieldsOf(const std::optional<scene::Entity>& iEntity) -> std::optional<LightFields> {
	if (!iEntity)
		return std::nullopt;
	if (iEntity->hasComponent<scene::component::Light>()) {
		auto& light = iEntity->getComponent<scene::component::Light>();
		return LightFields{.color = &light.color,
						   .intensity = &light.intensity,
						   .enabled = &light.enabled,
						   .range = &light.range};
	}
	if (iEntity->hasComponent<scene::component::Light2D>()) {
		auto& light = iEntity->getComponent<scene::component::Light2D>();
		return LightFields{.color = &light.color,
						   .intensity = &light.intensity,
						   .enabled = &light.enabled,
						   .range = &light.radius};
	}
	return std::nullopt;
}

auto luaEntitySetLightColor(lua_State* iState) -> int {
	const auto red = static_cast<float>(luaL_checknumber(iState, 2));
	const auto green = static_cast<float>(luaL_checknumber(iState, 3));
	const auto blue = static_cast<float>(luaL_checknumber(iState, 4));
	const auto fields = lightFieldsOf(findEntity(iState));
	if (fields)
		*fields->color = math::vec3{red, green, blue};
	lua_pushboolean(iState, fields ? 1 : 0);
	return 1;
}

auto luaEntityGetLightColor(lua_State* iState) -> int {
	const auto fields = lightFieldsOf(findEntity(iState));
	if (!fields)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(fields->color->x()));
	lua_pushnumber(iState, static_cast<lua_Number>(fields->color->y()));
	lua_pushnumber(iState, static_cast<lua_Number>(fields->color->z()));
	return 3;
}

auto luaEntitySetLightIntensity(lua_State* iState) -> int {
	const auto intensity = static_cast<float>(luaL_checknumber(iState, 2));
	const auto fields = lightFieldsOf(findEntity(iState));
	if (fields)
		*fields->intensity = std::max(0.f, intensity);
	lua_pushboolean(iState, fields ? 1 : 0);
	return 1;
}

// The particle system of the entity's emitter, made when a script reaches it before its first frame.
auto particleSystemOf(lua_State* iState) -> renderer::ParticleSystem* {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ParticleEmitter>())
		return nullptr;
	auto& emitter = entity->getComponent<scene::component::ParticleEmitter>();
	if (!emitter.m_slot.system)
		if (auto* renderer = rendererOf(iState); renderer != nullptr)
			emitter.m_slot.system = renderer->getParticles().createSystem();
	return emitter.m_slot.system.get();
}

// `entity.particles_<action>(id)`: one call of the entity's particle system.
template<void (renderer::ParticleSystem::*Action)()>
auto luaEntityParticles(lua_State* iState) -> int {
	auto* const system = particleSystemOf(iState);
	if (system != nullptr)
		(system->*Action)();
	lua_pushboolean(iState, system != nullptr ? 1 : 0);
	return 1;
}

auto luaEntityParticlesEmit(lua_State* iState) -> int {
	const auto count = checkInteger(iState, 2);
	auto* const system = particleSystemOf(iState);
	if (system != nullptr && count > 0)
		system->emit(static_cast<uint32_t>(std::min<int64_t>(count, renderer::g_maxParticles)));
	lua_pushboolean(iState, system != nullptr ? 1 : 0);
	return 1;
}

auto luaEntityParticlesIsEmitting(lua_State* iState) -> int {
	const auto* const system = particleSystemOf(iState);
	if (system == nullptr)
		return 0;
	lua_pushboolean(iState, system->isEmitting() && system->isPlaying() ? 1 : 0);
	return 1;
}

auto luaEntityGetTimeOfDay(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::DayNightCycle>())
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(entity->getComponent<scene::component::DayNightCycle>().timeOfDay));
	return 1;
}

auto luaEntityGetShipVelocity(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>())
		return 0;
	const auto& velocity = entity->getComponent<scene::component::ShipController>().m_velocity;
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(velocity.z()));
	return 3;
}

auto luaEntitySetShipVelocity(lua_State* iState) -> int {
	const math::vec3 velocity{static_cast<float>(luaL_checknumber(iState, 2)),
							  static_cast<float>(luaL_checknumber(iState, 3)),
							  static_cast<float>(luaL_checknumber(iState, 4))};
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::ShipController>().m_velocity = velocity;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityGetShipSpeed(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>())
		return 0;
	lua_pushnumber(iState,
				   static_cast<lua_Number>(entity->getComponent<scene::component::ShipController>().getSpeed()));
	return 1;
}

auto luaEntityGetShipThrottle(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>())
		return 0;
	lua_pushnumber(iState,
				   static_cast<lua_Number>(entity->getComponent<scene::component::ShipController>().m_throttle));
	return 1;
}

auto luaEntitySetShipThrottle(lua_State* iState) -> int {
	const auto throttle = static_cast<float>(luaL_checknumber(iState, 2));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& ship = entity->getComponent<scene::component::ShipController>();
	ship.m_throttle = std::clamp(throttle, ship.throttleRate > 0.f ? ship.minThrottle : -1.f, 1.f);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetShipTurn(lua_State* iState) -> int {
	const math::vec2 turn{std::clamp(static_cast<float>(luaL_checknumber(iState, 2)), -1.f, 1.f),
						  std::clamp(static_cast<float>(luaL_checknumber(iState, 3)), -1.f, 1.f)};
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::ShipController>().m_turnInput = turn;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetShipAssist(lua_State* iState) -> int {
	const bool assist = lua_toboolean(iState, 2) != 0;
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::ShipController>().flightAssist = assist;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetShipInvertPitch(lua_State* iState) -> int {
	const bool invert = lua_toboolean(iState, 2) != 0;
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::ShipController>().invertPitch = invert;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityIsShipAssistOn(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ShipController>())
		return 0;
	lua_pushboolean(iState, entity->getComponent<scene::component::ShipController>().flightAssist ? 1 : 0);
	return 1;
}

auto luaEntitySetTimeOfDay(lua_State* iState) -> int {
	const auto hours = static_cast<float>(luaL_checknumber(iState, 2));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::DayNightCycle>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::DayNightCycle>().timeOfDay = std::fmod(std::fmod(hours, 24.f) + 24.f, 24.f);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityGetLightIntensity(lua_State* iState) -> int {
	const auto fields = lightFieldsOf(findEntity(iState));
	if (!fields)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(*fields->intensity));
	return 1;
}

auto luaEntitySetLightEnabled(lua_State* iState) -> int {
	const bool enabled = lua_toboolean(iState, 2) != 0;
	const auto fields = lightFieldsOf(findEntity(iState));
	if (fields)
		*fields->enabled = enabled;
	lua_pushboolean(iState, fields ? 1 : 0);
	return 1;
}

auto luaEntityIsLightEnabled(lua_State* iState) -> int {
	const auto fields = lightFieldsOf(findEntity(iState));
	if (!fields)
		return 0;
	lua_pushboolean(iState, *fields->enabled ? 1 : 0);
	return 1;
}

auto luaEntitySetLightRange(lua_State* iState) -> int {
	const auto range = static_cast<float>(luaL_checknumber(iState, 2));
	const auto fields = lightFieldsOf(findEntity(iState));
	if (fields)
		*fields->range = std::max(0.01f, range);
	lua_pushboolean(iState, fields ? 1 : 0);
	return 1;
}

// The camera of the entity at argument 1, if it carries one.
auto findCamera(lua_State* iState) -> scene::SceneCamera* {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Camera>())
		return nullptr;
	return &entity->getComponent<scene::component::Camera>().camera;
}

auto luaEntitySetCameraSize(lua_State* iState) -> int {
	const auto size = static_cast<float>(luaL_checknumber(iState, 2));
	auto* camera = findCamera(iState);
	if (camera != nullptr)
		camera->setOrthographicSize(std::max(0.01f, size));
	lua_pushboolean(iState, camera != nullptr ? 1 : 0);
	return 1;
}

auto luaEntityGetCameraSize(lua_State* iState) -> int {
	const auto* camera = findCamera(iState);
	if (camera == nullptr)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(camera->getOrthographicSize()));
	return 1;
}

auto luaEntitySetCameraExposure(lua_State* iState) -> int {
	const auto exposure = static_cast<float>(luaL_checknumber(iState, 2));
	auto* camera = findCamera(iState);
	if (camera != nullptr && std::isfinite(exposure)) {
		auto settings = camera->getPostProcess();
		settings.exposure = std::clamp(exposure, -16.f, 16.f);
		camera->setPostProcess(settings);
	}
	lua_pushboolean(iState, camera != nullptr ? 1 : 0);
	return 1;
}

auto luaEntityGetCameraExposure(lua_State* iState) -> int {
	const auto* camera = findCamera(iState);
	if (camera == nullptr)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(camera->getPostProcess().exposure));
	return 1;
}

auto luaEntitySetEnvironmentIntensity(lua_State* iState) -> int {
	const auto intensity = static_cast<float>(luaL_checknumber(iState, 2));
	const auto entity = findEntity(iState);
	const bool found = entity && entity->hasComponent<scene::component::Environment>();
	if (found && std::isfinite(intensity))
		entity->getComponent<scene::component::Environment>().intensity = std::max(0.f, intensity);
	lua_pushboolean(iState, found ? 1 : 0);
	return 1;
}

auto luaEntityGetEnvironmentIntensity(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Environment>())
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(entity->getComponent<scene::component::Environment>().intensity));
	return 1;
}

auto luaEntitySetCameraFov(lua_State* iState) -> int {
	const auto fov = static_cast<float>(luaL_checknumber(iState, 2));
	auto* camera = findCamera(iState);
	if (camera != nullptr)
		camera->setPerspectiveVerticalFov(std::clamp(fov, 0.01f, 3.f));
	lua_pushboolean(iState, camera != nullptr ? 1 : 0);
	return 1;
}

auto luaEntityGetCameraFov(lua_State* iState) -> int {
	const auto* camera = findCamera(iState);
	if (camera == nullptr)
		return 0;
	lua_pushnumber(iState, static_cast<lua_Number>(camera->getPerspectiveVerticalFov()));
	return 1;
}

auto luaEntitySetHudMarkerLabel(lua_State* iState) -> int {
	const std::string label = luaL_checkstring(iState, 2);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::HudMarker>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::HudMarker>().label = label;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetPersistent(lua_State* iState) -> int {
	const bool persistent = lua_toboolean(iState, 2) != 0;
	auto entity = findEntity(iState);
	if (!entity) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	if (entity->hasComponent<scene::component::Persistent>())
		entity->getComponent<scene::component::Persistent>().enabled = persistent;
	else if (persistent)
		entity->addComponent<scene::component::Persistent>();
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetRenderTargetIsolated(lua_State* iState) -> int {
	const char* const layerText = luaL_checkstring(iState, 2);
	const std::string layer = layerText != nullptr ? layerText : "";
	const bool isolated = lua_toboolean(iState, 3) != 0;
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::RenderTarget>() || layer.empty()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& layers = entity->getComponent<scene::component::RenderTarget>().isolatedLayers;
	if (isolated && std::ranges::find(layers, layer) == layers.end())
		layers.push_back(layer);
	else if (!isolated)
		std::erase(layers, layer);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityRefreshRenderTarget(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::RenderTarget>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::RenderTarget>().requestUpdate();
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetLightCascadeSplits(lua_State* iState) -> int {
	luaL_checktype(iState, 2, LUA_TTABLE);
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Light>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& splits = entity->getComponent<scene::component::Light>().cascadeSplits;
	splits.clear();
	const auto count = std::min<size_t>(static_cast<size_t>(lua_objlen(iState, 2)), renderer::g_maxShadowCascades);
	for (size_t index = 1; index <= count; ++index) {
		lua_rawgeti(iState, 2, static_cast<int>(index));
		splits.push_back(std::max(static_cast<float>(lua_tonumber(iState, -1)), 0.f));
		lua_pop(iState, 1);
	}
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetParticleSoftDistance(lua_State* iState) -> int {
	const auto distance = static_cast<float>(luaL_checknumber(iState, 2));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ParticleEmitter>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::ParticleEmitter>().settings.softDistance = std::max(distance, 0.f);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntitySetParticleLighting(lua_State* iState) -> int {
	const bool lit = lua_toboolean(iState, 2) != 0;
	const bool castShadows = lua_toboolean(iState, 3) != 0;
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::ParticleEmitter>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& settings = entity->getComponent<scene::component::ParticleEmitter>().settings;
	settings.lit = lit;
	settings.castShadows = castShadows;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityVolumeInject(lua_State* iState) -> int {
	const math::vec3 point{static_cast<float>(luaL_checknumber(iState, 2)),
						   static_cast<float>(luaL_checknumber(iState, 3)),
						   static_cast<float>(luaL_checknumber(iState, 4))};
	const auto radius = static_cast<float>(luaL_checknumber(iState, 5));
	const auto amount = static_cast<float>(luaL_optnumber(iState, 6, 1.0));
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Volume>() ||
		entity->getComponent<scene::component::Volume>().look.source != renderer::VolumeSource::Grid) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::Volume>().injectAt(entity->getScene()->getWorldTransform(*entity)(), point,
															  radius, amount);
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityVolumeClear(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Volume>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	if (const auto& grid = entity->getComponent<scene::component::Volume>().m_runtime.grid; grid)
		grid->clear();
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityGetVolumeSmoke(lua_State* iState) -> int {
	const math::vec3 point{static_cast<float>(luaL_checknumber(iState, 2)),
						   static_cast<float>(luaL_checknumber(iState, 3)),
						   static_cast<float>(luaL_checknumber(iState, 4))};
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Volume>()) {
		lua_pushnumber(iState, 0.0);
		return 1;
	}
	lua_pushnumber(iState, static_cast<lua_Number>(entity->getComponent<scene::component::Volume>().getSmokeAt(
								   entity->getScene()->getWorldTransform(*entity)(), point)));
	return 1;
}

auto luaEntitySetDecalTint(lua_State* iState) -> int {
	const math::vec4 tint{
			static_cast<float>(luaL_checknumber(iState, 2)), static_cast<float>(luaL_checknumber(iState, 3)),
			static_cast<float>(luaL_checknumber(iState, 4)), static_cast<float>(luaL_optnumber(iState, 5, 1.0))};
	const auto entity = findEntity(iState);
	if (!entity || !entity->hasComponent<scene::component::Decal>()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	entity->getComponent<scene::component::Decal>().tint = tint;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaEntityIsPersistent(lua_State* iState) -> int {
	const auto entity = findEntity(iState);
	lua_pushboolean(iState, entity && entity->hasComponent<scene::component::Persistent>() &&
											entity->getComponent<scene::component::Persistent>().enabled
									? 1
									: 0);
	return 1;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendEntityBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "entity", .name = "has_component", .function = guarded<luaEntityHasComponent>,
		 .description = "Whether the entity has a component: `Transform`, `PhysicBody`, `SpriteRenderer`, "
						"`MeshRenderer`, `Light`, `Light2D`, `Camera`, `Text`, `SoundSource`, `Canvas`, a `Ui*` "
						"component, or any other by its YAML key (a game or mod component).",
		 .params = {entityId, {"component", String}}, .returns = {{"has", Boolean}}},
		{.table = "entity", .name = "add_component", .function = guarded<luaEntityAddComponent>,
		 .description = "Add a component with its default values by YAML key (`SpriteRenderer`, `PhysicBody`, ...), "
						"kept when the entity has it already; false for an unknown or mandatory component.",
		 .params = {entityId, {"component", String}}, .returns = {{"added", Boolean}}},
		{.table = "entity", .name = "get_field", .function = guarded<luaEntityGetField>,
		 .description = "Value of a field of a component declared by a mod (`components` table of its entry script), "
						"or of a `Planet`, `GravitySource`, `Environment`, `Light` or `Spin` field by its scene key (`radius`, "
						"`strength`, `lowColor`, `sunDisc`, `flare`...) or of the post process of a `Camera` "
						"(`lensFlareIntensity`, `bloom`...): a number, string, boolean, entity, `{x, y[, z]}`, `{r, g, b, a}` or a list. "
						"Any other component is read as its scene file writes it, the path dotted through maps and "
						"lists (`\"rate\"`, `\"shells.1.opacity\"`, lists from 1): a map is a table, a list an array. "
						"Nil when the entity has no such component or field.",
		 .params = {entityId, {"component", String}, {"field", String}}, .returns = {{"value", Any}}},
		{.table = "entity", .name = "set_field", .function = guarded<luaEntitySetField>,
		 .description = "Set a field of a component declared by a mod, or of a `Planet`, `GravitySource`, "
						"`Environment`, `Light`, `Spin` or a `Camera` post process by its scene key; a `Spin` given an "
						"`angle` turns at once and its next tick goes on from it; a `Planet` given a new `graph`, `seed` or `heightResolution` builds its height map "
						"on the workers and keeps its previous ground until then. Any other component, or a dotted path, "
						"is written in its scene file form and read back from it, as an edit in Owl Nest during Play "
						"(a list may grow by one at its end). A vector or a colour is given by its keys (`{x = 1, y = 0, z = 0}`) "
						"or as a list in order (`{1, 0, 0}`). A field the component holds in double precision keeps every digit. A HUD widget keeps the field over its style. False when the entity has no such component or field, "
						"the value is not of the type of the field, or nothing was written.",
		 .params = {entityId, {"component", String}, {"field", String}, {"value", Any}},
		 .returns = {{"set", Boolean}}},
		{.table = "entity", .name = "bind_field", .function = guarded<luaEntityBindField>,
		 .description = "Bind a field of a component of an entity and return its handle, for reads and writes that skip "
						"the lookup of `get_field` and `set_field`: keep the handle (in `on_create`) and pass it to "
						"`read_bound` and `write_bound`. The field is found as `get_field` finds it, once: a component "
						"the entity lacks, a field no source holds, or a dotted path the scene file does not write is "
						"refused with a warning and nil. A handle resolves to nothing once its entity, its component "
						"or its scene is gone, and a handle of a previous scene is refused.",
		 .params = {entityId, {"component", String}, {"field", String}}, .returns = {{"handle", Integer}}},
		{.table = "entity", .name = "read_bound", .function = guarded<luaEntityReadBound>,
		 .description = "Value of a field bound by `entity.bind_field`, as `get_field` returns it; nil when the entity, "
						"its component or its scene is gone, or the handle is of a previous scene.",
		 .params = {{"handle", Integer}}, .returns = {{"value", Any}}},
		{.table = "entity", .name = "write_bound", .function = guarded<luaEntityWriteBound>,
		 .description = "Set a field bound by `entity.bind_field`, as `set_field` sets it; false when nothing was written, "
						"including when the entity, its component or its scene is gone.",
		 .params = {{"handle", Integer}, {"value", Any}}, .returns = {{"set", Boolean}}},
		{.table = "entity", .name = "sound_play", .function = guarded<luaEntitySoundPlay>,
		 .description = "Start the `SoundSource` of the entity (restarting it when it plays); the handle of the sound, "
						"for `sound.set_pitch` and the others, invalid when the entity has none or sound is off.",
		 .params = {entityId}, .returns = {{"handle", Integer}}},
		{.table = "entity", .name = "sound_stop", .function = guarded<luaEntitySoundStop>,
		 .description = "Stop the `SoundSource` of the entity.", .params = {entityId}},
		{.table = "entity", .name = "get_name", .function = guarded<luaEntityGetName>,
		 .description = "Tag of the entity (empty when unknown).", .params = {entityId}, .returns = {{"name", String}}},
		{.table = "entity", .name = "get_children", .function = guarded<luaEntityGetChildren>,
		 .description = "Children of the entity in the hierarchy, as an array of ids (empty when it has none).",
		 .params = {entityId}, .returns = {{"child_ids", Table}}},
		{.table = "entity", .name = "get_parent", .function = guarded<luaEntityGetParent>,
		 .description = "Parent of the entity in the hierarchy, nil for a root.", .params = {entityId},
		 .returns = {{"parent_id", Entity, true}}},
		{.table = "entity", .name = "destroy", .function = guarded<luaEntityDestroy>,
		 .description = "Destroy the entity at the end of the frame, as `scene.destroy_entity`, its children with it; "
						"with `{keep_children = true}`, its children go to its parent (the root without one) now, keeping "
						"their place in the world, and only the entity is destroyed: a part of its assembly takes a body "
						"of its own.",
		 .params = {entityId, {"options", Table, true}}},
		{.table = "entity", .name = "set_parent", .function = guarded<luaEntitySetParent>,
		 .description = "Move the entity under a parent, or to the root with nil; it keeps its place in the world. "
						"False when the parent is the entity itself or one of its children.",
		 .params = {entityId, {"parent_id", Entity, true}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_link", .function = guarded<luaEntityGetLink>,
		 .description = "Entity an `EntityLink` of this entity points at (0 when it has none or the target is missing).",
		 .params = {entityId}, .returns = {{"linked_id", Entity}}},
		{.table = "entity", .name = "set_tint", .function = guarded<luaEntitySetTint>,
		 .description = "Set the colour multiplied into a `SpriteRenderer`, `AnimatedSpriteRenderer`, `MeshRenderer` or "
						"`ParticleEmitter` (hit flash, fade, a burst in the colour of what broke); false when the entity "
						"has none of them. `a` is 1 when omitted.",
		 .params = {entityId, {"r", Number}, {"g", Number}, {"b", Number}, {"a", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_sprite_frame", .function = guarded<luaIsometricSetSpriteFrame>,
		 .description = "Show one frame (from 0, row by row) of the sheet of an `AnimatedSpriteRenderer` and stop its animation there, so one entity picks its picture from its heading; false when the entity has no such sprite.",
		 .params = {entityId, {"frame", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_sprite_frame", .function = guarded<luaIsometricGetSpriteFrame>,
		 .description = "Frame an `AnimatedSpriteRenderer` shows now; nothing when the entity has no such sprite.",
		 .params = {entityId}, .returns = {{"frame", Integer}}},
		{.table = "entity", .name = "get_tint", .function = guarded<luaEntityGetTint>,
		 .description = "Colour multiplied into a `SpriteRenderer`, `AnimatedSpriteRenderer`, `MeshRenderer` or "
						"`ParticleEmitter`; nothing when the entity has none of them.",
		 .params = {entityId},
		 .returns = {{"r", Number}, {"g", Number}, {"b", Number}, {"a", Number}}},
		{.table = "entity", .name = "set_mesh", .function = guarded<luaEntitySetMesh>,
		 .description = "Draw another mesh file (`.gltf`, `.glb`, `.obj`, asset path) with the entity's `MeshRenderer`, "
						"loaded before the next frame; false when the entity has no `MeshRenderer`.",
		 .params = {entityId, {"path", String}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_visible", .function = guarded<luaEntitySetVisible>,
		 .description = "Show or hide the entity in game (its `Visibility`): a hidden entity draws none of its "
						"meshes, sprites, lights or particles, nor do its children; its body, scripts and sound go on. "
						"`set_mesh(id, \"\")` empties a `MeshRenderer` instead. False without an entity.",
		 .params = {entityId, {"visible", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_visible", .function = guarded<luaEntityIsVisible>,
		 .description = "Whether the entity itself is shown in game (`set_visible`); a hidden ancestor hides it "
						"all the same. False without an entity.",
		 .params = {entityId}, .returns = {{"visible", Boolean}}},
		{.table = "entity", .name = "get_mesh", .function = guarded<luaEntityGetMesh>,
		 .description = "Asset path of the mesh file of the entity's `MeshRenderer`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"path", String}}},
		{.table = "entity", .name = "set_material", .function = guarded<luaEntitySetMaterial>,
		 .description = "Give a submesh slot (0-based, -1 for every slot) of the entity's `MeshRenderer` a `.owlmat` "
						"material (asset path, empty for the file's own material); false when the entity has no "
						"`MeshRenderer` or the slot is invalid.",
		 .params = {entityId, {"slot", Number}, {"path", String}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_material_param", .function = guarded<luaEntitySetMaterialParam>,
		 .description = "Override a parameter of the material of a submesh slot (0-based, -1 for every slot) of the "
						"entity's `MeshRenderer`, for this entity only: a field of the material by its `.owlmat` name "
						"(`emissive = {r, g, b}`, `emissiveLuminance`, `baseColor`, `roughness`...) or a parameter of "
						"its graph by name (a number or a list of numbers): a part glowing with its heat or charred, "
						"without a material per part. False when the entity has no `MeshRenderer` or the slot is "
						"invalid.",
		 .params = {entityId, {"slot", Number}, {"name", String}, {"value", Any}},
		 .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_material", .function = guarded<luaEntityGetMaterial>,
		 .description = "Asset path of the `.owlmat` of a submesh slot (0-based) of the entity's `MeshRenderer`, empty "
						"for the file's own material; nothing when it has no `MeshRenderer`.",
		 .params = {entityId, {"slot", Number}}, .returns = {{"path", String}}},
		{.table = "entity", .name = "set_light_color", .function = guarded<luaEntitySetLightColor>,
		 .description = "Set the colour (sRGB, 0 to 1) of the entity's `Light` or `Light2D`; false when it has none.",
		 .params = {entityId, {"r", Number}, {"g", Number}, {"b", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_light_color", .function = guarded<luaEntityGetLightColor>,
		 .description = "Colour of the entity's `Light` or `Light2D`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"r", Number}, {"g", Number}, {"b", Number}}},
		{.table = "entity", .name = "set_light_intensity", .function = guarded<luaEntitySetLightIntensity>,
		 .description = "Set the intensity (at least 0) of the entity's `Light` or `Light2D`; false when it has "
						"none.",
		 .params = {entityId, {"intensity", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_light_intensity", .function = guarded<luaEntityGetLightIntensity>,
		 .description = "Intensity of the entity's `Light` or `Light2D`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"intensity", Number}}},
		{.table = "entity", .name = "set_light_enabled", .function = guarded<luaEntitySetLightEnabled>,
		 .description = "Switch the entity's `Light` or `Light2D` on or off (it keeps its settings); false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_light_enabled", .function = guarded<luaEntityIsLightEnabled>,
		 .description = "Whether the entity's `Light` or `Light2D` shines; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_camera_size", .function = guarded<luaEntitySetCameraSize>,
		 .description = "Set the orthographic size (the height seen, in world units, at least 0.01) of the entity's "
						"`Camera`, so one scene frames levels of any size; false when it has none.",
		 .params = {entityId, {"size", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_camera_size", .function = guarded<luaEntityGetCameraSize>,
		 .description = "Orthographic size of the entity's `Camera`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"size", Number}}},
		{.table = "entity", .name = "set_camera_exposure", .function = guarded<luaEntitySetCameraExposure>,
		 .description = "Set the exposure compensation (EV, from -16 to 16; +1 doubles the brightness) of the entity's "
						"`Camera`, on top of its `ev100` or its automatic exposure; false when it has none.",
		 .params = {entityId, {"exposure", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_camera_exposure", .function = guarded<luaEntityGetCameraExposure>,
		 .description = "Exposure compensation of the entity's `Camera`, in EV; nothing when it has none.",
		 .params = {entityId}, .returns = {{"exposure", Number}}},
		{.table = "entity", .name = "set_environment_intensity", .function = guarded<luaEntitySetEnvironmentIntensity>,
		 .description = "Set the intensity (luminance in cd/m2 of a pixel of 1, at least 0) of the entity's "
						"`Environment`, its sky and its light; false when it has none.",
		 .params = {entityId, {"intensity", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_environment_intensity", .function = guarded<luaEntityGetEnvironmentIntensity>,
		 .description = "Intensity of the entity's `Environment`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"intensity", Number}}},
		{.table = "entity", .name = "set_camera_fov", .function = guarded<luaEntitySetCameraFov>,
		 .description = "Set the vertical field of view (radians, from 0.01 to 3) of the entity's perspective "
						"`Camera` (a zoom, a sprint); false when it has none.",
		 .params = {entityId, {"fov", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_camera_fov", .function = guarded<luaEntityGetCameraFov>,
		 .description = "Vertical field of view of the entity's `Camera`, in radians; nothing when it has none.",
		 .params = {entityId}, .returns = {{"fov", Number}}},
		{.table = "entity", .name = "set_light_range", .function = guarded<luaEntitySetLightRange>,
		 .description = "Set the range (world units, at least 0.01) of the entity's point or spot `Light`, or the "
						"radius of its `Light2D`; false when it has neither.",
		 .params = {entityId, {"range", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_behaviour_tree_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::BehaviourTreeAgent>>,
		 .description = "Switch the entity's `BehaviourTreeAgent` on or off (off stops the tree and its walk); false "
						"when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_behaviour_tree_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::BehaviourTreeAgent>>,
		 .description = "Whether the entity's `BehaviourTreeAgent` runs; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_steering_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::SteeringAgent>>,
		 .description = "Switch the entity's `SteeringAgent` on or off (it stays where it is while off); false when it "
						"has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_steering_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::SteeringAgent>>,
		 .description = "Whether the entity's `SteeringAgent` moves it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_flicker_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::LightFlicker>>,
		 .description = "Switch the entity's `LightFlicker` on or off (the light keeps its authored values while off); "
						"false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_flicker_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::LightFlicker>>,
		 .description = "Whether the entity's `LightFlicker` runs; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "particles_play",
		 .function = guarded<luaEntityParticles<&renderer::ParticleSystem::play>>,
		 .description = "Start or resume the entity's `ParticleEmitter` (its emission and its particles); false when it "
						"has none.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "particles_pause",
		 .function = guarded<luaEntityParticles<&renderer::ParticleSystem::pause>>,
		 .description = "Freeze the particles and the emission of the entity's `ParticleEmitter` where they are; false "
						"when it has none.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "particles_stop",
		 .function = guarded<luaEntityParticles<&renderer::ParticleSystem::stop>>,
		 .description = "Stop the emission of the entity's `ParticleEmitter`; the living particles finish their life. "
						"False when it has none.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "particles_restart",
		 .function = guarded<luaEntityParticles<&renderer::ParticleSystem::restart>>,
		 .description = "Kill the particles of the entity's `ParticleEmitter` and start its emission from the beginning; "
						"false when it has none.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "particles_emit", .function = guarded<luaEntityParticlesEmit>,
		 .description = "Spawn a burst of particles from the entity's `ParticleEmitter` at the next frame, emitting or "
						"not; false when it has none.",
		 .params = {entityId, {"count", Integer}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "particles_is_emitting", .function = guarded<luaEntityParticlesIsEmitting>,
		 .description = "Whether the entity's `ParticleEmitter` plays and emits; nothing when it has none.",
		 .params = {entityId}, .returns = {{"emitting", Boolean}}},
		{.table = "entity", .name = "set_trail_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::Trail>>,
		 .description = "Switch the entity's `Trail` on or off (off clears it); false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_persistent", .function = guarded<luaEntitySetPersistent>,
		 .description = "Carry the entity and its children to the next level (a `Persistent` component, added when "
						"missing), or stop carrying it; false when the entity does not exist.",
		 .params = {entityId, {"persistent", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_persistent", .function = guarded<luaEntityIsPersistent>,
		 .description = "Whether the entity is carried to the next level by an enabled `Persistent` component.",
		 .params = {entityId}, .returns = {{"persistent", Boolean}}},
		{.table = "entity", .name = "set_oscillator_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::Oscillator>>,
		 .description = "Switch the entity's `Oscillator` on or off (it stays where it is while off); false when it "
						"has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_oscillator_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::Oscillator>>,
		 .description = "Whether the entity's `Oscillator` moves it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_patrol_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::Patrol>>,
		 .description = "Switch the entity's `Patrol` on or off (it stops where it is while off); false when it has "
						"none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_patrol_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::Patrol>>,
		 .description = "Whether the entity's `Patrol` walks it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_drift_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::Drift>>,
		 .description = "Switch the entity's `Drift` on or off (it stays where it is while off); false when it has "
						"none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_drift_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::Drift>>,
		 .description = "Whether the entity's `Drift` moves it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_gravity_source_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::GravitySource>>,
		 .description = "Switch the entity's `GravitySource` field on or off; false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_gravity_source_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::GravitySource>>,
		 .description = "Whether the entity's `GravitySource` pulls; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_simulation_lod_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::SimulationLod>>,
		 .description = "Allow the entity's `SimulationLod` to demote it, or keep it fully simulated; false when it has "
						"none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_simulation_lod_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::SimulationLod>>,
		 .description = "Whether the entity's `SimulationLod` may demote it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "is_demoted", .function = guarded<luaEntityIsDemoted>,
		 .description = "Whether the entity's `SimulationLod` demoted it: its script runs `on_coarse_tick` instead of "
						"`on_update` and `on_tick`.",
		 .params = {entityId}, .returns = {{"demoted", Boolean}}},
		{.table = "entity", .name = "set_hud_marker_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::HudMarker>>,
		 .description = "Show or hide the entity's `HudMarker`, the HUD icon anchored to it; false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_hud_marker_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::HudMarker>>,
		 .description = "Whether the entity's `HudMarker` is drawn; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_hud_marker_label", .function = guarded<luaEntitySetHudMarkerLabel>,
		 .description = "Set the label of the entity's `HudMarker`; false when it has none.",
		 .params = {entityId, {"label", String}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_follow_target_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::FollowTarget>>,
		 .description = "Switch the entity's `FollowTarget` on or off (it stays where it is while off); false when it "
						"has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_follow_target_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::FollowTarget>>,
		 .description = "Whether the entity's `FollowTarget` places it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "get_time_of_day", .function = guarded<luaEntityGetTimeOfDay>,
		 .description = "Time of day of the entity's `DayNightCycle`, in hours from 0 to 24; nothing when it has none.",
		 .params = {entityId}, .returns = {{"hours", Number}}},
		{.table = "entity", .name = "set_time_of_day", .function = guarded<luaEntitySetTimeOfDay>,
		 .description = "Set the time of day of the entity's `DayNightCycle`, in hours (wrapped to 0 to 24); false when "
						"it has none.",
		 .params = {entityId, {"hours", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_day_night_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::DayNightCycle>>,
		 .description = "Let the hours of the entity's `DayNightCycle` advance or freeze them; false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_day_night_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::DayNightCycle>>,
		 .description = "Whether the hours of the entity's `DayNightCycle` advance; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_first_person_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::FirstPersonController>>,
		 .description = "Switch the entity's `FirstPersonController` on or off (scripts move it while off); false "
						"when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_first_person_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::FirstPersonController>>,
		 .description = "Whether the entity's `FirstPersonController` walks it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_ship_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::ShipController>>,
		 .description = "Switch the entity's `ShipController` on or off (scripts move it while off); false when it has "
						"none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_ship_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::ShipController>>,
		 .description = "Whether the entity's `ShipController` flies it; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "get_ship_velocity", .function = guarded<luaEntityGetShipVelocity>,
		 .description = "Velocity of the entity's `ShipController` in world space, in metres per second; nothing when "
						"it has none.",
		 .params = {entityId}, .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "entity", .name = "set_ship_velocity", .function = guarded<luaEntitySetShipVelocity>,
		 .description = "Set the velocity of the entity's `ShipController` in world space, in metres per second (a "
						"rebound, a knock); false when it has none.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_ship_speed", .function = guarded<luaEntityGetShipSpeed>,
		 .description = "Speed of the entity's `ShipController`, in metres per second; nothing when it has none.",
		 .params = {entityId}, .returns = {{"speed", Number}}},
		{.table = "entity", .name = "get_ship_throttle", .function = guarded<luaEntityGetShipThrottle>,
		 .description = "Throttle of the entity's `ShipController`, from -1 (reverse) to 1 (full ahead): the thrust "
						"input of the frame, or the persistent throttle with a `throttleRate`; nothing when it has none.",
		 .params = {entityId}, .returns = {{"throttle", Number}}},
		{.table = "entity", .name = "set_ship_throttle", .function = guarded<luaEntitySetShipThrottle>,
		 .description = "Set the persistent throttle of the entity's `ShipController` (cut to 0, full ahead), from its "
						"`minThrottle` to 1; false when it has none.",
		 .params = {entityId, {"throttle", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_ship_turn", .function = guarded<luaEntitySetShipTurn>,
		 .description = "Turn the entity's `ShipController` next frame on top of the `look` action, as shares of its "
						"turn rate from -1 to 1: `x` turns right, `y` lowers the nose (screen directions, never "
						"inverted); call it every frame of the turn. False when it has none.",
		 .params = {entityId, {"x", Number}, {"y", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_ship_assist", .function = guarded<luaEntitySetShipAssist>,
		 .description = "Switch the flight assist of the entity's `ShipController` on or off; false when it has none.",
		 .params = {entityId, {"assist", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_ship_invert_pitch", .function = guarded<luaEntitySetShipInvertPitch>,
		 .description = "Invert the pitch of the entity's `ShipController` (stick or mouse forward raises the nose); "
						"false when it has none.",
		 .params = {entityId, {"invert", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_ship_assist_on", .function = guarded<luaEntityIsShipAssistOn>,
		 .description = "Whether the flight assist of the entity's `ShipController` stabilises it; nothing when it has "
						"none.",
		 .params = {entityId}, .returns = {{"assist", Boolean}}},
		{.table = "entity", .name = "set_render_target_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::RenderTarget>>,
		 .description = "Switch the entity's `RenderTarget` on or off (its image keeps the last frame while off); "
						"false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_camera_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::Camera>>,
		 .description = "Switch the entity's `Camera` on or off. A disabled main camera draws none of its passes "
						"(world, shadows, post process): the frame is cleared and the HUD drawn over it, for a "
						"full-screen map or menu covering the scene. A disabled `RenderTarget` camera keeps its last "
						"image. False when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_camera_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::Camera>>,
		 .description = "Whether the entity's `Camera` draws its view; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_render_target_isolated", .function = guarded<luaEntitySetRenderTargetIsolated>,
		 .description = "Make the entity's `RenderTarget` draw a renderer-stack layer alone (an isolated view, the main "
						"view then leaves the layer out), or give it back to the world; false when it has no "
						"`RenderTarget`.",
		 .params = {entityId, {"layer", String}, {"isolated", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "refresh_render_target", .function = guarded<luaEntityRefreshRenderTarget>,
		 .description = "Ask for a redraw of the entity's `RenderTarget` when it is drawn on request (`Update` "
						"`OnRequest`): its image is drawn for the next frames, then kept. False when it has no "
						"`RenderTarget`.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_light_cascade_splits", .function = guarded<luaEntitySetLightCascadeSplits>,
		 .description = "Set the end distance of the first shadow cascades of the entity's directional `Light`, from the "
						"camera, in world units and increasing (at most 4, such as `{20, 200, 2000}`); an empty "
						"array goes back to the automatic distribution. False when it has no `Light`.",
		 .params = {entityId, {"splits", Table}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_particle_soft_distance", .function = guarded<luaEntitySetParticleSoftDistance>,
		 .description = "Set the depth fade of the entity's `ParticleEmitter`, in world units: its particles fade out "
						"within that distance of the 3D geometry behind them; 0 turns it off. False when it has no "
						"emitter.",
		 .params = {entityId, {"distance", Number}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_particle_lighting", .function = guarded<luaEntitySetParticleLighting>,
		 .description = "Light the particles of the entity's alpha-blended `ParticleEmitter` by the sun and the "
						"ambient (`lit`), and draw them into the sun shadow with their opacity as a coverage "
						"(`cast_shadows`). False when it has no emitter.",
		 .params = {entityId, {"lit", Boolean}, {"cast_shadows", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "volume_inject", .function = guarded<luaEntityVolumeInject>,
		 .description = "Puff smoke into the entity's `Volume` of the `Grid` source: a ball of density `amount` (1 by "
						"default) at its centre falling to 0 at `radius`, at a point in world coordinates; it is "
						"carried by the wind and fades over the dissipation of the volume. False when it has no grid "
						"volume.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}, {"radius", Number},
					{"amount", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "volume_clear", .function = guarded<luaEntityVolumeClear>,
		 .description = "Empty the smoke grid of the entity's `Volume`; false when it has none.",
		 .params = {entityId}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "get_volume_smoke", .function = guarded<luaEntityGetVolumeSmoke>,
		 .description = "Density of the smoke of the entity's `Volume` at a point in world coordinates; 0 outside it or "
						"without smoke.",
		 .params = {entityId, {"x", Number}, {"y", Number}, {"z", Number}}, .returns = {{"density", Number}}},
		{.table = "entity", .name = "set_volume_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::Volume>>,
		 .description = "Show or hide the entity's `Volume`; false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "set_decal_enabled",
		 .function = guarded<luaEntitySetBehaviourEnabled<scene::component::Decal>>,
		 .description = "Show or hide the entity's `Decal`; false when it has none.",
		 .params = {entityId, {"enabled", Boolean}}, .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_decal_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::Decal>>,
		 .description = "Whether the entity's `Decal` is drawn; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
		{.table = "entity", .name = "set_decal_tint", .function = guarded<luaEntitySetDecalTint>,
		 .description = "Set the tint of the entity's `Decal` (red, green, blue, alpha from 0 to 1, as authored in "
						"sRGB; alpha 1 by default), to fade it or colour it; false when it has none.",
		 .params = {entityId, {"r", Number}, {"g", Number}, {"b", Number}, {"a", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "entity", .name = "is_render_target_enabled",
		 .function = guarded<luaEntityIsBehaviourEnabled<scene::component::RenderTarget>>,
		 .description = "Whether the entity's `RenderTarget` is switched on; nothing when it has none.",
		 .params = {entityId}, .returns = {{"enabled", Boolean}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
