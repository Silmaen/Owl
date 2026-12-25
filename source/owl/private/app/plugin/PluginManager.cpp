/**
 * @file PluginManager.cpp
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "app/plugin/PluginManager.h"

#include "PluginRenderLayer.h"
#include "SharedLibrary.h"
#include "core/Log.h"
#include "data/assets/pack/ExtensionRegistry.h"
#include "data/assets/pack/PackFormat.h"
#include "platform/AtomicFile.h"
#include "platform/UserDirectory.h"
#include "renderer/RenderLayerFactory.h"
#include "renderer/Renderer.h"
#include "renderer/Renderer2D.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/PhysicsSteps.h"
#include "scene/Scene.h"
#include "scene/ScriptedComponents.h"
#include "scene/component/Transform.h"
#include "script/ScriptEngine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

static_assert(OWL_PLUGIN_API_MAJOR == OWL_MAJOR && OWL_PLUGIN_API_MINOR == OWL_MINOR,
			  "The plugin interface version follows the engine version: update PluginApi.h.");

// Fields of a Lua call crossing the plugin interface.
struct OwlTable {
	// The fields.
	std::map<std::string, owl::script::HostValue> fields;
	// Message of the Lua error raised when the call fails.
	std::string error;
};

// The engine's record of one loaded plugin.
struct OwlPlugin {
	// Id of the pack carrying it.
	std::string packId;
	// Name in the manifest.
	std::string name;
	// The binary; empty for a plugin linked into the game.
	std::filesystem::path binary;
	// What it says of itself.
	owl::app::plugin::PluginInfo info;
	// The open binary.
	owl::app::plugin::SharedLibrary library;
	// Its entry points.
	OwlPluginEntryPoints entry{};
	// The functions given to it.
	OwlPluginHost host{};
	// False once it unloads: the closures the engine keeps stop calling it.
	owl::shared<bool> alive = owl::mkShared<bool>(true);
	// Dotted paths of its Lua functions.
	std::vector<std::string> luaFunctions;
	// Keys of its components.
	std::vector<std::string> components;
	// Its render layer families.
	std::vector<owl::shared<owl::app::plugin::PluginLayerFamily>> families;
	// Registered names of its physics steps (`<pack id>/<name>`).
	std::vector<std::string> physicsSteps;
};

namespace owl::app::plugin {

namespace {

using data::assets::pack::ExtensionPermission;

auto staticPlugins() -> std::map<std::string, OwlPluginEntryPoints>& {
	static std::map<std::string, OwlPluginEntryPoints> map;
	return map;
}

auto staticPluginsMutex() -> std::mutex& {
	static std::mutex mutex;
	return mutex;
}

auto findStaticPlugin(const std::string& iName) -> std::optional<OwlPluginEntryPoints> {
	const std::scoped_lock<std::mutex> lock{staticPluginsMutex()};
	if (const auto found = staticPlugins().find(iName); found != staticPlugins().end())
		return found->second;
	return std::nullopt;
}

// The C interface names engine objects by opaque types: these read them back as what they are.
auto toScene(OwlScene* iScene) -> scene::Scene* { return reinterpret_cast<scene::Scene*>(iScene); }

auto fromScene(scene::Scene& iScene) -> OwlScene* { return reinterpret_cast<OwlScene*>(&iScene); }

auto findEntity(OwlScene* iScene, const OwlEntity iEntity) -> scene::Entity {
	if (iScene == nullptr || iEntity == 0)
		return {};
	return toScene(iScene)->findEntityByUUID(core::UUID{iEntity});
}

void hostLog(OwlPlugin* iPlugin, const uint32_t iLevel, const char* iMessage) {
	const std::string_view name = iPlugin != nullptr ? std::string_view{iPlugin->name} : std::string_view{"?"};
	const std::string_view message = iMessage != nullptr ? std::string_view{iMessage} : std::string_view{};
	switch (iLevel) {
		case OWL_LOG_TRACE:
			OWL_CORE_TRACE("Plugin {}: {}", name, message)
			break;
		case OWL_LOG_DEBUG:
			OWL_CORE_DEBUG("Plugin {}: {}", name, message)
			break;
		case OWL_LOG_INFO:
			OWL_CORE_INFO("Plugin {}: {}", name, message)
			break;
		case OWL_LOG_WARN:
			OWL_CORE_WARN("Plugin {}: {}", name, message)
			break;
		default:
			OWL_CORE_ERROR("Plugin {}: {}", name, message)
			break;
	}
}

auto hostRegisterLuaFunction(OwlPlugin* iPlugin, const char* iPath, const OwlLuaFunction iFunction, void* iUserData)
		-> int {
	if (iPlugin == nullptr || iPath == nullptr || iFunction == nullptr || std::string_view{iPath}.empty()) {
		OWL_CORE_WARN("Plugin: A Lua function needs a path and a function.")
		return 0;
	}
	std::string path{iPath};
	script::ScriptEngine::registerHostFunction(
			path,
			[iFunction, iUserData, alive = iPlugin->alive,
			 path](const std::map<std::string, script::HostValue>& iArgs) -> script::HostResult {
				if (!*alive)
					return {.ok = false, .error = std::format("{}: its plugin is unloaded.", path), .fields = {}};
				const OwlTable args{.fields = iArgs, .error = {}};
				OwlTable results;
				if (iFunction(iUserData, &args, &results) == 0)
					return {.ok = false,
							.error = results.error.empty() ? std::format("{}: the call failed.", path) : results.error,
							.fields = {}};
				return {.ok = true, .error = {}, .fields = std::move(results.fields)};
			});
	iPlugin->luaFunctions.push_back(std::move(path));
	return 1;
}

auto toProperty(const OwlFieldDesc& iField) -> std::optional<script::ScriptProperty> {
	if (iField.name == nullptr || std::string_view{iField.name}.empty())
		return std::nullopt;
	script::ScriptProperty property;
	property.name = iField.name;
	const auto& value = iField.defaultValue;
	switch (iField.type) {
		case OWL_FIELD_FLOAT:
			property.type = script::ScriptPropertyType::Float;
			property.value = static_cast<float>(value[0]);
			break;
		case OWL_FIELD_INT:
			property.type = script::ScriptPropertyType::Int;
			property.value = static_cast<int64_t>(value[0]);
			break;
		case OWL_FIELD_STRING:
			property.type = script::ScriptPropertyType::String;
			property.value = std::string{iField.defaultText != nullptr ? iField.defaultText : ""};
			break;
		case OWL_FIELD_BOOL:
			property.type = script::ScriptPropertyType::Bool;
			property.value = value[0] != 0.0;
			break;
		case OWL_FIELD_COLOR:
			property.type = script::ScriptPropertyType::Color;
			property.value = std::array{static_cast<float>(value[0]), static_cast<float>(value[1]),
										static_cast<float>(value[2]), static_cast<float>(value[3])};
			break;
		case OWL_FIELD_VEC2:
			property.type = script::ScriptPropertyType::Vec2;
			property.value = std::array{static_cast<float>(value[0]), static_cast<float>(value[1])};
			break;
		case OWL_FIELD_VEC3:
			property.type = script::ScriptPropertyType::Vec3;
			property.value = std::array{static_cast<float>(value[0]), static_cast<float>(value[1]),
										static_cast<float>(value[2])};
			break;
		case OWL_FIELD_ENTITY:
			property.type = script::ScriptPropertyType::Entity;
			property.value = static_cast<uint64_t>(value[0]);
			break;
		default:
			return std::nullopt;
	}
	property.defaultValue = property.value;
	if ((iField.flags & OWL_FIELD_HAS_MIN) != 0)
		property.min = iField.min;
	if ((iField.flags & OWL_FIELD_HAS_MAX) != 0)
		property.max = iField.max;
	if ((iField.flags & OWL_FIELD_HAS_STEP) != 0)
		property.step = iField.step;
	return property;
}

auto hostRegisterComponent(OwlPlugin* iPlugin, const OwlComponentDesc* iComponent) -> int {
	if (iPlugin == nullptr || iComponent == nullptr || iComponent->key == nullptr ||
		(iComponent->fieldCount > 0 && iComponent->fields == nullptr)) {
		OWL_CORE_WARN("Plugin: A component needs a key and its fields.")
		return 0;
	}
	scene::ScriptedComponentType type{.key = iComponent->key,
									  .extensionId = iPlugin->packId,
									  .fields = {},
									  .native = true};
	for (const auto& field: std::span{iComponent->fields, iComponent->fieldCount}) {
		auto property = toProperty(field);
		if (!property) {
			OWL_CORE_WARN("Plugin {}: Component '{}' has a field without a name or of an unknown type.", iPlugin->name,
						  type.key)
			return 0;
		}
		type.fields.push_back(std::move(*property));
	}
	if (!scene::ScriptedComponents::registerType(type)) {
		OWL_CORE_WARN("Plugin {}: Component '{}' is not registered.", iPlugin->name, type.key)
		return 0;
	}
	if (!std::ranges::contains(iPlugin->components, type.key))
		iPlugin->components.push_back(type.key);
	return 1;
}

auto hostRegisterRenderLayer(OwlPlugin* iPlugin, const OwlRenderLayerDesc* iLayer) -> int {
	if (iPlugin == nullptr || iLayer == nullptr || iLayer->type == nullptr || iLayer->render == nullptr ||
		std::string_view{iLayer->type}.empty()) {
		OWL_CORE_WARN("Plugin: A render layer needs a type key and a render function.")
		return 0;
	}
	if (renderer::RenderLayerFactory::hasType(iLayer->type)) {
		OWL_CORE_WARN("Plugin {}: Render layer type '{}' is taken.", iPlugin->name, iLayer->type)
		return 0;
	}
	auto family = mkShared<PluginLayerFamily>();
	family->type = iLayer->type;
	family->desc = *iLayer;
	family->desc.type = family->type.c_str();
	renderer::RenderLayerFactory::registerType(family->type,
											   [family](const std::string& iName) -> shared<renderer::RenderLayer> {
												   return mkShared<PluginRenderLayer>(family, iName);
											   });
	iPlugin->families.push_back(std::move(family));
	return 1;
}

auto hostRegisterPhysicsStep(OwlPlugin* iPlugin, const char* iName, const OwlPhysicsStep iStep, void* iUserData)
		-> int {
	if (iPlugin == nullptr || iName == nullptr || iStep == nullptr || std::string_view{iName}.empty()) {
		OWL_CORE_WARN("Plugin: A physics step needs a name and a function.")
		return 0;
	}
	auto name = std::format("{}/{}", iPlugin->packId, iName);
	if (!scene::PhysicsSteps::add(
				name,
				[iStep, iUserData, alive = iPlugin->alive](scene::Scene& ioScene, const double iDeltaSeconds) -> void {
					if (*alive)
						iStep(iUserData, fromScene(ioScene), iDeltaSeconds);
				}))
		return 0;
	if (!std::ranges::contains(iPlugin->physicsSteps, name))
		iPlugin->physicsSteps.push_back(std::move(name));
	return 1;
}

auto findField(const OwlTable* iTable, const char* iKey) -> const script::HostValue* {
	if (iTable == nullptr || iKey == nullptr)
		return nullptr;
	const auto found = iTable->fields.find(iKey);
	return found != iTable->fields.end() ? &found->second : nullptr;
}

auto hostTableGetNumber(const OwlTable* iTable, const char* iKey, double* oValue) -> int {
	const auto* value = findField(iTable, iKey);
	if (value == nullptr || oValue == nullptr)
		return 0;
	if (const auto* number = std::get_if<double>(value); number != nullptr)
		*oValue = *number;
	else if (const auto* integer = std::get_if<int64_t>(value); integer != nullptr)
		*oValue = static_cast<double>(*integer);
	else if (const auto* boolean = std::get_if<bool>(value); boolean != nullptr)
		*oValue = *boolean ? 1.0 : 0.0;
	else
		return 0;
	return 1;
}

auto hostTableGetString(const OwlTable* iTable, const char* iKey) -> const char* {
	const auto* value = findField(iTable, iKey);
	const auto* text = value != nullptr ? std::get_if<std::string>(value) : nullptr;
	return text != nullptr ? text->c_str() : nullptr;
}

void hostTableSetNumber(OwlTable* iTable, const char* iKey, const double iValue) {
	if (iTable != nullptr && iKey != nullptr)
		iTable->fields[iKey] = iValue;
}

void hostTableSetInteger(OwlTable* iTable, const char* iKey, const int64_t iValue) {
	if (iTable != nullptr && iKey != nullptr)
		iTable->fields[iKey] = iValue;
}

void hostTableSetBool(OwlTable* iTable, const char* iKey, const int iValue) {
	if (iTable != nullptr && iKey != nullptr)
		iTable->fields[iKey] = iValue != 0;
}

void hostTableSetString(OwlTable* iTable, const char* iKey, const char* iValue) {
	if (iTable != nullptr && iKey != nullptr)
		iTable->fields[iKey] = std::string{iValue != nullptr ? iValue : ""};
}

void hostTableSetError(OwlTable* iTable, const char* iMessage) {
	if (iTable != nullptr)
		iTable->error = iMessage != nullptr ? iMessage : "";
}

void hostForEachEntity(OwlScene* iScene, const char* iComponentKey, const OwlEntityVisitor iVisitor, void* iUserData) {
	if (iScene == nullptr || iComponentKey == nullptr || iVisitor == nullptr)
		return;
	auto& scene = *toScene(iScene);
	const std::string key{iComponentKey};
	if (scene::ScriptedComponents::findType(key) != nullptr) {
		scene::ScriptedComponents::forEach(
				scene, key,
				[&](const scene::Entity& iEntity, scene::component::ScriptedComponent& /*ioValues*/) -> void {
					iVisitor(iUserData, iScene, iEntity.getUUID());
				});
		return;
	}
	const auto* descriptor = scene::ComponentRegistry::find(key);
	if (descriptor == nullptr)
		return;
	for (const auto& entity: scene.getAllEntities())
		if (descriptor->has(entity))
			iVisitor(iUserData, iScene, entity.getUUID());
}

