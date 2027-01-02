/**
 * @file PlanetTerrain.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "PlanetScatterCache.h"
#include "renderer/PlanetTerrain.h"

#include "renderer/AtlasMips.h"
#include "renderer/ColorEncoder.h"
#include "renderer/PlanetRelief.h"
#include "renderer/PlanetReliefShare.h"
#include "renderer/QualitySettings.h"
#include "renderer/Renderer.h"
#include "renderer/gpu/RenderDevice.h"

#include "core/Macros.h"
#include "core/task/Scheduler.h"
#include "core/task/Task.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace owl::renderer {

namespace {

struct FaceBasis {
	math::vec3d normal;
	math::vec3d right;
	math::vec3d up;
};

// Right-handed per face (`right ^ up == normal`): a grid walked along right then up winds counter-clockwise outside.
constexpr std::array<FaceBasis, g_planetFaces> g_faces{
		FaceBasis{.normal = {1.0, 0.0, 0.0}, .right = {0.0, 0.0, -1.0}, .up = {0.0, 1.0, 0.0}},
		FaceBasis{.normal = {-1.0, 0.0, 0.0}, .right = {0.0, 0.0, 1.0}, .up = {0.0, 1.0, 0.0}},
		FaceBasis{.normal = {0.0, 1.0, 0.0}, .right = {1.0, 0.0, 0.0}, .up = {0.0, 0.0, -1.0}},
		FaceBasis{.normal = {0.0, -1.0, 0.0}, .right = {1.0, 0.0, 0.0}, .up = {0.0, 0.0, 1.0}},
		FaceBasis{.normal = {0.0, 0.0, 1.0}, .right = {1.0, 0.0, 0.0}, .up = {0.0, 1.0, 0.0}},
		FaceBasis{.normal = {0.0, 0.0, -1.0}, .right = {-1.0, 0.0, 0.0}, .up = {0.0, 1.0, 0.0}},
};

auto toFloat(const math::vec3d& iVector) -> math::vec3 {
	return {static_cast<float>(iVector.x()), static_cast<float>(iVector.y()), static_cast<float>(iVector.z())};
}

auto clampFinite(const float iValue, const float iMin, const float iMax, const float iFallback) -> float {
	return std::isfinite(iValue) ? std::clamp(iValue, iMin, iMax) : iFallback;
}

auto clampFinite(const double iValue, const double iMin, const double iMax, const double iFallback) -> double {
	return std::isfinite(iValue) ? std::clamp(iValue, iMin, iMax) : iFallback;
}

auto clampColor(const math::vec3& iColor) -> math::vec3 {
	return {clampFinite(iColor.x(), 0.f, 1.f, 0.f), clampFinite(iColor.y(), 0.f, 1.f, 0.f),
			clampFinite(iColor.z(), 0.f, 1.f, 0.f)};
}

// A unit direction, kept as it is when already of unit length: clamping twice then changes nothing.
auto unitOr(const math::vec3& iDirection, const math::vec3& iFallback) -> math::vec3 {
	if (!std::isfinite(iDirection.x()) || !std::isfinite(iDirection.y()) || !std::isfinite(iDirection.z()))
		return iFallback;
	const float lengthSq = iDirection.normSq();
	if (std::abs(lengthSq - 1.f) <= 1e-6f)
		return iDirection;
	return lengthSq > 1e-12f ? iDirection.normalized() : iFallback;
}

auto lerp(const math::vec3& iA, const math::vec3& iB, const float iT) -> math::vec3 {
	return iA + (iB - iA) * std::clamp(iT, 0.f, 1.f);
}

auto packColor(const math::vec3& iColor) -> uint32_t {
	const auto channel = [](const float iValue) -> uint32_t {
		return static_cast<uint32_t>(std::lround(std::clamp(iValue, 0.f, 1.f) * 255.f));
	};
	return channel(iColor.x()) | channel(iColor.y()) << 8u | channel(iColor.z()) << 16u | 0xff000000u;
}

// Distance from a point to the bounding sphere of a chunk (0 inside it), and whether the horizon hides the chunk.
struct ChunkView {
	double distance = 0.0;
	bool hidden = false;
};

// The nearest and farthest radii of the base shape, and the surface giving its radius in a direction (none: a sphere).
struct ShapeBounds {
	double low = 0.0;
	double high = 0.0;
	const PlanetSurface* surface = nullptr;
};

auto viewChunk(const PlanetSettings& iSettings, const ShapeBounds& iBounds, const PlanetChunkKey& iKey,
			   const math::vec3d& iEye) -> ChunkView {
	// Sized on the farthest radius: a chunk on a free shape is never larger than that.
	const double size = getChunkSize(iKey, iBounds.high);
	const double top =
			static_cast<double>(iSettings.heightScale) * (1.0 + static_cast<double>(iSettings.detailAmplitude));
	const math::vec3d direction = getChunkDirection(iKey);
	const double base = iBounds.surface != nullptr ? iBounds.surface->getBaseRadius(direction) : iSettings.radius;
	const math::vec3d center = direction * (base + top * 0.5);
	// The relief a chunk spans, like the change of a free shape across it, is bounded by its size.
	const double bound = size * 0.6 + std::min(top, size) * 0.5 + std::min(iBounds.high - iBounds.low, size) * 0.5;
	const double distance = std::max(0.0, (iEye - center).norm() - bound);
	// Hidden beyond the horizons of the eye and of the highest ground over a sphere of the nearest sea radius.
	const double radius = iBounds.low;
	const double eyeSquared = iEye.normSq();
	bool hidden = false;
	if (eyeSquared > radius * radius && iKey.level > 0) {
		const double highest = iBounds.high + top;
		const double horizon = std::sqrt(eyeSquared - radius * radius) + std::sqrt(highest * highest - radius * radius);
		hidden = distance > horizon;
	}
	return {.distance = distance, .hidden = hidden};
}

// NOLINTNEXTLINE(misc-no-recursion) a quadtree walk, at most `g_planetMaxLevel` deep
void selectNode(const PlanetSettings& iSettings, const ShapeBounds& iBounds, const math::vec3d& iEye,
				const PlanetChunkKey& iKey, std::vector<PlanetChunkKey>& oLeaves) {
	const auto view = viewChunk(iSettings, iBounds, iKey, iEye);
	if (view.hidden)
		return;
	if (iKey.level >= iSettings.maxLevel ||
		view.distance >= static_cast<double>(iSettings.lodFactor) * getChunkSize(iKey, iBounds.high)) {
		oLeaves.push_back(iKey);
		return;
	}
	const auto level = static_cast<uint8_t>(iKey.level + 1);
	for (uint32_t child = 0; child < 4; ++child)
		selectNode(iSettings, iBounds, iEye,
				   {.face = iKey.face, .level = level, .x = iKey.x * 2 + (child & 1u), .y = iKey.y * 2 + (child >> 1u)},
				   oLeaves);
}

// Corners of a chunk in face coordinates: (u0, v0, u1, v1).
auto chunkRect(const PlanetChunkKey& iKey) -> std::array<double, 4> {
	const double cells = std::ldexp(1.0, iKey.level);
	const double step = 2.0 / cells;
	return {-1.0 + step * static_cast<double>(iKey.x), -1.0 + step * static_cast<double>(iKey.y),
			-1.0 + step * static_cast<double>(iKey.x + 1), -1.0 + step * static_cast<double>(iKey.y + 1)};
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
// Whether two settings build the same chunks.
auto hasSameGround(const PlanetSettings& iA, const PlanetSettings& iB) -> bool {
	return iA.radius == iB.radius && iA.heightScale == iB.heightScale && iA.seaLevel == iB.seaLevel &&
		   iA.detailAmplitude == iB.detailAmplitude && iA.detailFrequency == iB.detailFrequency &&
		   iA.detailOctaves == iB.detailOctaves && iA.detailLacunarity == iB.detailLacunarity &&
		   iA.detailGain == iB.detailGain && iA.detailMask == iB.detailMask && iA.microAmplitude == iB.microAmplitude &&
		   iA.microWavelength == iB.microWavelength && iA.chunkResolution == iB.chunkResolution &&
		   iA.seabed == iB.seabed && (iA.ocean == iB.ocean || !iA.seabed) && iA.seaLiquid == iB.seaLiquid &&
		   iA.sea == iB.sea &&
		   std::ranges::equal(iA.liquids, iB.liquids, {}, &PlanetLiquid::name, &PlanetLiquid::name) &&
		   iA.shape == iB.shape && iA.landforms == iB.landforms && iA.stamps == iB.stamps;
}
OWL_DIAG_POP

auto isGpuBackend(Renderer* ioRenderer) -> bool {
	return ioRenderer != nullptr && ioRenderer->getDevice().getApi() != gpu::RenderAPI::Type::Null &&
		   ioRenderer->get3D().isReady();
}

// Bytes of the vertices and indices of a chunk, the same on the GPU once uploaded.
auto meshBytes(const PlanetChunkMesh& iMesh) -> uint64_t {
	return (iMesh.vertices.size() + iMesh.liquidVertices.size()) * sizeof(Mesh3DVertex) +
		   (iMesh.indices.size() + iMesh.liquidIndices.size()) * sizeof(uint32_t);
}

// Hermite ramp from 1 at `iFrom` to 0 at `iTo`.
auto fallOff(const double iFrom, const double iTo, const double iValue) -> double {
	if (iValue <= iFrom)
		return 1.0;
	if (iValue >= iTo)
		return 0.0;
	const double t = (iValue - iFrom) / (iTo - iFrom);
	return 1.0 - t * t * (3.0 - 2.0 * t);
}

// Index of the liquid of the sea in the liquid table: the named one, else the first.
auto seaLiquidIndex(const PlanetSettings& iSettings) -> int32_t {
	return std::max(iSettings.findLiquid(iSettings.seaLiquid), 0);
}

// Weights of the four samples around a point at a fraction of its cell: a cubic through the samples, its slope continuous.
auto catmullRomWeights(const float iT) -> std::array<float, 4> {
	const float t2 = iT * iT;
	const float t3 = t2 * iT;
	return {0.5f * (-t3 + 2.f * t2 - iT), 0.5f * (3.f * t3 - 5.f * t2 + 2.f), 0.5f * (-3.f * t3 + 4.f * t2 + iT),
			0.5f * (t3 - t2)};
}

}// namespace

auto PlanetLiquid::preset(const PlanetLiquidPreset iPreset) -> PlanetLiquid {
	switch (iPreset) {
		case PlanetLiquidPreset::Water:
			break;
		case PlanetLiquidPreset::Lava:
			return {.name = "lava",
					.shallowColor = {0.95f, 0.45f, 0.08f},
					.deepColor = {0.25f, 0.04f, 0.02f},
					.depth = 2.f,
					.emissionColor = {1.f, 0.38f, 0.06f},
					.emission = 30000.f,
					.roughness = 0.7f,
					.density = 3100.f,
					.flowSpeed = 0.2f,
					.fogColor = {0.9f, 0.3f, 0.05f},
					.fogDensity = 2.f,
					.clarity = 0.f,
					.pattern = PlanetLiquidPattern::Crust,
					.patternColor = {0.07f, 0.05f, 0.05f},
					.patternScale = 14.f,
					.patternAmount = 0.55f,
					.patternGlow = 0.01f,
					.patternRoughness = 0.95f};
		case PlanetLiquidPreset::Methane:
			return {.name = "methane",
					.shallowColor = {0.55f, 0.45f, 0.25f},
					.deepColor = {0.2f, 0.13f, 0.06f},
					.depth = 60.f,
					.emissionColor = {1.f, 1.f, 1.f},
					.emission = 0.f,
					.roughness = 0.03f,
					.density = 450.f,
					.flowSpeed = 0.8f,
					.fogColor = {0.35f, 0.25f, 0.1f},
					.fogDensity = 0.02f,
					.clarity = 25.f};
		case PlanetLiquidPreset::Acid:
			return {.name = "acid",
					.shallowColor = {0.7f, 0.85f, 0.2f},
					.deepColor = {0.2f, 0.35f, 0.05f},
					.depth = 15.f,
					.emissionColor = {0.6f, 1.f, 0.2f},
					.emission = 60.f,
					.roughness = 0.1f,
					.density = 1800.f,
					.flowSpeed = 0.4f,
					.fogColor = {0.4f, 0.55f, 0.1f},
					.fogDensity = 0.15f,
					.clarity = 1.5f,
					.pattern = PlanetLiquidPattern::Veins,
					.patternColor = {0.85f, 1.f, 0.35f},
					.patternScale = 9.f,
					.patternAmount = 0.35f,
					.patternGlow = 8.f,
					.patternRoughness = 0.3f};
		case PlanetLiquidPreset::Mercury:
			return {.name = "mercury",
					.shallowColor = {0.82f, 0.82f, 0.84f},
					.deepColor = {0.75f, 0.76f, 0.79f},
					.depth = 1.f,
					.roughness = 0.04f,
					.density = 13500.f,
					.flowSpeed = 0.3f,
					.fogColor = {0.3f, 0.3f, 0.32f},
					.fogDensity = 50.f,
					.reflectivity = 0.8f,
					.clarity = 0.f};
		case PlanetLiquidPreset::Oil:
			return {.name = "oil",
					.shallowColor = {0.09f, 0.07f, 0.05f},
					.deepColor = {0.02f, 0.016f, 0.015f},
					.depth = 0.5f,
					.roughness = 0.08f,
					.density = 870.f,
					.flowSpeed = 0.15f,
					.fogColor = {0.02f, 0.015f, 0.01f},
					.fogDensity = 5.f,
					.reflectivity = 0.05f,
					.clarity = 0.f,
					.iridescence = 0.8f};
		case PlanetLiquidPreset::Plasma:
			return {.name = "plasma",
					.shallowColor = {0.6f, 0.2f, 0.9f},
					.deepColor = {0.2f, 0.05f, 0.45f},
					.depth = 5.f,
					.emissionColor = {0.62f, 0.2f, 1.f},
					.emission = 5000.f,
					.roughness = 0.2f,
					.density = 1200.f,
					.flowSpeed = 1.2f,
					.fogColor = {0.5f, 0.2f, 0.8f},
					.fogDensity = 0.3f,
					.clarity = 1.f,
					.pattern = PlanetLiquidPattern::Swirl,
					.patternColor = {0.1f, 0.9f, 1.f},
					.patternScale = 25.f,
					.patternAmount = 0.5f,
					.patternGlow = 0.3f,
					.patternRoughness = 0.1f};
	}
	return {};
}

auto PlanetLiquid::clamped() const -> PlanetLiquid {
	PlanetLiquid out = *this;
	const PlanetLiquid defaults;
	out.shallowColor = clampColor(shallowColor);
	out.deepColor = clampColor(deepColor);
	out.depth = clampFinite(depth, 0.01f, 1e7f, defaults.depth);
	out.emissionColor = clampColor(emissionColor);
	out.emission = clampFinite(emission, 0.f, 1e6f, 0.f);
	out.roughness = clampFinite(roughness, 0.f, 1.f, defaults.roughness);
	out.density = clampFinite(density, 0.f, 1e5f, defaults.density);
	out.flowSpeed = clampFinite(flowSpeed, -1e3f, 1e3f, defaults.flowSpeed);
	out.fogColor = clampColor(fogColor);
	out.fogDensity = clampFinite(fogDensity, 0.f, 1e3f, defaults.fogDensity);
	out.clarity = clampFinite(clarity, 0.f, 1e5f, defaults.clarity);
	out.reflectivity = clampFinite(reflectivity, 0.f, 1.f, defaults.reflectivity);
	out.iridescence = clampFinite(iridescence, 0.f, 1.f, defaults.iridescence);
	out.patternColor = clampColor(patternColor);
	out.patternScale = clampFinite(patternScale, 0.05f, 4096.f, defaults.patternScale);
	out.patternAmount = clampFinite(patternAmount, 0.f, 1.f, defaults.patternAmount);
	out.patternGlow = clampFinite(patternGlow, 0.f, 10.f, defaults.patternGlow);
	out.patternRoughness = clampFinite(patternRoughness, 0.f, 1.f, defaults.patternRoughness);
	return out;
}

auto PlanetSettings::findLiquid(const std::string_view iName) const -> int32_t {
	for (size_t index = 0; index < liquids.size() && index < g_planetMaxLiquids; ++index)
		if (liquids[index].name == iName)
			return static_cast<int32_t>(index);
	return -1;
}

auto PlanetSettings::hasSea() const -> bool { return sea && (ocean || !seaLiquid.empty()); }

auto PlanetSettings::getSeaLiquid() const -> const PlanetLiquid& {
	static const PlanetLiquid sWater;
	if (liquids.empty())
		return sWater;
	return liquids[static_cast<size_t>(seaLiquidIndex(*this))];
}

auto getPlanetOpenSeaDepth(const PlanetSettings& iSettings) -> float {
	// Depth where the bend of `planetSceneThrough` stops growing (planet_effects.slangh).
	constexpr float bendDepth = 4.f;
	return std::max({bendDepth, iSettings.getSeaLiquid().depth, iSettings.waves ? iSettings.foamDepth : 0.f});
}

auto PlanetScatterRule::clamped() const -> PlanetScatterRule {
	PlanetScatterRule out = *this;
	const PlanetScatterRule defaults;
	out.density = clampFinite(density, 0.f, 100.f, defaults.density);
	out.minAltitude = clampFinite(minAltitude, -g_planetLayerAltitudeLimit, 1.f, defaults.minAltitude);
	out.maxAltitude =
			std::max(clampFinite(maxAltitude, -g_planetLayerAltitudeLimit, 1.f, defaults.maxAltitude), out.minAltitude);
	out.maxSlope = clampFinite(maxSlope, 0.f, 2.f, defaults.maxSlope);
	std::erase_if(out.layers, [](const std::string& iName) -> bool { return iName.empty(); });
	out.distance = clampFinite(distance, 1.f, 1e6f, defaults.distance);
	out.minScale = clampFinite(minScale, 0.001f, 1000.f, defaults.minScale);
	out.maxScale = std::max(clampFinite(maxScale, 0.001f, 1000.f, defaults.maxScale), out.minScale);
	out.collideScale = clampFinite(collideScale, 0.f, 1000.f, defaults.collideScale);
	out.shadowDistance = clampFinite(shadowDistance, 0.f, 1e6f, defaults.shadowDistance);
	out.impostorDistance = clampFinite(impostorDistance, 0.f, 1e6f, defaults.impostorDistance);
	out.groundColor = clampColor(groundColor);
	out.groundRoughness = clampFinite(groundRoughness, 0.f, 1.f, defaults.groundRoughness);
	out.groundCover = clampFinite(groundCover, 0.f, 1.f, defaults.groundCover);
	return out;
}

auto PlanetSettings::clamped() const -> PlanetSettings {
	PlanetSettings out = *this;
	const PlanetSettings defaults;
	out.radius = clampFinite(radius, 1.0, 1e12, defaults.radius);
	out.shape = shape.clamped();
	out.heightScale = clampFinite(heightScale, 0.f, 1e7f, defaults.heightScale);
	out.seaLevel = clampFinite(seaLevel, 0.f, 1.f, defaults.seaLevel);
	out.detailAmplitude = clampFinite(detailAmplitude, 0.f, 1.f, defaults.detailAmplitude);
	out.detailFrequency = clampFinite(detailFrequency, 0.f, 10000.f, defaults.detailFrequency);
	out.detailOctaves = std::clamp(detailOctaves, 1u, g_planetMaxDetailOctaves);
	out.detailLacunarity = clampFinite(detailLacunarity, 1.f, 4.f, defaults.detailLacunarity);
	out.detailGain = clampFinite(detailGain, 0.f, 1.f, defaults.detailGain);
	out.detailMask = clampFinite(detailMask, 0.f, 1.f, 0.f);
	out.microAmplitude = clampFinite(microAmplitude, 0.f, 1e4f, 0.f);
	out.microWavelength = clampFinite(microWavelength, 0.01f, 1e6f, defaults.microWavelength);
	out.maxLevel = std::min(maxLevel, g_planetMaxLevel);
	out.lodFactor = clampFinite(lodFactor, 0.5f, 16.f, defaults.lodFactor);
	out.chunkResolution = std::clamp(chunkResolution, 2u, g_planetMaxChunkResolution);
	out.geomorphRange = clampFinite(geomorphRange, 0.f, 1.f, 0.f);
	if (out.liquids.size() > g_planetMaxLiquids)
		out.liquids.resize(g_planetMaxLiquids);
	for (auto& liquid: out.liquids) liquid = liquid.clamped();
	out.waveHeight = clampFinite(waveHeight, 0.f, 100.f, defaults.waveHeight);
	out.waveLength = clampFinite(waveLength, 0.1f, 1e4f, defaults.waveLength);
	out.foamDepth = clampFinite(foamDepth, 0.f, 1e3f, defaults.foamDepth);
	out.lowColor = clampColor(lowColor);
	out.highColor = clampColor(highColor);
	out.peakColor = clampColor(peakColor);
	if (out.layers.size() > g_planetMaxLayers)
		out.layers.resize(g_planetMaxLayers);
	for (auto& layer: out.layers) layer = layer.clamped();
	out.biomeStrength = clampFinite(biomeStrength, 0.f, 1.f, defaults.biomeStrength);
	out.biomeFrequency = clampFinite(biomeFrequency, 0.f, 1000.f, defaults.biomeFrequency);
	out.textureFadeStart = clampFinite(textureFadeStart, 0.f, 1e9f, defaults.textureFadeStart);
	out.textureFadeEnd =
			std::max(clampFinite(textureFadeEnd, 0.f, 1e9f, defaults.textureFadeEnd), out.textureFadeStart);
	out.atmosphereHeight = clampFinite(atmosphereHeight, 0.f, 1e8f, defaults.atmosphereHeight);
	out.rayleighDepth = {clampFinite(rayleighDepth.x(), 0.f, 10.f, 0.f), clampFinite(rayleighDepth.y(), 0.f, 10.f, 0.f),
						 clampFinite(rayleighDepth.z(), 0.f, 10.f, 0.f)};
	out.mieDepth = clampFinite(mieDepth, 0.f, 10.f, defaults.mieDepth);
	out.scatteringIntensity = clampFinite(scatteringIntensity, 0.f, 1000.f, defaults.scatteringIntensity);
	out.skyFadeStart = clampFinite(skyFadeStart, 0.f, 1e9f, 0.f);
	out.skyFadeEnd = clampFinite(skyFadeEnd, 0.f, 1e9f, 0.f);
	if (out.skyFadeEnd > 0.f)
		out.skyFadeEnd = std::max(out.skyFadeEnd, out.skyFadeStart + 1.f);
	out.aerialDistance = clampFinite(aerialDistance, 0.f, 1e9f, 0.f);
	out.nightIntensity = clampFinite(nightIntensity, 0.f, 1e6f, 0.f);
	out.overlayBlend = overlayBlend == PlanetOverlayBlend::Multiply || overlayBlend == PlanetOverlayBlend::Emit ||
									   overlayBlend == PlanetOverlayBlend::EmitNight
							   ? overlayBlend
							   : PlanetOverlayBlend::Mix;
	out.overlayOpacity = clampFinite(overlayOpacity, 0.f, 1.f, defaults.overlayOpacity);
	out.overlayEmission = clampFinite(overlayEmission, 0.f, 1e6f, defaults.overlayEmission);
	out.scaledSpaceDistance = clampFinite(scaledSpaceDistance, 0.0, 1e15, 0.0);
	if (out.scaledSpaceDistance > 0.0)
		out.scaledSpaceDistance = std::max(out.scaledSpaceDistance, out.radius * 2.0);
	if (out.scatter.size() > g_planetMaxScatterRules)
		out.scatter.resize(g_planetMaxScatterRules);
	for (auto& rule: out.scatter) rule = rule.clamped();
	if (out.landforms.size() > g_planetMaxLandforms)
		out.landforms.resize(g_planetMaxLandforms);
	for (auto& landform: out.landforms) landform = landform.clamped();
	if (out.stamps.size() > g_planetMaxStamps)
		out.stamps.resize(g_planetMaxStamps);
	for (auto& stamp: out.stamps) stamp = stamp.clamped();
	if (out.shells.size() > g_planetMaxShells)
		out.shells.resize(g_planetMaxShells);
	const PlanetShell shellDefaults;
	for (auto& shell: out.shells) {
		shell.opacity = clampFinite(shell.opacity, 0.f, 1.f, shellDefaults.opacity);
		shell.rotation = clampFinite(shell.rotation, -1e6f, 1e6f, 0.f);
		shell.spin = clampFinite(shell.spin, -1e4f, 1e4f, 0.f);
		shell.height = clampFinite(shell.height, 0.f, 1e8f, shellDefaults.height);
		shell.thickness = clampFinite(shell.thickness, 1.f, 1e7f, shellDefaults.thickness);
		shell.coverage = clampFinite(shell.coverage, 0.f, 1.f, shellDefaults.coverage);
		shell.cloudType = clampFinite(shell.cloudType, 0.f, 1.f, shellDefaults.cloudType);
		shell.extinction = clampFinite(shell.extinction, 1e-6f, 10.f, shellDefaults.extinction);
		shell.noiseScale = clampFinite(shell.noiseScale, 1.f, 1e7f, shellDefaults.noiseScale);
		shell.volumetricRange = clampFinite(shell.volumetricRange, 0.f, 1e9f, shellDefaults.volumetricRange);
		shell.innerRadius = clampFinite(shell.innerRadius, 1.f, 100.f, shellDefaults.innerRadius);
		shell.outerRadius = std::max(clampFinite(shell.outerRadius, 1.f, 100.f, shellDefaults.outerRadius),
									 shell.innerRadius + 0.01f);
		shell.ringThickness = clampFinite(shell.ringThickness, 0.f, 1e9f, 0.f);
	}
	return out;
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
auto PlanetSettings::operator==(const PlanetSettings& iOther) const -> bool = default;

auto PlanetLayer::operator==(const PlanetLayer& iOther) const -> bool = default;
OWL_DIAG_POP

auto PlanetStamp::clamped() const -> PlanetStamp {
	PlanetStamp out = *this;
	const PlanetStamp defaults;
	out.kind = kind == PlanetStampKind::Raise || kind == PlanetStampKind::Dig ? kind : PlanetStampKind::Flatten;
	out.direction = unitOr(direction, defaults.direction);
	out.radius = clampFinite(radius, 0.f, 1e8f, defaults.radius);
	out.falloff = clampFinite(falloff, 0.f, 1e8f, defaults.falloff);
	out.height = clampFinite(height, -1e7f, 1e7f, 0.f);
	return out;
}

auto PlanetStamp::getPresence(const math::vec3d& iDirection, const double iRadius) const -> float {
	const math::vec3d centre{static_cast<double>(direction.x()), static_cast<double>(direction.y()),
							 static_cast<double>(direction.z())};
	const double distance = std::acos(std::clamp(iDirection * centre, -1.0, 1.0)) * iRadius;
	const auto inner = static_cast<double>(radius);
	if (distance <= inner)
		return 1.f;
	if (falloff <= 0.f)
		return 0.f;
	const double share = std::clamp((distance - inner) / static_cast<double>(falloff), 0.0, 1.0);
	return static_cast<float>(1.0 - share * share * (3.0 - 2.0 * share));
}

auto PlanetLandform::clamped() const -> PlanetLandform {
	PlanetLandform out = *this;
	const PlanetLandform defaults;
	out.kind = kind == PlanetLandformKind::Band ? kind : PlanetLandformKind::Cap;
	out.axis = unitOr(axis, defaults.axis);
	out.angle = clampFinite(angle, 0.f, 180.f, defaults.angle);
	out.width = clampFinite(width, 0.f, 180.f, defaults.width);
	out.height = clampFinite(height, -2.f, 2.f, defaults.height);
	return out;
}

auto PlanetLandform::getPresence(const math::vec3d& iDirection) const -> float {
	const auto length = static_cast<double>(axis.norm());
	if (!(length > 1e-9))
		return 0.f;
	const math::vec3d unit{static_cast<double>(axis.x()) / length, static_cast<double>(axis.y()) / length,
						   static_cast<double>(axis.z()) / length};
	const auto from =
			static_cast<float>(std::acos(std::clamp(unit * iDirection, -1.0, 1.0)) * 180.0 / std::numbers::pi);
	const float beyond = kind == PlanetLandformKind::Cap ? from - angle : std::abs(from - angle);
	if (beyond <= 0.f)
		return 1.f;
	if (!(width > 0.f) || beyond >= width)
		return 0.f;
	const float t = 1.f - beyond / width;
	return t * t * (3.f - 2.f * t);
}

auto PlanetLayer::clamped() const -> PlanetLayer {
	PlanetLayer out = *this;
	const PlanetLayer defaults;
	out.color = clampColor(color);
	out.tiling = clampFinite(tiling, 0.01f, g_planetMaxLayerTiling, defaults.tiling);
	out.roughness = clampFinite(roughness, 0.f, 1.f, defaults.roughness);
	// A band within [iLow, iHigh], its end not before its start; a value that is not finite falls back to the widest band.
	const auto band = [](float& ioStart, float& ioEnd, float& ioBlend, const float iLow, const float iHigh) -> void {
		ioStart = clampFinite(ioStart, iLow, iHigh, iLow);
		ioEnd = std::max(clampFinite(ioEnd, iLow, iHigh, iHigh), ioStart);
		ioBlend = clampFinite(ioBlend, 0.f, iHigh - iLow, 0.f);
	};
	band(out.minAltitude, out.maxAltitude, out.altitudeBlend, -g_planetLayerAltitudeLimit, g_planetLayerAltitudeLimit);
	band(out.minSlope, out.maxSlope, out.slopeBlend, 0.f, 2.f);
	band(out.minLatitude, out.maxLatitude, out.latitudeBlend, 0.f, 1.f);
	band(out.minNoise, out.maxNoise, out.noiseBlend, 0.f, 1.f);
	band(out.minFacing, out.maxFacing, out.facingBlend, -1.f, 1.f);
	out.facingAxis = unitOr(facingAxis, defaults.facingAxis);
	out.polarDrop = clampFinite(polarDrop, -2.f, 2.f, 0.f);
	out.noiseShift = clampFinite(noiseShift, -2.f, 2.f, 0.f);
	return out;
}

namespace {

auto makeLayer(std::string iName, const math::vec3& iColor, const float iTiling, const float iRoughness)
		-> PlanetLayer {
	PlanetLayer layer;
	layer.name = std::move(iName);
	layer.color = iColor;
	layer.tiling = iTiling;
	layer.roughness = iRoughness;
	return layer;
}

// A layer on the slopes, fading in from `iSlope` over `iBlend`.
auto slopeLayer(std::string iName, const math::vec3& iColor, const float iTiling, const float iRoughness,
				const float iSlope, const float iBlend) -> PlanetLayer {
	PlanetLayer layer = makeLayer(std::move(iName), iColor, iTiling, iRoughness);
	layer.minSlope = iSlope + iBlend;
	layer.slopeBlend = iBlend;
	return layer;
}

// A layer on the heights, fading in from `iAltitude` over `iBlend`.
auto heightLayer(std::string iName, const math::vec3& iColor, const float iTiling, const float iRoughness,
				 const float iAltitude, const float iBlend) -> PlanetLayer {
	PlanetLayer layer = makeLayer(std::move(iName), iColor, iTiling, iRoughness);
	layer.minAltitude = iAltitude + iBlend;
	layer.altitudeBlend = iBlend;
	return layer;
}

// A layer along the shores, below an altitude, fading out over `iBlend`.
auto shoreLayer(std::string iName, const math::vec3& iColor, const float iTiling, const float iRoughness,
				const float iAltitude, const float iBlend) -> PlanetLayer {
	PlanetLayer layer = makeLayer(std::move(iName), iColor, iTiling, iRoughness);
	layer.minAltitude = -g_planetLayerAltitudeLimit;
	layer.maxAltitude = iAltitude;
	layer.altitudeBlend = iBlend;
	return layer;
}

}// namespace

auto makePlanetBiomeLayers(const PlanetBiome iBiome) -> std::vector<PlanetLayer> {
	switch (iBiome) {
		case PlanetBiome::Desert:
			{
				auto dunes = makeLayer("dunes", {0.72f, 0.42f, 0.24f}, 8.f, 0.75f);
				dunes.minNoise = 0.55f;
				dunes.noiseBlend = 0.1f;
				dunes.maxSlope = 0.15f;
				dunes.slopeBlend = 0.05f;
				return {makeLayer("sand", {0.82f, 0.66f, 0.42f}, 6.f, 0.7f), std::move(dunes),
						shoreLayer("salt", {0.9f, 0.88f, 0.82f}, 6.f, 0.4f, 0.03f, 0.04f),
						slopeLayer("rock", {0.55f, 0.38f, 0.26f}, 12.f, 0.6f, 0.1f, 0.1f)};
			}
		case PlanetBiome::Tundra:
			{
				auto frozen = makeLayer("frozen", {0.6f, 0.62f, 0.6f}, 8.f, 0.6f);
				frozen.minNoise = 0.5f;
				frozen.noiseBlend = 0.15f;
				auto ice = heightLayer("ice", {0.86f, 0.92f, 0.98f}, 6.f, 0.15f, 0.45f, 0.1f);
				ice.polarDrop = 0.9f;
				ice.noiseShift = 0.2f;
				return {makeLayer("moss", {0.42f, 0.45f, 0.32f}, 8.f, 0.8f), std::move(frozen), std::move(ice),
						slopeLayer("rock", {0.3f, 0.3f, 0.32f}, 12.f, 0.6f, 0.1f, 0.1f)};
			}
		case PlanetBiome::Volcanic:
			{
				auto scoria = makeLayer("scoria", {0.55f, 0.18f, 0.1f}, 8.f, 0.85f);
				scoria.maxNoise = 0.4f;
				scoria.noiseBlend = 0.1f;
				scoria.maxAltitude = 0.4f;
				scoria.altitudeBlend = 0.1f;
				return {makeLayer("ash", {0.28f, 0.26f, 0.25f}, 8.f, 0.9f), std::move(scoria),
						heightLayer("basalt", {0.1f, 0.1f, 0.11f}, 10.f, 0.6f, 0.55f, 0.15f),
						slopeLayer("cliffs", {0.14f, 0.13f, 0.13f}, 12.f, 0.65f, 0.1f, 0.1f)};
			}
		case PlanetBiome::Airless:
			{
				auto mare = makeLayer("mare", {0.27f, 0.27f, 0.28f}, 8.f, 0.9f);
				mare.maxNoise = 0.45f;
				mare.noiseBlend = 0.1f;
				mare.maxAltitude = 0.35f;
				mare.altitudeBlend = 0.15f;
				return {makeLayer("regolith", {0.5f, 0.49f, 0.47f}, 8.f, 0.95f), std::move(mare),
						heightLayer("highland", {0.72f, 0.71f, 0.68f}, 8.f, 0.9f, 0.6f, 0.2f),
						slopeLayer("rock", {0.38f, 0.37f, 0.36f}, 12.f, 0.8f, 0.15f, 0.1f)};
			}
		case PlanetBiome::Temperate:
			break;
	}
	auto sand = shoreLayer("sand", {0.76f, 0.69f, 0.48f}, 6.f, 0.5f, 0.f, 0.06f);
	sand.noiseShift = 0.1f;
	auto snow = heightLayer("snow", {0.93f, 0.93f, 0.95f}, 6.f, 0.5f, 0.7f, 0.12f);
	snow.polarDrop = 0.6f;
	snow.noiseShift = 0.25f;
	return {makeLayer("grass", {0.33f, 0.47f, 0.2f}, 8.f, 0.5f), std::move(sand), std::move(snow),
			slopeLayer("rock", {0.45f, 0.4f, 0.35f}, 12.f, 0.5f, 0.12f, 0.12f)};
}

auto findPlanetLayer(const PlanetSettings& iSettings, const std::string_view iName) -> std::optional<size_t> {
	const size_t count = std::min(iSettings.layers.size(), g_planetMaxLayers);
	for (size_t index = 0; index < count; ++index)
		if (iSettings.layers[index].name == iName)
			return index;
	return std::nullopt;
}

auto PlanetLayerWeights::dominant() const -> std::optional<size_t> {
	const auto best = static_cast<size_t>(std::ranges::distance(layers.begin(), std::ranges::max_element(layers)));
	if (layers[best] <= 0.f || layers[best] < sea)
		return std::nullopt;
	return best;
}

namespace {

// Bicubic value of a grid of cells, in the units of the cells.
template<typename Cell>
auto sampleCells(const math::vec2ui& size, const std::span<const Cell> iCells, const float iU, const float iV)
		-> float {
	const float fx = std::clamp(iU, 0.f, 1.f) * static_cast<float>(size.x() - 1);
	const float fy = std::clamp(iV, 0.f, 1.f) * static_cast<float>(size.y() - 1);
	const auto x1 = static_cast<int32_t>(fx);
	const auto y1 = static_cast<int32_t>(fy);
	const auto columns = catmullRomWeights(fx - static_cast<float>(x1));
	const auto rows = catmullRomWeights(fy - static_cast<float>(y1));
	const auto lastX = static_cast<int32_t>(size.x()) - 1;
	const auto lastY = static_cast<int32_t>(size.y()) - 1;
	std::array<size_t, 4> xs{};
	for (int32_t i = 0; i < 4; ++i) xs[static_cast<size_t>(i)] = static_cast<size_t>(std::clamp(x1 + i - 1, 0, lastX));
	float value = 0.f;
	for (int32_t j = 0; j < 4; ++j) {
		const size_t row = static_cast<size_t>(std::clamp(y1 + j - 1, 0, lastY)) * size.x();
		value += rows[static_cast<size_t>(j)] * (columns[0] * static_cast<float>(iCells[row + xs[0]]) +
												 columns[1] * static_cast<float>(iCells[row + xs[1]]) +
												 columns[2] * static_cast<float>(iCells[row + xs[2]]) +
												 columns[3] * static_cast<float>(iCells[row + xs[3]]));
	}
	// The cubic may overshoot past a steep step of the map (the scale of a packed map applied after).
	const float top = std::is_same_v<Cell, uint16_t> ? 65535.f : 1.f;
	return std::clamp(value, 0.f, top);
}

}// namespace

auto PlanetHeightMap::fromValues(const math::vec2ui& iSize, std::vector<float> iValues, const uint32_t iWindows)
		-> PlanetHeightMap {
	PlanetHeightMap map{.size = iSize, .values = {}, .packed = {}, .windows = std::max(iWindows, 1u)};
	for (auto& value: iValues) value = std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f;
	if (std::max(iSize.x(), iSize.y() / map.windows) <= g_floatSide &&
		iValues.size() <= static_cast<size_t>(g_floatSide) * g_floatSide) {
		map.values = std::move(iValues);
		return map;
	}
	map.packed.reserve(iValues.size());
	for (const float value: iValues) map.packed.push_back(static_cast<uint16_t>(std::lround(value * 65535.f)));
	return map;
}

auto PlanetHeightMap::getCell(const size_t iIndex) const -> float {
	if (!packed.empty())
		return static_cast<float>(packed[iIndex]) * (1.f / 65535.f);
	return values[iIndex];
}

auto PlanetHeightMap::sampleGrid(const float iU, const float iV, const uint32_t iWindow) const -> float {
	const math::vec2ui window{size.x(), size.y() / std::max(windows, 1u)};
	const auto cells = static_cast<size_t>(window.x()) * window.y();
	const size_t first = cells * iWindow;
	if (cells == 0 || (values.size() < first + cells && packed.size() < first + cells))
		return 0.5f;
	if (!packed.empty())
		return sampleCells(window, std::span{packed}.subspan(first, cells), iU, iV) * (1.f / 65535.f);
	return sampleCells(window, std::span{values}.subspan(first, cells), iU, iV);
}


auto PlanetHeightMap::sample(const math::vec3d& iDirection) const -> float {
	if (size.x() == 0 || size.y() == 0)
		return 0.5f;
	const auto x = static_cast<float>(iDirection.x());
	const auto y = static_cast<float>(iDirection.y());
	const auto z = static_cast<float>(iDirection.z());
	const auto weight = [](const float iValue) -> float {
		const float square = iValue * iValue;
		return square * square;
	};
	const float wx = weight(x);
	const float wy = weight(y);
	const float wz = weight(z);
	const float total = wx + wy + wz;
	if (total <= 0.f)
		return 0.5f;
	// Each projection is weighted out on its own plane: its two sides may take different windows of the map.
	const auto project = [this](const float iA, const float iB, const bool iBack, const uint32_t iAxis) -> float {
		const float u = (iA + 1.f) * 0.5f;
		const float v = (iB + 1.f) * 0.5f;
		if (windows == g_sides)
			return sampleGrid(u, v, 2 * iAxis + (iBack ? 1u : 0u));
		return iBack ? sampleGrid(1.f - v, u) : sampleGrid(u, v);
	};
	return (project(z, y, x < 0.f, 0) * wx + project(x, z, y < 0.f, 1) * wy + project(x, y, z < 0.f, 2) * wz) / total;
}

namespace {

// Mean light a liquid gives off: its emission, less in the share its second matter takes.
auto getPlanetLiquidLuminance(const PlanetLiquid& iLiquid) -> math::vec3 {
	const float amount = iLiquid.pattern == PlanetLiquidPattern::None ? 0.f : iLiquid.patternAmount;
	const float mean = iLiquid.emission * std::lerp(1.f, iLiquid.patternGlow, amount);
	return math::vec3{ColorEncoder::srgbToLinear(iLiquid.emissionColor.x()),
					  ColorEncoder::srgbToLinear(iLiquid.emissionColor.y()),
					  ColorEncoder::srgbToLinear(iLiquid.emissionColor.z())} *
		   mean;
}

}// namespace

PlanetSurface::PlanetSurface(const PlanetSettings& iSettings, PlanetHeightMap iHeights, const uint64_t iSeed,
							 std::vector<PlanetRiverPath> iRivers, PlanetShapeMap iShapeMap)
	: m_settings{iSettings.clamped()}, m_heights{std::move(iHeights)}, m_seed{iSeed},
	  m_noise{static_cast<uint32_t>(iSeed ^ (iSeed >> 32u))}, m_rivers{std::move(iRivers)},
	  m_shapeMap{std::move(iShapeMap)}, m_minBase{m_settings.radius}, m_maxBase{m_settings.radius},
	  mp_scatterCache{mkShared<PlanetScatterCache>()} {
	const double radius = m_settings.radius;
	for (auto& path: m_rivers) {
		if (path.points.size() > g_planetMaxRiverPoints)
			path.points.resize(g_planetMaxRiverPoints);
		path.width = clampFinite(path.width, 0.f, 1e7f, PlanetRiverPath{}.width);
		path.depth = clampFinite(path.depth, 0.f, 1e7f, PlanetRiverPath{}.depth);
		path.falloff = clampFinite(path.falloff, 0.f, 1e7f, PlanetRiverPath{}.falloff);
		path.fill = clampFinite(path.fill, 0.f, 1.f, PlanetRiverPath{}.fill);
		path.shoreNoise = clampFinite(path.shoreNoise, 0.f, 1e7f, 0.f);
		River river;
		for (const auto& point: path.points) {
			if (const double length = point.norm(); length > 0.0 && std::isfinite(length))
				river.points.push_back(point * (1.0 / length));
		}
		if (river.points.empty() || m_settings.heightScale <= 0.f || path.depth <= 0.f ||
			path.width + path.falloff <= 0.f)
			continue;
		math::vec3d sum{0.0, 0.0, 0.0};
		for (const auto& point: river.points) sum += point;
		river.centre = sum.norm() > 1e-9 ? sum.normalized() : river.points.front();
		river.halfWidth = static_cast<double>(path.width) * 0.5 / radius;
		river.falloff = static_cast<double>(path.falloff) / radius;
		river.shoreNoise = static_cast<double>(path.shoreNoise) / radius;
		// A bay of the shore every few times how far it wanders.
		river.shoreFrequency = path.shoreNoise > 0.f ? static_cast<float>(radius) / (6.f * path.shoreNoise) : 0.f;
		double widest = 0.0;
		for (const auto& point: river.points)
			widest = std::max(widest, std::acos(std::clamp(point * river.centre, -1.0, 1.0)));
		river.reach = std::cos(std::min(widest + river.halfWidth + river.falloff + river.shoreNoise, std::numbers::pi));
		constexpr size_t runSegments = 8;
		for (size_t first = 0; first == 0 || first + 1 < river.points.size(); first += runSegments) {
			const size_t last = std::min(first + runSegments, river.points.size() - 1);
			const auto held = std::span{river.points}.subspan(first, last - first + 1);
			math::vec3d centre{0.0, 0.0, 0.0};
			for (const auto& point: held) centre += point;
			centre = centre * (1.0 / static_cast<double>(held.size()));
			double extent = 0.0;
			for (const auto& point: held) extent = std::max(extent, (point - centre).norm());
			const double reach = extent + river.halfWidth + river.falloff + river.shoreNoise;
			river.runs.push_back({.centre = centre, .reachSq = reach * reach, .first = first, .last = last});
		}
		river.depth = path.depth / m_settings.heightScale;
		river.fill = path.fill;
		river.liquid = m_settings.findLiquid(path.liquid);
		if (!path.lake) {
			m_riverCaps.push_back(std::move(river));
			continue;
		}
		float lowest = std::numeric_limits<float>::max();
		for (const auto& point: river.points) lowest = std::min(lowest, getGroundValue(point));
		river.level = lowest - river.depth * (1.f - river.fill);
		m_lakes.push_back(std::move(river));
	}
	if (m_settings.shape.isSphere()) {
		buildLiquidLights();
		return;
	}
	m_shapeCentre = getPlanetShapeCentre(m_settings.shape);
	// The extremes of the shape from directions around it, widened by a margin for the ones between them.
	constexpr uint32_t samples = 24;
	double low = std::numeric_limits<double>::max();
	double high = 0.0;
	for (uint8_t face = 0; face < g_planetFaces; ++face)
		for (uint32_t j = 0; j <= samples; ++j)
			for (uint32_t i = 0; i <= samples; ++i) {
				const double base =
						getBaseRadius(cubeToSphere(face, -1.0 + 2.0 * i / samples, -1.0 + 2.0 * j / samples));
				low = std::min(low, base);
				high = std::max(high, base);
			}
	const double margin = (high - low) * 0.05 + m_settings.radius * 0.01;
	m_minBase = std::max(low - margin, m_settings.radius * 0.005);
	m_maxBase = high + margin;
	buildLiquidLights();
}

void PlanetSurface::buildLiquidLights() {
	const auto cut = [this](const River& iRiver, const bool iLake) -> void {
		if (iRiver.liquid < 0)
			return;
		const auto& liquid = m_settings.liquids[static_cast<size_t>(iRiver.liquid)];
		const math::vec3 luminance = getPlanetLiquidLuminance(liquid);
		if (std::max({luminance.x(), luminance.y(), luminance.z()}) <= 0.f)
			return;
		const double radius = m_settings.radius;
		double length = 0.0;
		for (size_t index = 1; index < iRiver.points.size(); ++index)
			length += (iRiver.points[index] - iRiver.points[index - 1]).norm();
		const double width = 2.0 * iRiver.halfWidth;
		// A pool is a square of the area of its disc.
		constexpr double square = 0.886;
		const bool pool = length < width;
		const auto count =
				pool ? size_t{1}
					 : std::clamp<size_t>(static_cast<size_t>(std::round(length / width)), 1, g_planetMaxRiverPoints);
		const double stretch = length / static_cast<double>(count);
		double walked = 0.0;
		size_t point = 1;
		for (size_t index = 0; index < count; ++index) {
			const double target = (static_cast<double>(index) + 0.5) * stretch;
			math::vec3d direction = iRiver.points.front();
			math::vec3d along = std::abs(direction.y()) < 0.9 ? math::vec3d{0.0, 1.0, 0.0} : math::vec3d{1.0, 0.0, 0.0};
			for (; point < iRiver.points.size(); ++point) {
				const math::vec3d segment = iRiver.points[point] - iRiver.points[point - 1];
				const double norm = segment.norm();
				if (walked + norm < target && point + 1 < iRiver.points.size()) {
					walked += norm;
					continue;
				}
				if (norm > 0.0) {
					direction = (iRiver.points[point - 1] + segment * ((target - walked) / norm)).normalized();
					along = segment;
				}
				break;
			}
			along = (along - direction * (along * direction)).normalized();
			const float level = iLake ? iRiver.level : getGroundValue(direction) - iRiver.depth * (1.f - iRiver.fill);
			if (m_settings.hasSea() && level <= m_settings.seaLevel)
				continue;
			const double halfWidth = iRiver.halfWidth * radius * (pool ? square : 1.0);
			m_liquidLights.push_back(
					{.position = direction * (getBaseRadius(direction) + getHeightOf(level)),
					 .along = along,
					 .halfSize = {static_cast<float>(pool ? halfWidth + length * 0.5 * radius : stretch * 0.5 * radius),
								  static_cast<float>(halfWidth)},
					 .luminance = luminance});
		}
	};
	for (const auto& river: m_riverCaps) cut(river, false);
	for (const auto& lake: m_lakes) cut(lake, true);
}

auto PlanetSurface::collectLiquidLights(const math::vec3d& iEye, const size_t iMaxCount) const
		-> std::vector<LiquidLight> {
	if (m_liquidLights.empty() || iMaxCount == 0)
		return {};
	// How far a stretch still lights something the eye tells apart, in half widths.
	constexpr double reach = 120.0;
	std::vector<std::pair<double, size_t>> near;
	for (size_t index = 0; index < m_liquidLights.size(); ++index) {
		const auto& light = m_liquidLights[index];
		// Its distance relative to its reach: a wide lake counts from farther than a brook.
		const double distance = (light.position - iEye).norm() / (reach * static_cast<double>(light.halfSize.y()));
		if (distance < 1.0)
			near.emplace_back(distance, index);
	}
	const size_t count = std::min(near.size(), iMaxCount);
	const size_t sorted = std::min(near.size(), iMaxCount + 1);
	std::ranges::partial_sort(near, near.begin() + static_cast<std::ptrdiff_t>(sorted));
	const double last = near.size() > iMaxCount ? near[iMaxCount].first : 1.0;
	std::vector<LiquidLight> lights;
	lights.reserve(count);
	for (size_t rank = 0; rank < count; ++rank) {
		auto light = m_liquidLights[near[rank].second];
		light.luminance =
				light.luminance *
				static_cast<float>(std::clamp((last - near[rank].first) / std::max(last * 0.25, 1e-9), 0.0, 1.0));
		lights.push_back(light);
	}
	return lights;
}

auto PlanetSurface::getBaseRadius(const math::vec3d& iDirection) const -> double {
	const auto& shape = m_settings.shape;
	if (shape.isSphere())
		return m_settings.radius;
	double factor = shape.kind == PlanetShapeKind::Mesh ? m_shapeMap.sample(iDirection)
														: getPlanetShapeRadius(shape, m_shapeCentre, iDirection);
	if (shape.noiseAmplitude > 0.f && shape.noiseFrequency > 0.f) {
		const float frequency = shape.noiseFrequency / std::numbers::pi_v<float>;
		// Offset from the detail noise, so that the bumps do not follow the relief.
		constexpr float offset = 37.17f;
		factor +=
				static_cast<double>(shape.noiseAmplitude) *
				static_cast<double>(m_noise.fbm(static_cast<float>(iDirection.x()) * frequency + offset,
												static_cast<float>(iDirection.y()) * frequency + offset,
												static_cast<float>(iDirection.z()) * frequency + offset, 4, 2.f, 0.5f));
	}
	return m_settings.radius * std::max(factor, 0.01);
}

namespace {

// The lowest and highest height values the landforms and the stamps add together, a flattened level counting whole.
auto landformRange(const PlanetSettings& iSettings) -> std::pair<float, float> {
	std::pair<float, float> range{0.f, 0.f};
	for (const auto& landform: iSettings.landforms) {
		range.first += std::min(landform.height, 0.f);
		range.second += std::max(landform.height, 0.f);
	}
	if (iSettings.heightScale <= 0.f)
		return range;
	for (const auto& stamp: iSettings.stamps) {
		const float shift = stamp.height / iSettings.heightScale;
		switch (stamp.kind) {
			case PlanetStampKind::Flatten:
				range.first = std::min(range.first, iSettings.seaLevel + shift - 1.f);
				range.second = std::max(range.second, iSettings.seaLevel + shift);
				break;
			case PlanetStampKind::Raise:
				range.second += std::max(shift, 0.f);
				range.first += std::min(shift, 0.f);
				break;
			case PlanetStampKind::Dig:
				range.first -= std::max(shift, 0.f);
				range.second -= std::min(shift, 0.f);
				break;
		}
	}
	return range;
}

}// namespace

auto PlanetSurface::getMinSurfaceRadius() const -> double {
	// A seabed and the river beds put the ground below the sea surface.
	float carve = 0.f;
	for (const auto& river: m_riverCaps) carve = std::max(carve, river.depth);
	for (const auto& lake: m_lakes) carve = std::max(carve, lake.depth);
	return m_minBase +
		   std::min(0.0, getHeightOf(-m_settings.detailAmplitude - carve + landformRange(m_settings).first));
}

auto PlanetSurface::findNearest(const River& iRiver, const math::vec3d& iDirection) const -> std::optional<Nearest> {
	if (iDirection * iRiver.centre < iRiver.reach)
		return std::nullopt;
	// Chord distance to the nearest segment: the arc on the scale of a river bed.
	double nearest = std::numeric_limits<double>::max();
	math::vec3d along{0.0, 0.0, 0.0};
	for (const auto& run: iRiver.runs) {
		if ((iDirection - run.centre).normSq() > run.reachSq)
			continue;
		nearest = std::min(nearest, (iDirection - iRiver.points[run.first]).normSq());
		for (size_t index = run.first + 1; index <= run.last; ++index) {
			const math::vec3d& start = iRiver.points[index - 1];
			const math::vec3d segment = iRiver.points[index] - start;
			const double lengthSq = segment.normSq();
			const double t = lengthSq > 0.0 ? std::clamp(((iDirection - start) * segment) / lengthSq, 0.0, 1.0) : 0.0;
			if (const double distance = (iDirection - (start + segment * t)).normSq(); distance <= nearest) {
				nearest = distance;
				along = segment;
			}
		}
	}
	if (nearest >= std::numeric_limits<double>::max())
		return std::nullopt;
	double distance = std::sqrt(nearest);
	if (iRiver.shoreNoise > 0.0) {
		const auto x = static_cast<float>(iDirection.x()) * iRiver.shoreFrequency;
		const auto y = static_cast<float>(iDirection.y()) * iRiver.shoreFrequency;
		const auto z = static_cast<float>(iDirection.z()) * iRiver.shoreFrequency;
		distance = std::max(distance + iRiver.shoreNoise * static_cast<double>(std::clamp(
																   m_noise.fbm(x, y, z, 3, 2.f, 0.5f), -1.f, 1.f)),
							0.0);
	}
	return Nearest{.distance = distance, .along = along};
}

auto PlanetSurface::sampleRivers(const math::vec3d& iDirection) const -> RiverSample {
	RiverSample sample;
	for (const auto& river: m_riverCaps) {
		const auto nearest = findNearest(river, iDirection);
		if (!nearest)
			continue;
		const auto weight =
				static_cast<float>(fallOff(river.halfWidth, river.halfWidth + river.falloff, nearest->distance));
		const float carve = river.depth * weight;
		if (carve <= sample.carve)
			continue;
		sample = {.carve = carve, .weight = weight, .liquid = river.liquid, .fill = river.fill};
		const math::vec3d along = nearest->along - iDirection * (nearest->along * iDirection);
		if (const double length = along.norm(); length > 0.0)
			sample.current = toFloat(along * (static_cast<double>(weight) / length));
	}
	return sample;
}

auto PlanetSurface::sampleLake(const math::vec3d& iDirection) const -> LakeSample {
	LakeSample sample;
	for (const auto& lake: m_lakes) {
		const auto nearest = findNearest(lake, iDirection);
		if (!nearest)
			continue;
		if (const auto weight =
					static_cast<float>(fallOff(lake.halfWidth, lake.halfWidth + lake.falloff, nearest->distance));
			weight > sample.weight)
			sample = {.weight = weight,
					  .level = lake.level,
					  .bed = lake.level - lake.depth * lake.fill,
					  .liquid = lake.liquid};
	}
	return sample;
}

auto PlanetSurface::hasLiquidMeshes() const -> bool {
	if (m_settings.seabed && m_settings.ocean && m_settings.hasSea())
		return true;
	const auto filled = [](const River& iRiver) -> bool { return iRiver.liquid >= 0; };
	return std::ranges::any_of(m_riverCaps, filled) || std::ranges::any_of(m_lakes, filled);
}

namespace {

// The banks rise at least to the liquid at half the weight, then dip to the bed; the bed of a river mouth is not raised.
auto digLake(const PlanetSurface::LakeSample& iLake, const float iGround, const float iRiverWeight) -> float {
	const float bank = std::lerp(std::max(iGround, iLake.level), iGround, iRiverWeight);
	return iLake.weight < 0.5f ? std::lerp(iGround, bank, iLake.weight * 2.f)
							   : std::lerp(bank, std::min(bank, iLake.bed), iLake.weight * 2.f - 1.f);
}

}// namespace

auto PlanetSurface::getGroundValue(const math::vec3d& iDirection) const -> float {
	float value = m_heights.sample(iDirection);
	for (const auto& landform: m_settings.landforms) value += landform.height * landform.getPresence(iDirection);
	if (m_settings.detailAmplitude > 0.f && m_settings.detailFrequency > 0.f) {
		const float frequency = m_settings.detailFrequency / std::numbers::pi_v<float>;
		float detail = m_settings.detailAmplitude * m_noise.fbm(static_cast<float>(iDirection.x()) * frequency,
																static_cast<float>(iDirection.y()) * frequency,
																static_cast<float>(iDirection.z()) * frequency,
																m_settings.detailOctaves, m_settings.detailLacunarity,
																m_settings.detailGain);
		if (m_settings.detailMask > 0.f)
			detail *= 1.f - m_settings.detailMask * (1.f - std::clamp(value, 0.f, 1.f));
		value += detail;
	}
	return value;
}

auto PlanetSurface::getValue(const math::vec3d& iDirection) const -> float {
	float value = getGroundValue(iDirection);
	float riverWeight = 0.f;
	if (!m_riverCaps.empty()) {
		const auto river = sampleRivers(iDirection);
		value -= river.carve;
		riverWeight = river.weight;
	}
	if (!m_lakes.empty())
		if (const auto lake = sampleLake(iDirection); lake.weight > 0.f)
			value = digLake(lake, value, riverWeight);
	if (!m_settings.stamps.empty() && m_settings.heightScale > 0.f) {
		const double radius = m_settings.radius;
		for (const auto& stamp: m_settings.stamps) {
			const float presence = stamp.getPresence(iDirection, radius);
			if (presence <= 0.f)
				continue;
			const float shift = stamp.height / m_settings.heightScale;
			switch (stamp.kind) {
				case PlanetStampKind::Flatten:
					value += (m_settings.seaLevel + shift - value) * presence;
					break;
				case PlanetStampKind::Raise:
					value += shift * presence;
					break;
				case PlanetStampKind::Dig:
					value -= shift * presence;
					break;
			}
		}
	}
	return value;
}

auto PlanetSurface::getMicroRelief(const math::vec3d& iDirection) const -> double {
	if (m_settings.microAmplitude <= 0.f)
		return 0.0;
	// Wrapped on the period of the noise, so the far-away coordinates of a large planet keep their float precision.
	constexpr double period = 256.0;
	const double cycles = m_settings.radius / static_cast<double>(m_settings.microWavelength);
	const auto wrapped = [cycles](const double iAxis) -> float {
		const double cell = std::fmod(iAxis * cycles, period);
		return static_cast<float>(cell < 0.0 ? cell + period : cell);
	};
	constexpr float offset = 91.3f;
	return static_cast<double>(m_settings.microAmplitude) *
		   static_cast<double>(m_noise.fbm(wrapped(iDirection.x()) + offset, wrapped(iDirection.y()) + offset,
										   wrapped(iDirection.z()) + offset, 2, 2.f, 0.5f));
}

auto PlanetSurface::getHeightOf(const float iValue) const -> double {
	if (m_settings.seabed || !m_settings.hasSea())
		return static_cast<double>((iValue - m_settings.seaLevel) * m_settings.heightScale);
	return static_cast<double>(std::max(iValue - m_settings.seaLevel, 0.f) * m_settings.heightScale);
}

auto PlanetSurface::getSurfaceRadius(const math::vec3d& iDirection) const -> double {
	return getBaseRadius(iDirection) + getHeightOf(getValue(iDirection));
}

auto PlanetSurface::getGroundNormal(const math::vec3d& iDirection) const -> math::vec3d {
	constexpr double spacing = 0.5;
	const math::vec3d helper = std::abs(iDirection.y()) < 0.9 ? math::vec3d{0.0, 1.0, 0.0} : math::vec3d{1.0, 0.0, 0.0};
	const math::vec3d first = (helper ^ iDirection).normalized();
	const math::vec3d second = iDirection ^ first;
	const double angle = spacing / m_settings.radius;
	const auto groundAt = [this, &iDirection, angle](const math::vec3d& iTangent, const double iSign) -> math::vec3d {
		const math::vec3d direction = (iDirection + iTangent * (angle * iSign)).normalized();
		return direction * getSurfaceRadius(direction);
	};
	math::vec3d normal =
			(groundAt(first, 1.0) - groundAt(first, -1.0)) ^ (groundAt(second, 1.0) - groundAt(second, -1.0));
	if (normal * iDirection < 0.0)
		normal = normal * -1.0;
	const double length = normal.norm();
	return length > 0.0 ? normal * (1.0 / length) : iDirection;
}

auto PlanetSurface::getMaxSurfaceRadius() const -> double {
	// The detail noise stays within its amplitude around the map value, which stays within [0, 1].
	return m_maxBase + getHeightOf(1.f + m_settings.detailAmplitude + landformRange(m_settings).second);
}

auto PlanetChunkKey::packed() const -> uint64_t {
	constexpr uint64_t mask = (uint64_t{1} << 28u) - 1;
	return static_cast<uint64_t>(face & 7u) << 61u | static_cast<uint64_t>(level & 31u) << 56u | (x & mask) << 28u |
		   (y & mask);
}

auto PlanetChunkKey::getParent() const -> PlanetChunkKey {
	if (level == 0)
		return *this;
	return {.face = face, .level = static_cast<uint8_t>(level - 1), .x = x / 2, .y = y / 2};
}

auto cubeToSphere(const uint8_t iFace, const double iU, const double iV) -> math::vec3d {
	const auto& [normal, right, up] = g_faces[iFace % g_planetFaces];
	const math::vec3d cube = normal + right * iU + up * iV;
	const double x2 = cube.x() * cube.x();
	const double y2 = cube.y() * cube.y();
	const double z2 = cube.z() * cube.z();
	const math::vec3d sphere{cube.x() * std::sqrt(std::max(0.0, 1.0 - y2 / 2.0 - z2 / 2.0 + y2 * z2 / 3.0)),
							 cube.y() * std::sqrt(std::max(0.0, 1.0 - x2 / 2.0 - z2 / 2.0 + x2 * z2 / 3.0)),
							 cube.z() * std::sqrt(std::max(0.0, 1.0 - x2 / 2.0 - y2 / 2.0 + x2 * y2 / 3.0))};
	const double length = sphere.norm();
	return length > 0.0 ? sphere * (1.0 / length) : normal;
}

auto sphereToCube(const math::vec3d& iDirection) -> PlanetFacePoint {
	const double length = iDirection.norm();
	const math::vec3d direction = length > 0.0 ? iDirection * (1.0 / length) : math::vec3d{1.0, 0.0, 0.0};
	const double ax = std::abs(direction.x());
	const double ay = std::abs(direction.y());
	const double az = std::abs(direction.z());
	uint8_t face = 0;
	if (ax >= ay && ax >= az)
		face = direction.x() >= 0.0 ? 0 : 1;
	else if (ay >= az)
		face = direction.y() >= 0.0 ? 2 : 3;
	else
		face = direction.z() >= 0.0 ? 4 : 5;
	const auto& [normal, right, up] = g_faces[face];
	const double along = direction * normal;
	// The gnomonic projection starts the iterations close to the spherified cube point.
	double u = std::clamp((direction * right) / along, -1.0, 1.0);
	double v = std::clamp((direction * up) / along, -1.0, 1.0);
	constexpr double step = 1e-7;
	constexpr uint32_t iterations = 6;
	for (uint32_t iteration = 0; iteration < iterations; ++iteration) {
		const math::vec3d point = cubeToSphere(face, u, v);
		const math::vec3d error = direction - point;
		const math::vec3d du = (cubeToSphere(face, u + step, v) - point) * (1.0 / step);
		const math::vec3d dv = (cubeToSphere(face, u, v + step) - point) * (1.0 / step);
		const double a = du * du;
		const double b = du * dv;
		const double c = dv * dv;
		const double determinant = a * c - b * b;
		if (!(std::abs(determinant) > 0.0))
			break;
		const double eu = du * error;
		const double ev = dv * error;
		u = std::clamp(u + (c * eu - b * ev) / determinant, -1.0, 1.0);
		v = std::clamp(v + (a * ev - b * eu) / determinant, -1.0, 1.0);
	}
	return {.face = face, .u = u, .v = v};
}

auto getChunkDirection(const PlanetChunkKey& iKey) -> math::vec3d {
	const auto [u0, v0, u1, v1] = chunkRect(iKey);
	return cubeToSphere(iKey.face, (u0 + u1) * 0.5, (v0 + v1) * 0.5);
}

auto getChunkSize(const PlanetChunkKey& iKey, const double iRadius) -> double {
	return iRadius * std::numbers::pi / 2.0 / std::ldexp(1.0, iKey.level);
}

void selectPlanetChunks(const PlanetSettings& iSettings, const math::vec3d& iEye,
						std::vector<PlanetChunkKey>& oLeaves) {
	OWL_PROFILE_FUNCTION()

	oLeaves.clear();
	const auto settings = iSettings.clamped();
	const ShapeBounds bounds{.low = settings.radius, .high = settings.radius, .surface = nullptr};
	for (uint8_t face = 0; face < g_planetFaces; ++face)
		selectNode(settings, bounds, iEye, {.face = face, .level = 0, .x = 0, .y = 0}, oLeaves);
}

auto biasPlanetDetail(const PlanetSettings& iSettings, const float iLodBias) -> PlanetSettings {
	PlanetSettings biased = iSettings;
	if (!std::isfinite(iLodBias))
		return biased;
	biased.lodFactor = std::max(iSettings.lodFactor * std::exp2(-iLodBias), 0.25f);
	const auto level = static_cast<int64_t>(iSettings.maxLevel) - static_cast<int64_t>(std::lround(iLodBias));
	biased.maxLevel = static_cast<uint32_t>(std::clamp<int64_t>(level, 0, g_planetMaxLevel));
	return biased;
}

void selectPlanetChunks(const PlanetSurface& iSurface, const math::vec3d& iEye, std::vector<PlanetChunkKey>& oLeaves,
						const float iLodBias) {
	OWL_PROFILE_FUNCTION()

	oLeaves.clear();
	const auto settings = biasPlanetDetail(iSurface.getSettings(), iLodBias);
	const bool sphere = settings.shape.isSphere();
	const ShapeBounds bounds{.low = iSurface.getMinBaseRadius(),
							 .high = iSurface.getMaxBaseRadius(),
							 .surface = sphere ? nullptr : &iSurface};
	for (uint8_t face = 0; face < g_planetFaces; ++face)
		selectNode(settings, bounds, iEye, {.face = face, .level = 0, .x = 0, .y = 0}, oLeaves);
}

namespace {

// A vertex of the liquid surfaces of a chunk.
struct LiquidPoint {
	double radius = 0.0;
	float depth = 0.f;
	int32_t liquid = -1;
	bool sea = false;
	math::vec3 current{0.f, 0.f, 0.f};
};

// The liquid of each vertex of a chunk grid (seabed sea, filled rivers); empty when the chunk is dry.
auto sampleLiquidGrid(const PlanetSurface& iSurface, const std::span<const math::vec3d> iPoints,
					  const std::span<const float> iValues, const uint32_t iPadded) -> std::vector<LiquidPoint> {
	const auto& settings = iSurface.getSettings();
	const uint32_t side = settings.chunkResolution + 1;
	const bool sea = settings.seabed && settings.ocean && settings.hasSea();
	const int32_t seaIndex = std::max(settings.findLiquid(settings.seaLiquid), 0);
	std::vector<LiquidPoint> grid(static_cast<size_t>(side) * side);
	bool anyWet = false;
	for (uint32_t j = 0; j < side; ++j) {
		for (uint32_t i = 0; i < side; ++i) {
			const size_t padded = static_cast<size_t>(j + 1) * iPadded + i + 1;
			const double ground = iPoints[padded].norm();
			const float value = iValues[padded];
			auto& point = grid[static_cast<size_t>(j) * side + i];
			point.radius = ground;
			// The sea lies on the base shape.
			const math::vec3d direction = iPoints[padded] * (1.0 / ground);
			const double base = iSurface.getBaseRadius(direction);
			if (sea && value < settings.seaLevel) {
				point = {.radius = base, .depth = static_cast<float>(base - ground), .liquid = seaIndex, .sea = true};
			} else if (const auto lake = iSurface.sampleLake(direction);
					   lake.liquid >= 0 && lake.weight > 0.5f && value < lake.level && lake.level > settings.seaLevel) {
				const double surface = base + iSurface.getHeightOf(lake.level);
				point = {.radius = surface, .depth = static_cast<float>(surface - ground), .liquid = lake.liquid};
			} else if (const auto river = iSurface.sampleRivers(direction);
					   river.liquid >= 0 && river.weight > 0.02f &&
					   value + river.carve * river.fill > settings.seaLevel) {
				const double surface = base + iSurface.getHeightOf(value + river.carve * river.fill);
				point = {.radius = surface,
						 .depth = static_cast<float>(surface - ground),
						 .liquid = river.liquid,
						 .sea = false,
						 .current = river.current};
			}
			anyWet = anyWet || point.liquid >= 0;
		}
	}
	if (!anyWet)
		grid.clear();
	return grid;
}

// A dry vertex takes the liquid of a wet neighbour, at the sea radius next to the sea.
auto extendLiquidToShore(const PlanetSurface& iSurface, const std::vector<LiquidPoint>& iGrid,
						 const std::span<const math::vec3d> iPoints, const uint32_t iPadded, const uint32_t iSide)
		-> std::vector<LiquidPoint> {
	std::vector<LiquidPoint> dry(iGrid.size());
	for (uint32_t j = 0; j < iSide; ++j) {
		for (uint32_t i = 0; i < iSide; ++i) {
			const auto& point = iGrid[static_cast<size_t>(j) * iSide + i];
			auto& out = dry[static_cast<size_t>(j) * iSide + i];
			out = point;
			if (point.liquid >= 0)
				continue;
			for (const auto& [di, dj]: {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1},
										std::pair{-1, -1}, std::pair{1, 1}, std::pair{1, -1}, std::pair{-1, 1}}) {
				const int64_t ni = static_cast<int64_t>(i) + di;
				const int64_t nj = static_cast<int64_t>(j) + dj;
				if (ni < 0 || nj < 0 || ni >= iSide || nj >= iSide)
					continue;
				const auto& neighbour = iGrid[static_cast<size_t>(nj) * iSide + static_cast<size_t>(ni)];
				if (neighbour.liquid < 0)
					continue;
				// At the level of the liquid, its depth negative under the ground: the shader cuts the shore there.
				const double level =
						neighbour.sea ? iSurface.getBaseRadius(
												iPoints[static_cast<size_t>(j + 1) * iPadded + i + 1].normalized())
									  : neighbour.radius;
				if (out.liquid < 0 || level > out.radius) {
					out.liquid = neighbour.liquid;
					out.current = neighbour.current;
					out.depth = static_cast<float>(level - point.radius);
					out.radius = level;
				}
				if (neighbour.sea)
					break;
			}
		}
	}
	return dry;
}

// The smallest depth of a grid the sea of a spherical planet covers whole, -1 for any other.
auto getOpenSeaDepth(const PlanetSettings& iSettings, const std::span<const LiquidPoint> iGrid) -> float {
	if (!iSettings.shape.isSphere() || !std::ranges::all_of(iGrid, &LiquidPoint::sea))
		return -1.f;
	return std::ranges::min(iGrid, {}, &LiquidPoint::depth).depth;
}

// Liquid surfaces of a chunk grid, the current of the liquid as a tilt of their normals; a dry vertex by the liquid has a negative depth, so the shore is cut at zero.
void buildLiquidSurfaces(const PlanetSurface& iSurface, PlanetChunkMesh& ioMesh,
						 const std::span<const math::vec3d> iPoints, const std::span<const float> iValues,
						 const uint32_t iPadded) {
	auto grid = sampleLiquidGrid(iSurface, iPoints, iValues, iPadded);
	if (grid.empty())
		return;
	const uint32_t res = iSurface.getSettings().chunkResolution;
	const uint32_t side = res + 1;
	if (side == 0)// The largest resolution wraps around: no grid to cut.
		return;
	ioMesh.openSeaDepth = getOpenSeaDepth(iSurface.getSettings(), grid);
	const auto at = [&grid, side](const uint32_t iI, const uint32_t iJ) -> LiquidPoint& {
		return grid[static_cast<size_t>(iJ) * side + iI];
	};
	const auto dry = extendLiquidToShore(iSurface, grid, iPoints, iPadded, side);
	const auto wet = [&at](const uint32_t iI, const uint32_t iJ) -> bool { return at(iI, iJ).liquid >= 0; };
	// Only the vertices of the wet cells are kept, in the order the triangles meet them.
	std::vector<uint32_t> remap(dry.size(), std::numeric_limits<uint32_t>::max());
	const auto vertexOf = [&](const uint32_t iGrid) -> uint32_t {
		if (remap[iGrid] != std::numeric_limits<uint32_t>::max())
			return remap[iGrid];
		const auto& point = dry[iGrid];
		const uint32_t i = iGrid % side;
		const uint32_t j = iGrid / side;
		const math::vec3d direction = iPoints[static_cast<size_t>(j + 1) * iPadded + i + 1].normalized();
		remap[iGrid] = static_cast<uint32_t>(ioMesh.liquidVertices.size());
		ioMesh.liquidVertices.push_back({.position = toFloat(direction * point.radius - ioMesh.center),
										 .normal = (toFloat(direction) + point.current * 0.5f).normalized(),
										 .uv = {point.depth, static_cast<float>(std::max(point.liquid, 0))},
										 .textureIndex = 1,
										 .tileRect = {0.f, 0.f, 1.f, 1.f},
										 .ao = 1.f});
		return remap[iGrid];
	};
	const auto triangle = [&](const uint32_t iA, const uint32_t iB, const uint32_t iC) -> void {
		ioMesh.liquidIndices.insert(ioMesh.liquidIndices.end(), {vertexOf(iA), vertexOf(iB), vertexOf(iC)});
	};
	for (uint32_t j = 0; j < res; ++j) {
		for (uint32_t i = 0; i < res; ++i) {
			const uint32_t a = j * side + i;
			const uint32_t b = a + 1;
			const uint32_t c = a + side + 1;
			const uint32_t d = a + side;
			if (wet(i, j) || wet(i + 1, j) || wet(i + 1, j + 1))
				triangle(a, b, c);
			if (wet(i, j) || wet(i + 1, j + 1) || wet(i, j + 1))
				triangle(a, c, d);
		}
	}
}

// Weight of the micro relief on quads of a size: 0 above half its wavelength, then 1 two levels finer.
auto microWeight(const PlanetSettings& iSettings, const double iQuadSize) -> double {
	if (iSettings.microAmplitude <= 0.f || iQuadSize <= 0.0)
		return 0.0;
	return std::clamp(std::log2(static_cast<double>(iSettings.microWavelength) * 0.5 / iQuadSize) * 0.5, 0.0, 1.0);
}

}// namespace

auto buildPlanetChunk(const PlanetSurface& iSurface, const PlanetChunkKey& iKey) -> PlanetChunkMesh {
	const auto& settings = iSurface.getSettings();
	const uint32_t res = settings.chunkResolution;
	const uint32_t side = res + 1;
	const bool morphs = settings.geomorphRange > 0.f && iKey.level > 0;
	// A geomorphing chunk samples two cells more on every side, for the normals of its parent at the border.
	const uint32_t pad = morphs ? 2 : 1;
	const uint32_t padded = side + 2 * pad;
	const auto [u0, v0, u1, v1] = chunkRect(iKey);
	const double du = (u1 - u0) / static_cast<double>(res);
	const double dv = (v1 - v0) / static_cast<double>(res);
	PlanetChunkMesh mesh;
	mesh.key = iKey;
	mesh.center = getChunkDirection(iKey) * settings.radius;
	// Ground points on a grid wider than the chunk on every side, for the normals of the border vertices.
	std::vector<math::vec3d> points(static_cast<size_t>(padded) * padded);
	std::vector<float> values(points.size());
	double low = std::numeric_limits<double>::max();
	double high = 0.0;
	for (uint32_t j = 0; j < padded; ++j) {
		for (uint32_t i = 0; i < padded; ++i) {
			const math::vec3d direction =
					cubeToSphere(iKey.face, u0 + du * (static_cast<double>(i) - static_cast<double>(pad)),
								 v0 + dv * (static_cast<double>(j) - static_cast<double>(pad)));
			const size_t index = static_cast<size_t>(j) * padded + i;
			values[index] = iSurface.getValue(direction);
			const double radius = iSurface.getBaseRadius(direction) + iSurface.getHeightOf(values[index]);
			points[index] = direction * radius;
			if (i >= pad && j >= pad && i < pad + side && j < pad + side) {
				low = std::min(low, radius);
				high = std::max(high, radius);
			}
		}
	}
	const double size = getChunkSize(iKey, settings.radius);
	// The micro relief, on the drawn ground only: the chunk and its parent each at the weight of their quad size.
	std::vector<math::vec3d> drawn;
	std::vector<math::vec3d> parentDrawn;
	if (const double own = microWeight(settings, size / static_cast<double>(res)); own > 0.0) {
		const double parentWeight = morphs ? microWeight(settings, 2.0 * size / static_cast<double>(res)) : own;
		drawn.resize(points.size());
		parentDrawn.resize(points.size());
		for (size_t index = 0; index < points.size(); ++index) {
			const math::vec3d up = points[index].normalized();
			const double relief = iSurface.getMicroRelief(up);
			drawn[index] = points[index] + up * (relief * own);
			parentDrawn[index] = points[index] + up * (relief * parentWeight);
		}
		low -= static_cast<double>(settings.microAmplitude) * own;
		high += static_cast<double>(settings.microAmplitude) * own;
	}
	const std::vector<math::vec3d>& ground = drawn.empty() ? points : drawn;
	const std::vector<math::vec3d>& parentGround = parentDrawn.empty() ? points : parentDrawn;
	mesh.radiusRange = {low, high};
	const double skirt = std::max(size * 0.08, 0.5) + static_cast<double>(settings.heightScale) * 0.05;
	mesh.vertices.reserve(static_cast<size_t>(side) * side + size_t{4} * side);
	// Offset of the chunk grid in the grid of its parent, whose vertices are every other one of the children.
	const uint32_t offsetX = (iKey.x & 1u) * res;
	const uint32_t offsetY = (iKey.y & 1u) * res;
	const auto at = [&](const uint32_t iX, const uint32_t iY) -> const math::vec3d& {
		return ground[static_cast<size_t>(iY) * padded + iX];
	};
	const auto parentAt = [&](const uint32_t iX, const uint32_t iY) -> const math::vec3d& {
		return parentGround[static_cast<size_t>(iY) * padded + iX];
	};
	const auto valueAt = [&](const uint32_t iX, const uint32_t iY) -> float {
		return std::clamp(values[static_cast<size_t>(iY) * padded + iX], 0.f, 1.f);
	};
	// The normal of the parent at one of its vertices, from its neighbours two cells away.
	const auto parentNormalAt = [&](const uint32_t iX, const uint32_t iY) -> math::vec3d {
		return ((parentAt(iX + 2, iY) - parentAt(iX - 2, iY)) ^ (parentAt(iX, iY + 2) - parentAt(iX, iY - 2)))
				.normalized();
	};
	const auto vertexAt = [&](const uint32_t iI, const uint32_t iJ, const double iDrop) -> Mesh3DVertex {
		const uint32_t pi = iI + pad;
		const uint32_t pj = iJ + pad;
		const math::vec3d normal = ((at(pi + 1, pj) - at(pi - 1, pj)) ^ (at(pi, pj + 1) - at(pi, pj - 1))).normalized();
		const math::vec3d& point = at(pi, pj);
		const math::vec3d position = iDrop > 0.0 ? point - point.normalized() * iDrop : point;
		Mesh3DVertex vertex{.position = toFloat(position - mesh.center),
							.normal = toFloat(normal),
							.uv = {valueAt(pi, pj), 0.5f},
							.textureIndex = 1,
							.tileRect = {0.f, 0.f, 1.f, 1.f},
							.ao = 1.f};
		if (morphs) {
			// The parent surface there: its vertex, the middle of its edge, or the middle of its quad diagonal.
			const uint32_t oddX = (iI + offsetX) & 1u;
			const uint32_t oddY = (iJ + offsetY) & 1u;
			const math::vec3d parent = (parentAt(pi - oddX, pj - oddY) + parentAt(pi + oddX, pj + oddY)) * 0.5;
			vertex.uv.y() = static_cast<float>(parent.norm() - point.norm());
			// The shading of the parent there: its normal and its height value, carried in place of the sub-rect.
			const math::vec3d parentNormal =
					(parentNormalAt(pi - oddX, pj - oddY) + parentNormalAt(pi + oddX, pj + oddY)).normalized();
			const float parentValue = (valueAt(pi - oddX, pj - oddY) + valueAt(pi + oddX, pj + oddY)) * 0.5f;
			const math::vec3 packedNormal = toFloat(parentNormal);
			vertex.tileRect = {packedNormal.x(), packedNormal.y(), packedNormal.z(), parentValue};
		}
		return vertex;
	};
	for (uint32_t j = 0; j < side; ++j)
		for (uint32_t i = 0; i < side; ++i) mesh.vertices.push_back(vertexAt(i, j, 0.0));
	mesh.indices.reserve(size_t{6} * res * res + size_t{24} * res);
	const auto grid = [side](const uint32_t iI, const uint32_t iJ) -> uint32_t { return iJ * side + iI; };
	for (uint32_t j = 0; j < res; ++j) {
		for (uint32_t i = 0; i < res; ++i) {
			const uint32_t a = grid(i, j);
			const uint32_t b = grid(i + 1, j);
			const uint32_t c = grid(i + 1, j + 1);
			const uint32_t d = grid(i, j + 1);
			mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
		}
	}
	// Skirts: each edge walked counter-clockwise around the chunk, its copy dropped below it.
	const std::array<std::pair<math::vec2ui, math::vec2i>, 4> edges{
			std::pair{math::vec2ui{0, 0}, math::vec2i{1, 0}}, std::pair{math::vec2ui{res, 0}, math::vec2i{0, 1}},
			std::pair{math::vec2ui{res, res}, math::vec2i{-1, 0}}, std::pair{math::vec2ui{0, res}, math::vec2i{0, -1}}};
	for (const auto& [start, step]: edges) {
		const auto first = static_cast<uint32_t>(mesh.vertices.size());
		for (uint32_t k = 0; k < side; ++k) {
			const auto i = static_cast<uint32_t>(static_cast<int32_t>(start.x()) + step.x() * static_cast<int32_t>(k));
			const auto j = static_cast<uint32_t>(static_cast<int32_t>(start.y()) + step.y() * static_cast<int32_t>(k));
			mesh.vertices.push_back(vertexAt(i, j, skirt));
		}
		for (uint32_t k = 0; k < res; ++k) {
			const auto edgeAt = [&](const uint32_t iK) -> uint32_t {
				const auto i =
						static_cast<uint32_t>(static_cast<int32_t>(start.x()) + step.x() * static_cast<int32_t>(iK));
				const auto j =
						static_cast<uint32_t>(static_cast<int32_t>(start.y()) + step.y() * static_cast<int32_t>(iK));
				return grid(i, j);
			};
			const uint32_t top0 = edgeAt(k);
			const uint32_t top1 = edgeAt(k + 1);
			const uint32_t bottom0 = first + k;
			const uint32_t bottom1 = first + k + 1;
			mesh.indices.insert(mesh.indices.end(), {top0, bottom0, bottom1, top0, bottom1, top1});
		}
	}
	if (iSurface.hasLiquidMeshes())
		buildLiquidSurfaces(iSurface, mesh,
							std::span<const math::vec3d>{points}.subspan(size_t{pad - 1} * (padded + 1)),
							std::span<const float>{values}.subspan(size_t{pad - 1} * (padded + 1)), padded);
	float extent = 0.f;
	for (const auto* vertices: {&mesh.vertices, &mesh.liquidVertices})
		for (const auto& vertex: *vertices) extent = std::max(extent, vertex.position.normSq());
	// The geomorph moves a vertex toward its parent surface by at most the relief the chunk spans.
	mesh.extent = static_cast<double>(std::sqrt(extent)) + (mesh.radiusRange.y() - mesh.radiusRange.x());
	return mesh;
}

auto buildPlanetSeaPatch(const uint32_t iResolution, std::vector<uint32_t>& oIndices) -> std::vector<Mesh3DVertex> {
	const uint32_t side = iResolution + 1;
	const auto coordinate = [iResolution](const uint32_t iIndex) -> float {
		return -1.f + 2.f * static_cast<float>(iIndex) / static_cast<float>(std::max(iResolution, 1u));
	};
	std::vector<Mesh3DVertex> vertices;
	vertices.reserve(size_t{side} * side);
	oIndices.clear();
	oIndices.reserve(size_t{6} * iResolution * iResolution);
	for (uint32_t j = 0; j < side; ++j)
		for (uint32_t i = 0; i < side; ++i)
			vertices.push_back({.position = {coordinate(i), coordinate(j), 0.f},
								.normal = {0.f, 0.f, 1.f},
								.uv = {0.f, 0.f},
								.textureIndex = 1,
								.tileRect = {0.f, 0.f, 1.f, 1.f},
								.ao = 1.f});
	for (uint32_t j = 0; j < iResolution; ++j) {
		for (uint32_t i = 0; i < iResolution; ++i) {
			const uint32_t a = j * side + i;
			oIndices.insert(oIndices.end(), {a, a + 1, a + side + 1, a, a + side + 1, a + side});
		}
	}
	return vertices;
}

auto getPlanetSeaPatch(const PlanetChunkKey& iKey, const uint32_t iLiquid) -> math::vec4 {
	const auto [u0, v0, u1, v1] = chunkRect(iKey);
	return {static_cast<float>((u0 + u1) * 0.5), static_cast<float>((v0 + v1) * 0.5),
			static_cast<float>((u1 - u0) * 0.5),
			static_cast<float>(uint32_t{iKey.face} + uint32_t{g_planetFaces} * iLiquid)};
}

auto isPlanetChunkInView(const math::Frustum& iFrustum, const math::vec3d& iCentre, const double iRadius) -> bool {
	// Widened for the single precision of a far chunk.
	const double radius = iRadius * 1.01 + 1.0 + iCentre.norm() * 1e-6;
	const math::vec3 low{static_cast<float>(iCentre.x() - radius), static_cast<float>(iCentre.y() - radius),
						 static_cast<float>(iCentre.z() - radius)};
	const math::vec3 high{static_cast<float>(iCentre.x() + radius), static_cast<float>(iCentre.y() + radius),
						  static_cast<float>(iCentre.z() + radius)};
	return iFrustum.intersects(math::box3f{low, high});
}

auto buildPlanetColorRamp(const PlanetSettings& iSettings, const uint32_t iWidth) -> std::vector<uint32_t> {
	const auto settings = iSettings.clamped();
	std::vector<uint32_t> texels(iWidth);
	const float sea = settings.seaLevel;
	const math::vec3& seaColor = settings.getSeaLiquid().deepColor;
	for (uint32_t index = 0; index < iWidth; ++index) {
		const float value = iWidth > 1 ? static_cast<float>(index) / static_cast<float>(iWidth - 1) : 0.f;
		math::vec3 color;
		if (value < sea && settings.hasSea()) {
			color = lerp(seaColor * 0.45f, seaColor, sea > 0.f ? value / sea : 1.f);
		} else {
			const float land = sea < 1.f ? std::max((value - sea) / (1.f - sea), 0.f) : 0.f;
			if (land < 0.55f)
				color = lerp(settings.lowColor, settings.highColor, land / 0.55f);
			else if (land < 0.8f)
				color = settings.highColor;
			else
				color = lerp(settings.highColor, settings.peakColor, (land - 0.8f) / 0.12f);
		}
		texels[index] = packColor(color);
	}
	return texels;
}

namespace {

// Hermite ramp from 0 at `iFrom` to 1 at `iTo`; a step when the range is empty.
auto rampBetween(const float iFrom, const float iTo, const float iValue) -> float {
	if (iTo <= iFrom)
		return iValue >= iFrom ? 1.f : 0.f;
	const float t = std::clamp((iValue - iFrom) / (iTo - iFrom), 0.f, 1.f);
	return t * t * (3.f - 2.f * t);
}

}// namespace

auto getPlanetBandPresence(const float iValue, const float iMin, const float iMax, const float iBlend) -> float {
	if (!(iBlend > 0.f))
		return iValue >= iMin && iValue <= iMax ? 1.f : 0.f;
	const float rise = rampBetween(iMin - iBlend, iMin, iValue);
	const float fall = rampBetween(iMax, iMax + iBlend, iValue);
	return rise * (1.f - fall);
}

namespace {

// The facing of a point for a layer: the cosine between its up and the facing axis of the layer.
auto facingOf(const PlanetLayer& iLayer, const math::vec3& iUp) -> float {
	const float length = iLayer.facingAxis.norm();
	if (!(length > 1e-6f))
		return 1.f;
	return std::clamp((iLayer.facingAxis * iUp) / length, -1.f, 1.f);
}

}// namespace

auto computePlanetLayerWeights(const PlanetSettings& iSettings, const PlanetLayerInput& iInput) -> PlanetLayerWeights {
	PlanetLayerWeights weights;
	if (iInput.altitude <= 0.f && iSettings.hasSea()) {
		weights.sea = 1.f;
		return weights;
	}
	const size_t count = std::min(iSettings.layers.size(), g_planetMaxLayers);
	if (count == 0)
		return weights;
	const float noise = std::clamp(iInput.biome, 0.f, 1.f);
	const float bias = (noise - 0.5f) * 2.f * iSettings.biomeStrength;
	const float latitude = std::clamp(iInput.latitude, 0.f, 1.f);
	// From the top of the stack down: each layer takes its presence of what the ones above leave.
	float remaining = 1.f;
	for (size_t index = count - 1; index > 0; --index) {
		const auto& layer = iSettings.layers[index];
		const float shift = bias * layer.noiseShift - layer.polarDrop * latitude * latitude;
		const float presence =
				getPlanetBandPresence(iInput.altitude, layer.minAltitude + shift, layer.maxAltitude + shift,
									  layer.altitudeBlend) *
				getPlanetBandPresence(iInput.steepness, layer.minSlope, layer.maxSlope, layer.slopeBlend) *
				getPlanetBandPresence(latitude, layer.minLatitude, layer.maxLatitude, layer.latitudeBlend) *
				getPlanetBandPresence(noise, layer.minNoise, layer.maxNoise, layer.noiseBlend) *
				getPlanetBandPresence(facingOf(layer, iInput.up), layer.minFacing, layer.maxFacing, layer.facingBlend);
		weights.layers[index] = remaining * presence;
		remaining *= 1.f - presence;
	}
	weights.layers[0] = remaining;
	return weights;
}

namespace {

// The hash and the value noise of planet_layers.slangh, in the same float operations.
auto shaderFract(const float iValue) -> float { return iValue - std::floor(iValue); }

// NOLINTNEXTLINE(modernize-use-std-numbers) the literal of the shader, not 1/pi: the CPU hash matches the GPU one.
constexpr float g_shaderHashScale = 0.3183099f;

auto shaderHash(const float iX, const float iY, const float iZ) -> float {
	const float x = shaderFract(iX * g_shaderHashScale + 0.1f) * 17.f;
	const float y = shaderFract(iY * g_shaderHashScale + 0.1f) * 17.f;
	const float z = shaderFract(iZ * g_shaderHashScale + 0.1f) * 17.f;
	return shaderFract(x * y * z * (x + y + z));
}

auto shaderNoise(const float iX, const float iY, const float iZ) -> float {
	const float ix = std::floor(iX);
	const float iy = std::floor(iY);
	const float iz = std::floor(iZ);
	const auto smooth = [](const float iT) -> float { return iT * iT * (3.f - 2.f * iT); };
	const float fx = smooth(iX - ix);
	const float fy = smooth(iY - iy);
	const float fz = smooth(iZ - iz);
	const auto at = [&](const float iDx, const float iDy, const float iDz) -> float {
		return shaderHash(ix + iDx, iy + iDy, iz + iDz);
	};
	const auto mixed = [](const float iA, const float iB, const float iT) -> float { return iA + (iB - iA) * iT; };
	return mixed(mixed(mixed(at(0, 0, 0), at(1, 0, 0), fx), mixed(at(0, 1, 0), at(1, 1, 0), fx), fy),
				 mixed(mixed(at(0, 0, 1), at(1, 0, 1), fx), mixed(at(0, 1, 1), at(1, 1, 1), fx), fy), fz);
}

auto seedOffsetOf(const uint64_t iSeed) -> float { return static_cast<float>(iSeed % 997) * 1.37f; }

}// namespace

auto getPlanetRegionalNoise(const PlanetSettings& iSettings, const uint64_t iSeed, const math::vec3d& iDirection)
		-> float {
	const float frequency = iSettings.biomeFrequency;
	const float offset = seedOffsetOf(iSeed);
	return shaderNoise(static_cast<float>(iDirection.x()) * frequency + offset,
					   static_cast<float>(iDirection.y()) * frequency + offset,
					   static_cast<float>(iDirection.z()) * frequency + offset);
}

auto buildPlanetLayerTable(const PlanetSettings& iSettings, [[maybe_unused]] const uint64_t iSeed)
		-> std::array<float, 32> {
	const auto settings = iSettings.clamped();
	std::array<float, 32> table{};
	const math::vec3& seaColor = settings.getSeaLiquid().deepColor;
	table[0] = seaColor.x();
	table[1] = seaColor.y();
	table[2] = seaColor.z();
	table[3] = settings.seaLevel;
	return table;
}

auto getPlanetAtlasRows(const size_t iLayerCount) -> uint32_t {
	const size_t count = std::clamp<size_t>(iLayerCount, 1, g_planetMaxLayers);
	return static_cast<uint32_t>((count + g_planetAtlasColumns - 1) / g_planetAtlasColumns);
}

auto buildPlanetLayerRules(const PlanetSettings& iSettings, const uint64_t iSeed)
		-> std::array<float, size_t{4} * g_planetLayerRulesWidth> {
	const auto settings = iSettings.clamped();
	std::array<float, size_t{4} * g_planetLayerRulesWidth> table{};
	const auto set = [&table](const size_t iTexel, const float iX, const float iY, const float iZ,
							  const float iW) -> void {
		table[iTexel * 4] = iX;
		table[iTexel * 4 + 1] = iY;
		table[iTexel * 4 + 2] = iZ;
		table[iTexel * 4 + 3] = iW;
	};
	const size_t count = std::min(settings.layers.size(), g_planetMaxLayers);
	set(0, static_cast<float>(count), settings.biomeStrength, settings.biomeFrequency, seedOffsetOf(iSeed));
	const bool normals = std::ranges::any_of(std::span{settings.layers}.first(count),
											 [](const PlanetLayer& iLayer) -> bool { return !iLayer.normal.empty(); });
	set(1, settings.textureFadeStart, settings.textureFadeEnd, static_cast<float>(getPlanetAtlasRows(count)),
		normals ? 1.f : 0.f);
	for (size_t index = 0; index < count; ++index) {
		const auto& layer = settings.layers[index];
		const size_t first = 2 + index * g_planetLayerRuleTexels;
		// The shader tiles with a whole number of repeats per period of the planet, a texture seamless across chunks.
		const float repeats = std::max(1.f, std::round(g_planetTexturePeriod / layer.tiling));
		const float flags = (layer.texture.empty() ? 0.f : 1.f) + (layer.normal.empty() ? 0.f : 2.f);
		set(first, layer.color.x(), layer.color.y(), layer.color.z(), repeats);
		set(first + 1, layer.minAltitude, layer.maxAltitude, layer.altitudeBlend, layer.polarDrop);
		set(first + 2, layer.minSlope, layer.maxSlope, layer.slopeBlend, layer.noiseShift);
		set(first + 3, layer.minLatitude, layer.maxLatitude, layer.latitudeBlend, layer.roughness);
		set(first + 4, layer.minNoise, layer.maxNoise, layer.noiseBlend, flags);
		set(first + 5, layer.facingAxis.x(), layer.facingAxis.y(), layer.facingAxis.z(), layer.facingBlend);
		set(first + 6, layer.minFacing, layer.maxFacing, 0.f, 0.f);
	}
	return table;
}

auto getPlanetAir(const PlanetSettings& iSettings) -> PlanetAir {
	const auto height = static_cast<double>(std::max(iSettings.atmosphereHeight, 1e-3f));
	const double rayleighHeight = height * g_planetRayleighScale;
	const double mieHeight = height * g_planetMieScale;
	const auto perMetre = [](const float iDepth, const double iHeight) -> float {
		return static_cast<float>(static_cast<double>(iDepth) / iHeight);
	};
	return {.shape = {static_cast<float>(iSettings.radius), static_cast<float>(iSettings.radius + height),
					  static_cast<float>(rayleighHeight), static_cast<float>(mieHeight)},
			.scattering = {perMetre(iSettings.rayleighDepth.x(), rayleighHeight),
						   perMetre(iSettings.rayleighDepth.y(), rayleighHeight),
						   perMetre(iSettings.rayleighDepth.z(), rayleighHeight),
						   perMetre(iSettings.mieDepth, mieHeight)}};
}

auto buildPlanetSurfaceTable(const PlanetSettings& iSettings) -> std::array<float, 20> {
	const auto settings = iSettings.clamped();
	std::array<float, 20> table{};
	table[4] = settings.getSeaLiquid().roughness;
	const auto air = getPlanetAir(settings);
	for (size_t index = 0; index < 4; ++index) {
		table[12 + index] = air.shape[index];
		table[16 + index] = air.scattering[index];
	}
	return table;
}

auto buildPlanetLiquidTable(const PlanetSettings& iSettings)
		-> std::array<float, size_t{4} * g_planetLiquidTableWidth> {
	const auto settings = iSettings.clamped();
	std::array<float, size_t{4} * g_planetLiquidTableWidth> table{};
	const auto set = [&table](const size_t iTexel, const math::vec3& iRgb, const float iW) -> void {
		table[iTexel * 4] = iRgb.x();
		table[iTexel * 4 + 1] = iRgb.y();
		table[iTexel * 4 + 2] = iRgb.z();
		table[iTexel * 4 + 3] = iW;
	};
	set(0, {settings.waveHeight, settings.waveLength, settings.foamDepth}, settings.waves ? 1.f : 0.f);
	set(1, {static_cast<float>(seaLiquidIndex(settings)), settings.heightScale, settings.seabed ? 1.f : 0.f}, 0.f);
	for (size_t index = 0; index < g_planetMaxLiquids; ++index) {
		if (index > 0 && index >= settings.liquids.size())
			break;
		const PlanetLiquid& liquid =
				index < settings.liquids.size() ? settings.liquids[index] : settings.getSeaLiquid();
		const size_t first = 2 + index * g_planetLiquidTexels;
		set(first, liquid.shallowColor, liquid.depth);
		set(first + 1, liquid.deepColor, liquid.roughness);
		const math::vec3 emission{ColorEncoder::srgbToLinear(liquid.emissionColor.x()),
								  ColorEncoder::srgbToLinear(liquid.emissionColor.y()),
								  ColorEncoder::srgbToLinear(liquid.emissionColor.z())};
		set(first + 2, emission * liquid.emission, liquid.flowSpeed);
		set(first + 3, liquid.fogColor, liquid.fogDensity);
		set(first + 4, liquid.patternColor, liquid.patternScale);
		set(first + 5, {static_cast<float>(liquid.pattern), liquid.patternAmount, liquid.patternGlow},
			liquid.patternRoughness);
		set(first + 6, {liquid.reflectivity, liquid.iridescence, liquid.clarity}, 0.f);
	}
	return table;
}

namespace {

// Mask of the layers the ground cover of a rule stands on (0 for any); none for a rule without a cover or an object.
auto groundCoverLayers(const PlanetSettings& iSettings, const PlanetScatterRule& iRule) -> std::optional<uint32_t> {
	if (!(iRule.groundCover > 0.f) || !(iRule.density > 0.f) || iRule.mesh.empty())
		return std::nullopt;
	if (iRule.layers.empty())
		return 0u;
	uint32_t mask = 0;
	const size_t count = std::min(iSettings.layers.size(), g_planetMaxLayers);
	for (size_t index = 0; index < count; ++index)
		if (std::ranges::contains(iRule.layers, iSettings.layers[index].name))
			mask |= 1u << index;
	return mask == 0 ? std::nullopt : std::optional<uint32_t>{mask};
}

}// namespace

auto hasPlanetGroundCover(const PlanetSettings& iSettings) -> bool {
	return std::ranges::any_of(iSettings.scatter, [&iSettings](const PlanetScatterRule& iRule) -> bool {
		return groundCoverLayers(iSettings, iRule).has_value();
	});
}

auto buildPlanetCoverTable(const PlanetSettings& iSettings) -> std::array<float, size_t{4} * g_planetCoverTableWidth> {
	const auto settings = iSettings.clamped();
	std::array<float, size_t{4} * g_planetCoverTableWidth> table{};
	size_t count = 0;
	bool onLayers = false;
	for (const auto& rule: settings.scatter) {
		const auto mask = groundCoverLayers(settings, rule);
		if (!mask)
			continue;
		const std::array<float, size_t{4} * g_planetCoverTexels> texels{rule.groundColor.x(),
																		rule.groundColor.y(),
																		rule.groundColor.z(),
																		rule.groundCover,
																		rule.minAltitude,
																		rule.maxAltitude,
																		rule.maxSlope,
																		rule.distance,
																		rule.groundRoughness,
																		static_cast<float>(*mask),
																		0.f,
																		0.f};
		const size_t first = (1 + count * g_planetCoverTexels) * 4;
		std::ranges::copy(texels, table.begin() + static_cast<std::ptrdiff_t>(first));
		onLayers = onLayers || *mask != 0;
		++count;
	}
	table[0] = static_cast<float>(count);
	table[1] = settings.hasSea() ? 1.f : 0.f;
	table[2] = onLayers ? 1.f : 0.f;
	return table;
}

auto buildPlanetLayerAtlas(const std::span<const DecodedImage> iImages, const std::array<uint8_t, 4>& iFill)
		-> gpu::TextureLevels {
	constexpr uint32_t cell = g_planetAtlasCell;
	constexpr uint32_t side = g_planetAtlasColumns * cell;
	const uint32_t rows = getPlanetAtlasRows(iImages.size());
	const uint32_t high = rows * cell;
	std::vector<uint8_t> pixels(size_t{side} * high * 4);
	for (uint32_t layer = 0; layer < rows * g_planetAtlasColumns; ++layer) {
		const DecodedImage* image = layer < iImages.size() ? &iImages[layer] : nullptr;
		const bool valid = image != nullptr && image->valid && image->size.surface() > 0 &&
						   image->pixels.size() >= size_t{image->size.surface()} * 4;
		const uint32_t originX = (layer % g_planetAtlasColumns) * cell;
		const uint32_t originY = (layer / g_planetAtlasColumns) * cell;
		for (uint32_t y = 0; y < cell; ++y) {
			for (uint32_t x = 0; x < cell; ++x) {
				uint8_t* out = pixels.data() + (size_t{originY + y} * side + originX + x) * 4;
				if (!valid) {
					std::ranges::copy(iFill, out);
					continue;
				}
				const auto width = static_cast<float>(image->size.x());
				const auto height = static_cast<float>(image->size.y());
				const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(cell) * width - 0.5f;
				const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(cell) * height - 0.5f;
				const float u0 = std::floor(u);
				const float v0 = std::floor(v);
				const float tu = u - u0;
				const float tv = v - v0;
				const auto wrap = [](const float iValue, const uint32_t iSize) -> uint32_t {
					const auto size = static_cast<int64_t>(iSize);
					return static_cast<uint32_t>(((static_cast<int64_t>(iValue) % size) + size) % size);
				};
				const uint32_t x0 = wrap(u0, image->size.x());
				const uint32_t x1 = wrap(u0 + 1.f, image->size.x());
				const uint32_t y0 = wrap(v0, image->size.y());
				const uint32_t y1 = wrap(v0 + 1.f, image->size.y());
				for (size_t channel = 0; channel < 4; ++channel) {
					const auto at = [&](const uint32_t iX, const uint32_t iY) -> float {
						return static_cast<float>(image->pixels[(size_t{iY} * image->size.x() + iX) * 4 + channel]);
					};
					const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tu;
					const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tu;
					out[channel] = static_cast<uint8_t>(std::clamp(std::lround(top + (bottom - top) * tv), 0l, 255l));
				}
			}
		}
	}
	return buildCellMips(pixels, {side, high}, {cell, cell});
}

auto placePlanet(const PlanetSettings& iSettings, const math::vec3d& iCenterFromEye) -> PlanetPlacement {
	const auto settings = iSettings.clamped();
	const double distance = iCenterFromEye.norm();
	if (settings.scaledSpaceDistance <= 0.0 || distance <= settings.scaledSpaceDistance)
		return {.center = iCenterFromEye, .scale = 1.0, .scaledSpace = false};
	const double scale = settings.scaledSpaceDistance / distance;
	return {.center = iCenterFromEye * scale, .scale = scale, .scaledSpace = true};
}

auto getScaledSpaceScale(const std::span<const PlanetInView> iPlanets) -> double {
	const PlanetInView* nearest = nullptr;
	double nearestDistance = 0.0;
	for (const auto& planet: iPlanets) {
		if (planet.settings == nullptr)
			continue;
		const double distance = planet.centerFromEye.norm();
		if (!placePlanet(*planet.settings, planet.centerFromEye).scaledSpace)
			continue;
		if (nearest == nullptr || distance < nearestDistance) {
			nearest = &planet;
			nearestDistance = distance;
		}
	}
	if (nearest == nullptr)
		return 1.0;
	const auto settings = nearest->settings->clamped();
	double scale = settings.scaledSpaceDistance / nearestDistance;
	// The far side of the nearer planets drawn at full scale stays in front of its near side.
	const double nearSide = nearestDistance - settings.radius;
	for (const auto& planet: iPlanets) {
		if (planet.settings == nullptr || placePlanet(*planet.settings, planet.centerFromEye).scaledSpace)
			continue;
		const double distance = planet.centerFromEye.norm();
		if (distance < nearestDistance && nearSide > 0.0)
			scale = std::max(scale, (distance + planet.settings->clamped().radius) / nearSide);
	}
	return std::min(scale, 1.0);
}

auto placePlanet(const PlanetSettings& iSettings, const math::vec3d& iCenterFromEye, const double iSharedScale)
		-> PlanetPlacement {
	auto placement = placePlanet(iSettings, iCenterFromEye);
	if (!placement.scaledSpace || iSharedScale <= 0.0)
		return placement;
	placement.scale = std::min(iSharedScale, 1.0);
	placement.center = iCenterFromEye * placement.scale;
	return placement;
}

namespace {

// Levels below a leaf not built yet searched for the built chunks of a merge.
constexpr uint32_t g_mergeDepth = 3;

auto childOf(const PlanetChunkKey& iKey, const uint32_t iChild) -> PlanetChunkKey {
	return {.face = iKey.face,
			.level = static_cast<uint8_t>(iKey.level + 1),
			.x = iKey.x * 2 + (iChild & 1u),
			.y = iKey.y * 2 + (iChild >> 1u)};
}

// A row of RGBA32F texels read with nearest filtering.
auto makeTableTexture(gpu::RenderDevice& ioDevice, const std::span<const float> iTable) -> shared<gpu::Texture2D> {
	auto texture = gpu::Texture2D::create(
			ioDevice, gpu::Texture2D::Specification{.size = {static_cast<uint32_t>(iTable.size() / 4), 1},
													.format = gpu::ImageFormat::Rgba32F});
	if (texture) {
		texture->setFilterMode(gpu::FilterMode::Nearest);
		std::vector<float> texels{iTable.begin(), iTable.end()};
		texture->setData(texels.data(), static_cast<uint32_t>(texels.size() * sizeof(float)));
	}
	return texture;
}

auto makeLayerTable(gpu::RenderDevice& ioDevice, const PlanetSettings& iSettings, const uint64_t iSeed)
		-> shared<gpu::Texture2D> {
	const auto layers = buildPlanetLayerTable(iSettings, iSeed);
	const auto surfaces = buildPlanetSurfaceTable(iSettings);
	const auto liquids = buildPlanetLiquidTable(iSettings);
	const auto covers = buildPlanetCoverTable(iSettings);
	std::array<float, size_t{g_planetShadingTableWidth} * 4> table{};
	std::ranges::copy(layers, table.begin());
	std::ranges::copy(surfaces, table.begin() + static_cast<std::ptrdiff_t>(layers.size()));
	std::ranges::copy(liquids, table.begin() + static_cast<std::ptrdiff_t>(size_t{4} * g_planetLiquidTableStart));
	std::ranges::copy(covers, table.begin() + static_cast<std::ptrdiff_t>(size_t{4} * g_planetCoverTableStart));
	return makeTableTexture(ioDevice, table);
}

auto makeLayerRules(gpu::RenderDevice& ioDevice, const PlanetSettings& iSettings, const uint64_t iSeed)
		-> shared<gpu::Texture2D> {
	return makeTableTexture(ioDevice, buildPlanetLayerRules(iSettings, iSeed));
}

auto makeColorRamp(gpu::RenderDevice& ioDevice, const PlanetSettings& iSettings) -> shared<gpu::Texture2D> {
	constexpr uint32_t width = 256;
	auto texels = buildPlanetColorRamp(iSettings, width);
	auto texture = gpu::Texture2D::create(
			ioDevice, gpu::Texture2D::Specification{.size = {width, 1}, .format = gpu::ImageFormat::Rgba8});
	if (texture)
		texture->setData(texels.data(), static_cast<uint32_t>(texels.size() * sizeof(uint32_t)));
	return texture;
}

}// namespace

PlanetTerrain::PlanetTerrain() : m_inbox{mkShared<Inbox>()} {}

PlanetTerrain::~PlanetTerrain() = default;

void PlanetTerrain::setSurface(const shared<const PlanetSurface>& iSurface) {
	if (m_surface == iSurface)
		return;
	if (m_surface && iSurface && hasSameGround(m_surface->getSettings(), iSurface->getSettings()) &&
		m_surface->getSeed() == iSurface->getSeed() && m_surface->getHeights() == iSurface->getHeights() &&
		m_surface->getRivers() == iSurface->getRivers() && m_surface->getShapeMap() == iSurface->getShapeMap()) {
		// The chunks stay: only the colours, the detail or the atmosphere changed.
		if (!(m_surface->getSettings() == iSurface->getSettings())) {
			m_colorRamp.reset();
			m_layerTable.reset();
			m_layerRules.reset();
		}
		m_surface = iSurface;
		return;
	}
	m_surface = iSurface;
	m_cache.clear();
	m_pending.clear();
	m_inbox = mkShared<Inbox>();
	m_selection.clear();
	m_drawList.clear();
	m_colorRamp.reset();
	m_layerTable.reset();
	m_layerRules.reset();
	m_seaPatch.reset();
	m_relief.reset();
	m_reliefSide = 0;
	m_reliefRequested = false;
	m_reliefFullSide = 0;
	m_reliefBakeSide = 0;
	m_reliefBake.reset();
}

void PlanetTerrain::collectBuilds() {
	std::vector<PlanetChunkMesh> done;
	std::optional<gpu::TextureLevels> relief;
	{
		const std::lock_guard<std::mutex> lock{m_inbox->mutex};
		done.swap(m_inbox->done);
		relief.swap(m_inbox->relief);
	}
	if (relief) {
		uploadRelief(*relief, m_reliefBakeSide);
		m_reliefBakeSide = 0;
		m_reliefBake.reset();
	}
	for (auto& mesh: done) {
		const uint64_t packed = mesh.key.packed();
		m_pending.erase(packed);
		const uint64_t bytes = meshBytes(mesh);
		m_cache[packed] = CachedChunk{.mesh = std::move(mesh),
									  .gpuMesh = nullptr,
									  .gpuLiquid = nullptr,
									  .lastUsed = m_frame,
									  .bytes = bytes};
		++m_stats.built;
	}
}

void PlanetTerrain::requestBuild(const PlanetChunkKey& iKey, core::task::Scheduler* ioScheduler, uint32_t& ioBudget) {
	const uint64_t packed = iKey.packed();
	if (ioBudget == 0 || m_cache.contains(packed) || m_pending.contains(packed))
		return;
	--ioBudget;
	if (ioScheduler == nullptr) {
		auto mesh = buildPlanetChunk(*m_surface, iKey);
		const uint64_t bytes = meshBytes(mesh);
		m_cache[packed] = CachedChunk{.mesh = std::move(mesh),
									  .gpuMesh = nullptr,
									  .gpuLiquid = nullptr,
									  .lastUsed = m_frame,
									  .bytes = bytes};
		++m_stats.built;
		return;
	}
	m_pending.emplace(packed, iKey);
	ioScheduler->pushTask(core::task::Task{[surface = m_surface, inbox = m_inbox, iKey]() -> void {
		auto mesh = buildPlanetChunk(*surface, iKey);
		const std::lock_guard<std::mutex> lock{inbox->mutex};
		inbox->done.push_back(std::move(mesh));
	}});
}

auto PlanetTerrain::drawChunkOf(const uint64_t iPacked) -> CachedChunk* {
	const auto found = m_cache.find(iPacked);
	if (found == m_cache.end())
		return nullptr;
	auto& chunk = found->second;
	if (!chunk.gpuMesh && isGpuBackend(mp_renderer) && !chunk.mesh.vertices.empty()) {
		chunk.gpuMesh = mp_renderer->get3D().createMesh(chunk.mesh.vertices, chunk.mesh.indices);
		if (!chunk.mesh.liquidIndices.empty())
			chunk.gpuLiquid = mp_renderer->get3D().createMesh(chunk.mesh.liquidVertices, chunk.mesh.liquidIndices);
		chunk.mesh.vertices = {};
		chunk.mesh.indices = {};
		chunk.mesh.liquidVertices = {};
		chunk.mesh.liquidIndices = {};
	}
	return &chunk;
}

void PlanetTerrain::update(Renderer& ioRenderer, const math::vec3d& iEye, const bool iScaledSpace,
						   core::task::Scheduler* ioScheduler) {
	mp_renderer = &ioRenderer;
	OWL_PROFILE_FUNCTION()

	++m_frame;
	collectBuilds();
	m_drawList.clear();
	m_drawnKeys.clear();
	if (!m_surface) {
		m_selection.clear();
		m_stats = {.selected = 0, .drawn = 0, .cached = 0, .pending = 0, .built = m_stats.built};
		return;
	}
	const auto& settings = m_surface->getSettings();
	makeShadingTables();
	requestRelief(ioScheduler);
	// A far terrain draws its level-0 chunks and gives the others back at once.
	if (m_far)
		std::erase_if(m_cache, [](const auto& iEntry) -> bool { return iEntry.second.mesh.key.level > 0; });
	if (iScaledSpace || m_far) {
		m_selection.clear();
		for (uint8_t face = 0; face < g_planetFaces; ++face)
			m_selection.push_back({.face = face, .level = 0, .x = 0, .y = 0});
	} else {
		selectPlanetChunks(*m_surface, iEye, m_selection, ioRenderer.getQuality().clamped().lodBias);
	}
	uint32_t budget = ioScheduler != nullptr ? g_asyncBuildBudget : g_syncBuildBudget;
	// The roots first: a leaf always has a built ancestor to stand in for it.
	for (uint8_t face = 0; face < g_planetFaces; ++face) {
		uint32_t rootBudget = 1;
		requestBuild({.face = face, .level = 0, .x = 0, .y = 0}, ioScheduler, rootBudget);
	}
	m_missing.clear();
	m_selectedKeys.clear();
	m_branchKeys.clear();
	// Sorted vectors rather than hash sets: reused from frame to frame, no allocation per key.
	std::array<uint64_t, g_planetMaxLevel + 1> lastAncestor{};
	lastAncestor.fill(~uint64_t{0});
	for (const auto& leaf: m_selection) {
		m_selectedKeys.push_back(leaf.packed());
		if (!m_cache.contains(leaf.packed()) && !m_pending.contains(leaf.packed()))
			m_missing.emplace_back((getChunkDirection(leaf) * settings.radius - iEye).normSq(), leaf);
		// The selection walks the quadtree depth first: an ancestor shared with the previous leaf ends the chain.
		for (PlanetChunkKey node = leaf; node.level > 0;) {
			node = node.getParent();
			if (lastAncestor[node.level] == node.packed())
				break;
			lastAncestor[node.level] = node.packed();
			m_branchKeys.push_back(node.packed());
		}
	}
	std::ranges::sort(m_selectedKeys);
	std::ranges::sort(m_branchKeys);
	const auto [first, last] = std::ranges::unique(m_branchKeys);
	m_branchKeys.erase(first, last);
	// The nearest missing chunks are asked for first.
	std::ranges::sort(m_missing, [](const auto& iA, const auto& iB) -> bool { return iA.first < iB.first; });
	for (const auto& missing: m_missing) {
		if (budget == 0)
			break;
		requestBuild(missing.second, ioScheduler, budget);
	}
	for (uint8_t face = 0; face < g_planetFaces; ++face)
		coverNode({.face = face, .level = 0, .x = 0, .y = 0}, ioScheduler, budget);
	for (const uint64_t packed: m_drawnKeys) {
		auto* chunk = drawChunkOf(packed);
		if (chunk == nullptr)
			continue;
		chunk->lastUsed = m_frame;
		m_drawList.push_back({.mesh = chunk->gpuMesh,
							  .liquid = chunk->gpuLiquid,
							  .center = chunk->mesh.center,
							  .key = chunk->mesh.key,
							  .extent = chunk->mesh.extent,
							  .openSeaDepth = chunk->mesh.openSeaDepth});
	}
	std::erase_if(m_cache, [this](const auto& iEntry) -> bool {
		return iEntry.second.mesh.key.level > 0 && m_frame - iEntry.second.lastUsed > g_cacheFrames;
	});
	m_stats.selected = static_cast<uint32_t>(m_selection.size());
	m_stats.drawn = static_cast<uint32_t>(m_drawList.size());
	m_stats.cached = static_cast<uint32_t>(m_cache.size());
	m_stats.pending = static_cast<uint32_t>(m_pending.size());
}

// NOLINTNEXTLINE(misc-no-recursion) a quadtree walk, at most `g_planetMaxLevel` deep
auto PlanetTerrain::coverNode(const PlanetChunkKey& iKey, core::task::Scheduler* ioScheduler, uint32_t& ioBudget)
		-> bool {
	const uint64_t packed = iKey.packed();
	if (std::ranges::binary_search(m_selectedKeys, packed)) {
		if (m_cache.contains(packed)) {
			m_drawnKeys.push_back(packed);
			return true;
		}
		return coverWithDescendants(iKey, g_mergeDepth);
	}
	// Nothing selected below: the horizon hides the node.
	if (!std::ranges::binary_search(m_branchKeys, packed))
		return true;
	// An ancestor of the chunks drawn below stays cached while they draw.
	const auto found = m_cache.find(packed);
	const bool cached = found != m_cache.end();
	if (cached)
		found->second.lastUsed = m_frame;
	const size_t mark = m_drawnKeys.size();
	bool covered = true;
	for (uint32_t child = 0; child < 4 && covered; ++child)
		covered = coverNode(childOf(iKey, child), ioScheduler, ioBudget);
	if (covered)
		return true;
	m_drawnKeys.resize(mark);
	if (!cached) {
		// Built, it stands in for its leaves next time instead of a coarser ancestor.
		requestBuild(iKey, ioScheduler, ioBudget);
		return false;
	}
	m_drawnKeys.push_back(packed);
	return true;
}

// NOLINTNEXTLINE(misc-no-recursion) at most `g_mergeDepth` levels deep
auto PlanetTerrain::coverWithDescendants(const PlanetChunkKey& iKey, const uint32_t iDepth) -> bool {
	if (iDepth == 0 || iKey.level >= g_planetMaxLevel)
		return false;
	const size_t mark = m_drawnKeys.size();
	for (uint32_t child = 0; child < 4; ++child) {
		const PlanetChunkKey key = childOf(iKey, child);
		if (m_cache.contains(key.packed())) {
			m_drawnKeys.push_back(key.packed());
			continue;
		}
		if (!coverWithDescendants(key, iDepth - 1)) {
			m_drawnKeys.resize(mark);
			return false;
		}
	}
	return true;
}

void PlanetTerrain::makeShadingTables() {
	if (!isGpuBackend(mp_renderer))
		return;
	const auto& settings = m_surface->getSettings();
	const bool covered = hasPlanetGroundCover(settings);
	if ((settings.layered || settings.ocean || settings.atmosphereContinuous || covered ||
		 m_surface->hasLiquidMeshes()) &&
		!m_layerTable)
		m_layerTable = makeLayerTable(mp_renderer->getDevice(), settings, m_surface->getSeed());
	if ((settings.layered || covered) && !m_layerRules)
		m_layerRules = makeLayerRules(mp_renderer->getDevice(), settings, m_surface->getSeed());
	if (!settings.layered && !m_colorRamp)
		m_colorRamp = makeColorRamp(mp_renderer->getDevice(), settings);
	// WebGPU draws without the terrain shader, which places the patches.
	if (!m_seaPatch && settings.seabed && settings.ocean && settings.hasSea() && settings.shape.isSphere() &&
		mp_renderer->getDevice().getApi() != gpu::RenderAPI::Type::WebGpu) {
		std::vector<uint32_t> indices;
		const auto vertices = buildPlanetSeaPatch(settings.chunkResolution, indices);
		m_seaPatch = mp_renderer->get3D().createMesh(vertices, indices);
	}
}

namespace {

// The six baked faces side by side, and the smaller levels of the map.
auto makeReliefLevels(const std::array<std::vector<uint8_t>, g_planetFaces>& iFaces, const uint32_t iSide)
		-> gpu::TextureLevels {
	return buildCellMips(assemblePlanetReliefAtlas(iFaces, iSide), {3 * iSide, 2 * iSide}, {iSide, iSide});
}

}// namespace

void PlanetTerrain::requestRelief(core::task::Scheduler* ioScheduler) {
	if (!isGpuBackend(mp_renderer))
		return;
	if (!m_reliefRequested) {
		m_reliefRequested = true;
		m_reliefFullSide = getPlanetReliefSide(*m_surface);
	}
	if (m_reliefFullSide == 0)
		return;
	const uint32_t wanted = m_far ? std::min(m_reliefFullSide, g_planetReliefFarSide) : m_reliefFullSide;
	if (m_reliefBakeSide != 0 || m_reliefSide == wanted)
		return;
	auto& share = PlanetReliefShare::get();
	const PlanetReliefShare::Key key{.device = &mp_renderer->getDevice(), .surface = m_surface, .side = wanted};
	if (auto texture = share.find(key); texture) {
		m_relief = std::move(texture);
		m_reliefSide = wanted;
		return;
	}
	// Another terrain bakes this map: the one drawn stays until its upload.
	if (share.isBaking(key))
		return;
	m_reliefBakeSide = wanted;
	m_reliefBake = share.startBake(key);
	if (ioScheduler == nullptr) {
		std::array<std::vector<uint8_t>, g_planetFaces> faces;
		for (uint8_t face = 0; face < g_planetFaces; ++face)
			faces[face] = buildPlanetReliefFace(*m_surface, face, wanted);
		uploadRelief(makeReliefLevels(faces, wanted), wanted);
		m_reliefBakeSide = 0;
		m_reliefBake.reset();
		return;
	}
	for (uint8_t face = 0; face < g_planetFaces; ++face) {
		ioScheduler->pushTask(core::task::Task{[surface = m_surface, inbox = m_inbox, face, side = wanted]() -> void {
			auto texels = buildPlanetReliefFace(*surface, face, side);
			std::array<std::vector<uint8_t>, g_planetFaces> faces;
			{
				const std::lock_guard<std::mutex> lock{inbox->mutex};
				inbox->reliefFaces[face] = std::move(texels);
				if (++inbox->reliefDone < g_planetFaces)
					return;
				inbox->reliefDone = 0;
				faces.swap(inbox->reliefFaces);
			}
			// The last face makes the levels: the main thread only uploads them.
			auto levels = makeReliefLevels(faces, side);
			const std::lock_guard<std::mutex> lock{inbox->mutex};
			inbox->relief = std::move(levels);
		}});
	}
}

void PlanetTerrain::uploadRelief(const gpu::TextureLevels& iLevels, const uint32_t iSide) {
	OWL_PROFILE_FUNCTION()

	if (!isGpuBackend(mp_renderer) || iSide == 0)
		return;
	// A side that cannot be uploaded is not baked again.
	m_reliefSide = iSide;
	const math::vec2ui size{3 * iSide, 2 * iSide};
	auto texture = gpu::Texture2D::create(
			mp_renderer->getDevice(), gpu::Texture2D::Specification{.size = size, .format = gpu::ImageFormat::Rgba8});
	if (!texture || !texture->setLevels(iLevels)) {
		OWL_CORE_WARN("PlanetTerrain: Cannot upload the relief map ({} texels a face).", iSide)
		return;
	}
	m_relief = texture;
	PlanetReliefShare::get().publish({.device = &mp_renderer->getDevice(), .surface = m_surface, .side = iSide},
									 texture);
}

auto PlanetTerrain::getMemory() const -> Memory {
	Memory memory{.relief = m_relief ? getPlanetReliefBytes(m_reliefSide) : 0};
	for (const auto& [packed, chunk]: m_cache) {
		memory.chunks += chunk.bytes;
		if (chunk.mesh.key.level == 0)
			memory.roots += chunk.bytes;
	}
	return memory;
}

void PlanetTerrain::waitForBuilds(core::task::Scheduler* ioScheduler) {
	if (ioScheduler != nullptr)
		ioScheduler->waitEmptyQueue();
	collectBuilds();
	m_stats.pending = static_cast<uint32_t>(m_pending.size());
}

}// namespace owl::renderer
