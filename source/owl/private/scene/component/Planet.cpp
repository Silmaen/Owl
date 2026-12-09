/**
 * @file Planet.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/Planet.h"

#include "core/SerializerImpl.h"
#include "data/assets/AssetSearchPaths.h"
#include "math/YamlSerializers.h"
#include "scene/pcg/PcgGraph.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <utility>

namespace owl::scene::component {

namespace {

template<typename T>
void readValue(const core::YamlNode& iNode, T& oValue) {
	if (iNode)
		oValue = iNode.as<T>();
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
	ioOut << core::yaml::Key << "seaColor" << core::yaml::Value << iSettings.seaColor;
	ioOut << core::yaml::Key << "lowColor" << core::yaml::Value << iSettings.lowColor;
	ioOut << core::yaml::Key << "highColor" << core::yaml::Value << iSettings.highColor;
	ioOut << core::yaml::Key << "peakColor" << core::yaml::Value << iSettings.peakColor;
	ioOut << core::yaml::Key << "atmosphere" << core::yaml::Value << iSettings.atmosphere;
	ioOut << core::yaml::Key << "atmosphereHeight" << core::yaml::Value << iSettings.atmosphereHeight;
	ioOut << core::yaml::Key << "rayleighDepth" << core::yaml::Value << iSettings.rayleighDepth;
	ioOut << core::yaml::Key << "mieDepth" << core::yaml::Value << iSettings.mieDepth;
	ioOut << core::yaml::Key << "scatteringIntensity" << core::yaml::Value << iSettings.scatteringIntensity;
	ioOut << core::yaml::Key << "scaledSpaceDistance" << core::yaml::Value << iSettings.scaledSpaceDistance;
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
	readValue(iNode["seaColor"], ioSettings.seaColor);
	readValue(iNode["lowColor"], ioSettings.lowColor);
	readValue(iNode["highColor"], ioSettings.highColor);
	readValue(iNode["peakColor"], ioSettings.peakColor);
	readValue(iNode["atmosphere"], ioSettings.atmosphere);
	readValue(iNode["atmosphereHeight"], ioSettings.atmosphereHeight);
	readValue(iNode["rayleighDepth"], ioSettings.rayleighDepth);
	readValue(iNode["mieDepth"], ioSettings.mieDepth);
	readValue(iNode["scatteringIntensity"], ioSettings.scatteringIntensity);
	readValue(iNode["scaledSpaceDistance"], ioSettings.scaledSpaceDistance);
	ioSettings = ioSettings.clamped();
}

}// namespace

void Planet::serialize(const core::Serializer& iOut) const {
	auto& out = iOut.getImpl()->emitter;
	out << core::yaml::Key << key() << core::yaml::BeginMap;
	out << core::yaml::Key << "graph" << core::yaml::Value << graph;
	out << core::yaml::Key << "seed" << core::yaml::Value << seed;
	out << core::yaml::Key << "heightResolution" << core::yaml::Value << heightResolution;
	emitSettings(out, settings);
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
	readSettings(node, settings);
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

auto Planet::getSurface() -> const shared<const renderer::PlanetSurface>& {
	const auto clamped = settings.clamped();
	const auto key = std::format("{}|{}|{}", graph, seed, heightResolution);
	if (m_runtime.surface && m_runtime.surfaceKey == key && m_runtime.surface->getSettings() == clamped)
		return m_runtime.surface;
	renderer::PlanetHeightMap heights;
	if (m_runtime.surface && m_runtime.surfaceKey == key) {
		heights = m_runtime.surface->getHeights();
	} else if (!graph.empty()) {
		if (const auto text = data::assets::readAssetText(graph); text)
			heights = evaluatePlanetHeights(*text, graph, heightResolution, seed);
		else
			OWL_CORE_WARN("Planet: The graph '{}' is not found, the planet keeps its detail noise only.", graph)
	}
	m_runtime.surface = mkShared<const renderer::PlanetSurface>(clamped, std::move(heights), seed);
	m_runtime.surfaceKey = key;
	return m_runtime.surface;
}

auto Planet::getTerrain() -> renderer::PlanetTerrain& {
	if (!m_runtime.terrain)
		m_runtime.terrain = mkShared<renderer::PlanetTerrain>();
	m_runtime.terrain->setSurface(getSurface());
	return *m_runtime.terrain;
}

}// namespace owl::scene::component