auto hostHasComponent(OwlScene* iScene, const OwlEntity iEntity, const char* iComponentKey) -> int {
	const auto entity = findEntity(iScene, iEntity);
	if (!entity || iComponentKey == nullptr)
		return 0;
	const auto* descriptor = scene::ComponentRegistry::find(iComponentKey);
	return descriptor != nullptr && descriptor->has(entity) ? 1 : 0;
}

auto hostGetTransform(OwlScene* iScene, const OwlEntity iEntity, OwlTransform* oTransform) -> int {
	const auto entity = findEntity(iScene, iEntity);
	if (!entity || oTransform == nullptr || !entity.hasComponent<scene::component::Transform>())
		return 0;
	const auto& transform = entity.getComponent<scene::component::Transform>().transform;
	for (size_t axis = 0; axis < 3; ++axis) {
		oTransform->translation[axis] = transform.translation()[axis];
		oTransform->rotation[axis] = transform.rotation()[axis];
		oTransform->scale[axis] = transform.scale()[axis];
	}
	return 1;
}

auto hostSetTransform(OwlScene* iScene, const OwlEntity iEntity, const OwlTransform* iTransform) -> int {
	auto entity = findEntity(iScene, iEntity);
	if (!entity || iTransform == nullptr || !entity.hasComponent<scene::component::Transform>())
		return 0;
	auto& transform = entity.getComponent<scene::component::Transform>().transform;
	for (size_t axis = 0; axis < 3; ++axis) {
		transform.translation()[axis] = iTransform->translation[axis];
		transform.rotation()[axis] = iTransform->rotation[axis];
		transform.scale()[axis] = iTransform->scale[axis];
	}
	return 1;
}

