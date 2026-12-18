/**
 * @file SceneTilemapAssets.cpp
 * @author Silmaen
 * @date 06/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/Scene.h"

#include "app/Application.h"
#include "app/EngineContext.h"
#include "physics/PhysicCommand.h"
#include "platform/FileUtils.h"
#include "renderer/Renderer.h"
#include "scene/ComponentRegistry.h"
#include "scene/Entity.h"
#include "scene/HudLibrary.h"
#include "scene/HudTheme.h"
#include "scene/ScreenTransition.h"
#include "scene/TilemapAsset.h"
#include "scene/Tileset.h"
#include "scene/WorldStreamer.h"
#include "scene/component/components.h"
#include "scene/nav/NavDebugDraw.h"
#include "scene/nav/NavWorld.h"
#include "scene/ui/HudPass.h"
#include "script/ScriptInstance.h"
#include "sound/SoundHelper.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <iterator>
#include <limits>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace owl::scene {

void Scene::detachSharedTilemapAssets() {
	// A Play copy shares the edit scene's tilemaps: the runtime edits its own copy so Stop finds the map untouched.
	std::unordered_map<const TilemapAsset*, shared<TilemapAsset>> detached;
	for (const auto view = m_registry.view<component::Tilemap>(); const auto entity: view) {
		auto& tilemap = view.get<component::Tilemap>(entity);
		if (!tilemap.asset)
			continue;
		const auto* original = tilemap.asset.get();
		if (const auto known = detached.find(original); known != detached.end()) {
			tilemap.asset = known->second;
		} else if (tilemap.asset.use_count() > 1) {
			auto copy = mkShared<TilemapAsset>(*tilemap.asset);
			detached.emplace(original, copy);
			tilemap.asset = std::move(copy);
		}
	}
}

auto Scene::setTilemapAsset(const Entity& iEntity, const std::filesystem::path& iPath) -> bool {
	if (!iEntity || !iEntity.hasComponent<component::Tilemap>()) {
		OWL_CORE_WARN("Scene: No Tilemap on the entity given '{}'.", iPath.generic_string())
		return false;
	}
	auto& tilemap = iEntity.getComponent<component::Tilemap>();
	const auto previousPath = std::exchange(tilemap.tilemapPath, iPath);
	auto previousAsset = std::exchange(tilemap.asset, nullptr);
	m_tilemapAssetsDirty = true;
	resolveAllTilemapAssets();
	if (!tilemap.asset) {
		OWL_CORE_WARN("Scene: Tilemap '{}' cannot be loaded, the entity keeps '{}'.", iPath.generic_string(),
					  previousPath.generic_string())
		tilemap.tilemapPath = previousPath;
		tilemap.asset = std::move(previousAsset);
		return false;
	}
	physics::PhysicCommand::rebuildTilemapBody(iEntity);
	return true;
}

namespace {

class TilemapAssetResolver {
public:
	TilemapAssetResolver(const app::Application& iApp, renderer::Renderer& ioRenderer)
		: m_app{iApp}, mp_renderer{&ioRenderer} {}

	// Try the open pack first (packaged games have no loose files on disk), then the asset directories.
	template<typename FromBytes, typename FromFile>
	[[nodiscard]] auto loadAsset(const std::filesystem::path& iRelative, const FromBytes& iFromBytes,
								 const FromFile& iFromFile) const -> bool {
		if (loadPacked(iRelative, iFromBytes))
			return true;
		std::error_code error;
		for (const auto& [title, assetsPath]: m_app.getAssetDirectories()) {
			if (const auto fullPath = assetsPath / iRelative; exists(fullPath, error)) {
				if (iFromFile(fullPath))
					return true;
			}
		}
		return exists(iRelative, error) && iFromFile(iRelative);
	}

	[[nodiscard]] auto resolveTileset(const std::filesystem::path& iPath) -> shared<Tileset> {
		if (iPath.empty())
			return nullptr;
		const std::string key = iPath.generic_string();
		if (const auto cached = m_tilesetCache.find(key); cached != m_tilesetCache.end())
			return cached->second;
		auto fresh = mkShared<Tileset>();
		const bool loaded = loadAsset(
				iPath,
				[&](const std::string_view iYaml) -> bool { return fresh->deserializeFromString(*mp_renderer, iYaml); },
				[&](const std::filesystem::path& iFullPath) -> bool {
					return fresh->loadFromFile(*mp_renderer, iFullPath);
				});
		if (!loaded) {
			OWL_CORE_WARN("Scene: Tileset '{}' not found.", key)
			m_tilesetCache.emplace(key, nullptr);
			return nullptr;
		}
		m_tilesetCache.emplace(key, fresh);
		return fresh;
	}

	[[nodiscard]] auto resolveObjectSet(const std::filesystem::path& iPath) -> shared<renderer::IsometricObjectSet> {
		const std::string key = iPath.generic_string();
		if (const auto cached = m_objectSetCache.find(key); cached != m_objectSetCache.end())
			return cached->second;
		auto fresh = mkShared<renderer::IsometricObjectSet>();
		const auto parse = [&fresh](const std::string_view iText) -> bool {
			auto parsed = renderer::IsometricObjectSet::parse(iText);
			if (!parsed)
				return false;
			*fresh = std::move(*parsed);
			return true;
		};
		const bool loaded = loadAsset(iPath, parse, [&parse](const std::filesystem::path& iFullPath) -> bool {
			return parse(platform::fileToString(iFullPath));
		});
		if (!loaded)
			OWL_CORE_WARN("Scene: Isometric object sheet '{}' not found or invalid.", key)
		else {
			const std::filesystem::path texturePath = std::filesystem::path{iPath}.replace_extension(".png");
			fresh->setTexture(renderer::gpu::Texture2D::createFromSerializedForDeserialize(
					*mp_renderer, (texturePath.is_absolute() ? "pat:" : "nam:") + texturePath.generic_string()));
		}
		m_objectSetCache.emplace(key, fresh);
		return fresh;
	}

	void resolveTilemaps(entt::registry& ioRegistry) const {
		for (const auto view = ioRegistry.view<component::Tilemap>(); const auto entity: view) {
			auto& tilemap = view.get<component::Tilemap>(entity);
			const auto& tilemapPath = tilemap.tilemapPath;
			if (tilemap.asset || tilemapPath.empty())
				continue;
			auto resolved = mkShared<TilemapAsset>();
			const bool loaded = loadAsset(
					tilemapPath,
					[&](const std::string_view iYaml) -> bool { return resolved->deserializeFromString(iYaml); },
					[&](const std::filesystem::path& iPath) -> bool { return resolved->loadFromFile(iPath); });
			if (!loaded) {
				OWL_CORE_WARN("Scene: Tilemap '{}' not found.", tilemapPath.generic_string())
				continue;
			}
			tilemap.asset = std::move(resolved);
		}
	}

	void resolveTilemapTilesets(entt::registry& ioRegistry) {
		for (const auto view = ioRegistry.view<component::Tilemap>(); auto entity: view) {
			auto& tilemap = view.get<component::Tilemap>(entity);
			if (!tilemap.asset || tilemap.asset->tileset || tilemap.asset->tilesetPath.empty())
				continue;
			if (auto resolved = resolveTileset(tilemap.asset->tilesetPath); resolved)
				tilemap.asset->tileset = std::move(resolved);
		}
	}

	void resolveIsometricObjects(entt::registry& ioRegistry) {
		for (const auto view = ioRegistry.view<component::IsometricObject>(); const auto entity: view) {
			auto& object = view.get<component::IsometricObject>(entity);
			if (!object.atlas && !object.atlasPath.empty())
				object.atlas = resolveObjectSet(object.atlasPath);
		}
	}

	template<typename Component>
	void resolveOwnTilesets(entt::registry& ioRegistry) {
		for (const auto view = ioRegistry.view<Component>(); auto entity: view) {
			auto& owner = view.template get<Component>(entity);
			if (owner.tileset || owner.tilesetPath.empty())
				continue;
			if (auto resolved = resolveTileset(owner.tilesetPath); resolved)
				owner.tileset = std::move(resolved);
		}
	}

private:
	template<typename FromBytes>
	[[nodiscard]] auto loadPacked(const std::filesystem::path& iRelative, const FromBytes& iFromBytes) const -> bool {
		const std::string rel = iRelative.generic_string();
		if (!m_app.hasPackedAssets() || !m_app.packContains(rel))
			return false;
		const auto data = m_app.loadFromPack(rel);
		if (!data)
			return false;
		const std::string text(data->begin(), data->end());
		return iFromBytes(text);
	}

	const app::Application& m_app;
	std::unordered_map<std::string, shared<Tileset>> m_tilesetCache;
	std::unordered_map<std::string, shared<renderer::IsometricObjectSet>> m_objectSetCache;
	// The engine renderer loading the textures.
	renderer::Renderer* mp_renderer;
};

}// namespace

void Scene::resolveAllTilemapAssets() {
	const auto hasPendingObject = [this]() -> bool {
		return std::ranges::any_of(m_registry.view<component::IsometricObject>(), [this](const auto iEntity) -> bool {
			const auto& object = m_registry.get<component::IsometricObject>(iEntity);
			return !object.atlas && !object.atlasPath.empty();
		});
	};
	if (!m_tilemapAssetsDirty && !hasPendingObject())
		return;
	if (!app::Application::instanced())
		return;
	TilemapAssetResolver resolver{app::Application::get(), rendering()};
	resolver.resolveTilemaps(m_registry);
	resolver.resolveTilemapTilesets(m_registry);
	resolver.resolveIsometricObjects(m_registry);
	resolver.resolveOwnTilesets<component::RaycastDoor>(m_registry);
	resolver.resolveOwnTilesets<component::RaycastPushWall>(m_registry);
	resolver.resolveOwnTilesets<component::VoxelWorld>(m_registry);

	m_tilemapAssetsDirty = false;
}

}// namespace owl::scene
