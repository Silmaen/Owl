/**
 * @file RendererMeshLayer.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/Renderer.h"
#include "renderer/RendererMeshLayer.h"

#include "core/YamlEmitter.h"
#include "renderer/RaycastProjection.h"
#include "renderer/RenderLayerFactory.h"
#include "renderer/RenderStackYaml.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace owl::renderer {

namespace {
// Room left above the eye of the perspective camera and below the plane it frames.
constexpr float g_perspectiveNear = 0.05f;
constexpr float g_perspectiveDepth = 1000.f;

auto readVec3(const core::YamlNode& iNode, const math::vec3& iFallback) -> math::vec3 {
	if (iNode && iNode.isSequence() && iNode.size() >= 3)
		return math::vec3{iNode[0].as<float>(), iNode[1].as<float>(), iNode[2].as<float>()};
	return iFallback;
}
}// namespace

void RendererMeshLayer::registerWithFactory() {
	if (RenderLayerFactory::hasType(typeKey()))
		return;
	RenderLayerFactory::registerType(typeKey(), [](const std::string& iName) -> shared<RenderLayer> {
		return mkShared<RendererMeshLayer>(iName);
	});
}

auto RendererMeshLayer::makePerspectiveCamera(const Camera& iCamera, const float iFovDegrees) -> Camera {
	const math::mat4& projection = iCamera.getProjection();
	if (projection(3, 3) != 1.f || projection(1, 1) == 0.f)
		return iCamera;
	const float halfHeight = 1.f / projection(1, 1);
	const float aspect = projection(1, 1) / projection(0, 0);
	const float distance = halfHeight / std::tan(math::radians(iFovDegrees) * 0.5f);
	Camera camera{math::perspectiveReversedZ(math::radians(iFovDegrees), aspect, g_perspectiveNear,
											 distance + g_perspectiveDepth)};
	math::mat4 transform = inverse(iCamera.getView());
	// The centre of the orthographic view, offset by its projection, lifted to frame the plane Z = 0.
	const math::vec4 centre = transform * math::vec4{-projection(0, 3) / projection(0, 0),
													 -projection(1, 3) / projection(1, 1), 0.f, 1.f};
	transform(0, 3) = centre.x();
	transform(1, 3) = centre.y();
	transform(2, 3) = distance;
	camera.setTransform(transform);
	return camera;
}

RendererMeshLayer::RendererMeshLayer(std::string iName) : m_name{std::move(iName)} {}

void RendererMeshLayer::onBeginFrame(Renderer& ioRenderer, const Camera& iCamera) {
	OWL_PROFILE_FUNCTION()

	if (m_projection == Projection::Raycast) {
		ioRenderer.getMesh().beginScene(raycast::makeCamera(iCamera, m_fovDegrees), m_config);
		return;
	}
	if (m_projection == Projection::Perspective) {
		ioRenderer.getMesh().beginScene(makePerspectiveCamera(iCamera, m_fovDegrees), m_config);
		return;
	}
	ioRenderer.getMesh().beginScene(iCamera, m_config);
}

auto RendererMeshLayer::getEffectiveViewProjection(const Camera& iCamera) const -> math::mat4 {
	if (m_projection == Projection::Raycast)
		return raycast::makeCamera(iCamera, m_fovDegrees).getViewProjection();
	if (m_projection == Projection::Perspective)
		return makePerspectiveCamera(iCamera, m_fovDegrees).getViewProjection();
	return iCamera.getViewProjection();
}

void RendererMeshLayer::onRender([[maybe_unused]] Renderer& ioRenderer, [[maybe_unused]] scene::Scene& ioScene) {}

void RendererMeshLayer::onEndFrame(Renderer& ioRenderer) {
	OWL_PROFILE_FUNCTION()

	ioRenderer.getMesh().endScene();
}

void RendererMeshLayer::applyConfig(const std::string& iConfig) {
	const auto document = parseYamlText(iConfig);
	const auto config = document->getRoot();
	if (!config.isMap())
		return;
	m_config.sunDirection = readVec3(config["SunDirection"], m_config.sunDirection);
	m_config.ambient = readVec3(config["Ambient"], m_config.ambient);
	if (const auto sun = config["SunIlluminance"]; sun)
		m_config.sunIlluminance = sun.as<float>();
	if (const auto luminance = config["AmbientLuminance"]; luminance)
		m_config.ambientLuminance = luminance.as<float>();
	if (const auto occlusion = config["OcclusionCulling"]; occlusion)
		m_config.occlusionCulling = occlusion.as<bool>();
	if (const auto scale = config["OcclusionScale"]; scale)
		m_config.occlusionScale = std::clamp(scale.as<float>(), 0.125f, 1.f);
	if (const auto projection = config["Projection"]; projection && projection.isScalar()) {
		auto value = projection.as<std::string>();
		std::ranges::transform(value, value.begin(),
							   [](const unsigned char iC) -> char { return static_cast<char>(std::tolower(iC)); });
		m_projection = Projection::Scene;
		if (value == "raycast")
			m_projection = Projection::Raycast;
		else if (value == "perspective")
			m_projection = Projection::Perspective;
	}
	if (const auto fov = config["Fov"]; fov && fov.isScalar())
		m_fovDegrees = std::clamp(fov.as<float>(m_fovDegrees), 1.f, 179.f);
	m_config.pixelArt = PixelArtSettings::fromConfig(iConfig, m_config.pixelArt);
}

}// namespace owl::renderer