auto findScriptedField(OwlScene* iScene, const OwlEntity iEntity, const char* iComponentKey, const char* iField)
		-> script::ScriptProperty* {
	const auto entity = findEntity(iScene, iEntity);
	if (!entity || iComponentKey == nullptr || iField == nullptr)
		return nullptr;
	auto* values = scene::ScriptedComponents::get(entity, iComponentKey);
	return values != nullptr ? values->find(iField) : nullptr;
}

auto hostGetField(OwlScene* iScene, const OwlEntity iEntity, const char* iComponentKey, const char* iField,
				  double oValues[4]) -> uint32_t {
	const auto* field = findScriptedField(iScene, iEntity, iComponentKey, iField);
	if (field == nullptr || oValues == nullptr)
		return 0;
	const std::span out{oValues, 4};
	return std::visit(
			[&out]<typename T>(const T& iValue) -> uint32_t {
				if constexpr (std::is_same_v<T, float> || std::is_same_v<T, int64_t> || std::is_same_v<T, uint64_t>) {
					out[0] = static_cast<double>(iValue);
					return 1;
				} else if constexpr (std::is_same_v<T, bool>) {
					out[0] = iValue ? 1.0 : 0.0;
					return 1;
				} else if constexpr (std::is_same_v<T, std::array<float, 2>> ||
									 std::is_same_v<T, std::array<float, 3>> ||
									 std::is_same_v<T, std::array<float, 4>>) {
					for (size_t index = 0; index < iValue.size(); ++index)
						out[index] = static_cast<double>(iValue[index]);
					return static_cast<uint32_t>(iValue.size());
				} else {
					return 0;
				}
			},
			field->value);
}

