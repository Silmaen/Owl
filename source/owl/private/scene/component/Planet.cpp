/**
 * @file Planet.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "scene/component/Planet.h"

#include "app/EngineContext.h"
#include "core/Macros.h"
#include "core/SerializerImpl.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"
#include "data/assets/AssetReference.h"
#include "data/assets/AssetSearchPaths.h"
#include "data/geometry/MeshLoader.h"
#include "math/YamlSerializers.h"
#include "renderer/ColorEncoder.h"
#include "renderer/MeshCache.h"
#include "renderer/PlanetScatter.h"
#include "scene/Entity.h"
#include "scene/Scene.h"
#include "scene/component/Light.h"
#include "scene/component/Spin.h"
#include "scene/pcg/PcgGraph.h"

#include <xxhash.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace owl::scene::component {

// Written by one worker, read on the main thread once `done` is set.
struct PlanetSurfaceBuild {
	std::string key;
	shared<const renderer::PlanetSurface> surface;
	std::atomic<bool> done = false;
};

namespace {

template<typename T>
void readValue(const core::YamlNode& iNode, T& oValue) {
	if (iNode)
		oValue = iNode.as<T>();
}

auto differs(const float iValue, const float iDefault) -> bool { return iValue < iDefault || iValue > iDefault; }

// The float fields of a layer rule with their YAML keys, written when they differ from the default layer.
constexpr std::array<std::pair<const char*, float renderer::PlanetLayer::*>, 17> g_layerRuleFields{
		std::pair{"minAltitude", &renderer::PlanetLayer::minAltitude},
		std::pair{"maxAltitude", &renderer::PlanetLayer::maxAltitude},
		std::pair{"altitudeBlend", &renderer::PlanetLayer::altitudeBlend},
		std::pair{"minSlope", &renderer::PlanetLayer::minSlope},
		std::pair{"maxSlope", &renderer::PlanetLayer::maxSlope},
		std::pair{"slopeBlend", &renderer::PlanetLayer::slopeBlend},
		std::pair{"minLatitude", &renderer::PlanetLayer::minLatitude},
		std::pair{"maxLatitude", &renderer::PlanetLayer::maxLatitude},
		std::pair{"latitudeBlend", &renderer::PlanetLayer::latitudeBlend},
		std::pair{"minNoise", &renderer::PlanetLayer::minNoise},
		std::pair{"maxNoise", &renderer::PlanetLayer::maxNoise},
		std::pair{"noiseBlend", &renderer::PlanetLayer::noiseBlend},
		std::pair{"polarDrop", &renderer::PlanetLayer::polarDrop},
		std::pair{"noiseShift", &renderer::PlanetLayer::noiseShift},
		std::pair{"minFacing", &renderer::PlanetLayer::minFacing},
		std::pair{"maxFacing", &renderer::PlanetLayer::maxFacing},
		std::pair{"facingBlend", &renderer::PlanetLayer::facingBlend}};

void emitLayers(core::YamlEmitter& ioOut, const renderer::PlanetSettings& iSettings) {
	const renderer::PlanetLayer defaults;
	ioOut << core::yaml::Key << "layered" << core::yaml::Value << iSettings.layered;
	ioOut << core::yaml::Key << "layers" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& layer: iSettings.layers) {
		ioOut << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "name" << core::yaml::Value << layer.name;
		ioOut << core::yaml::Key << "color" << core::yaml::Value << layer.color;
		if (!layer.texture.empty())
			ioOut << core::yaml::Key << "texture" << core::yaml::Value << layer.texture;
		if (!layer.normal.empty())
			ioOut << core::yaml::Key << "normal" << core::yaml::Value << layer.normal;
		ioOut << core::yaml::Key << "tiling" << core::yaml::Value << layer.tiling;
		ioOut << core::yaml::Key << "roughness" << core::yaml::Value << layer.roughness;
		for (const auto& [key, field]: g_layerRuleFields)
			if (differs(layer.*field, defaults.*field))
				ioOut << core::yaml::Key << key << core::yaml::Value << layer.*field;
		if (layer.facingAxis != defaults.facingAxis)
			ioOut << core::yaml::Key << "facingAxis" << core::yaml::Value << layer.facingAxis;
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "biomeStrength" << core::yaml::Value << iSettings.biomeStrength;
	ioOut << core::yaml::Key << "biomeFrequency" << core::yaml::Value << iSettings.biomeFrequency;
	ioOut << core::yaml::Key << "textureFadeStart" << core::yaml::Value << iSettings.textureFadeStart;
	ioOut << core::yaml::Key << "textureFadeEnd" << core::yaml::Value << iSettings.textureFadeEnd;
}

// The rules of the four fixed layers of a scene written before the layer list, onto the temperate preset.
void readLegacyRules(const core::YamlNode& iNode, renderer::PlanetSettings& ioSettings) {
	const auto layer = [&ioSettings](const std::string_view iName) -> renderer::PlanetLayer* {
		const auto index = renderer::findPlanetLayer(ioSettings, iName);
		return index.has_value() ? &ioSettings.layers[*index] : nullptr;
	};
	// The old thresholds were where a layer starts to fade in: the band is whole one blend above.
	if (auto* rock = layer("rock"); rock != nullptr) {
		float start = rock->minSlope - rock->slopeBlend;
		readValue(iNode["rockSlope"], start);
		readValue(iNode["rockBlend"], rock->slopeBlend);
		rock->minSlope = start + rock->slopeBlend;
	}
	if (auto* snow = layer("snow"); snow != nullptr) {
		float start = snow->minAltitude - snow->altitudeBlend;
		readValue(iNode["snowAltitude"], start);
		readValue(iNode["snowBlend"], snow->altitudeBlend);
		snow->minAltitude = start + snow->altitudeBlend;
		readValue(iNode["polarSnow"], snow->polarDrop);
	}
	if (auto* sand = layer("sand"); sand != nullptr)
		readValue(iNode["beachWidth"], sand->altitudeBlend);
}

void readLayers(const core::YamlNode& iNode, renderer::PlanetSettings& ioSettings) {
	readValue(iNode["layered"], ioSettings.layered);
	if (const auto layers = iNode["layers"]; layers && layers.isSequence()) {
		ioSettings.layers.clear();
		for (const auto node: layers) {
			renderer::PlanetLayer layer;
			readValue(node["name"], layer.name);
			readValue(node["color"], layer.color);
			readValue(node["texture"], layer.texture);
			readValue(node["normal"], layer.normal);
			readValue(node["tiling"], layer.tiling);
			readValue(node["roughness"], layer.roughness);
			for (const auto& [key, field]: g_layerRuleFields) readValue(node[key], layer.*field);
			readValue(node["facingAxis"], layer.facingAxis);
			ioSettings.layers.push_back(std::move(layer));
		}
	} else {
		ioSettings.layers = renderer::makePlanetBiomeLayers(renderer::PlanetBiome::Temperate);
		readLegacyRules(iNode, ioSettings);
	}
	// A layer's look by its name (`rockNormal`): the keys of the scenes written before the layer list.
	for (auto& layer: ioSettings.layers) {
		if (layer.name.empty())
			continue;
		readValue(iNode[layer.name + "Color"], layer.color);
		readValue(iNode[layer.name + "Texture"], layer.texture);
		readValue(iNode[layer.name + "Tiling"], layer.tiling);
		readValue(iNode[layer.name + "Roughness"], layer.roughness);
		readValue(iNode[layer.name + "Normal"], layer.normal);
	}
	readValue(iNode["biomeStrength"], ioSettings.biomeStrength);
	readValue(iNode["biomeFrequency"], ioSettings.biomeFrequency);
	readValue(iNode["textureFadeStart"], ioSettings.textureFadeStart);
	readValue(iNode["textureFadeEnd"], ioSettings.textureFadeEnd);
}

void emitLiquids(core::YamlEmitter& ioOut, const renderer::PlanetSettings& iSettings) {
	ioOut << core::yaml::Key << "liquids" << core::yaml::Value << core::yaml::BeginSeq;
	for (const auto& liquid: iSettings.liquids) {
		ioOut << core::yaml::BeginMap;
		ioOut << core::yaml::Key << "name" << core::yaml::Value << liquid.name;
		ioOut << core::yaml::Key << "shallowColor" << core::yaml::Value << liquid.shallowColor;
		ioOut << core::yaml::Key << "deepColor" << core::yaml::Value << liquid.deepColor;
		ioOut << core::yaml::Key << "depth" << core::yaml::Value << liquid.depth;
		if (liquid.emission > 0.f) {
			ioOut << core::yaml::Key << "emissionColor" << core::yaml::Value << liquid.emissionColor;
			ioOut << core::yaml::Key << "emission" << core::yaml::Value << liquid.emission;
		}
		ioOut << core::yaml::Key << "roughness" << core::yaml::Value << liquid.roughness;
		ioOut << core::yaml::Key << "density" << core::yaml::Value << liquid.density;
		ioOut << core::yaml::Key << "flowSpeed" << core::yaml::Value << liquid.flowSpeed;
		ioOut << core::yaml::Key << "fogColor" << core::yaml::Value << liquid.fogColor;
		ioOut << core::yaml::Key << "fogDensity" << core::yaml::Value << liquid.fogDensity;
		if (std::abs(liquid.reflectivity - renderer::PlanetLiquid{}.reflectivity) > 1e-6f)
			ioOut << core::yaml::Key << "reflectivity" << core::yaml::Value << liquid.reflectivity;
		ioOut << core::yaml::Key << "clarity" << core::yaml::Value << liquid.clarity;
		if (liquid.iridescence > 0.f)
			ioOut << core::yaml::Key << "iridescence" << core::yaml::Value << liquid.iridescence;
		if (liquid.pattern != renderer::PlanetLiquidPattern::None) {
			ioOut << core::yaml::Key << "pattern" << core::yaml::Value
				  << std::string{magic_enum::enum_name(liquid.pattern)};
			ioOut << core::yaml::Key << "patternColor" << core::yaml::Value << liquid.patternColor;
			ioOut << core::yaml::Key << "patternScale" << core::yaml::Value << liquid.patternScale;
			ioOut << core::yaml::Key << "patternAmount" << core::yaml::Value << liquid.patternAmount;
			ioOut << core::yaml::Key << "patternGlow" << core::yaml::Value << liquid.patternGlow;
			ioOut << core::yaml::Key << "patternRoughness" << core::yaml::Value << liquid.patternRoughness;
		}
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
	ioOut << core::yaml::Key << "seaLiquid" << core::yaml::Value << iSettings.seaLiquid;
	if (iSettings.ocean)
		ioOut << core::yaml::Key << "ocean" << core::yaml::Value << iSettings.ocean;
	if (iSettings.waves) {
		ioOut << core::yaml::Key << "waves" << core::yaml::Value << iSettings.waves;
		ioOut << core::yaml::Key << "waveHeight" << core::yaml::Value << iSettings.waveHeight;
		ioOut << core::yaml::Key << "waveLength" << core::yaml::Value << iSettings.waveLength;
		ioOut << core::yaml::Key << "foamDepth" << core::yaml::Value << iSettings.foamDepth;
	}
	if (iSettings.seabed)
		ioOut << core::yaml::Key << "seabed" << core::yaml::Value << iSettings.seabed;
	if (!iSettings.sea)
		ioOut << core::yaml::Key << "sea" << core::yaml::Value << iSettings.sea;
}

// The liquids, or the water of an older scene (`seaColor`, `oceanShallowColor`, `oceanDepth`, `seaRoughness`).
void readLiquids(const core::YamlNode& iNode, renderer::PlanetSettings& ioSettings) {
	ioSettings.liquids.clear();
	if (const auto liquids = iNode["liquids"]; liquids.isSequence()) {
		for (const auto node: liquids) {
			renderer::PlanetLiquid liquid;
			readValue(node["name"], liquid.name);
			readValue(node["shallowColor"], liquid.shallowColor);
			readValue(node["deepColor"], liquid.deepColor);
			readValue(node["depth"], liquid.depth);
			readValue(node["emissionColor"], liquid.emissionColor);
			readValue(node["emission"], liquid.emission);
			readValue(node["roughness"], liquid.roughness);
			readValue(node["density"], liquid.density);
			readValue(node["flowSpeed"], liquid.flowSpeed);
			readValue(node["fogColor"], liquid.fogColor);
			readValue(node["fogDensity"], liquid.fogDensity);
			readValue(node["reflectivity"], liquid.reflectivity);
			readValue(node["clarity"], liquid.clarity);
			readValue(node["iridescence"], liquid.iridescence);
			if (const auto pattern = node["pattern"]; pattern)
				liquid.pattern = magic_enum::enum_cast<renderer::PlanetLiquidPattern>(pattern.as<std::string>())
										 .value_or(renderer::PlanetLiquidPattern::None);
			readValue(node["patternColor"], liquid.patternColor);
			readValue(node["patternScale"], liquid.patternScale);
			readValue(node["patternAmount"], liquid.patternAmount);
			readValue(node["patternGlow"], liquid.patternGlow);
			readValue(node["patternRoughness"], liquid.patternRoughness);
			ioSettings.liquids.push_back(std::move(liquid));
		}
		readValue(iNode["seaLiquid"], ioSettings.seaLiquid);
	} else {
		renderer::PlanetLiquid water;
		readValue(iNode["seaColor"], water.deepColor);
		readValue(iNode["oceanShallowColor"], water.shallowColor);
		readValue(iNode["oceanDepth"], water.depth);
		readValue(iNode["seaRoughness"], water.roughness);
		ioSettings.liquids.push_back(std::move(water));
		ioSettings.seaLiquid = ioSettings.liquids.front().name;
	}
	readValue(iNode["ocean"], ioSettings.ocean);
	readValue(iNode["waves"], ioSettings.waves);
	readValue(iNode["waveHeight"], ioSettings.waveHeight);
	readValue(iNode["waveLength"], ioSettings.waveLength);
	readValue(iNode["foamDepth"], ioSettings.foamDepth);
	readValue(iNode["seabed"], ioSettings.seabed);
	readValue(iNode["sea"], ioSettings.sea);
}

// The layers a scatter rule targets: names, or the old bit mask (sand 1, grass 2, rock 4, snow 8; all four is any).
void readScatterLayers(const core::YamlNode& iNode, std::vector<std::string>& oLayers) {
	oLayers.clear();
	if (!iNode)
		return;
	if (iNode.isSequence()) {
		for (const auto name: iNode) oLayers.push_back(name.as<std::string>());
		return;
	}
	constexpr std::array<const char*, 4> legacyNames{"sand", "grass", "rock", "snow"};
	const auto mask = iNode.as<uint32_t>() & 0xfu;
	if (mask == 0xfu)
		return;
	for (uint32_t bit = 0; bit < legacyNames.size(); ++bit)
		if ((mask & (1u << bit)) != 0)
			oLayers.emplace_back(legacyNames[bit]);
}

// The ground cover of a scatter rule, its look kept while the cover is off.
void emitGroundCover(core::YamlEmitter& ioOut, const renderer::PlanetScatterRule& iRule) {
	const renderer::PlanetScatterRule defaults;
	if (!(iRule.groundCover > 0.f) && iRule.groundColor == defaults.groundColor &&
		!(std::abs(iRule.groundRoughness - defaults.groundRoughness) > 0.f))
		return;
	ioOut << core::yaml::Key << "groundColor" << core::yaml::Value << iRule.groundColor;
	ioOut << core::yaml::Key << "groundRoughness" << core::yaml::Value << iRule.groundRoughness;
	ioOut << core::yaml::Key << "groundCover" << core::yaml::Value << iRule.groundCover;
}

void emitShape(core::YamlEmitter& ioOut, const renderer::PlanetShape& iShape) {
	if (iShape == renderer::PlanetShape{})
		return;
	const renderer::PlanetShape defaults;
	ioOut << core::yaml::Key << "shape" << core::yaml::Value << core::yaml::BeginMap;
	ioOut << core::yaml::Key << "kind" << core::yaml::Value << std::string{magic_enum::enum_name(iShape.kind)};
	if (iShape.kind == renderer::PlanetShapeKind::Ellipsoid)
		ioOut << core::yaml::Key << "axes" << core::yaml::Value << iShape.axes;
	if (!iShape.spheres.empty()) {
		ioOut << core::yaml::Key << "spheres" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& sphere: iShape.spheres) {
			ioOut << core::yaml::Flow << core::yaml::BeginMap;
			ioOut << core::yaml::Key << "centre" << core::yaml::Value << sphere.centre;
			ioOut << core::yaml::Key << "radius" << core::yaml::Value << sphere.radius;
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	if (differs(iShape.smoothness, defaults.smoothness))
		ioOut << core::yaml::Key << "smoothness" << core::yaml::Value << iShape.smoothness;
	if (iShape.noiseAmplitude > 0.f) {
		ioOut << core::yaml::Key << "noiseAmplitude" << core::yaml::Value << iShape.noiseAmplitude;
		ioOut << core::yaml::Key << "noiseFrequency" << core::yaml::Value << iShape.noiseFrequency;
	}
	if (!iShape.mesh.empty())
		ioOut << core::yaml::Key << "mesh" << core::yaml::Value << data::assets::toAssetReference(iShape.mesh);
	ioOut << core::yaml::EndMap;
}

void readShape(const core::YamlNode& iNode, renderer::PlanetShape& oShape) {
	oShape = {};
	if (!iNode || !iNode.isMap())
		return;
	if (iNode["kind"]) {
		if (const auto kind = magic_enum::enum_cast<renderer::PlanetShapeKind>(iNode["kind"].as<std::string>());
			kind.has_value())
			oShape.kind = *kind;
	}
	readValue(iNode["axes"], oShape.axes);
	if (const auto spheres = iNode["spheres"]; spheres && spheres.isSequence()) {
		for (const auto node: spheres) {
			renderer::PlanetShapeSphere sphere;
			readValue(node["centre"], sphere.centre);
			readValue(node["radius"], sphere.radius);
			oShape.spheres.push_back(sphere);
		}
	}
	readValue(iNode["smoothness"], oShape.smoothness);
	readValue(iNode["noiseAmplitude"], oShape.noiseAmplitude);
	readValue(iNode["noiseFrequency"], oShape.noiseFrequency);
	readValue(iNode["mesh"], oShape.mesh);
	oShape.mesh = data::assets::toAssetPath(oShape.mesh);
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
// The octaves, the mask and the micro relief of the detail, written when they differ from the defaults.
void emitDetail(core::YamlEmitter& ioOut, const renderer::PlanetSettings& iSettings) {
	const renderer::PlanetSettings defaults;
	if (iSettings.detailOctaves != defaults.detailOctaves)
		ioOut << core::yaml::Key << "detailOctaves" << core::yaml::Value << iSettings.detailOctaves;
	if (iSettings.detailLacunarity != defaults.detailLacunarity)
		ioOut << core::yaml::Key << "detailLacunarity" << core::yaml::Value << iSettings.detailLacunarity;
	if (iSettings.detailGain != defaults.detailGain)
		ioOut << core::yaml::Key << "detailGain" << core::yaml::Value << iSettings.detailGain;
	if (iSettings.detailMask > 0.f)
		ioOut << core::yaml::Key << "detailMask" << core::yaml::Value << iSettings.detailMask;
	if (iSettings.microAmplitude > 0.f) {
		ioOut << core::yaml::Key << "microAmplitude" << core::yaml::Value << iSettings.microAmplitude;
		ioOut << core::yaml::Key << "microWavelength" << core::yaml::Value << iSettings.microWavelength;
	}
}
OWL_DIAG_POP

void emitShells(core::YamlEmitter& ioOut, const renderer::PlanetSettings& iSettings) {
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
		if (shell.volumetric) {
			ioOut << core::yaml::Key << "volumetric" << core::yaml::Value << true;
			ioOut << core::yaml::Key << "thickness" << core::yaml::Value << shell.thickness;
			ioOut << core::yaml::Key << "coverage" << core::yaml::Value << shell.coverage;
			ioOut << core::yaml::Key << "cloudType" << core::yaml::Value << shell.cloudType;
			ioOut << core::yaml::Key << "extinction" << core::yaml::Value << shell.extinction;
			ioOut << core::yaml::Key << "noiseScale" << core::yaml::Value << shell.noiseScale;
			ioOut << core::yaml::Key << "volumetricRange" << core::yaml::Value << shell.volumetricRange;
		}
		ioOut << core::yaml::Key << "innerRadius" << core::yaml::Value << shell.innerRadius;
		ioOut << core::yaml::Key << "outerRadius" << core::yaml::Value << shell.outerRadius;
		if (shell.castShadow)
			ioOut << core::yaml::Key << "castShadow" << core::yaml::Value << true;
		if (shell.receivePlanetShadow)
			ioOut << core::yaml::Key << "receivePlanetShadow" << core::yaml::Value << true;
		if (shell.ringThickness > 0.f)
			ioOut << core::yaml::Key << "ringThickness" << core::yaml::Value << shell.ringThickness;
		ioOut << core::yaml::EndMap;
	}
	ioOut << core::yaml::EndSeq;
}

void emitSettings(core::YamlEmitter& ioOut, const renderer::PlanetSettings& iSettings) {
	ioOut << core::yaml::Key << "radius" << core::yaml::Value << iSettings.radius;
	emitShape(ioOut, iSettings.shape);
	ioOut << core::yaml::Key << "heightScale" << core::yaml::Value << iSettings.heightScale;
	ioOut << core::yaml::Key << "seaLevel" << core::yaml::Value << iSettings.seaLevel;
	ioOut << core::yaml::Key << "detailAmplitude" << core::yaml::Value << iSettings.detailAmplitude;
	ioOut << core::yaml::Key << "detailFrequency" << core::yaml::Value << iSettings.detailFrequency;
	emitDetail(ioOut, iSettings);
	ioOut << core::yaml::Key << "maxLevel" << core::yaml::Value << iSettings.maxLevel;
	ioOut << core::yaml::Key << "lodFactor" << core::yaml::Value << iSettings.lodFactor;
	ioOut << core::yaml::Key << "chunkResolution" << core::yaml::Value << iSettings.chunkResolution;
	if (iSettings.geomorphRange > 0.f)
		ioOut << core::yaml::Key << "geomorphRange" << core::yaml::Value << iSettings.geomorphRange;
	emitLiquids(ioOut, iSettings);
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
	if (iSettings.aerialDistance > 0.f)
		ioOut << core::yaml::Key << "aerialDistance" << core::yaml::Value << iSettings.aerialDistance;
	if (iSettings.atmosphereContinuous)
		ioOut << core::yaml::Key << "atmosphereContinuous" << core::yaml::Value << iSettings.atmosphereContinuous;
	if (iSettings.atmosphereVeilObjects)
		ioOut << core::yaml::Key << "atmosphereVeilObjects" << core::yaml::Value << iSettings.atmosphereVeilObjects;
	if (!iSettings.nightLights.empty() || iSettings.nightIntensity > 0.f) {
		ioOut << core::yaml::Key << "nightLights" << core::yaml::Value << iSettings.nightLights;
		ioOut << core::yaml::Key << "nightIntensity" << core::yaml::Value << iSettings.nightIntensity;
	}
	if (!iSettings.overlay.empty()) {
		ioOut << core::yaml::Key << "overlay" << core::yaml::Value << iSettings.overlay;
		ioOut << core::yaml::Key << "overlayBlend" << core::yaml::Value
			  << std::string{magic_enum::enum_name(iSettings.overlayBlend)};
		ioOut << core::yaml::Key << "overlayOpacity" << core::yaml::Value << iSettings.overlayOpacity;
		ioOut << core::yaml::Key << "overlayEmission" << core::yaml::Value << iSettings.overlayEmission;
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
			if (!rule.layers.empty())
				ioOut << core::yaml::Key << "layers" << core::yaml::Value << rule.layers;
			ioOut << core::yaml::Key << "distance" << core::yaml::Value << rule.distance;
			ioOut << core::yaml::Key << "minScale" << core::yaml::Value << rule.minScale;
			ioOut << core::yaml::Key << "maxScale" << core::yaml::Value << rule.maxScale;
			ioOut << core::yaml::Key << "seed" << core::yaml::Value << rule.seed;
			if (rule.collide) {
				ioOut << core::yaml::Key << "collide" << core::yaml::Value << rule.collide;
				ioOut << core::yaml::Key << "collideScale" << core::yaml::Value << rule.collideScale;
			}
			if (!rule.castShadows)
				ioOut << core::yaml::Key << "castShadows" << core::yaml::Value << rule.castShadows;
			if (rule.shadowDistance > 0.f)
				ioOut << core::yaml::Key << "shadowDistance" << core::yaml::Value << rule.shadowDistance;
			if (rule.impostorDistance > 0.f)
				ioOut << core::yaml::Key << "impostorDistance" << core::yaml::Value << rule.impostorDistance;
			emitGroundCover(ioOut, rule);
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	if (!iSettings.landforms.empty()) {
		ioOut << core::yaml::Key << "landforms" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& landform: iSettings.landforms) {
			ioOut << core::yaml::BeginMap;
			ioOut << core::yaml::Key << "kind" << core::yaml::Value
				  << std::string{magic_enum::enum_name(landform.kind)};
			ioOut << core::yaml::Key << "axis" << core::yaml::Value << landform.axis;
			ioOut << core::yaml::Key << "angle" << core::yaml::Value << landform.angle;
			ioOut << core::yaml::Key << "width" << core::yaml::Value << landform.width;
			ioOut << core::yaml::Key << "height" << core::yaml::Value << landform.height;
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	if (!iSettings.stamps.empty()) {
		ioOut << core::yaml::Key << "stamps" << core::yaml::Value << core::yaml::BeginSeq;
		for (const auto& stamp: iSettings.stamps) {
			ioOut << core::yaml::Flow << core::yaml::BeginMap;
			ioOut << core::yaml::Key << "kind" << core::yaml::Value << std::string{magic_enum::enum_name(stamp.kind)};
			ioOut << core::yaml::Key << "direction" << core::yaml::Value << stamp.direction;
			ioOut << core::yaml::Key << "radius" << core::yaml::Value << stamp.radius;
			ioOut << core::yaml::Key << "falloff" << core::yaml::Value << stamp.falloff;
			ioOut << core::yaml::Key << "height" << core::yaml::Value << stamp.height;
			ioOut << core::yaml::EndMap;
		}
		ioOut << core::yaml::EndSeq;
	}
	emitShells(ioOut, iSettings);
}

void readSettings(const core::YamlNode& iNode, renderer::PlanetSettings& ioSettings) {
	readValue(iNode["radius"], ioSettings.radius);
	readShape(iNode["shape"], ioSettings.shape);
	readValue(iNode["heightScale"], ioSettings.heightScale);
	readValue(iNode["seaLevel"], ioSettings.seaLevel);
	readValue(iNode["detailAmplitude"], ioSettings.detailAmplitude);
	readValue(iNode["detailFrequency"], ioSettings.detailFrequency);
	readValue(iNode["detailOctaves"], ioSettings.detailOctaves);
	readValue(iNode["detailLacunarity"], ioSettings.detailLacunarity);
	readValue(iNode["detailGain"], ioSettings.detailGain);
	readValue(iNode["detailMask"], ioSettings.detailMask);
	readValue(iNode["microAmplitude"], ioSettings.microAmplitude);
	readValue(iNode["microWavelength"], ioSettings.microWavelength);
	readValue(iNode["maxLevel"], ioSettings.maxLevel);
	readValue(iNode["lodFactor"], ioSettings.lodFactor);
	readValue(iNode["chunkResolution"], ioSettings.chunkResolution);
	readValue(iNode["geomorphRange"], ioSettings.geomorphRange);
	readLiquids(iNode, ioSettings);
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
	readValue(iNode["aerialDistance"], ioSettings.aerialDistance);
	readValue(iNode["atmosphereContinuous"], ioSettings.atmosphereContinuous);
	readValue(iNode["atmosphereVeilObjects"], ioSettings.atmosphereVeilObjects);
	readValue(iNode["nightLights"], ioSettings.nightLights);
	readValue(iNode["nightIntensity"], ioSettings.nightIntensity);
	readValue(iNode["overlay"], ioSettings.overlay);
	if (const auto blend = iNode["overlayBlend"]; blend && blend.isScalar())
		ioSettings.overlayBlend = magic_enum::enum_cast<renderer::PlanetOverlayBlend>(blend.as<std::string>())
										  .value_or(ioSettings.overlayBlend);
	readValue(iNode["overlayOpacity"], ioSettings.overlayOpacity);
	readValue(iNode["overlayEmission"], ioSettings.overlayEmission);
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
			readValue(node["volumetric"], shell.volumetric);
			readValue(node["thickness"], shell.thickness);
			readValue(node["coverage"], shell.coverage);
			readValue(node["cloudType"], shell.cloudType);
			readValue(node["extinction"], shell.extinction);
			readValue(node["noiseScale"], shell.noiseScale);
			readValue(node["volumetricRange"], shell.volumetricRange);
			readValue(node["innerRadius"], shell.innerRadius);
			readValue(node["outerRadius"], shell.outerRadius);
			readValue(node["castShadow"], shell.castShadow);
			readValue(node["receivePlanetShadow"], shell.receivePlanetShadow);
			readValue(node["ringThickness"], shell.ringThickness);
			ioSettings.shells.push_back(std::move(shell));
		}
	}
	ioSettings.landforms.clear();
	if (const auto landforms = iNode["landforms"]; landforms.isSequence()) {
		for (const auto node: landforms) {
			renderer::PlanetLandform landform;
			if (const auto kind = node["kind"]; kind)
				landform.kind = magic_enum::enum_cast<renderer::PlanetLandformKind>(kind.as<std::string>(),
																					magic_enum::case_insensitive)
										.value_or(landform.kind);
			readValue(node["axis"], landform.axis);
			readValue(node["angle"], landform.angle);
			readValue(node["width"], landform.width);
			readValue(node["height"], landform.height);
			ioSettings.landforms.push_back(landform);
		}
	}
	ioSettings.stamps.clear();
	if (const auto stamps = iNode["stamps"]; stamps.isSequence()) {
		for (const auto node: stamps) {
			renderer::PlanetStamp stamp;
			if (const auto kind = node["kind"]; kind)
				stamp.kind = magic_enum::enum_cast<renderer::PlanetStampKind>(kind.as<std::string>(),
																			  magic_enum::case_insensitive)
									 .value_or(stamp.kind);
			readValue(node["direction"], stamp.direction);
			readValue(node["radius"], stamp.radius);
			readValue(node["falloff"], stamp.falloff);
			readValue(node["height"], stamp.height);
			ioSettings.stamps.push_back(stamp);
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
			readScatterLayers(node["layers"], rule.layers);
			readValue(node["distance"], rule.distance);
			readValue(node["minScale"], rule.minScale);
			readValue(node["maxScale"], rule.maxScale);
			readValue(node["seed"], rule.seed);
			readValue(node["collide"], rule.collide);
			readValue(node["collideScale"], rule.collideScale);
			readValue(node["castShadows"], rule.castShadows);
			readValue(node["shadowDistance"], rule.shadowDistance);
			readValue(node["impostorDistance"], rule.impostorDistance);
			readValue(node["groundColor"], rule.groundColor);
			readValue(node["groundRoughness"], rule.groundRoughness);
			readValue(node["groundCover"], rule.groundCover);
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
	if (distinctSides)
		out << core::yaml::Key << "distinctSides" << core::yaml::Value << distinctSides;
	if (referenceResolution != 0)
		out << core::yaml::Key << "referenceResolution" << core::yaml::Value << referenceResolution;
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
	distinctSides = false;
	readValue(node["distinctSides"], distinctSides);
	referenceResolution = 0;
	readValue(node["referenceResolution"], referenceResolution);
	if (referenceResolution != 0)
		referenceResolution = getReferenceSide(referenceResolution, heightResolution);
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

namespace {

// A square field brought down to a smaller side, each cell the mean of the ones it stands for.
auto shrunk(const pcg::Field& iField, const uint32_t iSide) -> pcg::Field {
	pcg::Field result{.size = {iSide, iSide}, .values = {}};
	result.values.reserve(static_cast<size_t>(iSide) * iSide);
	const uint32_t last = iField.size.x() - 1;
	const float ratio = static_cast<float>(last) / static_cast<float>(iSide - 1);
	const auto spanOf = [last, ratio](const uint32_t iCell) -> std::pair<uint32_t, uint32_t> {
		const float centre = static_cast<float>(iCell) * ratio;
		return {static_cast<uint32_t>(std::ceil(std::max(centre - ratio * 0.5f, 0.f))),
				std::min(static_cast<uint32_t>(centre + ratio * 0.5f), last)};
	};
	for (uint32_t y = 0; y < iSide; ++y) {
		const auto [top, bottom] = spanOf(y);
		for (uint32_t x = 0; x < iSide; ++x) {
			const auto [left, right] = spanOf(x);
			float sum = 0.f;
			for (uint32_t row = top; row <= bottom; ++row)
				for (uint32_t column = left; column <= right; ++column) sum += iField.get(column, row);
			result.values.push_back(sum / static_cast<float>((bottom - top + 1) * (right - left + 1)));
		}
	}
	return result;
}

}// namespace

auto evaluatePlanetHeights(const std::string& iGraphText, const std::string& iSourceName, const uint32_t iResolution,
						   const uint64_t iSeed, const bool iDistinctSides, const uint32_t iReferenceResolution)
		-> renderer::PlanetHeightMap {
	OWL_PROFILE_FUNCTION()

	const auto graph = pcg::deserialize(iGraphText, iSourceName);
	if (!graph) {
		OWL_CORE_WARN("Planet: The graph '{}' cannot be read, the planet keeps its detail noise only.", iSourceName)
		return {};
	}
	const uint32_t side = std::clamp(iResolution, Planet::minHeightResolution, Planet::maxHeightResolution);
	const uint32_t reference = Planet::getReferenceSide(iReferenceResolution, side);
	// A map coarser than its reference is the one of the reference brought down.
	const uint32_t evaluated = std::max(side, reference);
	const uint32_t windows = iDistinctSides ? renderer::PlanetHeightMap::g_sides : 1;
	const uint32_t keptSide = iDistinctSides ? 2 : 0;
	math::vec2ui window{0, 0};
	std::vector<float> values;
	for (uint32_t index = 0; index < windows; ++index) {
		// The +Y side, where the editor lays rivers and lakes, keeps the seed of the planet.
		const uint64_t spread = (index + windows - keptSide) % windows;
		auto result = pcg::evaluate(*graph, {.size = {evaluated, evaluated},
											 .seed = iSeed + spread * 0x9E3779B97F4A7C15ull,
											 .reference = {reference, reference},
											 .keepValues = false});
		if (!result) {
			OWL_CORE_WARN("Planet: The graph '{}' failed to evaluate, the planet keeps its detail noise only.",
						  iSourceName)
			return {};
		}
		if (result->height.size.surface() == 0 || result->height.values.empty()) {
			OWL_CORE_WARN("Planet: The graph '{}' has no Write Heights node, the planet keeps its detail noise only.",
						  iSourceName)
			return {};
		}
		if (evaluated != side)
			result->height = shrunk(result->height, side);
		window = result->height.size;
		if (windows == 1) {
			values = std::move(result->height.values);
		} else {
			values.reserve(result->height.values.size() * windows);
			values.insert(values.end(), result->height.values.begin(), result->height.values.end());
		}
	}
	return renderer::PlanetHeightMap::fromValues({window.x(), window.y() * windows}, std::move(values), windows);
}

auto loadPlanetShapeMap(const std::string& iMesh) -> renderer::PlanetShapeMap {
	OWL_PROFILE_FUNCTION()

	if (iMesh.empty())
		return {};
	const auto bytes = data::assets::readAssetBytes(iMesh);
	if (!bytes) {
		OWL_CORE_WARN("Planet: The shape mesh '{}' is not found, the planet keeps a sphere.", iMesh)
		return {};
	}
	const std::filesystem::path path{iMesh};
	const auto readFile = [](const std::string& iPath) -> std::optional<std::vector<uint8_t>> {
		return data::assets::readAssetBytes(iPath);
	};
	const auto loaded = data::geometry::MeshLoader::loadMeshFromMemory(*bytes, path.extension().string(), iMesh,
																	   path.parent_path(), readFile);
	if (!loaded.mesh) {
		OWL_CORE_WARN("Planet: The shape mesh '{}' cannot be read, the planet keeps a sphere.", iMesh)
		return {};
	}
	std::vector<math::vec3> positions;
	positions.reserve(loaded.mesh->getVertices().size());
	for (const auto& vertex: loaded.mesh->getVertices()) positions.push_back(vertex.getPosition());

	std::vector<uint32_t> indices;
	indices.reserve(loaded.mesh->getTriangles().size() * 3);
	const auto& vertices = loaded.mesh->getVertices();
	for (const auto& triangle: loaded.mesh->getTriangles())
		for (const auto* vertex: triangle.getVertices()) {
			if (vertex == nullptr || vertices.empty()) {
				indices.push_back(0);
				continue;
			}
			// NOLINTNEXTLINE(bugprone-pointer-arithmetic-on-polymorphic-object) the triangle points into vertices
			const std::ptrdiff_t offset = vertex - vertices.data();
			indices.push_back(static_cast<uint32_t>(std::clamp<std::ptrdiff_t>(offset, 0, std::ssize(vertices) - 1)));
		}
	return renderer::buildPlanetShapeMap(positions, indices, renderer::g_planetShapeMapResolution);
}

namespace {

auto hashOf(const void* iData, const size_t iSize) -> std::string {
	return std::format("{:016x}", XXH3_64bits(iData, iSize));
}

// Surfaces by key: weak references to the ones alive, strong ones for the last few within a byte budget.
class PlanetSurfaceCache {
public:
	// The surfaces of a key still alive.
	[[nodiscard]] auto alive(const std::string& iKey) -> std::vector<shared<const renderer::PlanetSurface>> {
		const std::scoped_lock<std::mutex> lock{m_mutex};
		std::vector<shared<const renderer::PlanetSurface>> found;
		for (const auto& entry: m_entries) {
			if (entry.key != iKey)
				continue;
			if (auto surface = entry.surface.lock(); surface)
				found.push_back(std::move(surface));
		}
		return found;
	}

	// Record a surface built for a key, most recent first.
	void keep(const std::string& iKey, const shared<const renderer::PlanetSurface>& iSurface) {
		const auto bytes = bytesOf(*iSurface);
		const std::scoped_lock<std::mutex> lock{m_mutex};
		m_entries.insert(m_entries.begin(),
						 Entry{.key = iKey, .surface = iSurface, .strong = iSurface, .bytes = bytes});
		size_t strong = 0;
		size_t strongBytes = 0;
		for (auto& entry: m_entries) {
			if (!entry.strong)
				continue;
			if (strong < g_maxStrong && strongBytes + entry.bytes <= g_maxBytes) {
				++strong;
				strongBytes += entry.bytes;
			} else {
				entry.strong.reset();
			}
		}
		std::erase_if(m_entries, [](const Entry& iEntry) -> bool { return iEntry.surface.expired(); });
	}

private:
	struct Entry {
		std::string key;
		weak<const renderer::PlanetSurface> surface;
		shared<const renderer::PlanetSurface> strong;
		size_t bytes = 0;
	};

	// Strong references kept at most.
	static constexpr size_t g_maxStrong = 4;
	// Bytes of heights and shape maps the strong references may hold together.
	static constexpr size_t g_maxBytes = size_t{64} * 1024 * 1024;

	static auto bytesOf(const renderer::PlanetSurface& iSurface) -> size_t {
		const auto& heights = iSurface.getHeights();
		return heights.values.size() * sizeof(float) + heights.packed.size() * sizeof(uint16_t) +
			   iSurface.getShapeMap().radii.size() * sizeof(float);
	}

	std::mutex m_mutex;
	std::vector<Entry> m_entries;
};

auto planetSurfaceCache() -> PlanetSurfaceCache& {
	static PlanetSurfaceCache cache;
	return cache;
}

}// namespace

auto buildPlanetSurface(const std::string& iGraph, const uint64_t iSeed, const uint32_t iResolution,
						const renderer::PlanetSettings& iSettings,
						const std::vector<renderer::PlanetRiverPath>& iRivers, const bool iDistinctSides,
						const uint32_t iReferenceResolution) -> shared<const renderer::PlanetSurface> {
	std::optional<std::string> graphText;
	if (!iGraph.empty()) {
		graphText = data::assets::readAssetText(iGraph);
		if (!graphText)
			OWL_CORE_WARN("Planet: The graph '{}' is not found, the planet keeps its detail noise only.", iGraph)
	}
	const bool mesh = iSettings.shape.kind == renderer::PlanetShapeKind::Mesh;
	std::string meshHash{"none"};
	if (mesh && !iSettings.shape.mesh.empty()) {
		if (const auto bytes = data::assets::readAssetBytes(iSettings.shape.mesh); bytes)
			meshHash = hashOf(bytes->data(), bytes->size());
	}
	// The graph text and the mesh bytes are in the key; the settings and the rivers are compared.
	const auto key = std::format("{}|{}|{}|{}|{}|{}|{}", iGraph,
								 graphText ? hashOf(graphText->data(), graphText->size()) : std::string{"none"}, iSeed,
								 iResolution, iDistinctSides, iReferenceResolution, meshHash);
	renderer::PlanetHeightMap heights;
	if (graphText)
		heights = loadPlanetHeights(*graphText, iGraph, iResolution, iSeed, iDistinctSides, iReferenceResolution);
	const auto clamped = iSettings.clamped();
	auto& cache = planetSurfaceCache();
	// Heights are held by value in a surface: a reloaded map is compared with the one the surface was made from.
	for (const auto& surface: cache.alive(key)) {
		if (surface->getSettings() == clamped && surface->getRivers() == iRivers && surface->getSeed() == iSeed &&
			surface->getHeights() == heights)
			return surface;
	}
	renderer::PlanetShapeMap shapeMap;
	if (mesh)
		shapeMap = loadPlanetShapeMap(iSettings.shape.mesh);
	auto surface =
			mkShared<const renderer::PlanetSurface>(clamped, std::move(heights), iSeed, iRivers, std::move(shapeMap));
	cache.keep(key, surface);
	return surface;
}

auto Planet::getSurfaceKey() const -> std::string {
	// The radius map of a mesh shape is made with the heights: a new mesh builds the surface again.
	const bool mesh = settings.shape.kind == renderer::PlanetShapeKind::Mesh;
	return std::format("{}|{}|{}|{}|{}|{}", graph, seed, heightResolution, distinctSides, referenceResolution,
					   mesh ? settings.shape.mesh : std::string{});
}

auto Planet::adoptSurface(const shared<const renderer::PlanetSurface>& iSurface, const std::string& iKey) -> bool {
	if (!iSurface || iKey != getSurfaceKey() || !(iSurface->getSettings() == settings.clamped()))
		return false;
	m_runtime.surface = iSurface;
	m_runtime.surfaceKey = iKey;
	m_runtime.checked = {};
	return true;
}

auto Planet::getSurface() -> const shared<const renderer::PlanetSurface>& {
	// Asked for by every ground query: nothing is copied nor formatted while the fields are those of the last check.
	auto& checked = m_runtime.checked;
	if (!m_runtime.build && m_runtime.surface && checked.riverRevision == m_runtime.riverRevision &&
		checked.seed == seed && checked.heightResolution == heightResolution &&
		checked.distinctSides == distinctSides && checked.referenceResolution == referenceResolution &&
		checked.graph == graph && checked.settings == settings)
		return m_runtime.surface;
	const auto clamped = settings.clamped();
	const auto key = getSurfaceKey();
	if (m_runtime.build) {
		// A build of other fields is dropped: the surface of the current ones is made below.
		if (m_runtime.build->key == key && !m_runtime.build->done.load(std::memory_order_acquire))
			return m_runtime.surface;
		if (m_runtime.build->key == key && m_runtime.build->surface) {
			m_runtime.surface = m_runtime.build->surface;
			m_runtime.surfaceKey = key;
		}
		m_runtime.build.reset();
	}
	checked = {.graph = graph,
			   .seed = seed,
			   .heightResolution = heightResolution,
			   .distinctSides = distinctSides,
			   .referenceResolution = referenceResolution,
			   .settings = settings,
			   .riverRevision = m_runtime.riverRevision};
	if (m_runtime.surface && m_runtime.surfaceKey == key && m_runtime.surface->getSettings() == clamped &&
		m_runtime.surface->getRivers() == m_runtime.rivers)
		return m_runtime.surface;
	if (m_runtime.surface && m_runtime.surfaceKey == key)
		m_runtime.surface = mkShared<const renderer::PlanetSurface>(clamped, m_runtime.surface->getHeights(), seed,
																	m_runtime.rivers, m_runtime.surface->getShapeMap());
	else
		m_runtime.surface = buildPlanetSurface(graph, seed, heightResolution, settings, m_runtime.rivers, distinctSides,
											   referenceResolution);
	m_runtime.surfaceKey = key;
	return m_runtime.surface;
}

void Planet::requestSurface(core::task::Scheduler* iScheduler) {
	const auto key = getSurfaceKey();
	if (m_runtime.build ? m_runtime.build->key == key : m_runtime.surface && m_runtime.surfaceKey == key)
		return;
	auto build = mkShared<PlanetSurfaceBuild>();
	build->key = key;
	m_runtime.build = build;
	auto work = [build, graphPath = graph, buildSeed = seed, resolution = heightResolution, buildSettings = settings,
				 rivers = m_runtime.rivers, sides = distinctSides, reference = referenceResolution]() -> void {
		build->surface = buildPlanetSurface(graphPath, buildSeed, resolution, buildSettings, rivers, sides, reference);
		build->done.store(true, std::memory_order_release);
	};
	if (iScheduler == nullptr) {
		work();
		return;
	}
	iScheduler->pushTask(core::task::Task(
			std::move(work), []() -> void {},
			[build](const std::exception_ptr&) -> void { build->done.store(true, std::memory_order_release); }));
}

auto Planet::isSurfaceBuilding() const -> bool {
	return m_runtime.build && m_runtime.build->key == getSurfaceKey() &&
		   !m_runtime.build->done.load(std::memory_order_acquire);
}

auto Planet::hasSurface() -> bool { return getSurface() != nullptr; }

auto Planet::getTerrain() -> renderer::PlanetTerrain& {
	if (!m_runtime.terrain)
		m_runtime.terrain = mkShared<renderer::PlanetTerrain>();
	if (const auto& surface = getSurface(); surface)
		m_runtime.terrain->setSurface(surface);
	return *m_runtime.terrain;
}

namespace {

// The ground along the direction of an offset from the centre; the point and the normal only when asked.
auto groundAlong(const renderer::PlanetSurface* iSurface, const double iRadius, const math::vec3d& iOffset,
				 const bool iNormals) -> PlanetGround {
	const double distance = iOffset.norm();
	const math::vec3d direction = distance > 0.0 ? iOffset * (1.0 / distance) : math::vec3d{0.0, 1.0, 0.0};
	if (iSurface == nullptr)
		return {.point = iNormals ? direction * iRadius : math::vec3d{0.0, 0.0, 0.0},
				.normal = iNormals ? direction : math::vec3d{0.0, 0.0, 0.0},
				.height = 0.0};
	return {.point = iNormals ? direction * iSurface->getSurfaceRadius(direction) : math::vec3d{0.0, 0.0, 0.0},
			.normal = iNormals ? iSurface->getGroundNormal(direction) : math::vec3d{0.0, 0.0, 0.0},
			.height = iSurface->getHeightOf(iSurface->getValue(direction))};
}

}// namespace

auto Planet::getGround(const math::vec3d& iOffset) -> PlanetGround {
	return groundAlong(getSurface().get(), settings.radius, iOffset, true);
}

auto getPlanetGrounds(const Entity& iPlanet, const std::span<const math::vec3d> iPositions, const bool iNormals,
					  std::vector<PlanetGround>& oGrounds) -> bool {
	oGrounds.assign(iPositions.size(),
					PlanetGround{.point = {0.0, 0.0, 0.0}, .normal = {0.0, 0.0, 0.0}, .height = 0.0});
	if (!iPlanet || iPlanet.getScene() == nullptr || !iPlanet.hasComponent<Planet>())
		return false;
	const PlanetFrame frame = getPlanetFrame(*iPlanet.getScene(), iPlanet);
	auto& planet = iPlanet.getComponent<Planet>();
	const auto* surface = planet.getSurface().get();
	for (size_t index = 0; index < iPositions.size(); ++index) {
		const auto ground = groundAlong(surface, planet.settings.radius, frame.toLocal(iPositions[index]), iNormals);
		if (!iNormals) {
			oGrounds[index].height = ground.height;
			continue;
		}
		oGrounds[index] = {.point = frame.toWorld(ground.point),
						   .normal = frame.toWorldDirection(ground.normal),
						   .height = ground.height};
	}
	return true;
}

auto cloudWindSpins(const Atmosphere& iAir, const renderer::PlanetSettings& iSettings, const math::vec3d& iAxis)
		-> std::array<float, renderer::g_planetMaxShells> {
	std::array<float, renderer::g_planetMaxShells> spins{};
	if (!iAir.hasWind())
		return spins;
	Atmosphere steady = iAir;
	steady.gustStrength = 0.f;
	const double axisLength = iAxis.norm();
	const math::vec3d axis = axisLength > 0.0 ? iAxis / axisLength : math::vec3d{0.0, 1.0, 0.0};
	for (size_t index = 0; index < iSettings.shells.size() && index < spins.size(); ++index) {
		const auto& shell = iSettings.shells[index];
		if (shell.kind != renderer::PlanetShellKind::Clouds)
			continue;
		const double radius = iSettings.radius + static_cast<double>(shell.height);
		if (radius <= 0.0)
			continue;
		const math::vec3d wind = steady.getWind(static_cast<double>(shell.height), {0.0, 0.0, 0.0}, 0.0);
		const math::vec3d across = wind - axis * (wind * axis);
		spins[index] = static_cast<float>(across.norm() / radius * 180.0 / std::numbers::pi);
	}
	return spins;
}

auto getPlanetFrame(const Scene& iScene, const Entity& iPlanet) -> PlanetFrame {
	if (!iPlanet)
		return {};
	if (iPlanet.hasComponent<Spin>() && iPlanet.getComponent<Spin>().enabled) {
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

void collectSunOccluders(Scene& iScene, const entt::entity iReceiver, std::vector<renderer::SunOccluder>& oOccluders) {
	oOccluders.clear();
	for (const auto [handle, planet]: iScene.view<const Planet>().each()) {
		if (!planet.eclipses || handle == iReceiver)
			continue;
		oOccluders.push_back({.centre = iScene.getEntityWorldPosition(Entity{handle, &iScene}),
							  .radius = planet.settings.clamped().radius});
	}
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

auto addPlanetStamp(const Entity& iPlanet, renderer::PlanetStamp iStamp, const bool iLevelHere) -> size_t {
	if (!iPlanet || !iPlanet.hasComponent<Planet>())
		return 0;
	auto& planet = iPlanet.getComponent<Planet>();
	if (planet.settings.stamps.size() >= renderer::g_planetMaxStamps) {
		OWL_CORE_WARN("Planet: '{}' holds {} stamps already, no more added.", iPlanet.getName(),
					  renderer::g_planetMaxStamps)
		return 0;
	}
	iStamp = iStamp.clamped();
	if (const auto& surface = planet.getSurface();
		iLevelHere && iStamp.kind == renderer::PlanetStampKind::Flatten && surface) {
		const math::vec3d centre{static_cast<double>(iStamp.direction.x()), static_cast<double>(iStamp.direction.y()),
								 static_cast<double>(iStamp.direction.z())};
		iStamp.height = static_cast<float>(surface->getHeightOf(surface->getValue(centre)));
	}
	planet.settings.stamps.push_back(iStamp);
	planet.requestSurface(iPlanet.getScene() != nullptr ? iPlanet.getScene()->getTaskScheduler() : nullptr);
	return planet.settings.stamps.size();
}

auto PlanetObjectFilter::accepts(const size_t iIndex, const renderer::PlanetScatterRule& iRule) const -> bool {
	return !iRule.mesh.empty() && (!solid || iRule.collide) &&
		   (rules.empty() || std::ranges::find(rules, iIndex) != rules.end());
}

auto getPlanetObjects(const Entity& iPlanet, const math::vec3d& iPosition, const double iRadius,
					  const PlanetObjectFilter& iFilter) -> std::vector<PlanetObject> {
	std::vector<PlanetObject> objects;
	if (!iPlanet || iPlanet.getScene() == nullptr || !iPlanet.hasComponent<Planet>())
		return objects;
	const auto& surface = iPlanet.getComponent<Planet>().getSurface();
	if (!surface)
		return objects;
	const PlanetFrame frame = getPlanetFrame(*iPlanet.getScene(), iPlanet);
	const math::vec3d local = frame.toLocal(iPosition);
	auto* context = iPlanet.getScene()->getEngineContext();
	const auto& rules = surface->getSettings().scatter;
	for (size_t index = 0; index < rules.size(); ++index) {
		const auto& rule = rules[index];
		if (!iFilter.accepts(index, rule))
			continue;
		const auto mesh = context != nullptr ? context->getMeshCache().get(rule.mesh) : nullptr;
		const double bound = mesh != nullptr && !mesh->getGeometry().isEmpty()
									 ? static_cast<double>(mesh->getBoundingRadius())
									 : 1.0;
		for (const auto& point: renderer::findScatterObjects(*surface, rule, local, iRadius)) {
			if (iFilter.solid && point.scale < rule.collideScale)
				continue;
			objects.push_back({.position = frame.toWorld(point.position),
							   .up = frame.toWorldDirection(point.up),
							   .radius = bound * static_cast<double>(point.scale),
							   .scale = point.scale,
							   .rule = index});
		}
	}
	return objects;
}

}// namespace owl::scene::component
