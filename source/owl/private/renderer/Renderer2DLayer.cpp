/**
 * @file Renderer2DLayer.cpp
 * @author Silmaen
 * @date 30/04/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Renderer.h"
#include "renderer/Renderer2DLayer.h"

#include "renderer/RenderLayerFactory.h"
#include "renderer/RenderStackYaml.h"
#include "renderer/Renderer2D.h"
#include "renderer/RendererTilemap.h"
#include "renderer/utils/LayerTilemaps.h"

#include <algorithm>
#include <cctype>

namespace owl::renderer {

namespace {
auto parseSpace(const std::string& iValue) -> Renderer2DLayer::Space {
	std::string lower = iValue;
	std::ranges::transform(lower, lower.begin(),
						   [](const unsigned char iC) -> char { return static_cast<char>(std::tolower(iC)); });
	if (lower == "screen" || lower == "screenoverlay" || lower == "pixel")
		return Renderer2DLayer::Space::Screen;
	return Renderer2DLayer::Space::World;
}

auto parseBillboard(const std::string& iValue) -> Renderer2DLayer::Billboard {
	std::string lower = iValue;
	std::ranges::transform(lower, lower.begin(),
						   [](const unsigned char iC) -> char { return static_cast<char>(std::tolower(iC)); });
	if (lower == "upright")
		return Renderer2DLayer::Billboard::Upright;
	if (lower == "full")
		return Renderer2DLayer::Billboard::Full;
	return Renderer2DLayer::Billboard::None;
}

}// namespace

void Renderer2DLayer::registerWithFactory() {
	if (RenderLayerFactory::hasType(typeKey()))
		return;
	RenderLayerFactory::registerType(typeKey(), [](const std::string& iName) -> shared<RenderLayer> {
		return mkShared<Renderer2DLayer>(iName);
	});
}

Renderer2DLayer::Renderer2DLayer(std::string iName) : m_name{std::move(iName)} {}

auto Renderer2DLayer::buildPixelOrtho() const -> CameraOrtho {
	const auto vw = static_cast<float>(m_viewport.x());
	const auto vh = static_cast<float>(m_viewport.y());
	if (m_referenceHeight <= 0.f)
		return CameraOrtho{0.f, vw, 0.f, vh};
	return CameraOrtho{0.f, vw * m_referenceHeight / vh, 0.f, m_referenceHeight};
}

void Renderer2DLayer::onBeginFrame(Renderer& ioRenderer, const Camera& iCamera) {
	ioRenderer.get2D().resetStats();
	if (m_space == Space::Screen) {
		const auto ortho = buildPixelOrtho();
		ioRenderer.get2D().beginScene(ortho);
	} else {
		ioRenderer.get2D().beginScene(iCamera);
		ioRenderer.get2D().setDepthTest(m_depthTest);
	}
	m_cameraWorld = math::inverse(iCamera.getView());
}

void Renderer2DLayer::onRender(Renderer& ioRenderer, scene::Scene& ioScene) {
	OWL_PROFILE_FUNCTION()

	utils::forEachLayerTilemap(ioScene,
							   [&ioRenderer](const scene::TilemapAsset& iAsset, const math::Transform& iTransform,
											 const int iEntityId) -> void {
								   ioRenderer.getTilemap().drawTilemap(iAsset, iTransform, iEntityId);
							   });
}

void Renderer2DLayer::onEndFrame(Renderer& ioRenderer) { ioRenderer.get2D().endScene(); }

void Renderer2DLayer::applyConfig(const std::string& iConfig) {
	const auto document = parseYamlText(iConfig);
	const auto config = document->getRoot();
	if (!config.isMap())
		return;
	if (const auto v = config["Space"]; v && v.isScalar())
		m_space = parseSpace(v.as<std::string>());
	if (const auto v = config["ReferenceHeight"]; v && v.isScalar())
		m_referenceHeight = std::max(0.f, v.as<float>(0.f));
	if (const auto v = config["Billboard"]; v && v.isScalar())
		m_billboard = parseBillboard(v.as<std::string>());
	if (const auto v = config["DepthTest"]; v && v.isScalar())
		m_depthTest = v.as<bool>(false);
}

void Renderer2DLayer::setViewport(const math::vec2ui& iViewport) {
	if (iViewport.x() == 0 || iViewport.y() == 0)
		return;
	m_viewport = iViewport;
}

auto Renderer2DLayer::getEffectiveViewProjection(const Camera& iCamera) const -> math::mat4 {
	if (m_space == Space::Screen)
		return buildPixelOrtho().getViewProjection();
	return iCamera.getViewProjection();
}

}// namespace owl::renderer