auto hostSetField(OwlScene* iScene, const OwlEntity iEntity, const char* iComponentKey, const char* iField,
				  const double* iValues, const uint32_t iCount) -> int {
	auto* field = findScriptedField(iScene, iEntity, iComponentKey, iField);
	if (field == nullptr || iValues == nullptr || iCount == 0)
		return 0;
	const std::span values{iValues, iCount};
	auto floats = [&values]<size_t N>() -> std::optional<std::array<float, N>> {
		if (values.size() < N)
			return std::nullopt;
		std::array<float, N> out{};
		for (size_t index = 0; index < N; ++index) out[index] = static_cast<float>(values[index]);
		return out;
	};
	switch (field->type) {
		case script::ScriptPropertyType::Float:
			field->value = static_cast<float>(values[0]);
			return 1;
		case script::ScriptPropertyType::Int:
			field->value = static_cast<int64_t>(values[0]);
			return 1;
		case script::ScriptPropertyType::Bool:
			field->value = values[0] != 0.0;
			return 1;
		case script::ScriptPropertyType::Entity:
			field->value = static_cast<uint64_t>(values[0]);
			return 1;
		case script::ScriptPropertyType::Vec2:
			if (const auto vec = floats.template operator()<2>(); vec) {
				field->value = *vec;
				return 1;
			}
			return 0;
		case script::ScriptPropertyType::Vec3:
			if (const auto vec = floats.template operator()<3>(); vec) {
				field->value = *vec;
				return 1;
			}
			return 0;
		case script::ScriptPropertyType::Color:
			if (const auto vec = floats.template operator()<4>(); vec) {
				field->value = *vec;
				return 1;
			}
			return 0;
		case script::ScriptPropertyType::String:
		case script::ScriptPropertyType::Numbers:
		case script::ScriptPropertyType::Strings:
			return 0;
	}
	return 0;
}

void hostDrawQuad(OwlDrawContext* iContext, const OwlQuad* iQuad) {
	if (iContext == nullptr || iContext->renderer == nullptr || iQuad == nullptr)
		return;
	renderer::Quad2DData quad;
	quad.transform = math::Transform{{iQuad->position[0], iQuad->position[1], iQuad->position[2]},
									 {0.f, 0.f, iQuad->rotation},
									 {iQuad->size[0], iQuad->size[1], 1.f}};
	quad.color = {iQuad->color[0], iQuad->color[1], iQuad->color[2], iQuad->color[3]};
	iContext->renderer->get2D().drawQuad(quad);
}

