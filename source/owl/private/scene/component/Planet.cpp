/**
 * @file Planet.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/Planet.h"

#include "core/Macros.h"
#include "core/SerializerImpl.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "math/YamlSerializers.h"
#include "renderer/ColorEncoder.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Light.h"
#include "scene/component/Spin.h"
#include "scene/pcg/PcgGraph.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace owl::scene::component {

namespace {

template<typename T>
void readValue(const core::YamlNode& iNode, T& oValue) {
	if (iNode)
		oValue = iNode.as<T>();
}

auto differs(const float iValue, const float iDefault) -> bool { return iValue < iDefault || iValue > iDefault; }

constexpr std::array<const char*, renderer::g_planetLayerCount> g_layerNames{"sand", "grass", "rock", "snow"};

void emitLayers(core::YamlEmitter& ioOut, const renderer::PlanetSettings& iSettings) {
	const renderer::PlanetSettings defaults;
	ioOut << core::yaml::Key << "layered" << core::yaml::Value << iSettings.layered;
	for (size_t index = 0; index < renderer::g_planetLayerCount; ++index) {
		const std::string name = g_layerNames[index];
		const auto& layer = iSettings.layers[index];
		ioOut << core::yaml::Key << name + "Color" << core::yaml::Value << layer.color;
		ioOut << core::yaml::Key << name + "Texture" << core::yaml::Value << layer.texture;
		ioOut << core::yaml::Key << name + "Tiling" << core::yaml::Value << layer.tiling;
		if (differs(layer.roughness, defaults.layers[index].roughness))
			ioOut << core::yaml::Key << name + "Roughness" << core::yaml::Value << layer.roughness;
		if (!layer.normal.empty())
			ioOut << core::yaml::Key << name + "Normal" << core::yaml::Value << layer.normal;
	}
	ioOut << core::yaml::Key << "rockSlope" << core::yaml::Value << iSettings.rockSlope;
	ioOut << core::yaml::Key << "rockBlend" << core::yaml::Value << iSettings.rockBlend;
	ioOut << core::yaml::Key << "snowAltitude" << core::yaml::Value << iSettings.snowAltitude;
	ioOut << core::yaml::Key << "snowBlend" << core::yaml::Value << iSettings.snowBlend;
	ioOut << core::yaml::Key << "beachWidth" << core::yaml::Value << iSettings.beachWidth;
	ioOut << core::yaml::Key << "polarSnow" << core::yaml::Value << iSettings.polarSnow;
	ioOut << core::yaml::Key << "biomeStrength" << core::yaml::Value << iSettings.biomeStrength;
	ioOut << core::yaml::Key << "biomeFrequency" << core::yaml::Value << iSettings.biomeFrequency;
	ioOut << core::yaml::Key << "textureFadeStart" << core::yaml::Value << iSettings.textureFadeStart;
	ioOut << core::yaml::Key << "textureFadeEnd" << core::yaml::Value << iSettings.textureFadeEnd;
}

void readLayers(const core::YamlNode& iNode, renderer::PlanetSettings& ioSettings) {
	readValue(iNode["layered"], ioSettings.layered);
	for (size_t index = 0; index < renderer::g_planetLayerCount; ++index) {
		const std::string name = g_layerNames[index];
		auto& layer = ioSettings.layers[index];
		readValue(iNode[name + "Color"], layer.color);
		readValue(iNode[name + "Texture"], layer.texture);
		readValue(iNode[name + "Tiling"], layer.tiling);
		readValue(iNode[name + "Roughness"], layer.roughness);
		readValue(iNode[name + "Normal"], layer.normal);
	}
	readValue(iNode["rockSlope"], ioSettings.rockSlope);
	readValue(iNode["rockBlend"], ioSettings.rockBlend);
	readValue(iNode["snowAltitude"], ioSettings.snowAltitude);
	readValue(iNode["snowBlend"], ioSettings.snowBlend);
	readValue(iNode["beachWidth"], ioSettings.beachWidth);
	readValue(iNode["polarSnow"], ioSettings.polarSnow);
	readValue(iNode["biomeStrength"], ioSettings.biomeStrength);
	readValue(iNode["biomeFrequency"], ioSettings.biomeFrequency);
	readValue(iNode["textureFadeStart"], ioSettings.textureFadeStart);
	readValue(iNode["textureFadeEnd"], ioSettings.textureFadeEnd);
}

void emitSettings(core::YamlEmitter& ioOut, const renderer::PlanetSettings& iSettings) {
	ioOut << core::yaml::Key << "radius" << core::yaml::Value << iSettings.radius;
	ioOut << core::yaml::Key << "heightScale" << core::yaml::Value << iSettings.heightScale;
	ioOut << core::yaml::Key << "seaLevel" << core::yaml::Value << iSettings.seaLevel;
	ioOut << core::yaml::Key << "detailAmplitude" << core::yaml::Value << iSettings.detailAmplitude;
	ioOut << core::yaml::Key << "detailFrequency" << core::yaml::Value << iSettings.detailFrequency;
	ioOut << core::yaml::Key << "maxLevel" << core::yaml::Value << iSettings.maxLevel;
	ioOut << core::yaml::Key << "lodFactor" << core::yaml::Value << iSettings.lodFactor;
	ioOut << core::yaml::Key << "chunkResolution" << core::yaml::Value << iSettings.chunkResolution;
	if (iSettings.geomorphRange > 0.f)
		ioOut << core::yaml::Key << "geomorphRange" << core::yaml::Value << iSettings.geomorphRange;
	ioOut << core::yaml::Key << "seaColor" << core::yaml::Value << iSettings.seaColor;
	ioOut << core::yaml::Key << "lowColor" << core::yaml::Value << iSettings.lowColor;
	ioOut << core::yaml::Key << "highColor" << core::yaml::Value << iSettings.highColor;
	ioOut << core::yaml::Key << "peakColor" << core::yaml::Value << iSettings.peakColor;
	emitLayers(ioOut, iSettings);
	ioOut << core::yaml::Key << "atmosphere" << core::yaml::Value << iSettings.atmosphere;
	ioOut << core::yaml::Key << "atmosphereHeight" << core::yaml::Value << iSettings.atmosphereHeight;
	ioOut << core::yaml::Key << "rayleighDepth" << core::yaml::Value << iSettings.rayleighDepth;
	ioOut << core::yaml::Key << "mieDepth" << core::yaml::Value << iSettings.mieDepth;
	ioOut << core::yaml::Key << "scatteringIntensity" << core::yaml::Value << iSettings.scatteringIntensity;
	if (iSettings.skyFadeEnd > 0.f) {
		ioOut << core::yaml::Key << "skyFadeStart" << core::yaml::Value << iSettings.skyFadeStart;
		ioOut << core::yaml::Key << "skyFadeEnd" << core::yaml::Value << iSettings.skyFadeEnd;
	}
	if (iSettings.ocean) {
		ioOut << core::yaml::Key << "ocean" << core::yaml::Value << iSettings.ocean;
		ioOut << core::yaml::Key << "oceanShallowColor" << core::yaml::Value << iSettings.oceanShallowColor;
		ioOut << core::yaml::Key << "oceanDepth" << core::yaml::Value << iSettings.oceanDepth;
		if (differs(iSettings.seaRoughness, renderer::PlanetSettings{}.seaRoughness))
			ioOut << core::yaml::Key << "seaRoughness" << core::yaml::Value << iSettings.seaRoughness;
	}
	if (iSettings.aerialDistance > 0.f)
		ioOut << core::yaml::Key << "aerialDistance" << core::yaml::Value << iSettings.aerialDistance;
	if (iSettings.atmosphereContinuous)
		ioOut << core::yaml::Key << "atmosphereContinuous" << core::yaml::Value << iSettings.atmosphereContinuous;
	if (!iSettings.nightLights.empty() || iSettings.nightIntensity > 0.f) {
		ioOut << core::yaml::Key << "nightLights" << core::yaml::Value << iSettings.nightLights;
		ioOut << core::yaml::Key << "nightIntensity" << core::yaml::Value << iSettings.nightIntensity;
	}
	ioOut << core::yaml::Key << "scaledSpaceDistance" << core::yaml::Value << iSettings.scaledSpaceDistance;
	if (!iSettings.scatter.empty()) {
		ioOut << core::yaml::Key << "scatter" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& rule: iSettings.scatter) {
			ioOut << core::yaml::BeginMap;
			ioOut << core::yaml::Key << "mesh" << core::yaml::Value << data::assets::toAssetReference(rule.mesh);
			ioOut << core::yaml::Key << "density" << core::yaml::Value << rule.density;
			ioOut << core::yaml::Key << "minAltitude" << core::yaml::Value << rule.minAltitude;
			ioOut << core::yaml::Key << "maxAltitude" << core::yaml::Value << rule.maxAltitude;
			ioOut << core::yaml::Key << "maxSlope" << core::yaml::Value << rule.maxSlope;
			ioOut << core::yaml::Key << "layers" << core::yaml::Value << rule.layers;
			ioOut << core::yaml::Key << "distance" << core::yaml::Value << rule.distance;
			ioOut << core::yaml::Key << "minScale" << core::yaml::Value << rule.minScale;
			ioOut << core::yaml::Key << "maxScale" << core::yaml::Value << rule.maxScale;
			ioOut << core::yaml::Key << "seed" << core::yaml::Value << rule.seed;
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	if (iSettings.shells.empty())
		return;
	ioOut << core::yaml::Key << "shells" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& shell: iSettings.shells) {
		ioOut << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "kind" << core::yaml::Value << std::string{magic_enum::enum_name(shell.kind)};
		if (!shell.texture.empty())
			ioOut << core::yaml::Key << "texture" << core::yaml::Value << shell.texture;
		ioOut << core::yaml::Key << "color" << core::yaml::Value << shell.color;
		ioOut << core::yaml::Key << "opacity" << core::yaml::Value << shell.opacity;
		ioOut << core::yaml::Key << "rotation" << core::yaml::Value << shell.rotation;
		ioOut << core::yaml::Key << "spin" << core::yaml::Value << shell.spin;
		ioOut << core::yaml::Key << "height" << core::yaml::Value << shell.height;
		ioOut << core::yaml::Key << "innerRadius" << core::yaml::Value << shell.innerRadius;
		ioOut << core::yaml::Key << "outerRadius" << core::yaml::Value << shell.outerRadius;
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

void readSettings(const core::YamlNode& iNode, renderer::PlanetSettings& ioSettings) {
	readValue(iNode["radius"], ioSettings.radius);
	readValue(iNode["heightScale"], ioSettings.heightScale);
	readValue(iNode["seaLevel"], ioSettings.seaLevel);
	readValue(iNode["detailAmplitude"], ioSettings.detailAmplitude);
	readValue(iNode["detailFrequency"], ioSettings.detailFrequency);
	readValue(iNode["maxLevel"], ioSettings.maxLevel);
	readValue(iNode["lodFactor"], ioSettings.lodFactor);
	readValue(iNode["chunkResolution"], ioSettings.chunkResolution);
	readValue(iNode["geomorphRange"], ioSettings.geomorphRange);
	readValue(iNode["seaColor"], ioSettings.seaColor);
	readValue(iNode["lowColor"], ioSettings.lowColor);
	readValue(iNode["highColor"], ioSettings.highColor);
	readValue(iNode["peakColor"], ioSettings.peakColor);
	readLayers(iNode, ioSettings);
	readValue(iNode["atmosphere"], ioSettings.atmosphere);
	readValue(iNode["atmosphereHeight"], ioSettings.atmosphereHeight);
	readValue(iNode["rayleighDepth"], ioSettings.rayleighDepth);
	readValue(iNode["mieDepth"], ioSettings.mieDepth);
	readValue(iNode["scatteringIntensity"], ioSettings.scatteringIntensity);
	readValue(iNode["skyFadeStart"], ioSettings.skyFadeStart);
	readValue(iNode["skyFadeEnd"], ioSettings.skyFadeEnd);
	readValue(iNode["ocean"], ioSettings.ocean);
	readValue(iNode["oceanShallowColor"], ioSettings.oceanShallowColor);
	readValue(iNode["oceanDepth"], ioSettings.oceanDepth);
	readValue(iNode["seaRoughness"], ioSettings.seaRoughness);
	readValue(iNode["aerialDistance"], ioSettings.aerialDistance);
	readValue(iNode["atmosphereContinuous"], ioSettings.atmosphereContinuous);
	readValue(iNode["nightLights"], ioSettings.nightLights);
	readValue(iNode["nightIntensity"], ioSettings.nightIntensity);
	readValue(iNode["scaledSpaceDistance"], ioSettings.scaledSpaceDistance);
	ioSettings.shells.clear();
	if (const auto shells = iNode["shells"]; shells.isSequence()) {
		for (const auto node: shells) {
			renderer::PlanetShell shell;
			if (node["kind"]) {
				if (const auto kind = magic_enum::enum_cast<renderer::PlanetShellKind>(node["kind"].as<std::string>());
					kind.has_value())
					shell.kind = *kind;
			}
			readValue(node["texture"], shell.texture);
			readValue(node["color"], shell.color);
			readValue(node["opacity"], shell.opacity);
			readValue(node["rotation"], shell.rotation);
			readValue(node["spin"], shell.spin);
			readValue(node["height"], shell.height);
			readValue(node["innerRadius"], shell.innerRadius);
			readValue(node["outerRadius"], shell.outerRadius);
			ioSettings.shells.push_back(std::move(shell));
		}
	}
	ioSettings.scatter.clear();
	if (const auto rules = iNode["scatter"]; rules.isSequence()) {
		for (const auto node: rules) {
			renderer::PlanetScatterRule rule;
			readValue(node["mesh"], rule.mesh);
			rule.mesh = data::assets::toAssetPath(rule.mesh);
			readValue(node["density"], rule.density);
			readValue(node["minAltitude"], rule.minAltitude);
			readValue(node["maxAltitude"], rule.maxAltitude);
			readValue(node["maxSlope"], rule.maxSlope);
			readValue(node["layers"], rule.layers);
			readValue(node["distance"], rule.distance);
			readValue(node["minScale"], rule.minScale);
			readValue(node["maxScale"], rule.maxScale);
			readValue(node["seed"], rule.seed);
			ioSettings.scatter.push_back(std::move(rule));
		}
	}
	ioSettings = ioSettings.clamped();
}

void emitCollision(core::YamlEmitter& ioOut, const PlanetCollision& iCollision) {
	ioOut << core::yaml::Key << "collision" << core::yaml::Value << iCollision.enabled;
	ioOut << core::yaml::Key << "collisionPatchSize" << core::yaml::Value << iCollision.patchSize;
	ioOut << core::yaml::Key << "collisionPatchResolution" << core::yaml::Value << iCollision.patchResolution;
}

void readCollision(const core::YamlNode& iNode, PlanetCollision& ioCollision) {
	readValue(iNode["collision"], ioCollision.enabled);
	readValue(iNode["collisionPatchSize"], ioCollision.patchSize);
	readValue(iNode["collisionPatchResolution"], ioCollision.patchResolution);
	ioCollision = ioCollision.clamped();
}

}// namespace

auto PlanetCollision::clamped() const -> PlanetCollision {
	PlanetCollision out = *this;
	out.patchSize =
			std::isfinite(patchSize) ? std::clamp(patchSize, minPatchSize, maxPatchSize) : PlanetCollision{}.patchSize;
	out.patchResolution = std::clamp(patchResolution, minPatchResolution, maxPatchResolution);
	return out;
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
auto PlanetCollision::operator==(const PlanetCollision& iOther) const -> bool = default;

auto PlanetFrame::operator==(const PlanetFrame& iOther) const -> bool = default;
OWL_DIAG_POP

auto PlanetFrame::toLocalDirection(const math::vec3d& iDirection) const -> math::vec3d {
	return {iDirection * axisX, iDirection * axisY, iDirection * axisZ};
}

auto PlanetFrame::toWorldDirection(const math::vec3d& iDirection) const -> math::vec3d {
	return axisX * iDirection.x() + axisY * iDirection.y() + axisZ * iDirection.z();
}

auto PlanetFrame::toLocal(const math::vec3d& iPosition) const -> math::vec3d {
	return toLocalDirection(iPosition - centre);
}

auto PlanetFrame::toWorld(const math::vec3d& iOffset) const -> math::vec3d {
	return centre + toWorldDirection(iOffset);
}

void Planet::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key() << core::yaml::BeginMap;
	out << core::yaml::Key << "graph" << core::yaml::Value << graph;
	out << core::yaml::Key << "seed" << core::yaml::Value << seed;
	out << core::yaml::Key << "heightResolution" << core::yaml::Value << heightResolution;
	if (eclipses)
		out << core::yaml::Key << "eclipses" << core::yaml::Value << eclipses;
	if (sun != core::UUID{0})
		out << core::yaml::Key << "sun" << core::yaml::Value << static_cast<uint64_t>(sun);
	emitSettings(out, settings);
	emitCollision(out, collision);
	out << core::yaml::EndMap;
}

void Planet::deserialize(const core::Serializer& iNode) {
	const auto& node = iNode.getImpl()->node;
	settings = {};
	graph.clear();
	seed = 0;
	heightResolution = Planet{}.heightResolution;
	readValue(node["graph"], graph);
	readValue(node["seed"], seed);
	readValue(node["heightResolution"], heightResolution);
	heightResolution = std::clamp(heightResolution, minHeightResolution, maxHeightResolution);
	eclipses = false;
	readValue(node["eclipses"], eclipses);
	sun = core::UUID{0};
	if (node["sun"])
		sun = core::UUID{node["sun"].as<uint64_t>()};
	readSettings(node, settings);
	collision = {};
	readCollision(node, collision);
	m_runtime = PlanetRuntime{};
}

auto evaluatePlanetHeights(const std::string& iGraphText, const std::string& iSourceName, const uint32_t iResolution,
						   const uint64_t iSeed) -> renderer::PlanetHeightMap {
	OWL_PROFILE_FUNCTION()

	const auto graph = pcg::deserialize(iGraphText, iSourceName);
	if (!graph) {
		OWL_CORE_WARN("Planet: The graph '{}' cannot be read, the planet keeps its detail noise only.", iSourceName)
		return {};
	}
	const uint32_t side = std::clamp(iResolution, Planet::minHeightResolution, Planet::maxHeightResolution);
	const auto result = pcg::evaluate(*graph, {.size = {side, side}, .seed = iSeed});
	if (!result) {
		OWL_CORE_WARN("Planet: The graph '{}' failed to evaluate, the planet keeps its detail noise only.", iSourceName)
		return {};
	}
	if (result->height.size.surface() == 0 || result->height.values.empty()) {
		OWL_CORE_WARN("Planet: The graph '{}' has no Write Heights node, the planet keeps its detail noise only.",
					  iSourceName)
		return {};
	}
	renderer::PlanetHeightMap map{.size = result->height.size, .values = result->height.values};
	for (auto& value: map.values) value = std::clamp(value, 0.f, 1.f);
	return map;
}

auto buildPlanetSurface(const std::string& iGraph, const uint64_t iSeed, const uint32_t iResolution,
						const renderer::PlanetSettings& iSettings) -> shared<const renderer::PlanetSurface> {
	renderer::PlanetHeightMap heights;
	if (!iGraph.empty()) {
		if (const auto text = data::assets::readAssetText(iGraph); text)
			heights = evaluatePlanetHeights(*text, iGraph, iResolution, iSeed);
		else
			OWL_CORE_WARN("Planet: The graph '{}' is not found, the planet keeps its detail noise only.", iGraph)
	}
	return mkShared<const renderer::PlanetSurface>(iSettings.clamped(), std::move(heights), iSeed);
}

auto Planet::getSurfaceKey() const -> std::string { return std::format("{}|{}|{}", graph, seed, heightResolution); }

auto Planet::adoptSurface(const shared<const renderer::PlanetSurface>& iSurface, const std::string& iKey) -> bool {
	if (!iSurface || iKey != getSurfaceKey() || !(iSurface->getSettings() == settings.clamped()))
		return false;
	m_runtime.surface = iSurface;
	m_runtime.surfaceKey = iKey;
	return true;
}

auto Planet::getSurface() -> const shared<const renderer::PlanetSurface>& {
	const auto clamped = settings.clamped();
	const auto key = getSurfaceKey();
	if (m_runtime.surface && m_runtime.surfaceKey == key && m_runtime.surface->getSettings() == clamped)
		return m_runtime.surface;
	if (m_runtime.surface && m_runtime.surfaceKey == key)
		m_runtime.surface = mkShared<const renderer::PlanetSurface>(clamped, m_runtime.surface->getHeights(), seed);
	else
		m_runtime.surface = buildPlanetSurface(graph, seed, heightResolution, settings);
	m_runtime.surfaceKey = key;
	return m_runtime.surface;
}

auto Planet::getTerrain() -> renderer::PlanetTerrain& {
	if (!m_runtime.terrain)
		m_runtime.terrain = mkShared<renderer::PlanetTerrain>();
	m_runtime.terrain->setSurface(getSurface());
	return *m_runtime.terrain;
}

auto Planet::getGround(const math::vec3d& iOffset) -> PlanetGround {
	const auto& surface = *getSurface();
	const double distance = iOffset.norm();
	const math::vec3d direction = distance > 0.0 ? iOffset * (1.0 / distance) : math::vec3d{0.0, 1.0, 0.0};
	return {.point = direction * surface.getSurfaceRadius(direction),
			.normal = surface.getGroundNormal(direction),
			.height = surface.getHeightOf(surface.getValue(direction))};
}

auto getPlanetFrame(const Scene& iScene, const Entity& iPlanet) -> PlanetFrame {
	if (!iPlanet)
		return {};
	if (iPlanet.hasComponent<Spin>()) {
		// The spin keeps the rotation in double: its float Euler angles would shake the ground by centimetres.
		PlanetFrame frame{.centre = iScene.getEntityWorldPosition(iPlanet)};
		iPlanet.getComponent<Spin>().getAxes(frame.axisX, frame.axisY, frame.axisZ);
		return frame;
	}
	const math::vec3 euler = iScene.getWorldTransform(iPlanet).rotation();
	const double cx = std::cos(static_cast<double>(euler.x()));
	const double sx = std::sin(static_cast<double>(euler.x()));
	const double cy = std::cos(static_cast<double>(euler.y()));
	const double sy = std::sin(static_cast<double>(euler.y()));
	const double cz = std::cos(static_cast<double>(euler.z()));
	const double sz = std::sin(static_cast<double>(euler.z()));
	// The columns of Rz * Ry * Rx: X applied first, then Y, then Z, as `math::Transform` composes them.
	return {.centre = iScene.getEntityWorldPosition(iPlanet),
			.axisX = {cz * cy, sz * cy, -sy},
			.axisY = {cz * sy * sx - sz * cx, sz * sy * sx + cz * cx, cy * sx},
			.axisZ = {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx}};
}

auto getPlanetSun(const Entity& iPlanet, const bool iEditorMode) -> Entity {
	Scene* scene = iPlanet ? iPlanet.getScene() : nullptr;
	if (scene == nullptr)
		return {};
	const auto isSun = [scene, iEditorMode](const Entity& iLight) -> bool {
		if (!iLight || !iLight.hasComponent<Light>())
			return false;
		const auto& light = iLight.getComponent<Light>();
		return light.enabled && light.type == Light::Type::Directional &&
			   scene->isEffectivelyVisible(iLight, iEditorMode);
	};
	if (iPlanet.hasComponent<Planet>()) {
		if (const auto sunId = iPlanet.getComponent<Planet>().sun; sunId != core::UUID{0}) {
			if (const Entity chosen = scene->findEntityByUUID(sunId); isSun(chosen))
				return chosen;
		}
	}
	Entity brightest;
	float best = -1.f;
	for (const auto [handle, light]: scene->view<Light>().each()) {
		const Entity entity{handle, scene};
		if (!isSun(entity))
			continue;
		const math::vec3 linear{renderer::ColorEncoder::srgbToLinear(light.color.x()),
								renderer::ColorEncoder::srgbToLinear(light.color.y()),
								renderer::ColorEncoder::srgbToLinear(light.color.z())};
		const float brightness = light.intensity * (0.2126f * linear.x() + 0.7152f * linear.y() + 0.0722f * linear.z());
		if (brightness > best) {
			best = brightness;
			brightest = entity;
		}
	}
	return brightest;
}

auto getPlanetGround(const Entity& iPlanet, const math::vec3d& iPosition) -> std::optional<PlanetGround> {
	if (!iPlanet || iPlanet.getScene() == nullptr || !iPlanet.hasComponent<Planet>())
		return std::nullopt;
	const PlanetFrame frame = getPlanetFrame(*iPlanet.getScene(), iPlanet);
	const auto ground = iPlanet.getComponent<Planet>().getGround(frame.toLocal(iPosition));
	return PlanetGround{.point = frame.toWorld(ground.point),
						.normal = frame.toWorldDirection(ground.normal),
						.height = ground.height};
}

}// namespace owl::scene::component
