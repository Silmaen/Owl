/**
 * @file RendererRaycastLayer.cpp
 * @author Silmaen
 * @date 04/05/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Renderer.h"
#include "renderer/RendererRaycastLayer.h"

#include "app/Application.h"
#include "math/YamlSerializers.h"
#include "math/trigonometry.h"
#include "renderer/RenderLayerFactory.h"
#include "renderer/RenderStackYaml.h"
#include "renderer/Renderer2D.h"
#include "renderer/gpu/RenderDevice.h"
#include "renderer/utils/LayerTilemaps.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace owl::renderer {

namespace {
auto loadTilesetByPath(Renderer& ioRenderer, const std::string& iPath) -> shared<scene::Tileset> {
	if (iPath.empty() || !app::Application::instanced())
		return nullptr;
	const auto& assetDirs = app::Application::get().getAssetDirectories();
	auto tileset = mkShared<scene::Tileset>();
	for (const auto& [title, assetsPath]: assetDirs) {
		if (const auto full = assetsPath / iPath; exists(full) && tileset->loadFromFile(ioRenderer, full))
			return tileset;
	}
	const std::filesystem::path bare{iPath};
	if (exists(bare) && tileset->loadFromFile(ioRenderer, bare))
		return tileset;
	return nullptr;
}

// Build the `(BL.x, BL.y, TR.x, TR.y)` atlas UV rect for a tile index.
auto tileUvRect(const scene::Tileset& iTileset, const uint32_t iTileIndex) -> math::vec4 {
	const auto corners = iTileset.getTileUv(iTileIndex);
	return {corners[0].x(), corners[0].y(), corners[2].x(), corners[2].y()};
}
}// namespace

void RendererRaycastLayer::registerWithFactory() {
	if (RenderLayerFactory::hasType(typeKey()))
		return;
	RenderLayerFactory::registerType(typeKey(), [](const std::string& iName) -> shared<RenderLayer> {
		return mkShared<RendererRaycastLayer>(iName);
	});
}

RendererRaycastLayer::RendererRaycastLayer(std::string iName) : m_name{std::move(iName)} {}

void RendererRaycastLayer::onBeginFrame(Renderer& ioRenderer, const Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	const auto vw = static_cast<float>(m_viewport.x());
	const auto vh = static_cast<float>(m_viewport.y());
	const CameraOrtho ortho(0.f, vw, 0.f, vh);
	resolveBackdropTilesets(ioRenderer);
	ioRenderer.get2D().resetStats();
	ioRenderer.get2D().beginScene(ortho);
	ioRenderer.getRaycast().resetStats();
	ioRenderer.getRaycast().beginScene(iCamera, m_viewport, m_config);
}

void RendererRaycastLayer::resolveBackdropTilesets(Renderer& ioRenderer) {
	if (!m_floorTileset && !m_config.floorTilesetPath.empty()) {
		m_floorTileset = loadTilesetByPath(ioRenderer, m_config.floorTilesetPath);
	}
	if (!m_ceilingTileset && !m_config.ceilingTilesetPath.empty()) {
		m_ceilingTileset = loadTilesetByPath(ioRenderer, m_config.ceilingTilesetPath);
	}
	if (m_floorTileset && m_floorTileset->texture) {
		m_config.floorTexture = m_floorTileset->texture;
		m_config.floorUvRect = tileUvRect(*m_floorTileset, m_config.floorTileIndex);
	} else {
		m_config.floorTexture.reset();
	}
	if (m_ceilingTileset && m_ceilingTileset->texture) {
		m_config.ceilingTexture = m_ceilingTileset->texture;
		m_config.ceilingUvRect = tileUvRect(*m_ceilingTileset, m_config.ceilingTileIndex);
	} else {
		m_config.ceilingTexture.reset();
	}
}

void RendererRaycastLayer::onRender(Renderer& ioRenderer, scene::Scene& ioScene) {
	OWL_PROFILE_FUNCTION()

	utils::forEachLayerTilemap(ioScene,
							   [&ioRenderer](const scene::TilemapAsset& iAsset, const math::Transform& iTransform,
											 const int iEntityId) -> void {
								   ioRenderer.getRaycast().drawTilemapWalls(iAsset, iTransform, iEntityId);
							   });
}

void RendererRaycastLayer::onEndFrame(Renderer& ioRenderer) {
	OWL_PROFILE_FUNCTION()

	ioRenderer.getRaycast().endScene();
	ioRenderer.get2D().endScene();
}

void RendererRaycastLayer::applyConfig(const std::string& iConfig) {
	const auto document = parseYamlText(iConfig);
	const auto config = document->getRoot();
	if (!config.isMap())
		return;
	if (const auto v = config["Fov"]; v && v.isScalar())
		m_config.fovDegrees = v.as<float>(m_config.fovDegrees);
	if (const auto v = config["MaxDistance"]; v && v.isScalar())
		m_config.maxDistance = v.as<float>(m_config.maxDistance);
	if (const auto v = config["CeilingColor"]; v && v.isSequence() && v.size() == 4)
		m_config.ceilingColor = v.as<math::vec4>(m_config.ceilingColor);
	if (const auto v = config["FloorColor"]; v && v.isSequence() && v.size() == 4)
		m_config.floorColor = v.as<math::vec4>(m_config.floorColor);
	if (const auto v = config["NumRays"]; v && v.isScalar())
		m_config.numRays = v.as<uint32_t>(m_config.numRays);
	if (const auto v = config["FogColor"]; v && v.isSequence() && v.size() == 4)
		m_config.fogColor = v.as<math::vec4>(m_config.fogColor);
	if (const auto v = config["FogStart"]; v && v.isScalar())
		m_config.fogStart = v.as<float>(m_config.fogStart);
	if (const auto v = config["FogEnd"]; v && v.isScalar())
		m_config.fogEnd = v.as<float>(m_config.fogEnd);
	if (const auto v = config["FloorTileset"]; v && v.isScalar())
		m_config.floorTilesetPath = v.as<std::string>(m_config.floorTilesetPath);
	if (const auto v = config["FloorTileIndex"]; v && v.isScalar())
		m_config.floorTileIndex = v.as<uint32_t>(m_config.floorTileIndex);
	if (const auto v = config["CeilingTileset"]; v && v.isScalar())
		m_config.ceilingTilesetPath = v.as<std::string>(m_config.ceilingTilesetPath);
	if (const auto v = config["CeilingTileIndex"]; v && v.isScalar())
		m_config.ceilingTileIndex = v.as<uint32_t>(m_config.ceilingTileIndex);
	m_floorTileset.reset();
	m_ceilingTileset.reset();
	m_config.floorTexture.reset();
	m_config.ceilingTexture.reset();
}

void RendererRaycastLayer::setViewport(const math::vec2ui& iViewport) {
	if (iViewport.x() == 0 || iViewport.y() == 0)
		return;
	m_viewport = iViewport;
}

auto RendererRaycastLayer::getEffectiveViewProjection([[maybe_unused]] const Camera& iCamera) const -> math::mat4 {
	const auto vw = static_cast<float>(m_viewport.x());
	const auto vh = static_cast<float>(m_viewport.y());
	const CameraOrtho ortho(0.f, vw, 0.f, vh);
	return ortho.getViewProjection();
}

auto RendererRaycastLayer::projectToViewport(const Camera& iCamera, const math::vec2ui& iViewport,
											 const math::vec3& iWorld) const -> ViewportPoint {
	// Same camera basis as `RendererRaycast::beginScene`: the camera's local +Y is the forward direction on the map.
	const math::mat4 invView = inverse(iCamera.getView());
	const math::vec4 eye = invView * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec4 forward = invView * math::vec4{0.f, 1.f, 0.f, 0.f};
	const math::vec4 right = invView * math::vec4{1.f, 0.f, 0.f, 0.f};
	math::vec2 dir{forward.x(), forward.y()};
	math::vec2 side{right.x(), right.y()};
	constexpr float epsilon = 1e-5f;
	if (dir.normSq() < epsilon)
		dir = {0.f, 1.f};
	if (side.normSq() < epsilon)
		side = {1.f, 0.f};
	dir.normalize();
	side.normalize();
	const math::vec2 delta{iWorld.x() - eye.x(), iWorld.y() - eye.y()};
	const float depth = delta.x() * dir.x() + delta.y() * dir.y();
	const float lateral =
			(delta.x() * side.x() + delta.y() * side.y()) / std::tan(math::radians(m_config.fovDegrees) * 0.5f);
	const float distance = std::max(std::abs(depth), epsilon);
	const auto width = static_cast<float>(iViewport.x());
	const auto height = static_cast<float>(iViewport.y());
	return {.position = {width * 0.5f * (1.f + lateral / distance), height * 0.5f - iWorld.z() * height / distance},
			.ahead = depth > epsilon,
			.depth = depth};
}

}// namespace owl::renderer