void hostDrawCircle(OwlDrawContext* iContext, const OwlCircle* iCircle) {
	if (iContext == nullptr || iContext->renderer == nullptr || iCircle == nullptr)
		return;
	renderer::CircleData circle;
	const float diameter = iCircle->radius * 2.f;
	circle.transform = math::Transform{{iCircle->position[0], iCircle->position[1], iCircle->position[2]},
									   {0.f, 0.f, 0.f},
									   {diameter, diameter, 1.f}};
	circle.color = {iCircle->color[0], iCircle->color[1], iCircle->color[2], iCircle->color[3]};
	circle.thickness = iCircle->thickness;
	circle.fade = iCircle->fade;
	iContext->renderer->get2D().drawCircle(circle);
}

auto hostGetLayerName(const OwlDrawContext* iContext) -> const char* {
	return iContext != nullptr && iContext->layerName != nullptr ? iContext->layerName->c_str() : "";
}

void fillHost(OwlPlugin& ioPlugin) {
	auto& host = ioPlugin.host;
	host.structSize = sizeof(OwlPluginHost);
	host.apiMajor = OWL_PLUGIN_API_MAJOR;
	host.apiMinor = OWL_PLUGIN_API_MINOR;
	host.plugin = &ioPlugin;
	host.packId = ioPlugin.packId.c_str();
	host.log = &hostLog;
	host.registerLuaFunction = &hostRegisterLuaFunction;
	host.registerComponent = &hostRegisterComponent;
	host.registerRenderLayer = &hostRegisterRenderLayer;
	host.registerPhysicsStep = &hostRegisterPhysicsStep;
	host.tableGetNumber = &hostTableGetNumber;
	host.tableGetString = &hostTableGetString;
	host.tableSetNumber = &hostTableSetNumber;
	host.tableSetInteger = &hostTableSetInteger;
	host.tableSetBool = &hostTableSetBool;
	host.tableSetString = &hostTableSetString;
	host.tableSetError = &hostTableSetError;
	host.forEachEntity = &hostForEachEntity;
	host.hasComponent = &hostHasComponent;
	host.getTransform = &hostGetTransform;
	host.setTransform = &hostSetTransform;
	host.getField = &hostGetField;
	host.setField = &hostSetField;
	host.drawQuad = &hostDrawQuad;
	host.drawCircle = &hostDrawCircle;
	host.getLayerName = &hostGetLayerName;
}

// Takes back what a plugin registered, so the engine never calls it again.
void withdraw(OwlPlugin& ioPlugin) {
	*ioPlugin.alive = false;
	for (const auto& path: ioPlugin.luaFunctions) std::ignore = script::ScriptEngine::unregisterHostFunction(path);
	for (const auto& key: ioPlugin.components) std::ignore = scene::ScriptedComponents::unregisterType(key);
	for (const auto& name: ioPlugin.physicsSteps) std::ignore = scene::PhysicsSteps::remove(name);
	for (const auto& family: ioPlugin.families) {
		std::ignore = renderer::RenderLayerFactory::unregisterType(family->type);
		family->release();
	}
}

auto toInfo(const OwlPluginInfo& iInfo) -> PluginInfo {
	return {.name = iInfo.name != nullptr ? iInfo.name : "",
			.version = iInfo.version != nullptr ? iInfo.version : "",
			.description = iInfo.description != nullptr ? iInfo.description : "",
			.apiMajor = iInfo.apiMajor,
			.apiMinor = iInfo.apiMinor};
}

auto readEntryPoints(const SharedLibrary& iLibrary) -> std::optional<OwlPluginEntryPoints> {
	// Entry points are functions whose addresses the platform loader returns as `void*`.
	OwlPluginEntryPoints entry{
			.info = reinterpret_cast<OwlPluginInfoFunction>(iLibrary.getSymbol(OWL_PLUGIN_INFO_SYMBOL)),
			.load = reinterpret_cast<OwlPluginLoadFunction>(iLibrary.getSymbol(OWL_PLUGIN_LOAD_SYMBOL)),
			.unload = reinterpret_cast<OwlPluginUnloadFunction>(iLibrary.getSymbol(OWL_PLUGIN_UNLOAD_SYMBOL))};
	if (entry.info == nullptr || entry.load == nullptr)
		return std::nullopt;
	return entry;
}

auto leftOutStatus(const std::string& iPackId, const std::string& iName, const std::filesystem::path& iBinary,
				   const PluginError iError) -> PluginStatus {
	return {.packId = iPackId,
			.name = iName,
			.binary = iBinary,
			.info = {},
			.loaded = false,
			.issue = std::string{describe(iError)},
			.luaFunctions = {},
			.components = {},
			.renderLayers = {},
			.physicsSteps = {}};
}

auto openLibrary(const std::filesystem::path& iBinary, SharedLibrary& oLibrary) -> expected<void, PluginError> {
	if (!SharedLibrary::isSupported()) {
		OWL_CORE_WARN("Plugin: '{}' not loaded, this platform links its plugins.", iBinary.string())
		return unexpected{PluginError::Unsupported};
	}
	std::string error;
	if (!oLibrary.open(iBinary, error)) {
		OWL_CORE_WARN("Plugin: '{}' does not open ({}).", iBinary.string(), error)
		return unexpected{PluginError::OpenFailed};
	}
	return {};
}

}// namespace

