/**
 * @file RendererParticlesLayer.cpp
 * @author Silmaen
 * @date 29/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Renderer.h"
#include "renderer/RendererParticlesLayer.h"

#include "renderer/RaycastProjection.h"
#include "renderer/RenderLayerFactory.h"
#include "renderer/RenderStackYaml.h"
#include "renderer/RendererParticles.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <utility>

namespace owl::renderer {

namespace {
auto parseProjection(const std::string& iValue) -> RendererParticlesLayer::Projection {
	std::string lower = iValue;
	std::ranges::transform(lower, lower.begin(),
						   [](const unsigned char iC) -> char { return static_cast<char>(std::tolower(iC)); });
	return lower == "raycast" ? RendererParticlesLayer::Projection::Raycast : RendererParticlesLayer::Projection::Scene;
}

}// namespace

void RendererParticlesLayer::registerWithFactory() {
	if (RenderLayerFactory::hasType(typeKey()))
		return;
	RenderLayerFactory::registerType(typeKey(), [](const std::string& iName) -> shared<RenderLayer> {
		return mkShared<RendererParticlesLayer>(iName);
	});
}

RendererParticlesLayer::RendererParticlesLayer(std::string iName) : m_name{std::move(iName)} {}

void RendererParticlesLayer::onBeginFrame(Renderer& ioRenderer, const Camera& iCamera) {
	if (m_projection == Projection::Raycast) {
		ioRenderer.getParticles().beginScene(makeRaycastCamera(iCamera, m_fovDegrees));
		return;
	}
	ioRenderer.getParticles().beginScene(iCamera);
}

void RendererParticlesLayer::onRender([[maybe_unused]] Renderer& ioRenderer, [[maybe_unused]] scene::Scene& ioScene) {}

void RendererParticlesLayer::onEndFrame(Renderer& ioRenderer) { ioRenderer.getParticles().endScene(); }

void RendererParticlesLayer::applyConfig(const std::string& iConfig) {
	const auto document = parseYamlText(iConfig);
	const auto config = document->getRoot();
	if (!config.isMap())
		return;
	if (const auto v = config["Projection"]; v && v.isScalar())
		m_projection = parseProjection(v.as<std::string>());
	if (const auto v = config["Fov"]; v && v.isScalar())
		m_fovDegrees = std::clamp(v.as<float>(m_fovDegrees), 1.f, 179.f);
}

auto RendererParticlesLayer::getEffectiveViewProjection(const Camera& iCamera) const -> math::mat4 {
	if (m_projection == Projection::Raycast)
		return makeRaycastCamera(iCamera, m_fovDegrees).getViewProjection();
	return iCamera.getViewProjection();
}

auto RendererParticlesLayer::makeRaycastCamera(const Camera& iCamera, const float iFovDegrees) -> Camera {
	return raycast::makeCamera(iCamera, iFovDegrees);
}

}// namespace owl::renderer
