/**
 * @file LuaSceneBindings.cpp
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
#include "LuaModAccess.h"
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
#include "renderer/PlanetMap.h"
#include "renderer/Renderer.h"
#include "renderer/RendererIsometricLayer.h"
#include "renderer/RendererParticles.h"
#include "renderer/RendererPlanet.h"
#include "renderer/Residency.h"
#include "renderer/ShadowCache.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/KeptScenes.h"
#include "scene/PrefabSerializer.h"
#include "scene/SaveManager.h"
#include "scene/Scene.h"
#include "scene/ScenePicking.h"
#include "scene/ScenePreload.h"
#include "scene/ScenePreview.h"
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
#include <chrono>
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
auto luaSceneGetWorldOrigin(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	return pushVector(iState, activeScene != nullptr ? activeScene->getWorldOrigin() : math::vec3d{0.0, 0.0, 0.0});
}

auto luaSceneFindEntity(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		pushInteger(iState, 0);
		return 1;
	}
	const char* name = luaL_checkstring(iState, 1);
	uint64_t found = findByTag(*activeScene, *activeScene, name);
	if (const auto hud = activeScene->getHud(); found == 0 && hud)
		found = findByTag(*activeScene, *hud, name);
	pushHandle(iState, found);
	return 1;
}

auto luaSceneFindByUuid(lua_State* iState) -> int {
	const char* text = luaL_checkstring(iState, 1);
	const auto* activeScene = getBoundScene(iState);
	uint64_t uuid = 0;
	const std::string_view view{text};
	if (const auto [ptr, ec] = std::from_chars(view.data(), view.data() + view.size(), uuid);
		activeScene == nullptr || ec != std::errc{} || ptr != view.data() + view.size()) {
		pushHandle(iState, 0);
		return 1;
	}
	pushHandle(iState, getEntityHandle(*activeScene, core::UUID{uuid}));
	return 1;
}

auto luaSceneFindEntities(lua_State* iState) -> int {
	lua_newtable(iState);
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 1;
	const char* name = luaL_checkstring(iState, 1);
	int64_t index = 0;
	for (const auto view = activeScene->view<scene::component::Tag>(); const auto entity: view) {
		if (view.get<scene::component::Tag>(entity).tag != name)
			continue;
		pushEntity(iState, scene::Entity{entity, activeScene});
		lua_rawseti(iState, -2, static_cast<int>(++index));
	}
	return 1;
}

auto luaSceneCreateEntity(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		pushInteger(iState, 0);
		return 1;
	}
	const char* name = luaL_checkstring(iState, 1);
	const auto entity = activeScene->createEntity(name);
	pushEntity(iState, entity);
	return 1;
}

auto luaSceneSetOutlines(lua_State* iState) -> int {
	luaL_checktype(iState, 1, LUA_TTABLE);
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const math::vec4 color{
			static_cast<float>(luaL_optnumber(iState, 2, 1.0)), static_cast<float>(luaL_optnumber(iState, 3, 0.8)),
			static_cast<float>(luaL_optnumber(iState, 4, 0.35)), static_cast<float>(luaL_optnumber(iState, 5, 1.0))};
	std::vector<scene::Scene::Outline> outlines;
	const auto count = static_cast<int>(lua_objlen(iState, 1));
	for (int index = 1; index <= count; ++index) {
		lua_rawgeti(iState, 1, index);
		if (const auto entity = entityAt(iState, -1); entity)
			outlines.push_back({.root = entity->getUUID(), .color = color});
		lua_pop(iState, 1);
	}
	activeScene->setOutlines(outlines);
	return 0;
}

// The numbers of the array at a stack index.
template<typename T>
auto getNumberArray(lua_State* iState, const int iIndex) -> std::vector<T> {
	std::vector<T> values;
	readNumberArray(iState, iIndex, values);
	return values;
}

// The numbers of a field of the options table at a stack index, empty without the table or the field.
template<typename T>
auto readOptionArray(lua_State* iState, const int iIndex, const char* iKey) -> std::vector<T> {
	if (lua_istable(iState, iIndex) == 0)
		return {};
	lua_getfield(iState, iIndex, iKey);
	auto values = lua_istable(iState, -1) != 0 ? getNumberArray<T>(iState, lua_gettop(iState)) : std::vector<T>{};
	lua_pop(iState, 1);
	return values;
}

// The geometry of `mesh.create` / `mesh.update` and the index counts of its submeshes.
auto readMeshGeometry(lua_State* iState, const int iFirst) -> std::pair<renderer::MeshGeometry, std::vector<uint32_t>> {
	const auto positions = getNumberArray<float>(iState, iFirst);
	auto indices = getNumberArray<uint32_t>(iState, iFirst + 1);
	for (auto& index: indices) index = index > 0 ? index - 1 : std::numeric_limits<uint32_t>::max();
	const auto uvs = getNumberArray<float>(iState, iFirst + 2);
	const auto normals = readOptionArray<float>(iState, iFirst + 3, "normals");
	return {renderer::MeshGeometry::fromArrays(positions, uvs, indices, normals),
			readOptionArray<uint32_t>(iState, iFirst + 3, "submeshes")};
}

// The bodies with a hull or a mesh collider of a runtime mesh follow its new geometry.
void rebuildMeshColliders(scene::Scene& ioScene, const std::filesystem::path& iPath) {
	for (const auto [handle, meshRenderer]: ioScene.view<scene::component::MeshRenderer>().each()) {
		if (meshRenderer.meshPath != iPath)
			continue;
		for (auto& slot: meshRenderer.materials) slot.invalidate();
		const scene::Entity entity{handle, &ioScene};
		if (!entity.hasComponent<scene::component::PhysicBody>())
			continue;
		if (const auto shape = entity.getComponent<scene::component::PhysicBody>().body.shape;
			shape == scene::SceneBody::Shape::ConvexHull || shape == scene::SceneBody::Shape::Mesh)
			physics::PhysicCommand::rebuildCollider(entity);
	}
}

auto luaMeshCreate(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr || activeScene->getEngineContext() == nullptr || name.empty())
		return 0;
	auto [geometry, submeshes] = readMeshGeometry(iState, 2);
	activeScene->getEngineContext()->getMeshCache().setRuntimeMesh(name, std::move(geometry), submeshes);
	activeScene->markMeshBoundsChanged();
	lua_pushstring(iState, renderer::MeshCache::runtimePath(name).generic_string().c_str());
	return 1;
}

auto luaMeshUpdate(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	auto* activeScene = getBoundScene(iState);
	const bool known = activeScene != nullptr && activeScene->getEngineContext() != nullptr &&
					   activeScene->getEngineContext()->getMeshCache().find(renderer::MeshCache::runtimePath(name));
	if (!known) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto [geometry, submeshes] = readMeshGeometry(iState, 2);
	activeScene->getEngineContext()->getMeshCache().setRuntimeMesh(name, std::move(geometry), submeshes);
	activeScene->markMeshBoundsChanged();
	rebuildMeshColliders(*activeScene, renderer::MeshCache::runtimePath(name));
	lua_pushboolean(iState, 1);
	return 1;
}

// The RGBA bytes of a texture of a Lua array, top row first, bottom row first as the textures take it.
auto readTexturePixels(lua_State* iState, const int iIndex, const uint32_t iWidth, const uint32_t iHeight)
		-> std::vector<uint8_t> {
	const size_t rowBytes = size_t{iWidth} * 4;
	std::vector<uint8_t> pixels(rowBytes * iHeight, 0);
	if (lua_istable(iState, iIndex) == 0)
		return pixels;
	const auto count = std::min(static_cast<size_t>(lua_objlen(iState, iIndex)), pixels.size());
	for (size_t index = 0; index < count; ++index) {
		lua_rawgeti(iState, iIndex, static_cast<int>(index + 1));
		const auto value = static_cast<uint8_t>(std::clamp(lua_tonumber(iState, -1), 0.0, 255.0));
		lua_pop(iState, 1);
		const size_t row = index / rowBytes;
		pixels[(iHeight - 1 - row) * rowBytes + index % rowBytes] = value;
	}
	return pixels;
}

auto luaTextureCreate(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	const auto width = static_cast<uint32_t>(std::clamp<int64_t>(checkInteger(iState, 2), 1, 8192));
	const auto height = static_cast<uint32_t>(std::clamp<int64_t>(checkInteger(iState, 3), 1, 8192));
	auto* renderer = rendererOf(iState);
	if (renderer == nullptr || name.empty())
		return 0;
	auto texture = renderer::gpu::Texture2D::create(
			renderer->getDevice(),
			renderer::gpu::Texture2D::Specification{.size = {width, height},
													.format = renderer::gpu::ImageFormat::Rgba8});
	if (!texture)
		return 0;
	auto pixels = readTexturePixels(iState, 4, width, height);
	texture->setData(pixels.data(), static_cast<uint32_t>(pixels.size()));
	renderer->setRuntimeTexture(name, texture);
	lua_pushstring(iState, renderer::Renderer::getRuntimeTextureReference(name).c_str());
	return 1;
}

auto luaTextureUpdate(lua_State* iState) -> int {
	const std::string name = luaL_checkstring(iState, 1);
	auto* renderer = rendererOf(iState);
	const auto reference = renderer::Renderer::getRuntimeTextureReference(name);
	auto texture = renderer != nullptr && renderer->getTextureLibrary().exists(reference)
						   ? renderer->getTextureLibrary().get(reference)
						   : nullptr;
	if (!texture) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto size = texture->getSize();
	auto pixels = readTexturePixels(iState, 2, size.x(), size.y());
	texture->setData(pixels.data(), static_cast<uint32_t>(pixels.size()));
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaPlanetBakeMap(lua_State* iState) -> int {
	const std::string typeName = luaL_checkstring(iState, 3);
	const auto width = static_cast<uint32_t>(std::max(luaL_optnumber(iState, 4, 1024.0), 2.0));
	auto* activeScene = getBoundScene(iState);
	const auto planet = entityAt(iState, 1);
	const auto image = entityAt(iState, 2);
	const auto type = renderer::parsePlanetMapType(typeName);
	if (activeScene == nullptr || !planet || !image || !type.has_value() ||
		!planet->hasComponent<scene::component::Planet>() || !image->hasComponent<scene::component::UiImage>() ||
		activeScene->getRenderer() == nullptr) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	const auto& surface = planet->getComponent<scene::component::Planet>().getSurface();
	auto texture = surface ? activeScene->getRenderer()->getPlanet().bakeMap(*surface, *type, width) : nullptr;
	if (!texture) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	auto& ui = image->getComponent<scene::component::UiImage>();
	ui.texture = std::move(texture);
	ui.renderTarget.clear();
	lua_pushboolean(iState, 1);
	return 1;
}

// The options of a planet map: a table with `type`, `width`, `longitude`, `stretch`, `palette` and `sea`.
auto readPlanetMapOptions(lua_State* iState, const int iIndex) -> std::optional<renderer::PlanetMapOptions> {
	renderer::PlanetMapOptions options;
	if (lua_isnoneornil(iState, iIndex))
		return options;
	luaL_checktype(iState, iIndex, LUA_TTABLE);
	bool known = true;
	if (lua_getfield(iState, iIndex, "type") == LUA_TSTRING) {
		const auto type = renderer::parsePlanetMapType(lua_tostring(iState, -1));
		known = type.has_value();
		options.type = type.value_or(options.type);
	}
	lua_pop(iState, 1);
	if (lua_getfield(iState, iIndex, "width") == LUA_TNUMBER)
		options.width = static_cast<uint32_t>(std::clamp(lua_tonumber(iState, -1), 2.0, 4096.0));
	lua_pop(iState, 1);
	if (lua_getfield(iState, iIndex, "longitude") == LUA_TNUMBER)
		options.centerLongitude = lua_tonumber(iState, -1);
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "stretch");
	options.stretch = lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
	const auto readColor = [iState]() -> math::vec4 {
		math::vec4 color{0.f, 0.f, 0.f, 1.f};
		for (int channel = 0; channel < 4; ++channel) {
			if (lua_rawgeti(iState, -1, channel + 1) == LUA_TNUMBER)
				color[static_cast<size_t>(channel)] = static_cast<float>(lua_tonumber(iState, -1));
			lua_pop(iState, 1);
		}
		return color;
	};
	if (lua_getfield(iState, iIndex, "sea") == LUA_TTABLE)
		options.seaColor = readColor();
	lua_pop(iState, 1);
	if (lua_getfield(iState, iIndex, "palette") == LUA_TTABLE) {
		constexpr int maxColors = 256;
		const int count = std::min(static_cast<int>(lua_objlen(iState, -1)), maxColors);
		for (int index = 1; index <= count; ++index) {
			if (lua_rawgeti(iState, -1, index) == LUA_TTABLE)
				options.palette.push_back(readColor());
			lua_pop(iState, 1);
		}
	}
	lua_pop(iState, 1);
	return known ? std::optional{std::move(options)} : std::nullopt;
}

auto luaPlanetRequestMap(lua_State* iState) -> int {
	const auto planet = entityAt(iState, 1);
	const std::string name = luaL_checkstring(iState, 2);
	auto options = readPlanetMapOptions(iState, 3);
	auto* activeScene = getBoundScene(iState);
	auto* renderer = rendererOf(iState);
	if (activeScene == nullptr || renderer == nullptr || !options || !planet ||
		!planet->hasComponent<scene::component::Planet>())
		return 0;
	const auto reference =
			renderer->getPlanet().requestMap(name, planet->getComponent<scene::component::Planet>().getSurface(),
											 *options, activeScene->getTaskScheduler());
	if (reference.empty())
		return 0;
	lua_pushstring(iState, reference.c_str());
	return 1;
}

auto luaPlanetIsMapReady(lua_State* iState) -> int {
	auto* renderer = rendererOf(iState);
	const std::string name = luaL_checkstring(iState, 1);
	lua_pushboolean(iState, renderer != nullptr && renderer->getPlanet().isMapReady(name) ? 1 : 0);
	return 1;
}

auto luaSceneRenderPreview(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const std::string name = luaL_checkstring(iState, 1);
	const std::string source = luaL_checkstring(iState, 2);
	const auto width = static_cast<uint32_t>(std::max<int64_t>(optInteger(iState, 3, 128), 16));
	const auto height = static_cast<uint32_t>(std::max<int64_t>(optInteger(iState, 4, 128), 16));
	scene::PreviewSettings settings{.source = source, .targetName = name, .size = {width, height}};
	settings.pitch = static_cast<float>(luaL_optnumber(iState, 5, static_cast<double>(settings.pitch)));
	settings.yaw = static_cast<float>(luaL_optnumber(iState, 6, static_cast<double>(settings.yaw)));
	lua_pushboolean(iState, activeScene != nullptr && scene::renderPreview(*activeScene, settings) ? 1 : 0);
	return 1;
}

auto luaSceneRemovePreview(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState,
					activeScene != nullptr && scene::removePreview(*activeScene, luaL_checkstring(iState, 1)) ? 1 : 0);
	return 1;
}

auto luaSceneHasPreview(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState,
					activeScene != nullptr && scene::hasPreview(*activeScene, luaL_checkstring(iState, 1)) ? 1 : 0);
	return 1;
}

auto luaSceneDestroyEntity(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	if (const auto entity = entityAt(iState, 1); entity)
		activeScene->destroyEntityDeferred(*entity);
	return 0;
}

// The planets of a spawned subtree build their height maps on the workers, drawn once built.
void requestPlanetSurfaces(const scene::Scene& iScene, const scene::Entity& iRoot) {
	std::vector<scene::Entity> pending{iRoot};
	while (!pending.empty()) {
		const scene::Entity entity = pending.back();
		pending.pop_back();
		if (entity.hasComponent<scene::component::Planet>())
			entity.getComponent<scene::component::Planet>().requestSurface(iScene.getTaskScheduler());
		const auto children = iScene.getChildren(entity);
		pending.insert(pending.end(), children.begin(), children.end());
	}
}

auto luaSceneSpawnPrefab(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	const bool placed = !lua_isnoneornil(iState, 2);
	const auto x = static_cast<float>(luaL_optnumber(iState, 2, 0.0));
	const auto y = static_cast<float>(luaL_optnumber(iState, 3, 0.0));
	const auto z = static_cast<float>(luaL_optnumber(iState, 4, 0.0));
	if (scene::SaveManager::isUserPrefabPath(path))
		requirePermission(iState, std::format("scene.spawn_prefab {}", path),
						  data::assets::pack::ExtensionPermission::UserFiles);
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		pushInteger(iState, 0);
		return 1;
	}
	const auto text = scene::SaveManager::isUserPrefabPath(path) ? scene::SaveManager::readUserPrefab(path)
																 : data::assets::readAssetText(path);
	if (!text) {
		OWL_CORE_WARN("Lua: Prefab '{}' not found, nothing spawned.", path)
		pushInteger(iState, 0);
		return 1;
	}
	const auto root = scene::PrefabSerializer::instantiateFromString(*text, *activeScene, path);
	if (!root) {
		pushInteger(iState, 0);
		return 1;
	}
	if (placed)
		root.getComponent<scene::component::Transform>().transform.translation() = {x, y, z};
	requestPlanetSurfaces(*activeScene, root);
	activeScene->startSpawnedSubtree(root);
	pushEntity(iState, root);
	return 1;
}

auto luaScenePickEntity(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		pushInteger(iState, 0);
		return 1;
	}
	// The viewport mouse of the last HUD update: in Owl Nest the game is drawn inside a panel, not at the window origin.
	const auto& uiState = activeScene->getUiInputState();
	const auto mouse = uiState.hasMouse ? uiState.mousePosition : activeScene->getInputFrame().getCursor();
	const auto pointX = static_cast<float>(luaL_optnumber(iState, 1, static_cast<lua_Number>(mouse.x())));
	const auto pointY = static_cast<float>(luaL_optnumber(iState, 2, static_cast<lua_Number>(mouse.y())));
	const std::string_view tag = luaL_optstring(iState, 3, "");
	const auto picked = scene::pickEntity(*activeScene, {pointX, pointY}, tag);
	pushEntity(iState, picked);
	return 1;
}

auto luaSceneIsWorldCellLoaded(lua_State* iState) -> int {
	const math::vec3i cell{static_cast<int32_t>(checkInteger(iState, 1)), static_cast<int32_t>(checkInteger(iState, 2)),
						   static_cast<int32_t>(checkInteger(iState, 3))};
	auto* activeScene = getBoundScene(iState);
	const bool loaded = activeScene != nullptr && activeScene->hasWorldStreamer() &&
						activeScene->getWorldStreamer().getState(cell) == scene::WorldCellState::Loaded;
	lua_pushboolean(iState, loaded ? 1 : 0);
	return 1;
}

auto luaSceneGetLoadedWorldCells(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto count = activeScene != nullptr && activeScene->hasWorldStreamer()
							   ? activeScene->getWorldStreamer().getStats().loaded
							   : 0u;
	pushInteger(iState, static_cast<int64_t>(count));
	return 1;
}

auto luaSceneGetShadowStats(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const auto stats = activeScene != nullptr ? activeScene->getShadowStatistics() : renderer::ShadowCacheStats{};
	lua_createtable(iState, 0, 5);
	const std::array<std::pair<const char*, uint32_t>, 5> fields{
			std::pair{"cascades_drawn", stats.cascadesDrawn}, std::pair{"cascades_reused", stats.cascadesReused},
			std::pair{"cascades_composed", stats.cascadesComposed}, std::pair{"local_drawn", stats.localDrawn},
			std::pair{"local_reused", stats.localReused}};
	for (const auto& [key, value]: fields) {
		pushInteger(iState, static_cast<int64_t>(value));
		lua_setfield(iState, -2, key);
	}
	lua_createtable(iState, 0, static_cast<int>(renderer::g_shadowRedrawCount));
	for (size_t reason = 0; reason < stats.reasons.size(); ++reason) {
		pushInteger(iState, static_cast<int64_t>(stats.reasons[reason]));
		lua_setfield(iState, -2, renderer::getShadowRedrawName(static_cast<renderer::ShadowRedraw>(reason)));
	}
	lua_setfield(iState, -2, "reasons");
	return 1;
}

auto luaSceneGetResidency(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	constexpr double megabyte = 1024.0 * 1024.0;
	const auto setNumber = [iState](const char* iKey, const double iValue) -> void {
		lua_pushnumber(iState, static_cast<lua_Number>(iValue));
		lua_setfield(iState, -2, iKey);
	};
	if (lua_gettop(iState) >= 1 && !lua_isnil(iState, 1)) {
		const auto planet = entityAt(iState, 1).value_or(scene::Entity{});
		const auto memory = activeScene != nullptr && planet ? activeScene->getPlanetMemory(planet) : std::nullopt;
		if (!memory.has_value()) {
			lua_pushnil(iState);
			return 1;
		}
		lua_createtable(iState, 0, 7);
		lua_pushboolean(iState, memory->far ? 0 : 1);
		lua_setfield(iState, -2, "resident");
		setNumber("relief_mb", static_cast<double>(memory->relief) / megabyte);
		setNumber("chunks_mb", static_cast<double>(memory->chunks) / megabyte);
		setNumber("atlases_mb", static_cast<double>(memory->atlases) / megabyte);
		setNumber("heights_mb", static_cast<double>(memory->heights) / megabyte);
		setNumber("scatter_mb", static_cast<double>(memory->scatter) / megabyte);
		setNumber("total_mb", static_cast<double>(memory->total()) / megabyte);
		return 1;
	}
	const auto stats = activeScene != nullptr ? activeScene->getResidencyStatistics() : renderer::ResidencyStats{};
	lua_createtable(iState, 0, 7);
	setNumber("bodies", static_cast<double>(stats.resources));
	setNumber("resident", static_cast<double>(stats.full));
	setNumber("far", static_cast<double>(stats.far));
	setNumber("resident_mb", static_cast<double>(stats.residentBytes) / megabyte);
	setNumber("released_mb", static_cast<double>(stats.releasedBytes) / megabyte);
	setNumber("releases", static_cast<double>(stats.releases));
	setNumber("restores", static_cast<double>(stats.restores));
	return 1;
}

auto luaSceneSetWorldStreaming(lua_State* iState) -> int {
	const bool enabled = lua_toboolean(iState, 1) != 0;
	if (auto* activeScene = getBoundScene(iState); activeScene != nullptr)
		activeScene->getWorldPartitionSettings().enabled = enabled;
	return 0;
}

auto luaSceneGetPlanetAltitude(lua_State* iState) -> int {
	auto planet = entityAt(iState, 1).value_or(scene::Entity{});
	const auto entity = entityAt(iState, 2).value_or(scene::Entity{});
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr) {
		lua_pushnumber(iState, 0.0);
		return 1;
	}
	if (!planet || !entity || !planet.hasComponent<scene::component::Planet>()) {
		lua_pushnumber(iState, 0.0);
		return 1;
	}
	// The relief turns with the planet: the direction is read in its frame.
	const math::vec3d offset =
			scene::component::getPlanetFrame(*activeScene, planet).toLocal(activeScene->getEntityWorldPosition(entity));
	const double distance = offset.norm();
	auto& planetComponent = planet.getComponent<scene::component::Planet>();
	const auto& surface = planetComponent.getSurface();
	// A planet still building its surface on the workers stands for its sea sphere.
	double ground = planetComponent.settings.radius;
	if (surface)
		ground = distance > 0.0 ? surface->getSurfaceRadius(offset * (1.0 / distance)) : surface->getSettings().radius;
	lua_pushnumber(iState, static_cast<lua_Number>(distance - ground));
	return 1;
}

auto luaSceneGetPlanetGround(lua_State* iState) -> int {
	const auto planet = entityAt(iState, 1).value_or(scene::Entity{});
	const math::vec3d position{luaL_checknumber(iState, 2), luaL_checknumber(iState, 3), luaL_checknumber(iState, 4)};
	if (getBoundScene(iState) == nullptr)
		return 0;
	const auto ground = scene::component::getPlanetGround(planet, position);
	if (!ground)
		return 0;
	for (const double value: {ground->point.x(), ground->point.y(), ground->point.z(), ground->normal.x(),
							  ground->normal.y(), ground->normal.z(), ground->height})
		lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 7;
}

auto luaSceneReadPlanetGround(lua_State* iState) -> int {
	thread_local std::vector<double> xs;
	thread_local std::vector<double> ys;
	thread_local std::vector<double> zs;
	thread_local std::vector<math::vec3d> positions;
	thread_local std::vector<scene::component::PlanetGround> grounds;
	const auto planet = entityAt(iState, 1).value_or(scene::Entity{});
	readNumberArray(iState, 2, xs);
	readNumberArray(iState, 3, ys);
	readNumberArray(iState, 4, zs);
	const bool normals = lua_toboolean(iState, 6) != 0;
	positions.assign(xs.size(), math::vec3d{0.0, 0.0, 0.0});
	for (size_t index = 0; index < xs.size(); ++index)
		positions[index] = math::vec3d{xs[index], valueAt(ys, index), valueAt(zs, index)};
	scene::component::getPlanetGrounds(planet, positions, normals, grounds);
	const int table = prepareOutTable(iState, 5, 8);
	lua_pushstring(iState, "count");
	lua_pushnumber(iState, static_cast<lua_Number>(grounds.size()));
	lua_rawset(iState, table);
	fillArray(iState, table, "height", grounds,
			  [](const scene::component::PlanetGround& iGround) -> double { return iGround.height; });
	if (!normals) {
		for (const char* field: {"px", "py", "pz", "nx", "ny", "nz"}) clearField(iState, table, field);
		return 1;
	}
	fillArray(iState, table, "px", grounds,
			  [](const scene::component::PlanetGround& iGround) -> double { return iGround.point.x(); });
	fillArray(iState, table, "py", grounds,
			  [](const scene::component::PlanetGround& iGround) -> double { return iGround.point.y(); });
	fillArray(iState, table, "pz", grounds,
			  [](const scene::component::PlanetGround& iGround) -> double { return iGround.point.z(); });
	fillArray(iState, table, "nx", grounds,
			  [](const scene::component::PlanetGround& iGround) -> double { return iGround.normal.x(); });
	fillArray(iState, table, "ny", grounds,
			  [](const scene::component::PlanetGround& iGround) -> double { return iGround.normal.y(); });
	fillArray(iState, table, "nz", grounds,
			  [](const scene::component::PlanetGround& iGround) -> double { return iGround.normal.z(); });
	return 1;
}

auto luaScenePlanetStamp(lua_State* iState) -> int {
	const auto planet = entityAt(iState, 1).value_or(scene::Entity{});
	const double latitude = luaL_checknumber(iState, 2) * std::numbers::pi / 180.0;
	const double longitude = luaL_checknumber(iState, 3) * std::numbers::pi / 180.0;
	const std::string kindName = luaL_optstring(iState, 5, "flatten");
	renderer::PlanetStamp stamp;
	stamp.kind = magic_enum::enum_cast<renderer::PlanetStampKind>(kindName, magic_enum::case_insensitive)
						 .value_or(renderer::PlanetStampKind::Flatten);
	stamp.direction = {static_cast<float>(std::cos(latitude) * std::sin(longitude)),
					   static_cast<float>(std::sin(latitude)),
					   static_cast<float>(std::cos(latitude) * std::cos(longitude))};
	stamp.radius = static_cast<float>(luaL_checknumber(iState, 4));
	const bool level = lua_isnoneornil(iState, 6);
	stamp.height = level ? 0.f : static_cast<float>(luaL_checknumber(iState, 6));
	stamp.falloff = static_cast<float>(luaL_optnumber(iState, 7, static_cast<double>(stamp.radius) * 0.5));
	pushInteger(iState, getBoundScene(iState) != nullptr
								? static_cast<int64_t>(scene::component::addPlanetStamp(planet, stamp, level))
								: 0);
	return 1;
}

// The filter table of `get_planet_objects`: `solid` and `rules`, a list of numbers from 1.
auto planetObjectFilterAt(lua_State* iState, const int iIndex) -> scene::component::PlanetObjectFilter {
	scene::component::PlanetObjectFilter filter;
	if (lua_isnoneornil(iState, iIndex))
		return filter;
	luaL_checktype(iState, iIndex, LUA_TTABLE);
	lua_getfield(iState, iIndex, "solid");
	filter.solid = lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "rules");
	if (lua_istable(iState, -1)) {
		// A rule out of range matches none, instead of an empty list matching all.
		for (int entry = 1; lua_rawgeti(iState, -1, entry) != LUA_TNIL; ++entry) {
			const auto rule = static_cast<int64_t>(lua_tointeger(iState, -1));
			filter.rules.push_back(rule > 0 ? static_cast<size_t>(rule - 1) : renderer::g_planetMaxScatterRules);
			lua_pop(iState, 1);
		}
		lua_pop(iState, 1);
		if (filter.rules.empty())
			filter.rules.push_back(renderer::g_planetMaxScatterRules);
	}
	lua_pop(iState, 1);
	return filter;
}

auto luaSceneGetPlanetObjects(lua_State* iState) -> int {
	const auto planet = entityAt(iState, 1).value_or(scene::Entity{});
	const math::vec3d position{luaL_checknumber(iState, 2), luaL_checknumber(iState, 3), luaL_checknumber(iState, 4)};
	const double radius = std::max(luaL_checknumber(iState, 5), 0.0);
	const auto filter = planetObjectFilterAt(iState, 6);
	lua_newtable(iState);
	if (getBoundScene(iState) == nullptr)
		return 1;
	int index = 0;
	for (const auto& object: scene::component::getPlanetObjects(planet, position, radius, filter)) {
		lua_createtable(iState, 0, 9);
		const std::array<std::pair<const char*, double>, 9> fields{
				std::pair{"x", object.position.x()},
				std::pair{"y", object.position.y()},
				std::pair{"z", object.position.z()},
				std::pair{"ux", object.up.x()},
				std::pair{"uy", object.up.y()},
				std::pair{"uz", object.up.z()},
				std::pair{"radius", object.radius},
				std::pair{"scale", static_cast<double>(object.scale)},
				std::pair{"rule", static_cast<double>(object.rule + 1)}};
		for (const auto& [key, value]: fields) {
			lua_pushnumber(iState, static_cast<lua_Number>(value));
			lua_setfield(iState, -2, key);
		}
		lua_rawseti(iState, -2, ++index);
	}
	return 1;
}

auto luaSceneGetCarriedVelocity(lua_State* iState) -> int {
	const auto entity = entityAt(iState, 1).value_or(scene::Entity{});
	const math::vec3d position{luaL_checknumber(iState, 2), luaL_checknumber(iState, 3), luaL_checknumber(iState, 4)};
	const auto* boundScene = getBoundScene(iState);
	const math::vec3d velocity = boundScene != nullptr
										 ? scene::component::getCarriedVelocity(*boundScene, entity, position)
										 : math::vec3d{0.0, 0.0, 0.0};
	for (const double value: {velocity.x(), velocity.y(), velocity.z()})
		lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 3;
}

auto luaSceneGetViewportSize(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const math::vec2ui size = activeScene != nullptr ? activeScene->getViewportSize() : math::vec2ui{0u, 0u};
	pushInteger(iState, static_cast<int64_t>(size.x()));
	pushInteger(iState, static_cast<int64_t>(size.y()));
	return 2;
}

auto luaSceneGetViewRay(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const auto pointX = static_cast<float>(luaL_checknumber(iState, 1));
	const auto pointY = static_cast<float>(luaL_checknumber(iState, 2));
	if (activeScene == nullptr)
		return 0;
	const auto ray = scene::getViewRay(*activeScene, {pointX, pointY});
	if (!ray)
		return 0;
	for (const float value: {ray->origin.x(), ray->origin.y(), ray->origin.z(), ray->direction.x(), ray->direction.y(),
							 ray->direction.z()})
		lua_pushnumber(iState, static_cast<lua_Number>(value));
	return 6;
}

// The optional camera entity at a stack index (empty: the frame's camera, else the primary one).
auto cameraAt(lua_State* iState, const int iIndex) -> scene::Entity {
	if (lua_isnoneornil(iState, iIndex))
		return {};
	return entityAt(iState, iIndex).value_or(scene::Entity{});
}

// A projected point as three numbers, or nil when it is behind the camera or not projected.
auto pushViewportPoint(lua_State* iState, const std::optional<renderer::ViewportPoint>& iPoint) -> int {
	if (!iPoint || !iPoint->ahead) {
		lua_pushnil(iState);
		return 1;
	}
	lua_pushnumber(iState, static_cast<lua_Number>(iPoint->position.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(iPoint->position.y()));
	lua_pushnumber(iState, static_cast<lua_Number>(iPoint->depth));
	return 3;
}

// Append a projected point to the flat result list at the top of the stack: x, y, depth (behind: depth <= 0).
void appendViewportPoint(lua_State* iState, const std::optional<renderer::ViewportPoint>& iPoint, int& ioIndex) {
	const math::vec2 position = iPoint ? iPoint->position : math::vec2{0.f, 0.f};
	float depth = 0.f;
	if (iPoint)
		depth = iPoint->ahead ? std::max(iPoint->depth, 1e-6f) : std::min(iPoint->depth, 0.f);
	for (const float value: {position.x(), position.y(), depth}) {
		lua_pushnumber(iState, static_cast<lua_Number>(value));
		lua_rawseti(iState, -2, ++ioIndex);
	}
}

auto luaSceneWorldToViewport(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const math::vec3 point{static_cast<float>(luaL_checknumber(iState, 1)),
						   static_cast<float>(luaL_checknumber(iState, 2)),
						   static_cast<float>(luaL_checknumber(iState, 3))};
	if (activeScene == nullptr) {
		lua_pushnil(iState);
		return 1;
	}
	return pushViewportPoint(iState, activeScene->worldToViewport(point, cameraAt(iState, 4), scene::Entity{}));
}

auto luaSceneWorldPositionToViewport(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const math::vec3d position{luaL_checknumber(iState, 1), luaL_checknumber(iState, 2), luaL_checknumber(iState, 3)};
	if (activeScene == nullptr) {
		lua_pushnil(iState);
		return 1;
	}
	return pushViewportPoint(iState, activeScene->worldPositionToViewport(position, cameraAt(iState, 4)));
}

auto luaSceneEntityToViewport(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	const auto entity = findEntity(iState);
	const math::vec3 offset{static_cast<float>(luaL_optnumber(iState, 2, 0.0)),
							static_cast<float>(luaL_optnumber(iState, 3, 0.0)),
							static_cast<float>(luaL_optnumber(iState, 4, 0.0))};
	if (activeScene == nullptr || !entity) {
		lua_pushnil(iState);
		return 1;
	}
	return pushViewportPoint(iState, entity->getScene()->entityToViewport(*entity, offset, cameraAt(iState, 5)));
}

// Projects a flat list of points, each read as three doubles by the function given.
template<typename Project>
auto projectPoints(lua_State* iState, const Project& iProject) -> int {
	luaL_checktype(iState, 1, LUA_TTABLE);
	const scene::Entity camera = cameraAt(iState, 2);
	const auto count = static_cast<int>(lua_objlen(iState, 1));
	lua_createtable(iState, count, 0);
	int index = 0;
	for (int i = 1; i + 2 <= count; i += 3) {
		lua_rawgeti(iState, 1, i);
		lua_rawgeti(iState, 1, i + 1);
		lua_rawgeti(iState, 1, i + 2);
		const math::vec3d point{lua_tonumber(iState, -3), lua_tonumber(iState, -2), lua_tonumber(iState, -1)};
		lua_pop(iState, 3);
		appendViewportPoint(iState, iProject(point, camera), index);
	}
	return 1;
}

auto luaScenePointsToViewport(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	return projectPoints(iState,
						 [activeScene](const math::vec3d& iPoint,
									   const scene::Entity& iCamera) -> std::optional<renderer::ViewportPoint> {
							 if (activeScene == nullptr)
								 return std::nullopt;
							 return activeScene->worldToViewport({static_cast<float>(iPoint.x()),
																  static_cast<float>(iPoint.y()),
																  static_cast<float>(iPoint.z())},
																 iCamera, scene::Entity{});
						 });
}

auto luaSceneWorldPositionsToViewport(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	return projectPoints(iState,
						 [activeScene](const math::vec3d& iPoint,
									   const scene::Entity& iCamera) -> std::optional<renderer::ViewportPoint> {
							 if (activeScene == nullptr)
								 return std::nullopt;
							 return activeScene->worldPositionToViewport(iPoint, iCamera);
						 });
}

auto luaSceneEntitiesToViewport(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	luaL_checktype(iState, 1, LUA_TTABLE);
	const scene::Entity camera = cameraAt(iState, 2);
	const auto count = static_cast<int>(lua_objlen(iState, 1));
	lua_createtable(iState, count * 3, 0);
	int index = 0;
	for (int i = 1; i <= count; ++i) {
		lua_rawgeti(iState, 1, i);
		std::optional<renderer::ViewportPoint> point;
		if (activeScene != nullptr && lua_isnumber(iState, -1) != 0) {
			if (const auto entity = entityAt(iState, -1); entity)
				point = entity->getScene()->entityToViewport(*entity, {}, camera);
		}
		lua_pop(iState, 1);
		appendViewportPoint(iState, point, index);
	}
	return 1;
}

auto luaSceneGetViewportMouse(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	// The viewport mouse of the last HUD update, as `scene.pick_entity` reads it (Owl Nest draws the game in a panel).
	math::vec2 mouse = inputStateOf(iState).cursor;
	if (activeScene != nullptr && activeScene->getUiInputState().hasMouse)
		mouse = activeScene->getUiInputState().mousePosition;
	lua_pushnumber(iState, static_cast<lua_Number>(mouse.x()));
	lua_pushnumber(iState, static_cast<lua_Number>(mouse.y()));
	return 2;
}

auto luaSceneLoadScene(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene == nullptr)
		return 0;
	const char* levelName = luaL_checkstring(iState, 1);
	activeScene->teleportRequest.pending = true;
	activeScene->teleportRequest.levelName = data::assets::toAssetPath(levelName);
	activeScene->teleportRequest.targetName.clear();
	activeScene->teleportRequest.initialVelocity = {0.f, 0.f};
	activeScene->teleportRequest.rotationDelta = 0.f;
	activeScene->teleportRequest.keepCurrent = lua_toboolean(iState, 2) != 0;
	return 0;
}

auto luaSceneIsKept(lua_State* iState) -> int {
	const char* levelName = luaL_checkstring(iState, 1);
	const auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState, activeScene != nullptr && activeScene->getKeptScenes()->isKept(levelName) ? 1 : 0);
	return 1;
}

auto luaSceneDropKept(lua_State* iState) -> int {
	const char* levelName = luaL_checkstring(iState, 1);
	const auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState, activeScene != nullptr && activeScene->getKeptScenes()->drop(levelName) ? 1 : 0);
	return 1;
}

auto luaSceneSetKeptLimit(lua_State* iState) -> int {
	const auto limit = std::max<int64_t>(0, checkInteger(iState, 1));
	if (const auto* activeScene = getBoundScene(iState); activeScene != nullptr)
		activeScene->getKeptScenes()->setLimit(static_cast<size_t>(limit));
	return 0;
}

auto luaScenePreload(lua_State* iState) -> int {
	const char* levelName = luaL_checkstring(iState, 1);
	auto* activeScene = getBoundScene(iState);
	auto* context = contextOf(iState);
	const bool started = activeScene != nullptr && context != nullptr &&
						 context->getScenePreload().start(levelName, activeScene->getTaskScheduler());
	lua_pushboolean(iState, started ? 1 : 0);
	return 1;
}

auto luaSceneGetLoadProgress(lua_State* iState) -> int {
	auto* context = contextOf(iState);
	lua_pushnumber(iState, context != nullptr ? static_cast<double>(context->getScenePreload().getProgress()) : 0.0);
	return 1;
}

// The options table of `scene.transition_to`: kind, duration, hold, color {r, g, b, a}, loading screen and keep.
void readTransitionOptions(lua_State* iState, const int iIndex, scene::ScreenTransition::SceneLoadRequest& ioRequest,
						   std::string& ioKind) {
	if (lua_getfield(iState, iIndex, "kind") == LUA_TSTRING)
		ioKind = lua_tostring(iState, -1);
	lua_pop(iState, 1);
	if (lua_getfield(iState, iIndex, "duration") == LUA_TNUMBER)
		ioRequest.outDuration = ioRequest.inDuration = static_cast<float>(lua_tonumber(iState, -1));
	lua_pop(iState, 1);
	if (lua_getfield(iState, iIndex, "hold") == LUA_TNUMBER)
		ioRequest.minHoldDuration = std::max(0.f, static_cast<float>(lua_tonumber(iState, -1)));
	lua_pop(iState, 1);
	if (lua_getfield(iState, iIndex, "loading") == LUA_TSTRING)
		ioRequest.loadingScreen = data::assets::toAssetPath(lua_tostring(iState, -1));
	lua_pop(iState, 1);
	lua_getfield(iState, iIndex, "keep");
	ioRequest.keepCurrent = lua_toboolean(iState, -1) != 0;
	lua_pop(iState, 1);
	if (lua_getfield(iState, iIndex, "color") == LUA_TTABLE) {
		for (int channel = 0; channel < 4; ++channel) {
			if (lua_rawgeti(iState, -1, channel + 1) == LUA_TNUMBER)
				ioRequest.color[static_cast<size_t>(channel)] = static_cast<float>(lua_tonumber(iState, -1));
			lua_pop(iState, 1);
		}
	}
	lua_pop(iState, 1);
}

auto luaSceneTransitionTo(lua_State* iState) -> int {
	const char* path = luaL_checkstring(iState, 1);
	scene::ScreenTransition::SceneLoadRequest req;
	req.scenePath = path;
	const int top = lua_gettop(iState);
	std::string typeName{"fade"};
	if (const auto* activeScene = getBoundScene(iState); activeScene != nullptr)
		req.loadingScreen = activeScene->getLoadingScreen();
	if (top >= 2 && lua_istable(iState, 2)) {
		readTransitionOptions(iState, 2, req, typeName);
	} else if (top >= 2) {
		if (lua_isstring(iState, 2) != 0)
			typeName = lua_tostring(iState, 2);
		else if (lua_isnumber(iState, 2) != 0)
			req.outDuration = req.inDuration = static_cast<float>(lua_tonumber(iState, 2));
	}
	if (top >= 3 && lua_isnumber(iState, 3) != 0) {
		req.outDuration = req.inDuration = static_cast<float>(lua_tonumber(iState, 3));
	}
	if (top >= 6) {
		req.color = math::vec4{static_cast<float>(luaL_checknumber(iState, 4)),
							   static_cast<float>(luaL_checknumber(iState, 5)),
							   static_cast<float>(luaL_checknumber(iState, 6)),
							   top >= 7 ? static_cast<float>(luaL_checknumber(iState, 7)) : 1.f};
	}
	req.outType = parseTransitionType(typeName);
	if (req.outType == scene::ScreenTransition::Type::None)
		req.outType = scene::ScreenTransition::Type::FadeOut;
	switch (req.outType) {
		case scene::ScreenTransition::Type::FadeOut:
			req.inType = scene::ScreenTransition::Type::FadeIn;
			break;
		case scene::ScreenTransition::Type::FadeIn:
			req.inType = scene::ScreenTransition::Type::FadeOut;
			break;
		case scene::ScreenTransition::Type::WipeLeft:
		case scene::ScreenTransition::Type::WipeRight:
		case scene::ScreenTransition::Type::WipeUp:
		case scene::ScreenTransition::Type::WipeDown:
			// Same direction on both ends — bar slides off, slides back on.
			req.inType = req.outType;
			break;
		case scene::ScreenTransition::Type::None:
			req.inType = scene::ScreenTransition::Type::FadeIn;
			break;
	}
	if (auto* transition = transitionOf(iState); transition != nullptr)
		transition->requestSceneLoad(req);
	return 0;
}

auto luaSceneGetUnknownComponents(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	std::optional<core::UUID> only;
	bool none = activeScene == nullptr;
	if (!none && !lua_isnoneornil(iState, 1)) {
		const auto entity = entityAt(iState, 1);
		none = !entity;
		if (entity)
			only = entity->getUUID();
	}
	lua_newtable(iState);
	if (none)
		return 1;
	int index = 0;
	for (const auto& use: activeScene->getUnknownComponents()) {
		if (only && use.entity != *only)
			continue;
		lua_createtable(iState, 0, 2);
		pushEntity(iState, use.entity);
		lua_setfield(iState, -2, "entity");
		lua_pushlstring(iState, use.key.data(), use.key.size());
		lua_setfield(iState, -2, "key");
		lua_rawseti(iState, -2, ++index);
	}
	return 1;
}

auto luaSceneQuit([[maybe_unused]] lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	if (activeScene != nullptr)
		activeScene->quitRequested = true;
	return 0;
}

auto luaEngineVersion(lua_State* iState) -> int {
	static const std::string s_version = getVersionString();
	lua_pushlstring(iState, s_version.data(), s_version.size());
	return 1;
}

// The mod manager of the game, null outside an application.
auto modManager() -> data::assets::pack::ModManager* {
	return app::Application::instanced() ? &app::Application::get().getModManager() : nullptr;
}

auto luaModsIsManaged(lua_State* iState) -> int {
	const auto* mods = modManager();
	lua_pushboolean(iState, mods != nullptr && mods->isConfigured() ? 1 : 0);
	return 1;
}

auto luaModsCount(lua_State* iState) -> int {
	const auto* mods = modManager();
	pushInteger(iState, mods != nullptr ? static_cast<int64_t>(mods->getMods().size()) : 0);
	return 1;
}

auto luaModsGet(lua_State* iState) -> int {
	const auto index = luaL_checkinteger(iState, 1);
	const auto* mods = modManager();
	if (mods == nullptr || index < 1 || static_cast<size_t>(index) > mods->getMods().size())
		return 0;
	const auto& mod = mods->getMods()[static_cast<size_t>(index - 1)];
	lua_createtable(iState, 0, 11);
	const auto setString = [iState](const char* iKey, const std::string& iValue) -> void {
		lua_pushlstring(iState, iValue.data(), iValue.size());
		lua_setfield(iState, -2, iKey);
	};
	setString("id", mod.manifest.id);
	setString("name", mod.manifest.getDisplayName());
	setString("version", mod.manifest.version.toString());
	setString("author", mod.manifest.author);
	setString("description", mod.manifest.description);
	setString("issue", mod.issue);
	const auto requested = mod.manifest.getRequestedPermissions();
	const auto& extensions = app::Application::get().getExtensions();
	auto granted = requested.without(extensions.getRefusedPermissions());
	if (!extensions.areNativePluginsAllowed())
		granted.remove(data::assets::pack::ExtensionPermission::NativePlugins);
	setString("permissions", requested.toString());
	setString("refused_permissions", requested.without(granted).toString());
	std::string plugins;
	for (const auto& plugin: mod.manifest.plugins)
		plugins += std::format("{}{}", plugins.empty() ? "" : ", ", plugin.name);
	setString("plugins", plugins);
	lua_pushboolean(iState, mod.enabled ? 1 : 0);
	lua_setfield(iState, -2, "enabled");
	lua_pushboolean(iState, mod.mounted ? 1 : 0);
	lua_setfield(iState, -2, "mounted");
	const auto* scene = getBoundScene(iState);
	lua_pushnumber(iState, scene != nullptr ? scene->getPackScriptTime(mod.manifest.id) : 0.0);
	lua_setfield(iState, -2, "time_ms");
	return 1;
}

auto luaModsGetTimes(lua_State* iState) -> int {
	const auto* scene = getBoundScene(iState);
	const auto* times = scene != nullptr ? &scene->getPackScriptTimes() : nullptr;
	lua_createtable(iState, times != nullptr ? static_cast<int>(times->size()) : 0, 0);
	if (times == nullptr)
		return 1;
	int index = 0;
	for (const auto& pack: *times) {
		lua_createtable(iState, 0, 2);
		lua_pushlstring(iState, pack.packId.data(), pack.packId.size());
		lua_setfield(iState, -2, "id");
		lua_pushnumber(iState, pack.lastFrameMs);
		lua_setfield(iState, -2, "time_ms");
		lua_rawseti(iState, -2, ++index);
	}
	return 1;
}

auto luaModsAddSource(lua_State* iState) -> int {
	const char* folder = luaL_checkstring(iState, 1);
	auto* mods = modManager();
	lua_pushboolean(iState, mods != nullptr && mods->isConfigured() && mods->addSource(folder) ? 1 : 0);
	return 1;
}

auto luaModsSetEnabled(lua_State* iState) -> int {
	const char* id = luaL_checkstring(iState, 1);
	const bool enabled = lua_toboolean(iState, 2) != 0;
	auto* mods = modManager();
	lua_pushboolean(iState, mods != nullptr && mods->setEnabled(id, enabled) ? 1 : 0);
	return 1;
}

auto luaModsMove(lua_State* iState) -> int {
	const char* id = luaL_checkstring(iState, 1);
	const auto offset = static_cast<int32_t>(luaL_checkinteger(iState, 2));
	auto* mods = modManager();
	lua_pushboolean(iState, mods != nullptr && mods->move(id, offset) ? 1 : 0);
	return 1;
}

auto luaModsIsDirty(lua_State* iState) -> int {
	const auto* mods = modManager();
	lua_pushboolean(iState, mods != nullptr && mods->isDirty() ? 1 : 0);
	return 1;
}

auto luaModsApply(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	const auto* mods = modManager();
	if (activeScene == nullptr || mods == nullptr || !mods->isConfigured()) {
		lua_pushboolean(iState, 0);
		return 1;
	}
	activeScene->teleportRequest.pending = true;
	activeScene->teleportRequest.applyMods = true;
	activeScene->teleportRequest.levelName = data::assets::toAssetPath(luaL_optstring(iState, 1, ""));
	activeScene->teleportRequest.targetName.clear();
	activeScene->teleportRequest.initialVelocity = {0.f, 0.f};
	activeScene->teleportRequest.rotationDelta = 0.f;
	lua_pushboolean(iState, 1);
	return 1;
}

auto luaModsOpenScreen(lua_State* iState) -> int {
	auto* activeScene = getBoundScene(iState);
	auto* context = contextOf(iState);
	if (activeScene == nullptr || context == nullptr)
		return 0;
	context->setModReturnLevel(data::assets::toAssetPath(luaL_checkstring(iState, 1)));
	activeScene->teleportRequest.pending = true;
	activeScene->teleportRequest.applyMods = false;
	activeScene->teleportRequest.levelName = context->getModScreen();
	activeScene->teleportRequest.targetName.clear();
	activeScene->teleportRequest.initialVelocity = {0.f, 0.f};
	activeScene->teleportRequest.rotationDelta = 0.f;
	return 0;
}

auto luaModsReturnLevel(lua_State* iState) -> int {
	const auto* context = contextOf(iState);
	const std::string level = context != nullptr ? context->getModReturnLevel() : std::string{};
	lua_pushlstring(iState, level.data(), level.size());
	return 1;
}

auto luaModsConflicts(lua_State* iState) -> int {
	if (!app::Application::instanced()) {
		lua_createtable(iState, 0, 0);
		return 1;
	}
	const auto conflicts = app::Application::get().getExtensions().getConflicts();
	lua_createtable(iState, static_cast<int>(conflicts.size()), 0);
	for (size_t index = 0; index < conflicts.size(); ++index) {
		const auto& conflict = conflicts[index];
		lua_createtable(iState, 0, 3);
		lua_pushlstring(iState, conflict.path.data(), conflict.path.size());
		lua_setfield(iState, -2, "path");
		lua_pushlstring(iState, conflict.providers.back().data(), conflict.providers.back().size());
		lua_setfield(iState, -2, "winner");
		lua_createtable(iState, static_cast<int>(conflict.providers.size()), 0);
		for (size_t provider = 0; provider < conflict.providers.size(); ++provider) {
			lua_pushlstring(iState, conflict.providers[provider].data(), conflict.providers[provider].size());
			lua_rawseti(iState, -2, static_cast<int>(provider + 1));
		}
		lua_setfield(iState, -2, "providers");
		lua_rawseti(iState, -2, static_cast<int>(index + 1));
	}
	return 1;
}

auto luaTimeDelta(lua_State* iState) -> int {
	lua_pushnumber(iState, static_cast<lua_Number>(LuaEngine::getDeltaTime(iState)));
	return 1;
}

auto luaTimeRealDelta(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	lua_pushnumber(iState, activeScene != nullptr ? static_cast<lua_Number>(activeScene->getRealFrameSeconds())
												  : static_cast<lua_Number>(LuaEngine::getDeltaTime(iState)));
	return 1;
}

// Seconds of the steady clock since the first read in the process, so a double keeps sub-microsecond steps.
auto luaTimeNow(lua_State* iState) -> int {
	using Clock = std::chrono::steady_clock;
	static const Clock::time_point s_epoch = Clock::now();
	lua_pushnumber(iState, std::chrono::duration<lua_Number>(Clock::now() - s_epoch).count());
	return 1;
}

auto luaTimeSetScale(lua_State* iState) -> int {
	const auto scale = static_cast<float>(luaL_checknumber(iState, 1));
	if (auto* activeScene = getBoundScene(iState); activeScene != nullptr)
		activeScene->setTimeScale(scale);
	return 0;
}

auto luaTimeGetScale(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	lua_pushnumber(iState, activeScene != nullptr ? static_cast<lua_Number>(activeScene->getTimeScale()) : 1.0);
	return 1;
}

auto luaTimeSetPaused(lua_State* iState) -> int {
	const bool paused = lua_toboolean(iState, 1) != 0;
	if (auto* activeScene = getBoundScene(iState); activeScene != nullptr)
		activeScene->setPaused(paused);
	return 0;
}

auto luaTimeIsPaused(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	lua_pushboolean(iState, activeScene != nullptr && activeScene->isPaused() ? 1 : 0);
	return 1;
}

auto luaTimeTickAlpha(lua_State* iState) -> int {
	const auto* activeScene = getBoundScene(iState);
	lua_pushnumber(iState, activeScene != nullptr
								   ? static_cast<lua_Number>(activeScene->getSimulationClock().getAlpha())
								   : 0.0);
	return 1;
}

auto luaLogTrace(lua_State* iState) -> int {
	// Checked outside the macro: a disabled level evaluates none of its arguments.
	const char* message = luaL_checkstring(iState, 1);
	OWL_TRACE("{}", message)
	return 0;
}

auto luaLogDebug(lua_State* iState) -> int {
	const char* message = luaL_checkstring(iState, 1);
	OWL_DEBUG("{}", message)
	return 0;
}

auto luaLogInfo(lua_State* iState) -> int {
	const char* message = luaL_checkstring(iState, 1);
	OWL_INFO("{}", message)
	return 0;
}

auto luaLogWarn(lua_State* iState) -> int {
	const char* message = luaL_checkstring(iState, 1);
	OWL_WARN("{}", message)
	return 0;
}

auto luaLogError(lua_State* iState) -> int {
	const char* message = luaL_checkstring(iState, 1);
	OWL_ERROR("{}", message)
	return 0;
}

using enum LuaType;

}// namespace

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wmissing-designated-field-initializers")
OWL_DIAG_DISABLE_GCC("-Wmissing-field-initializers")
void appendSceneBindings(std::vector<LuaBinding>& ioBindings) {
	const LuaValue entityId{.name = "entity_id", .type = Entity};
	// clang-format off
	std::vector<LuaBinding> bindings{
		{.table = "scene", .name = "get_world_origin", .function = guarded<luaSceneGetWorldOrigin>,
		 .description = "World position of the scene origin, which local positions are relative to.",
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}}},
		{.table = "scene", .name = "find_entity", .function = guarded<luaSceneFindEntity>,
		 .description = "First entity with this tag (0 when none), in the scene then in its HUD; scans every entity, "
						"cache the result.",
		 .params = {{"name", String}}, .returns = {{"entity_id", Entity}}},
		{.table = "scene", .name = "find_by_uuid", .function = guarded<luaSceneFindByUuid>,
		 .description = "Entity of a UUID written as text, as the scene file saves it (0 when none), in the scene then "
						"in its HUD.",
		 .params = {{"uuid", String}}, .returns = {{"entity_id", Entity}}},
		{.table = "scene", .name = "find_entities", .function = guarded<luaSceneFindEntities>,
		 .description = "Every entity of the scene with this tag, as an array of ids (empty when none); scans every "
						"entity, cache the result.",
		 .params = {{"name", String}}, .returns = {{"entity_ids", Table}}},
		{.table = "scene", .name = "create_entity", .function = guarded<luaSceneCreateEntity>,
		 .description = "Create an empty entity.",
		 .params = {{"name", String}}, .returns = {{"entity_id", Entity}}},
		{.table = "scene", .name = "set_outlines", .function = guarded<luaSceneSetOutlines>,
		 .description = "Outline over the 3D scene the meshes of these entities and their children, all in one colour "
						"(red, green, blue, alpha from 0 to 1, a warm yellow by default); an empty array clears them.",
		 .params = {{"entity_ids", Table}, {"r", Number, true}, {"g", Number, true}, {"b", Number, true},
					{"a", Number, true}}},
		{.table = "mesh", .name = "create", .function = guarded<luaMeshCreate>,
		 .description = "Build a runtime mesh (or replace the one of that name) from flat arrays: `positions` as "
						"x, y, z per vertex, `indices` as three 1-based vertex numbers per triangle, optional `uvs` as "
						"u, v per vertex; the normals are smooth, computed from the triangles, unless the `options` "
						"table gives `normals` (x, y, z per vertex: a crease is a vertex per normal); its `submeshes` "
						"(index counts in order) cut the mesh into parts of a material slot each. Returns the asset "
						"path to give `entity.set_mesh` (or a `MeshRenderer`) to show it; a `PhysicBody` with a "
						"`ConvexHull` or `Mesh` shape collides with it.",
		 .params = {{"name", String},
					{"positions", Table},
					{"indices", Table},
					{"uvs", Table, true},
					{"options", Table, true}},
		 .returns = {{"path", String}}},
		{.table = "mesh", .name = "update", .function = guarded<luaMeshUpdate>,
		 .description = "Replace the geometry of a runtime mesh made by `mesh.create`, same arguments; the entities "
						"showing it follow from the next frame, and the hull or mesh colliders of their bodies are "
						"built again (velocities kept). False when no runtime mesh has that name.",
		 .params = {{"name", String},
					{"positions", Table},
					{"indices", Table},
					{"uvs", Table, true},
					{"options", Table, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "texture", .name = "create", .function = guarded<luaTextureCreate>,
		 .description = "Build a runtime texture (or replace the one of that name) of `width` by `height` texels from "
						"a flat array of bytes, red, green, blue, alpha (0 to 255) per texel, top row first; missing "
						"bytes are 0. Returns its reference (`runtime://<name>`) for a planet `overlay`, a material "
						"map or a `UiImage`.",
		 .params = {{"name", String}, {"width", Integer}, {"height", Integer}, {"pixels", Table, true}},
		 .returns = {{"reference", String}}},
		{.table = "texture", .name = "update", .function = guarded<luaTextureUpdate>,
		 .description = "Rewrite the texels of a runtime texture made by `texture.create`, same layout and size; what "
						"shows it follows from the next frame. False when no runtime texture has that name.",
		 .params = {{"name", String}, {"pixels", Table}}, .returns = {{"done", Boolean}}},
		{.table = "planetmap", .name = "bake", .function = blocking<luaPlanetBakeMap>,
		 .description = "Bake the ground of the entity's `Planet` into an equirectangular texture (longitude across, "
						"north up, the +Z meridian in the middle) and give it to the `UiImage` of another entity. "
						"`type` is `heights` (grey height values), `layers` (red the dominant ground layer, its index "
						"times 32, green its weight, blue and alpha 255 on land; "
						"all zero is sea) or `colors` (the planet seen from afar). `width` is in pixels, 1024 by "
						"default, at most 4096, the height is half of it; the bake runs on the CPU, a few hundred "
						"milliseconds at 1024. False when either entity lacks its component or the type is unknown.",
		 .params = {{"planet_id", Entity}, {"image_id", Entity}, {"type", String}, {"width", Integer, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "planetmap", .name = "request", .function = guarded<luaPlanetRequestMap>,
		 .description = "Bake the ground of the entity's `Planet` on the workers into the runtime texture `name`, which "
						"any number of images, materials and overlays may show at once: transparent, or with its "
						"previous picture, until the bake lands. Options: `type` as in `planetmap.bake` (`colors` by "
						"default), `width` (1024), `longitude` in degrees in the middle of the picture (0: +Z, 90: "
						"+X), `stretch` to run `heights` from the lowest to the highest land, `palette`, a list of "
						"sRGB colours `{r, g, b, [a]}` from 0 to 1 (a ramp over the heights, one per ground layer), and "
						"`sea`, the colour of the sea with a palette. Returns its reference (`runtime://<name>`), "
						"nothing when the entity has no built `Planet` or the type is unknown.",
		 .params = {{"planet_id", Entity}, {"name", String}, {"options", Table, true}},
		 .returns = {{"reference", String}}},
		{.table = "planetmap", .name = "is_ready", .function = guarded<luaPlanetIsMapReady>,
		 .description = "Whether the last map requested under that name holds its picture.",
		 .params = {{"name", String}}, .returns = {{"ready", Boolean}}},
		{.table = "scene", .name = "destroy_entity", .function = guarded<luaSceneDestroyEntity>,
		 .description = "Destroy an entity and its children at the end of the frame.", .params = {entityId}},
		{.table = "scene", .name = "spawn_prefab", .function = blocking<luaSceneSpawnPrefab>,
		 .description = "Instantiate a prefab asset (`.owlprefab`), or one the game wrote (`user://prefabs/<name>`, "
						"`save.write_prefab`), at runtime, its root placed at a position when one is given, in scene "
						"coordinates (relative to `scene.get_world_origin`); its scripts get `on_create` before or after "
						"the scripts of the frame; a `Planet` in it builds its height map on the workers and is drawn and "
						"collides once it is built. 0 on failure.",
		 .params = {{"prefab_path", String}, {"x", Number, true}, {"y", Number, true}, {"z", Number, true}},
		 .returns = {{"entity_id", Entity}}},
		{.table = "scene", .name = "render_preview", .function = guarded<luaSceneRenderPreview>,
		 .description = "Draw a mesh (`.glb`, `.gltf`, `.obj`) or a prefab (`.owlprefab`) as an image into the render "
						"target `name`, framed to fill it, `width` x `height` pixels (128 by default), turned by `pitch` "
						"and `yaw` radians: a `UiImage` whose render target is `name` shows it. Called again with the same "
						"source and size it only turns the object. The scene needs a mesh layer. False when the source is "
						"missing.",
		 .params = {{"name", String}, {"source", String}, {"width", Integer, true}, {"height", Integer, true},
					{"pitch", Number, true}, {"yaw", Number, true}},
		 .returns = {{"done", Boolean}}},
		{.table = "scene", .name = "remove_preview", .function = guarded<luaSceneRemovePreview>,
		 .description = "Remove the object and the image of a preview; false when there was none.",
		 .params = {{"name", String}}, .returns = {{"done", Boolean}}},
		{.table = "scene", .name = "has_preview", .function = guarded<luaSceneHasPreview>,
		 .description = "Whether a preview of that name is set up.", .params = {{"name", String}},
		 .returns = {{"exists", Boolean}}},
		{.table = "scene", .name = "pick_entity", .function = guarded<luaScenePickEntity>,
		 .description = "Entity drawn under a viewport pixel (the mouse by default), nearest to the viewer: sprites and "
						"circles (2D, isometric or billboards) and meshes, not the UI; with a tag, only the entities of that tag, "
						"a hit on a descendant giving its tagged ancestor (a tower built of parts). 0 when none.",
		 .params = {{"x", Number, true}, {"y", Number, true}, {"tag", String, true}},
		 .returns = {{"entity_id", Entity}}},
		{.table = "scene", .name = "is_world_cell_loaded", .function = guarded<luaSceneIsWorldCellLoaded>,
		 .description = "Whether the world partition cell at integer coordinates is merged into the scene.",
		 .params = {{"x", Integer}, {"y", Integer}, {"z", Integer}},
		 .returns = {{"loaded", Boolean}}},
		{.table = "scene", .name = "get_loaded_world_cells", .function = guarded<luaSceneGetLoadedWorldCells>,
		 .description = "Number of world partition cells merged into the scene.",
		 .returns = {{"count", Integer}}},
		{.table = "scene", .name = "get_shadow_stats", .function = guarded<luaSceneGetShadowStats>,
		 .description = "Shadow maps of the last frame: `{cascades_drawn, cascades_reused, cascades_composed, "
						"local_drawn, local_reused, reasons}`, `cascades_composed` counting the cascades copied to draw "
						"the moving casters over, the far cascades and the still lights keeping their map for "
						"`quality_shadow_cache_frames` frames while nothing they cover moves; `reasons` counts the maps by "
						"`kept`, `every_frame`, `missing`, `settings`, `light_turned`, `fit_moved`, `casters_changed` and "
						"`expired`.",
		 .returns = {{"stats", Table}}},
		{.table = "scene", .name = "get_residency", .function = guarded<luaSceneGetResidency>,
		 .description = "Residency of the planets (`quality_far_body_pixels`, `quality_body_memory_mb`): without an "
						"entity `{bodies, resident, far, resident_mb, released_mb, releases, restores}`, the bodies "
						"keeping their maps, those given back to what their far drawing needs and the megabytes they "
						"hold; with a planet `{resident, relief_mb, chunks_mb, atlases_mb, heights_mb, scatter_mb, "
						"total_mb}`, nil for another entity.",
		 .params = {{"planet_id", Entity, true}},
		 .returns = {{"residency", Table}}},
		{.table = "scene", .name = "set_world_streaming", .function = guarded<luaSceneSetWorldStreaming>,
		 .description = "Switch the streaming of the world partition on or off; off unloads every cell.",
		 .params = {{"enabled", Boolean}}},
		{.table = "scene", .name = "get_planet_altitude", .function = guarded<luaSceneGetPlanetAltitude>,
		 .description = "Height of an entity above the ground (or the sea) of a planet, in metres; negative below "
						"it, 0 when either entity is missing.",
		 .params = {{"planet_id", Entity}, {"entity_id", Entity}},
		 .returns = {{"altitude", Number}}},
		{.table = "scene", .name = "planet_stamp", .function = guarded<luaScenePlanetStamp>,
		 .description = "Edit the ground of the entity's `Planet` at a place (latitude and longitude in degrees, in "
						"the planet frame, the +Z meridian at 0): `kind` `flatten` (the default) brings it to `height` "
						"metres over the sea level (the ground at the centre without one), `raise` and `dig` add or "
						"take `height` metres, within `radius` metres fading over `falloff` (half the radius by "
						"default). Kept on the planet and applied in order; the ground is built again on the workers "
						"and the drawing, the collision and the ground queries follow. Returns the number of stamps, "
						"0 when the entity has no `Planet`.",
		 .params = {{"planet", Entity},
					{"latitude", Number},
					{"longitude", Number},
					{"radius", Number},
					{"kind", String, true},
					{"height", Number, true},
					{"falloff", Number, true}},
		 .returns = {{"count", Integer}}},
		{.table = "scene", .name = "get_planet_ground", .function = guarded<luaSceneGetPlanetGround>,
		 .description = "Ground of a planet under a world position, along the line to its centre, in double "
						"precision: the ground point (the sea surface over the sea), its unit normal and its height above "
						"the sea in metres; nothing when the entity is not a planet.",
		 .params = {{"planet_id", Entity}, {"x", Number}, {"y", Number}, {"z", Number}},
		 .returns = {{"x", Number}, {"y", Number}, {"z", Number}, {"nx", Number}, {"ny", Number}, {"nz", Number},
					 {"height", Number}}},
		{.table = "scene", .name = "read_planet_ground", .function = guarded<luaSceneReadPlanetGround>,
		 .description = "Ground of a planet under many world positions in one call, the values of "
						"`scene.get_planet_ground`: flat arrays `count` and `height` in the order of `xs`, `ys`, `zs` (a "
						"missing `ys` or `zs` entry is zero; every height is zero for an entity that is not a planet). "
						"With `normals`, also the ground points `px` `py` `pz` and their unit normals `nx` `ny` `nz`, "
						"else those arrays are cleared; the normals are not computed without it. Pass the table of the "
						"last call as `out` to reuse its arrays.",
		 .params = {{"planet_id", Entity}, {"xs", Table}, {"ys", Table}, {"zs", Table}, {"out", Table, true},
					{"normals", Boolean, true}},
		 .returns = {{"out", Table}}},
		{.table = "scene", .name = "get_planet_objects", .function = guarded<luaSceneGetPlanetObjects>,
		 .description = "Surface objects of a planet (its `scatter` rules) standing within a distance of a world "
						"position, drawn or not: a list of `{x, y, z, ux, uy, uz, radius, scale, rule}`, the place and the "
						"up in the world, the radius of the sphere around the mesh at its scale, the rule from 1; empty "
						"when the entity is not a planet. The optional `filter` table keeps the colliding objects "
						"(`solid = true`) or those of some rules (`rules = {1, 3}`). Cheap enough for every frame.",
		 .params = {{"planet_id", Entity},
					{"x", Number},
					{"y", Number},
					{"z", Number},
					{"radius", Number},
					{"filter", Table, true}},
		 .returns = {{"objects", Table}}},
		{.table = "scene", .name = "get_carried_velocity", .function = guarded<luaSceneGetCarriedVelocity>,
		 .description = "Velocity of a world point carried by an entity: its `Orbit` velocity plus the turn of its "
						"`Spin`; the ground of a turning planet moves at it. Zeros for an entity that does not move.",
		 .params = {{"entity_id", Entity}, {"x", Number}, {"y", Number}, {"z", Number}},
		 .returns = {{"vx", Number}, {"vy", Number}, {"vz", Number}}},
		{.table = "scene", .name = "get_viewport_size", .function = guarded<luaSceneGetViewportSize>,
		 .description = "Size of the viewport the scene is drawn into, in pixels (the window, or the game panel of "
						"Owl Nest); zeros before the first frame.",
		 .returns = {{"width", Integer}, {"height", Integer}}},
		{.table = "scene", .name = "get_view_ray", .function = guarded<luaSceneGetViewRay>,
		 .description = "Ray of the primary camera through a viewport pixel, in scene coordinates: its origin in the plane of "
						"the eye and its unit direction (a gun aimed at a point of the screen); nothing without a camera.",
		 .params = {{"x", Number}, {"y", Number}},
		 .returns = {{"ox", Number}, {"oy", Number}, {"oz", Number}, {"dx", Number}, {"dy", Number}, {"dz", Number}}},
		{.table = "scene", .name = "world_to_viewport", .function = guarded<luaSceneWorldToViewport>,
		 .description = "Where a point in scene coordinates (relative to `scene.get_world_origin`, as "
						"`transform.get_position` of a root) lands in the viewport as the frame draws it: pixels from the top left and "
						"the depth along the view axis, through the primary camera (or `camera`) at its pose of now, the "
						"drawn one from `on_late_update` on (interpolated physics, floating origin, a far render "
						"target); nil behind the camera. A position far from the zero of the world: "
						"`scene.world_position_to_viewport`. A widget pinned to an entity needs no script: `ui.follow`.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"camera", Entity, true}},
		 .returns = {{"px", Number}, {"py", Number}, {"depth", Number}}},
		{.table = "scene", .name = "world_position_to_viewport", .function = guarded<luaSceneWorldPositionToViewport>,
		 .description = "Where a world position, in double precision as `transform.get_world_position` gives it, lands in "
						"the viewport: `scene.world_to_viewport` without taking the world origin off first.",
		 .params = {{"x", Number}, {"y", Number}, {"z", Number}, {"camera", Entity, true}},
		 .returns = {{"px", Number}, {"py", Number}, {"depth", Number}}},
		{.table = "scene", .name = "entity_to_viewport", .function = guarded<luaSceneEntityToViewport>,
		 .description = "Where a point of an entity (`ox`, `oy`, `oz` in its own frame, its origin by default) lands in "
						"the viewport, composed in double from its root (a part of a far vessel keeps its place) and "
						"projected through its layer; as `scene.world_to_viewport`, nil behind the camera.",
		 .params = {entityId, {"ox", Number, true}, {"oy", Number, true}, {"oz", Number, true}, {"camera", Entity, true}},
		 .returns = {{"px", Number}, {"py", Number}, {"depth", Number}}},
		{.table = "scene", .name = "points_to_viewport", .function = guarded<luaScenePointsToViewport>,
		 .description = "Project many points in scene coordinates at once: a flat list `{x1, y1, z1, x2, ...}` gives a "
						"flat list `{px1, py1, depth1, px2, ...}`; a point behind the camera has a depth of 0 or less.",
		 .params = {{"points", Table}, {"camera", Entity, true}}, .returns = {{"projected", Table}}},
		{.table = "scene", .name = "world_positions_to_viewport", .function = guarded<luaSceneWorldPositionsToViewport>,
		 .description = "Project many world positions at once, in double precision (map markers, an orbit): the lists of "
						"`scene.points_to_viewport`, the points as `transform.get_world_position` gives them.",
		 .params = {{"positions", Table}, {"camera", Entity, true}}, .returns = {{"projected", Table}}},
		{.table = "scene", .name = "entities_to_viewport", .function = guarded<luaSceneEntitiesToViewport>,
		 .description = "Project the origins of many entities at once: a list of entities gives a flat list `{px1, py1, "
						"depth1, ...}`; a missing entity or one behind the camera has a depth of 0 or less.",
		 .params = {{"entities", Table}, {"camera", Entity, true}}, .returns = {{"projected", Table}}},
		{.table = "scene", .name = "get_viewport_mouse", .function = guarded<luaSceneGetViewportMouse>,
		 .description = "Mouse position in the viewport, in pixels from its top left (the pixel `scene.pick_entity` "
						"reads by default).",
		 .returns = {{"x", Number}, {"y", Number}}},
		{.table = "scene", .name = "load_scene", .function = guarded<luaSceneLoadScene>,
		 .description = "Load another level after this frame, keeping the game state (no transition). With `keep`, the "
						"scene left stays in memory, suspended: loading its level again resumes it as it was left.",
		 .params = {{"level", String}, {"keep", Boolean, true}}},
		{.table = "scene", .name = "is_kept", .function = guarded<luaSceneIsKept>,
		 .description = "Whether the scene of a level is kept in memory, suspended.",
		 .params = {{"level", String}},
		 .returns = {{"kept", Boolean}}},
		{.table = "scene", .name = "drop_kept", .function = blocking<luaSceneDropKept>,
		 .description = "End the kept scene of a level (its scripts get `on_destroy`); false when it is not kept.",
		 .params = {{"level", String}},
		 .returns = {{"dropped", Boolean}}},
		{.table = "scene", .name = "set_kept_limit", .function = blocking<luaSceneSetKeptLimit>,
		 .description = "Set how many scenes are kept in memory at most, 1 by default; the oldest ones over it end.",
		 .params = {{"count", Integer}}},
		{.table = "scene", .name = "preload", .function = guarded<luaScenePreload>,
		 .description = "Load a level on the workers while this one keeps running (file, entities, textures, planet "
						"height maps); the next `scene.load_scene` or `scene.transition_to` of that level switches to it "
						"without a stall. A new preload drops the previous one.",
		 .params = {{"level", String}},
		 .returns = {{"started", Boolean}}},
		{.table = "scene", .name = "get_load_progress", .function = guarded<luaSceneGetLoadProgress>,
		 .description = "Progress of the level preloaded by `scene.preload` (or by a transition), from 0 to 1 when it is "
						"ready; 0 with no preload.",
		 .returns = {{"progress", Number}}},
		{.table = "scene", .name = "transition_to", .function = guarded<luaSceneTransitionTo>,
		 .description = "Load a level behind a screen transition (kind as in `ui.transition_play`, `fade` by default), "
						"in a colour (opaque black by default). The second argument may be an options table instead: "
						"`kind`, `duration`, `hold` (minimum seconds of the loading screen), `color` ({r, g, b, a}), "
						"`keep` (true to keep the scene left in memory, as in `scene.load_scene`) and `loading`, a scene "
						"(`.owl`) or HUD (`.owlhud`) drawn and updated while the level loads, its scripts reading "
						"`scene.get_load_progress()`; without one, the scene's `LoadingScreen`.",
		 .params = {{"scene_path", String},
					{"kind", String, true},
					{"duration", Number, true},
					{"r", Number, true},
					{"g", Number, true},
					{"b", Number, true},
					{"a", Number, true}}},
		{.table = "scene", .name = "get_unknown_components", .function = guarded<luaSceneGetUnknownComponents>,
		 .description = "The components kept as they were read because no component has their key (those of a pack "
						"that is not mounted, written back unchanged): a list of tables with `entity` and `key`, of "
						"one entity when given.",
		 .params = {{"entity", Entity, true}}, .returns = {{"components", Table}}},
		{.table = "scene", .name = "quit", .function = guarded<luaSceneQuit>,
		 .description = "Quit the game (stop Play in the editor) after this frame."},
		{.table = "engine", .name = "version", .function = guarded<luaEngineVersion>,
		 .description = "Version of the engine running the game, as `major.minor.patch`.",
		 .returns = {{"version", String}}},
		{.table = "mods", .name = "is_managed", .function = guarded<luaModsIsManaged>,
		 .description = "Whether the player chooses the mods of this game: true in a game runner with a mods folder, "
						"false in Owl Nest (the plugins of the project are set in its Extensions panel).",
		 .returns = {{"managed", Boolean}}},
		{.table = "mods", .name = "count", .function = guarded<luaModsCount>,
		 .description = "Number of mods in the mods folder, enabled or not.", .returns = {{"count", Integer}}},
		{.table = "mods", .name = "get", .function = guarded<luaModsGet>,
		 .description = "The mod at a place of the list (1 loads first): a table with `id`, `name`, `version`, "
						"`author`, `description`, `enabled`, `mounted`, `issue` (why an enabled mod is not "
						"mounted), `permissions` (those it asks for, comma separated), `refused_permissions` "
						"(those the game refuses it), `plugins` (its native plugins, comma separated) and "
						"`time_ms` (time its scripts took in the last frame); nil past the end.",
		 .params = {{"index", Integer}}, .returns = {{"mod", Table}}},
		{.table = "mods", .name = "get_times", .function = guarded<luaModsGetTimes>,
		 .description = "Script time of each mounted pack in the last frame: a list of tables with `id` and "
						"`time_ms`, the time of its entry script and of every script of the scene it serves; "
						"empty outside Play.",
		 .returns = {{"times", Table}}},
		{.table = "mods", .name = "add_source", .function = guarded<luaModsAddSource>,
		 .description = "Add a folder of mods beside the mods folder (a Steam Workshop item, a folder of the user): "
						"its packs join the list, applied by `mods.apply`; a pack whose id is already listed is left "
						"out. False when the player does not choose the mods of this game, or the folder is missing "
						"or already scanned.",
		 .params = {{"folder", String}}, .returns = {{"added", Boolean}}},
		{.table = "mods", .name = "set_enabled", .function = guarded<luaModsSetEnabled>,
		 .description = "Enable or disable a mod, applied by `mods.apply`; false for an unknown id.",
		 .params = {{"id", String}, {"enabled", Boolean}}, .returns = {{"known", Boolean}}},
		{.table = "mods", .name = "move", .function = guarded<luaModsMove>,
		 .description = "Move a mod up (negative offset, loads earlier) or down (loads later, wins the assets it "
						"shares), applied by `mods.apply`; false when it does not move.",
		 .params = {{"id", String}, {"offset", Integer}}, .returns = {{"moved", Boolean}}},
		{.table = "mods", .name = "is_dirty", .function = guarded<luaModsIsDirty>,
		 .description = "Whether a choice changed since the mods were last applied.", .returns = {{"dirty", Boolean}}},
		{.table = "mods", .name = "apply", .function = guarded<luaModsApply>,
		 .description = "After this frame, mount the mods chosen, save the choices and load a level (this one when "
						"none is given); false when the player does not choose the mods of this game.",
		 .params = {{"level", String, true}}, .returns = {{"applied", Boolean}}},
		{.table = "mods", .name = "open_screen", .function = guarded<luaModsOpenScreen>,
		 .description = "After this frame, load the mod screen of the game (its `ModScreen`, else the one of the "
						"engine), which goes back to the level given when the player leaves it.",
		 .params = {{"return_level", String}}},
		{.table = "mods", .name = "return_level", .function = guarded<luaModsReturnLevel>,
		 .description = "Level the mod screen goes back to (empty when it was not opened by `mods.open_screen`).",
		 .returns = {{"level", String}}},
		{.table = "mods", .name = "conflicts", .function = guarded<luaModsConflicts>,
		 .description = "The assets several mounted mods hold: a list of tables with `path`, `winner` (the id of the "
						"mod serving it) and `providers` (every id holding it, in load order).",
		 .returns = {{"conflicts", Table}}},
		{.table = "time", .name = "delta", .function = guarded<luaTimeDelta>,
		 .description = "Duration of the current frame, or of the fixed tick inside `on_tick`, in seconds.",
		 .returns = {{"seconds", Number}}},
		{.table = "time", .name = "real_delta", .function = guarded<luaTimeRealDelta>,
		 .description = "Real duration of the current frame, in seconds, before the time scale and the pause (menus).",
		 .returns = {{"seconds", Number}}},
		{.table = "time", .name = "now", .function = guarded<luaTimeNow>,
		 .description = "Seconds of a monotonic high-resolution clock, read at the call (not at the frame start): the "
						"difference of two reads times a job within a call, to spread it over frames. Its origin is "
						"arbitrary; neither the time scale nor the pause changes it.",
		 .returns = {{"seconds", Number}}},
		{.table = "time", .name = "set_scale", .function = guarded<luaTimeSetScale>,
		 .description = "Speed of the scene clock (0 to 100000, 1 by default): `time.delta`, the ticks, the physics, "
						"the animations and the behaviours follow it; the UI keeps the real time. Above the scene's "
						"rails time scale the time warps: the bodies follow their arcs (`physics.is_on_rails`).",
		 .params = {{"scale", Number}}},
		{.table = "time", .name = "get_scale", .function = guarded<luaTimeGetScale>,
		 .description = "Speed of the scene clock set by `time.set_scale`.", .returns = {{"scale", Number}}},
		{.table = "time", .name = "set_paused", .function = guarded<luaTimeSetPaused>,
		 .description = "Pause or resume the scene clock: paused, `on_update` still runs with a zero `time.delta`, no "
						"tick, physics step nor animation runs.",
		 .params = {{"paused", Boolean}}},
		{.table = "time", .name = "is_paused", .function = guarded<luaTimeIsPaused>,
		 .description = "Whether the scene clock is paused.", .returns = {{"paused", Boolean}}},
		{.table = "time", .name = "tick_alpha", .function = guarded<luaTimeTickAlpha>,
		 .description = "Progress of the frame between the last two fixed ticks, in [0, 1), to blend what is drawn.",
		 .returns = {{"alpha", Number}}},
		{.table = "log", .name = "trace", .function = guarded<luaLogTrace>,
		 .description = "Log a message at trace level.", .params = {{"message", String}}},
		{.table = "log", .name = "debug", .function = guarded<luaLogDebug>,
		 .description = "Log a message at debug level.", .params = {{"message", String}}},
		{.table = "log", .name = "info", .function = guarded<luaLogInfo>,
		 .description = "Log a message at info level.", .params = {{"message", String}}},
		{.table = "log", .name = "warn", .function = guarded<luaLogWarn>,
		 .description = "Log a message at warning level.", .params = {{"message", String}}},
		{.table = "log", .name = "error", .function = guarded<luaLogError>,
		 .description = "Log a message at error level.", .params = {{"message", String}}},
	};
	// clang-format on
	ioBindings.insert(ioBindings.end(), std::make_move_iterator(bindings.begin()),
					  std::make_move_iterator(bindings.end()));
}
OWL_DIAG_POP

}// namespace owl::script