auto describe(const PluginError iError) -> std::string_view {
	switch (iError) {
		case PluginError::NotAllowed:
			return "the game does not allow native plugins";
		case PluginError::NoBinary:
			return "no binary for this platform";
		case PluginError::Unsupported:
			return "this platform links its plugins into the game";
		case PluginError::OpenFailed:
			return "the binary does not open";
		case PluginError::NoEntryPoint:
			return "the binary exports no plugin entry point";
		case PluginError::OtherMajor:
			return "built for another major version of the engine";
		case PluginError::NewerMinor:
			return "built for a later version of the engine";
		case PluginError::NameMismatch:
			return "the binary holds another plugin";
		case PluginError::LoadFailed:
			return "the plugin failed to load";
		case PluginError::AlreadyLoaded:
			return "already loaded";
	}
	return "unknown error";
}

auto getPluginPlatform() -> std::string_view {
#if defined(OWL_PLATFORM_WEB)
	return "web";
#elif defined(OWL_PLATFORM_ANDROID)
	return "android-arm64";
#elif defined(OWL_PLATFORM_WINDOWS)
	return "windows-x64";
#elif defined(OWL_PLATFORM_LINUX) && defined(__aarch64__)
	return "linux-arm64";
#elif defined(OWL_PLATFORM_LINUX)
	return "linux-x64";
#else
	return "unknown";
#endif
}

auto checkApiVersion(const uint32_t iMajor, const uint32_t iMinor) -> expected<void, PluginError> {
	if (iMajor != OWL_PLUGIN_API_MAJOR)
		return unexpected{PluginError::OtherMajor};
	if (iMinor > OWL_PLUGIN_API_MINOR)
		return unexpected{PluginError::NewerMinor};
	return {};
}

struct PluginManager::Impl {
	// The loaded plugins, in load order.
	std::vector<uniq<OwlPlugin>> plugins;
	// The plugins the last `sync` left out.
	std::vector<PluginStatus> leftOut;
	// Folders where missing binaries are looked for.
	std::vector<std::filesystem::path> searchFolders;

	auto load(const std::string& iPackId, const std::string& iName, const std::filesystem::path& iBinary,
			  SharedLibrary iLibrary, const OwlPluginEntryPoints& iEntry) -> expected<void, PluginError>;

	static void unload(OwlPlugin& ioPlugin);

	[[nodiscard]] auto resolveBinary(const data::assets::pack::ExtensionPack& iPack,
									 const data::assets::pack::ExtensionPlugin& iPlugin) const
			-> expected<std::filesystem::path, PluginError>;
};

auto PluginManager::Impl::load(const std::string& iPackId, const std::string& iName,
							   const std::filesystem::path& iBinary, SharedLibrary iLibrary,
							   const OwlPluginEntryPoints& iEntry) -> expected<void, PluginError> {
	if (std::ranges::any_of(plugins, [&](const uniq<OwlPlugin>& iPlugin) -> bool {
			return iPlugin->packId == iPackId && iPlugin->name == iName;
		})) {
		OWL_CORE_WARN("Plugin: '{}' of '{}' is already loaded.", iName, iPackId)
		return unexpected{PluginError::AlreadyLoaded};
	}
	const OwlPluginInfo* info = iEntry.info != nullptr ? iEntry.info() : nullptr;
	if (info == nullptr || iEntry.load == nullptr) {
		OWL_CORE_WARN("Plugin: '{}' of '{}' exports no entry point.", iName, iPackId)
		return unexpected{PluginError::NoEntryPoint};
	}
	if (const auto version = checkApiVersion(info->apiMajor, info->apiMinor); !version) {
		OWL_CORE_WARN("Plugin: '{}' of '{}' is built for Owl {}.{}, this engine is {}.{}: not loaded.", iName, iPackId,
					  info->apiMajor, info->apiMinor, OWL_PLUGIN_API_MAJOR, OWL_PLUGIN_API_MINOR)
		return unexpected{version.error()};
	}
	if (!iName.empty() && info->name != nullptr && iName != info->name) {
		OWL_CORE_WARN("Plugin: The binary of '{}' of '{}' holds the plugin '{}'.", iName, iPackId, info->name)
		return unexpected{PluginError::NameMismatch};
	}
	auto plugin = mkUniq<OwlPlugin>();
	plugin->packId = iPackId;
	plugin->name = iName.empty() && info->name != nullptr ? std::string{info->name} : iName;
	plugin->binary = iBinary;
	plugin->info = toInfo(*info);
	plugin->library = std::move(iLibrary);
	plugin->entry = iEntry;
	fillHost(*plugin);
	if (iEntry.load(&plugin->host) == 0) {
		OWL_CORE_WARN("Plugin: '{}' of '{}' failed to load.", plugin->name, iPackId)
		unload(*plugin);
		return unexpected{PluginError::LoadFailed};
	}
	OWL_CORE_INFO("Plugin: '{}' {} of '{}' loaded: {} Lua function(s), {} component(s), {} layer(s), {} step(s).",
				  plugin->name, plugin->info.version, iPackId, plugin->luaFunctions.size(), plugin->components.size(),
				  plugin->families.size(), plugin->physicsSteps.size())
	plugins.push_back(std::move(plugin));
	return {};
}

void PluginManager::Impl::unload(OwlPlugin& ioPlugin) {
	withdraw(ioPlugin);
	if (ioPlugin.entry.unload != nullptr)
		ioPlugin.entry.unload(&ioPlugin.host);
	ioPlugin.library.close();
}

auto PluginManager::Impl::resolveBinary(const data::assets::pack::ExtensionPack& iPack,
										const data::assets::pack::ExtensionPlugin& iPlugin) const
		-> expected<std::filesystem::path, PluginError> {
	const auto& packId = iPack.getManifest().id;
	const auto entry = iPlugin.binaries.find(std::string{getPluginPlatform()});
	if (entry == iPlugin.binaries.end()) {
		OWL_CORE_WARN("Plugin: '{}' of '{}' has no binary for {}.", iPlugin.name, packId, getPluginPlatform())
		return unexpected{PluginError::NoBinary};
	}
	const std::filesystem::path relative{entry->second};
	std::error_code error;
	if (!iPack.isPacked()) {
		if (auto file = iPack.getSource() / relative; std::filesystem::is_regular_file(file, error))
			return file;
	} else if (iPack.contains(entry->second)) {
		if (const auto bytes = iPack.readEntry(entry->second); bytes) {
			const auto hash = data::assets::pack::hashEntryData(*bytes);
			auto file = platform::getCacheDirectory() / "plugins" / packId / std::format("{:016x}", hash) /
						relative.filename();
			if (std::filesystem::is_regular_file(file, error))
				return file;
			std::filesystem::create_directories(file.parent_path(), error);
			const std::string_view content{reinterpret_cast<const char*>(bytes->data()), bytes->size()};
			if (platform::writeFileAtomic(file, content))
				return file;
			OWL_CORE_WARN("Plugin: '{}' of '{}' cannot be written to '{}'.", iPlugin.name, packId, file.string())
		}
	}
	for (const auto& folder: searchFolders)
		if (auto file = folder / packId / relative.filename(); std::filesystem::is_regular_file(file, error))
			return file;
	OWL_CORE_WARN("Plugin: '{}' of '{}' has no binary '{}'.", iPlugin.name, packId, entry->second)
	return unexpected{PluginError::NoBinary};
}

PluginManager::PluginManager() : mp_impl{mkUniq<Impl>()} {
	mp_impl->searchFolders.push_back(platform::getExecutableDirectory() / "plugins");
}

PluginManager::~PluginManager() { unloadAll(); }

void PluginManager::registerStaticPlugin(const std::string& iName, const OwlPluginEntryPoints& iEntryPoints) {
	const std::scoped_lock<std::mutex> lock{staticPluginsMutex()};
	staticPlugins()[iName] = iEntryPoints;
}

void PluginManager::clearStaticPlugins() {
	const std::scoped_lock<std::mutex> lock{staticPluginsMutex()};
	staticPlugins().clear();
}

auto PluginManager::readInfo(const std::filesystem::path& iBinary) -> expected<PluginInfo, PluginError> {
	SharedLibrary library;
	if (const auto opened = openLibrary(iBinary, library); !opened)
		return unexpected{opened.error()};
	const auto entry = readEntryPoints(library);
	const OwlPluginInfo* info = entry ? entry->info() : nullptr;
	if (info == nullptr) {
		OWL_CORE_WARN("Plugin: '{}' exports no plugin entry point.", iBinary.string())
		return unexpected{PluginError::NoEntryPoint};
	}
	return toInfo(*info);
}

void PluginManager::addSearchFolder(const std::filesystem::path& iFolder) {
	if (!std::ranges::contains(mp_impl->searchFolders, iFolder))
		mp_impl->searchFolders.push_back(iFolder);
}

auto PluginManager::getSearchFolders() const -> const std::vector<std::filesystem::path>& {
	return mp_impl->searchFolders;
}

auto PluginManager::sync(const data::assets::pack::ExtensionRegistry& iExtensions) -> size_t {
	OWL_PROFILE_FUNCTION()

	struct Wanted {
		std::string packId;
		std::string name;
		std::filesystem::path binary;
		std::optional<OwlPluginEntryPoints> linked;
	};
	std::vector<Wanted> wanted;
	mp_impl->leftOut.clear();
	for (const auto* pack: iExtensions.getPacks()) {
		const auto& manifest = pack->getManifest();
		if (manifest.plugins.empty())
			continue;
		const bool allowed = iExtensions.getGrantedPermissions(manifest.id).has(ExtensionPermission::NativePlugins);
		for (const auto& plugin: manifest.plugins) {
			if (!allowed) {
				OWL_CORE_WARN("Plugin: '{}' of '{}' not loaded: the game does not allow native plugins.", plugin.name,
							  manifest.id)
				mp_impl->leftOut.push_back(leftOutStatus(manifest.id, plugin.name, {}, PluginError::NotAllowed));
				continue;
			}
			if (auto linked = findStaticPlugin(plugin.name); linked) {
				wanted.push_back({.packId = manifest.id, .name = plugin.name, .binary = {}, .linked = linked});
				continue;
			}
			auto binary = mp_impl->resolveBinary(*pack, plugin);
			if (!binary) {
				mp_impl->leftOut.push_back(leftOutStatus(manifest.id, plugin.name, {}, binary.error()));
				continue;
			}
			wanted.push_back({.packId = manifest.id, .name = plugin.name, .binary = *binary, .linked = std::nullopt});
		}
	}
	auto isWanted = [&wanted](const OwlPlugin& iPlugin) -> bool {
		return std::ranges::any_of(wanted, [&iPlugin](const Wanted& iWanted) -> bool {
			return iWanted.packId == iPlugin.packId && iWanted.name == iPlugin.name && iWanted.binary == iPlugin.binary;
		});
	};
	for (auto& plugin: std::views::reverse(mp_impl->plugins))
		if (!isWanted(*plugin)) {
			OWL_CORE_INFO("Plugin: '{}' of '{}' unloaded.", plugin->name, plugin->packId)
			Impl::unload(*plugin);
			plugin.reset();
		}
	std::erase(mp_impl->plugins, nullptr);
	for (const auto& want: wanted) {
		if (std::ranges::any_of(mp_impl->plugins, [&want](const uniq<OwlPlugin>& iPlugin) -> bool {
				return iPlugin->packId == want.packId && iPlugin->name == want.name;
			}))
			continue;
		expected<void, PluginError> result;
		if (want.linked) {
			result = mp_impl->load(want.packId, want.name, {}, {}, *want.linked);
		} else {
			SharedLibrary library;
			result = openLibrary(want.binary, library);
			if (result) {
				const auto entry = readEntryPoints(library);
				result = entry ? mp_impl->load(want.packId, want.name, want.binary, std::move(library), *entry)
							   : expected<void, PluginError>{unexpected{PluginError::NoEntryPoint}};
			}
		}
		if (!result)
			mp_impl->leftOut.push_back(leftOutStatus(want.packId, want.name, want.binary, result.error()));
	}
	return mp_impl->plugins.size();
}

auto PluginManager::load(const std::string& iPackId, const std::string& iName, const std::filesystem::path& iBinary)
		-> expected<void, PluginError> {
	SharedLibrary library;
	if (const auto opened = openLibrary(iBinary, library); !opened)
		return opened;
	const auto entry = readEntryPoints(library);
	if (!entry) {
		OWL_CORE_WARN("Plugin: '{}' exports no plugin entry point.", iBinary.string())
		return unexpected{PluginError::NoEntryPoint};
	}
	return mp_impl->load(iPackId, iName, iBinary, std::move(library), *entry);
}

auto PluginManager::load(const std::string& iPackId, const std::string& iName, const OwlPluginEntryPoints& iEntryPoints)
		-> expected<void, PluginError> {
	return mp_impl->load(iPackId, iName, {}, {}, iEntryPoints);
}

auto PluginManager::unload(const std::string& iPackId) -> size_t {
	size_t count = 0;
	for (auto& plugin: std::views::reverse(mp_impl->plugins))
		if (plugin->packId == iPackId) {
			Impl::unload(*plugin);
			plugin.reset();
			++count;
		}
	std::erase(mp_impl->plugins, nullptr);
	return count;
}

void PluginManager::unloadAll() {
	if (!mp_impl)
		return;
	for (auto& plugin: std::views::reverse(mp_impl->plugins)) Impl::unload(*plugin);
	mp_impl->plugins.clear();
}

auto PluginManager::getLoadedCount() const -> size_t { return mp_impl->plugins.size(); }

auto PluginManager::getPlugins() const -> std::vector<PluginStatus> {
	std::vector<PluginStatus> list;
	for (const auto& plugin: mp_impl->plugins) {
		PluginStatus status{.packId = plugin->packId,
							.name = plugin->name,
							.binary = plugin->binary,
							.info = plugin->info,
							.loaded = true,
							.issue = {},
							.luaFunctions = plugin->luaFunctions,
							.components = plugin->components,
							.renderLayers = {},
							.physicsSteps = plugin->physicsSteps};
		for (const auto& family: plugin->families) status.renderLayers.push_back(family->type);
		list.push_back(std::move(status));
	}
	list.insert(list.end(), mp_impl->leftOut.begin(), mp_impl->leftOut.end());
	return list;
}

auto PluginManager::getPlugins(const std::string_view iPackId) const -> std::vector<PluginStatus> {
	auto list = getPlugins();
	std::erase_if(list, [iPackId](const PluginStatus& iStatus) -> bool { return iStatus.packId != iPackId; });
	return list;
}

}// namespace owl::app::plugin
