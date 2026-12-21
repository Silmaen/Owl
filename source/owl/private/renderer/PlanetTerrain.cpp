/**
 * @file PlanetTerrain.cpp
 * @author Silmaen
 * @date 30/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/PlanetTerrain.h"

#include "renderer/AtlasMips.h"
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
#include <limits>
#include <mutex>
#include <numbers>
#include <span>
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

auto viewChunk(const PlanetSettings& iSettings, const PlanetChunkKey& iKey, const math::vec3d& iEye) -> ChunkView {
	const double size = getChunkSize(iKey, iSettings.radius);
	const double top =
			static_cast<double>(iSettings.heightScale) * (1.0 + static_cast<double>(iSettings.detailAmplitude));
	const math::vec3d center = getChunkDirection(iKey) * (iSettings.radius + top * 0.5);
	// The relief a chunk spans is bounded by its size as much as by the height scale.
	const double bound = size * 0.6 + std::min(top, size) * 0.5;
	const double distance = std::max(0.0, (iEye - center).norm() - bound);
	// Hidden when farther than the horizon of the eye plus the horizon of the highest ground (a sphere at sea level).
	const double radius = iSettings.radius;
	const double eyeSquared = iEye.normSq();
	bool hidden = false;
	if (eyeSquared > radius * radius && iKey.level > 0) {
		const double highest = radius + top;
		const double horizon = std::sqrt(eyeSquared - radius * radius) + std::sqrt(highest * highest - radius * radius);
		hidden = distance > horizon;
	}
	return {.distance = distance, .hidden = hidden};
}

// NOLINTNEXTLINE(misc-no-recursion) a quadtree walk, at most `g_planetMaxLevel` deep
void selectNode(const PlanetSettings& iSettings, const math::vec3d& iEye, const PlanetChunkKey& iKey,
				std::vector<PlanetChunkKey>& oLeaves) {
	const auto view = viewChunk(iSettings, iKey, iEye);
	if (view.hidden)
		return;
	if (iKey.level >= iSettings.maxLevel ||
		view.distance >= static_cast<double>(iSettings.lodFactor) * getChunkSize(iKey, iSettings.radius)) {
		oLeaves.push_back(iKey);
		return;
	}
	const auto level = static_cast<uint8_t>(iKey.level + 1);
	for (uint32_t child = 0; child < 4; ++child)
		selectNode(iSettings, iEye,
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
		   iA.chunkResolution == iB.chunkResolution;
}
OWL_DIAG_POP

auto isGpuBackend(Renderer* ioRenderer) -> bool {
	return ioRenderer != nullptr && ioRenderer->getDevice().getApi() != gpu::RenderAPI::Type::Null &&
		   ioRenderer->get3D().isReady();
}

}// namespace

auto PlanetScatterRule::clamped() const -> PlanetScatterRule {
	PlanetScatterRule out = *this;
	const PlanetScatterRule defaults;
	out.density = clampFinite(density, 0.f, 100.f, defaults.density);
	out.minAltitude = clampFinite(minAltitude, 0.f, 1.f, defaults.minAltitude);
	out.maxAltitude = std::max(clampFinite(maxAltitude, 0.f, 1.f, defaults.maxAltitude), out.minAltitude);
	out.maxSlope = clampFinite(maxSlope, 0.f, 2.f, defaults.maxSlope);
	out.layers = layers & 0xfu;
	out.distance = clampFinite(distance, 1.f, 1e6f, defaults.distance);
	out.minScale = clampFinite(minScale, 0.001f, 1000.f, defaults.minScale);
	out.maxScale = std::max(clampFinite(maxScale, 0.001f, 1000.f, defaults.maxScale), out.minScale);
	return out;
}

auto PlanetSettings::clamped() const -> PlanetSettings {
	PlanetSettings out = *this;
	const PlanetSettings defaults;
	out.radius = clampFinite(radius, 1.0, 1e12, defaults.radius);
	out.heightScale = clampFinite(heightScale, 0.f, 1e7f, defaults.heightScale);
	out.seaLevel = clampFinite(seaLevel, 0.f, 1.f, defaults.seaLevel);
	out.detailAmplitude = clampFinite(detailAmplitude, 0.f, 1.f, defaults.detailAmplitude);
	out.detailFrequency = clampFinite(detailFrequency, 0.f, 10000.f, defaults.detailFrequency);
	out.maxLevel = std::min(maxLevel, g_planetMaxLevel);
	out.lodFactor = clampFinite(lodFactor, 0.5f, 16.f, defaults.lodFactor);
	out.chunkResolution = std::clamp(chunkResolution, 2u, g_planetMaxChunkResolution);
	out.geomorphRange = clampFinite(geomorphRange, 0.f, 1.f, 0.f);
	out.seaColor = clampColor(seaColor);
	out.oceanShallowColor = clampColor(oceanShallowColor);
	out.oceanDepth = clampFinite(oceanDepth, 0.01f, 1e7f, defaults.oceanDepth);
	out.seaRoughness = clampFinite(seaRoughness, 0.f, 1.f, defaults.seaRoughness);
	out.lowColor = clampColor(lowColor);
	out.highColor = clampColor(highColor);
	out.peakColor = clampColor(peakColor);
	for (size_t index = 0; index < g_planetLayerCount; ++index) {
		out.layers[index].color = clampColor(layers[index].color);
		out.layers[index].tiling =
				clampFinite(layers[index].tiling, 0.01f, g_planetMaxLayerTiling, defaults.layers[index].tiling);
		out.layers[index].roughness = clampFinite(layers[index].roughness, 0.f, 1.f, defaults.layers[index].roughness);
	}
	out.rockSlope = clampFinite(rockSlope, 0.f, 1.f, defaults.rockSlope);
	out.rockBlend = clampFinite(rockBlend, 0.f, 1.f, defaults.rockBlend);
	out.snowAltitude = clampFinite(snowAltitude, 0.f, 1.f, defaults.snowAltitude);
	out.snowBlend = clampFinite(snowBlend, 0.f, 1.f, defaults.snowBlend);
	out.beachWidth = clampFinite(beachWidth, 0.f, 1.f, defaults.beachWidth);
	out.polarSnow = clampFinite(polarSnow, 0.f, 1.f, defaults.polarSnow);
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
	out.scaledSpaceDistance = clampFinite(scaledSpaceDistance, 0.0, 1e15, 0.0);
	if (out.scaledSpaceDistance > 0.0)
		out.scaledSpaceDistance = std::max(out.scaledSpaceDistance, out.radius * 2.0);
	if (out.scatter.size() > g_planetMaxScatterRules)
		out.scatter.resize(g_planetMaxScatterRules);
	for (auto& rule: out.scatter) rule = rule.clamped();
	if (out.shells.size() > g_planetMaxShells)
		out.shells.resize(g_planetMaxShells);
	const PlanetShell shellDefaults;
	for (auto& shell: out.shells) {
		shell.opacity = clampFinite(shell.opacity, 0.f, 1.f, shellDefaults.opacity);
		shell.rotation = clampFinite(shell.rotation, -1e6f, 1e6f, 0.f);
		shell.spin = clampFinite(shell.spin, -1e4f, 1e4f, 0.f);
		shell.height = clampFinite(shell.height, 0.f, 1e8f, shellDefaults.height);
		shell.innerRadius = clampFinite(shell.innerRadius, 1.f, 100.f, shellDefaults.innerRadius);
		shell.outerRadius = std::max(clampFinite(shell.outerRadius, 1.f, 100.f, shellDefaults.outerRadius),
									 shell.innerRadius + 0.01f);
	}
	return out;
}

OWL_DIAG_PUSH
OWL_DIAG_DISABLE_CLANG("-Wfloat-equal")
auto PlanetSettings::operator==(const PlanetSettings& iOther) const -> bool = default;

auto PlanetLayer::operator==(const PlanetLayer& iOther) const -> bool = default;
OWL_DIAG_POP

auto PlanetHeightMap::sampleGrid(const float iU, const float iV) const -> float {
	if (size.x() == 0 || size.y() == 0 || values.size() < static_cast<size_t>(size.x()) * size.y())
		return 0.5f;
	const float fx = std::clamp(iU, 0.f, 1.f) * static_cast<float>(size.x() - 1);
	const float fy = std::clamp(iV, 0.f, 1.f) * static_cast<float>(size.y() - 1);
	const auto x0 = static_cast<uint32_t>(fx);
	const auto y0 = static_cast<uint32_t>(fy);
	const uint32_t x1 = std::min(x0 + 1, size.x() - 1);
	const uint32_t y1 = std::min(y0 + 1, size.y() - 1);
	const float tx = fx - static_cast<float>(x0);
	const float ty = fy - static_cast<float>(y0);
	const auto at = [this](const uint32_t iX, const uint32_t iY) -> float {
		return values[static_cast<size_t>(iY) * size.x() + iX];
	};
	const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
	const float bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
	return top + (bottom - top) * ty;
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
	const auto project = [this](const float iA, const float iB, const bool iBack) -> float {
		const float u = (iA + 1.f) * 0.5f;
		const float v = (iB + 1.f) * 0.5f;
		return iBack ? sampleGrid(1.f - v, u) : sampleGrid(u, v);
	};
	return (project(z, y, x < 0.f) * wx + project(x, z, y < 0.f) * wy + project(x, y, z < 0.f) * wz) / total;
}

PlanetSurface::PlanetSurface(const PlanetSettings& iSettings, PlanetHeightMap iHeights, const uint64_t iSeed)
	: m_settings{iSettings.clamped()}, m_heights{std::move(iHeights)}, m_seed{iSeed},
	  m_noise{static_cast<uint32_t>(iSeed ^ (iSeed >> 32u))} {}

auto PlanetSurface::getValue(const math::vec3d& iDirection) const -> float {
	float value = m_heights.sample(iDirection);
	if (m_settings.detailAmplitude > 0.f && m_settings.detailFrequency > 0.f) {
		const float frequency = m_settings.detailFrequency / std::numbers::pi_v<float>;
		value += m_settings.detailAmplitude * m_noise.fbm(static_cast<float>(iDirection.x()) * frequency,
														  static_cast<float>(iDirection.y()) * frequency,
														  static_cast<float>(iDirection.z()) * frequency, 4, 2.f, 0.5f);
	}
	return value;
}

auto PlanetSurface::getHeightOf(const float iValue) const -> double {
	return static_cast<double>(std::max(iValue - m_settings.seaLevel, 0.f) * m_settings.heightScale);
}

auto PlanetSurface::getSurfaceRadius(const math::vec3d& iDirection) const -> double {
	return m_settings.radius + getHeightOf(getValue(iDirection));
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
	return m_settings.radius + getHeightOf(1.f + m_settings.detailAmplitude);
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
	for (uint8_t face = 0; face < g_planetFaces; ++face)
		selectNode(settings, iEye, {.face = face, .level = 0, .x = 0, .y = 0}, oLeaves);
}

auto buildPlanetChunk(const PlanetSurface& iSurface, const PlanetChunkKey& iKey) -> PlanetChunkMesh {
	const auto& settings = iSurface.getSettings();
	const uint32_t res = settings.chunkResolution;
	const uint32_t side = res + 1;
	const uint32_t padded = res + 3;
	const auto [u0, v0, u1, v1] = chunkRect(iKey);
	const double du = (u1 - u0) / static_cast<double>(res);
	const double dv = (v1 - v0) / static_cast<double>(res);
	PlanetChunkMesh mesh;
	mesh.key = iKey;
	mesh.center = getChunkDirection(iKey) * settings.radius;
	// Ground points on a grid one cell wider on every side, for the normals of the border vertices.
	std::vector<math::vec3d> points(static_cast<size_t>(padded) * padded);
	std::vector<float> values(points.size());
	double low = std::numeric_limits<double>::max();
	double high = 0.0;
	for (uint32_t j = 0; j < padded; ++j) {
		for (uint32_t i = 0; i < padded; ++i) {
			const math::vec3d direction = cubeToSphere(iKey.face, u0 + du * (static_cast<double>(i) - 1.0),
													   v0 + dv * (static_cast<double>(j) - 1.0));
			const size_t index = static_cast<size_t>(j) * padded + i;
			values[index] = iSurface.getValue(direction);
			const double radius = settings.radius + iSurface.getHeightOf(values[index]);
			points[index] = direction * radius;
			if (i > 0 && j > 0 && i <= side && j <= side) {
				low = std::min(low, radius);
				high = std::max(high, radius);
			}
		}
	}
	mesh.radiusRange = {low, high};
	const double size = getChunkSize(iKey, settings.radius);
	const double skirt = std::max(size * 0.08, 0.5) + static_cast<double>(settings.heightScale) * 0.05;
	mesh.vertices.reserve(static_cast<size_t>(side) * side + size_t{4} * side);
	const bool morphs = settings.geomorphRange > 0.f && iKey.level > 0;
	// Offset of the chunk grid in the grid of its parent, whose vertices are every other one of the children.
	const uint32_t offsetX = (iKey.x & 1u) * res;
	const uint32_t offsetY = (iKey.y & 1u) * res;
	const auto vertexAt = [&](const uint32_t iI, const uint32_t iJ, const double iDrop) -> Mesh3DVertex {
		const auto at = [&](const uint32_t iX, const uint32_t iY) -> const math::vec3d& {
			return points[static_cast<size_t>(iY) * padded + iX];
		};
		const uint32_t pi = iI + 1;
		const uint32_t pj = iJ + 1;
		const math::vec3d normal = ((at(pi + 1, pj) - at(pi - 1, pj)) ^ (at(pi, pj + 1) - at(pi, pj - 1))).normalized();
		const math::vec3d& ground = at(pi, pj);
		const math::vec3d position = iDrop > 0.0 ? ground - ground.normalized() * iDrop : ground;
		const float value = values[static_cast<size_t>(pj) * padded + pi];
		float morph = 0.5f;
		if (morphs) {
			// The parent surface there: its vertex, the middle of its edge, or the middle of its quad diagonal.
			const uint32_t oddX = (iI + offsetX) & 1u;
			const uint32_t oddY = (iJ + offsetY) & 1u;
			const math::vec3d parent = (at(pi - oddX, pj - oddY) + at(pi + oddX, pj + oddY)) * 0.5;
			morph = static_cast<float>(parent.norm() - ground.norm());
		}
		return {.position = toFloat(position - mesh.center),
				.normal = toFloat(normal),
				.uv = {std::clamp(value, 0.f, 1.f), morph},
				.textureIndex = 1,
				.tileRect = {0.f, 0.f, 1.f, 1.f},
				.ao = 1.f};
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
	return mesh;
}

auto buildPlanetColorRamp(const PlanetSettings& iSettings, const uint32_t iWidth) -> std::vector<uint32_t> {
	const auto settings = iSettings.clamped();
	std::vector<uint32_t> texels(iWidth);
	const float sea = settings.seaLevel;
	for (uint32_t index = 0; index < iWidth; ++index) {
		const float value = iWidth > 1 ? static_cast<float>(index) / static_cast<float>(iWidth - 1) : 0.f;
		math::vec3 color;
		if (value < sea) {
			color = lerp(settings.seaColor * 0.45f, settings.seaColor, sea > 0.f ? value / sea : 1.f);
		} else {
			const float land = sea < 1.f ? (value - sea) / (1.f - sea) : 0.f;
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

auto computePlanetLayerWeights(const PlanetSettings& iSettings, const PlanetLayerInput& iInput) -> PlanetLayerWeights {
	if (iInput.altitude <= 0.f)
		return {.sea = 1.f, .sand = 0.f, .grass = 0.f, .rock = 0.f, .snow = 0.f};
	const float bias = (std::clamp(iInput.biome, 0.f, 1.f) - 0.5f) * 2.f * iSettings.biomeStrength;
	const float latitude = std::clamp(iInput.latitude, 0.f, 1.f);
	const float snowLine = iSettings.snowAltitude - iSettings.polarSnow * latitude * latitude + bias * 0.25f;
	const float sandWidth = iSettings.beachWidth * (1.f + 4.f * std::max(bias, 0.f));
	const float rock = rampBetween(iSettings.rockSlope, iSettings.rockSlope + iSettings.rockBlend, iInput.steepness);
	const float snowAmount = rampBetween(snowLine, snowLine + iSettings.snowBlend, iInput.altitude);
	const float sandAmount = 1.f - rampBetween(0.f, sandWidth, iInput.altitude);
	const float flat = 1.f - rock;
	return {.sea = 0.f,
			.sand = flat * (1.f - snowAmount) * sandAmount,
			.grass = flat * (1.f - snowAmount) * (1.f - sandAmount),
			.rock = rock,
			.snow = flat * snowAmount};
}

auto buildPlanetLayerTable(const PlanetSettings& iSettings, const uint64_t iSeed) -> std::array<float, 32> {
	const auto settings = iSettings.clamped();
	std::array<float, 32> table{};
	const auto set = [&table](const size_t iTexel, const float iX, const float iY, const float iZ,
							  const float iW) -> void {
		table[iTexel * 4] = iX;
		table[iTexel * 4 + 1] = iY;
		table[iTexel * 4 + 2] = iZ;
		table[iTexel * 4 + 3] = iW;
	};
	set(0, settings.seaColor.x(), settings.seaColor.y(), settings.seaColor.z(), settings.seaLevel);
	for (size_t index = 0; index < g_planetLayerCount; ++index) {
		const auto& layer = settings.layers[index];
		// The shader tiles with a whole number of repeats per period of the planet, a texture seamless across chunks.
		const float tiles =
				layer.texture.empty() ? 0.f : std::max(1.f, std::round(g_planetTexturePeriod / layer.tiling));
		set(1 + index, layer.color.x(), layer.color.y(), layer.color.z(), tiles);
	}
	set(5, settings.rockSlope, settings.rockBlend, settings.snowAltitude, settings.snowBlend);
	set(6, settings.beachWidth, settings.polarSnow, settings.biomeStrength, settings.biomeFrequency);
	set(7, static_cast<float>(iSeed % 997) * 1.37f, settings.textureFadeStart, settings.textureFadeEnd, 0.f);
	return table;
}

auto buildPlanetSurfaceTable(const PlanetSettings& iSettings) -> std::array<float, 20> {
	const auto settings = iSettings.clamped();
	std::array<float, 20> table{};
	for (size_t index = 0; index < g_planetLayerCount; ++index) table[index] = settings.layers[index].roughness;
	table[4] = settings.seaRoughness;
	uint32_t mask = 0;
	for (size_t index = 0; index < g_planetLayerCount; ++index)
		if (!settings.layers[index].normal.empty())
			mask |= 1u << index;
	table[5] = static_cast<float>(mask);
	for (size_t index = 0; index < g_planetLayerCount; ++index)
		table[8 + index] = std::max(1.f, std::round(g_planetTexturePeriod / settings.layers[index].tiling));
	const auto height = static_cast<double>(std::max(settings.atmosphereHeight, 1e-3f));
	const double rayleighHeight = height * g_planetRayleighScale;
	const double mieHeight = height * g_planetMieScale;
	table[12] = static_cast<float>(settings.radius);
	table[13] = static_cast<float>(settings.radius + height);
	table[14] = static_cast<float>(rayleighHeight);
	table[15] = static_cast<float>(mieHeight);
	for (size_t channel = 0; channel < 3; ++channel)
		table[16 + channel] = static_cast<float>(static_cast<double>(settings.rayleighDepth[channel]) / rayleighHeight);
	table[19] = static_cast<float>(static_cast<double>(settings.mieDepth) / mieHeight);
	return table;
}

auto buildPlanetLayerAtlas(const std::span<const DecodedImage> iImages, const std::array<uint8_t, 4>& iFill)
		-> gpu::TextureLevels {
	constexpr uint32_t cell = g_planetAtlasCell;
	constexpr uint32_t side = 2 * cell;
	std::vector<uint8_t> pixels(size_t{side} * side * 4);
	for (uint32_t layer = 0; layer < g_planetLayerCount; ++layer) {
		const DecodedImage* image = layer < iImages.size() ? &iImages[layer] : nullptr;
		const bool valid = image != nullptr && image->valid && image->size.surface() > 0 &&
						   image->pixels.size() >= size_t{image->size.surface()} * 4;
		const uint32_t originX = (layer % 2) * cell;
		const uint32_t originY = (layer / 2) * cell;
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
	return buildCellMips(pixels, {side, side}, {cell, cell});
}

auto placePlanet(const PlanetSettings& iSettings, const math::vec3d& iCenterFromEye) -> PlanetPlacement {
	const auto settings = iSettings.clamped();
	const double distance = iCenterFromEye.norm();
	if (settings.scaledSpaceDistance <= 0.0 || distance <= settings.scaledSpaceDistance)
		return {.center = iCenterFromEye, .scale = 1.0, .scaledSpace = false};
	const double scale = settings.scaledSpaceDistance / distance;
	return {.center = iCenterFromEye * scale, .scale = scale, .scaledSpace = true};
}

namespace {

// An ancestor standing in for a leaf hides the built leaves below it: they would overlap.
template<typename Cache>
auto hasDrawnAncestor(const Cache& iCache, const uint64_t iFrame, PlanetChunkKey iNode) -> bool {
	while (iNode.level > 0) {
		iNode = iNode.getParent();
		if (const auto found = iCache.find(iNode.packed()); found != iCache.end() && found->second.drawFrame == iFrame)
			return true;
	}
	return false;
}

auto makeLayerTable(gpu::RenderDevice& ioDevice, const PlanetSettings& iSettings, const uint64_t iSeed)
		-> shared<gpu::Texture2D> {
	const auto layers = buildPlanetLayerTable(iSettings, iSeed);
	const auto surfaces = buildPlanetSurfaceTable(iSettings);
	std::array<float, size_t{g_planetLayerTableWidth} * 4> table{};
	std::ranges::copy(layers, table.begin());
	std::ranges::copy(surfaces, table.begin() + static_cast<std::ptrdiff_t>(layers.size()));
	auto texture = gpu::Texture2D::create(ioDevice, gpu::Texture2D::Specification{.size = {g_planetLayerTableWidth, 1},
																				  .format = gpu::ImageFormat::Rgba32F});
	if (texture) {
		texture->setFilterMode(gpu::FilterMode::Nearest);
		texture->setData(table.data(), static_cast<uint32_t>(table.size() * sizeof(float)));
	}
	return texture;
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
		m_surface->getSeed() == iSurface->getSeed() && m_surface->getHeights() == iSurface->getHeights()) {
		// The chunks stay: only the colours, the detail or the atmosphere changed.
		if (!(m_surface->getSettings() == iSurface->getSettings())) {
			m_colorRamp.reset();
			m_layerTable.reset();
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
}

void PlanetTerrain::collectBuilds() {
	std::vector<PlanetChunkMesh> done;
	{
		const std::lock_guard<std::mutex> lock{m_inbox->mutex};
		done.swap(m_inbox->done);
	}
	for (auto& mesh: done) {
		const uint64_t packed = mesh.key.packed();
		m_pending.erase(packed);
		m_cache[packed] = CachedChunk{.mesh = std::move(mesh), .gpuMesh = nullptr, .lastUsed = m_frame, .drawFrame = 0};
		++m_stats.built;
	}
}

void PlanetTerrain::requestBuild(const PlanetChunkKey& iKey, core::task::Scheduler* ioScheduler, uint32_t& ioBudget) {
	const uint64_t packed = iKey.packed();
	if (ioBudget == 0 || m_cache.contains(packed) || m_pending.contains(packed))
		return;
	--ioBudget;
	if (ioScheduler == nullptr) {
		m_cache[packed] = CachedChunk{.mesh = buildPlanetChunk(*m_surface, iKey),
									  .gpuMesh = nullptr,
									  .lastUsed = m_frame,
									  .drawFrame = 0};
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
		chunk.mesh.vertices = {};
		chunk.mesh.indices = {};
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
	if (isGpuBackend(mp_renderer)) {
		if ((settings.layered || settings.ocean || settings.atmosphereContinuous) && !m_layerTable)
			m_layerTable = makeLayerTable(mp_renderer->getDevice(), settings, m_surface->getSeed());
		if (!settings.layered && !m_colorRamp)
			m_colorRamp = makeColorRamp(mp_renderer->getDevice(), settings);
	}
	if (iScaledSpace) {
		m_selection.clear();
		for (uint8_t face = 0; face < g_planetFaces; ++face)
			m_selection.push_back({.face = face, .level = 0, .x = 0, .y = 0});
	} else {
		selectPlanetChunks(settings, iEye, m_selection);
	}
	uint32_t budget = ioScheduler != nullptr ? g_asyncBuildBudget : g_syncBuildBudget;
	// The roots first: a leaf always has a built ancestor to stand in for it.
	for (uint8_t face = 0; face < g_planetFaces; ++face) {
		uint32_t rootBudget = 1;
		requestBuild({.face = face, .level = 0, .x = 0, .y = 0}, ioScheduler, rootBudget);
	}
	m_missing.clear();
	for (const auto& leaf: m_selection) {
		PlanetChunkKey node = leaf;
		auto found = m_cache.find(node.packed());
		if (found == m_cache.end()) {
			if (!m_pending.contains(node.packed()))
				m_missing.emplace_back((getChunkDirection(leaf) * settings.radius - iEye).normSq(), leaf);
			while (found == m_cache.end() && node.level > 0) {
				node = node.getParent();
				found = m_cache.find(node.packed());
			}
			if (found == m_cache.end())
				continue;
		}
		if (found->second.drawFrame != m_frame) {
			found->second.drawFrame = m_frame;
			m_drawnKeys.push_back(found->first);
		}
	}
	// The nearest missing chunks are asked for first.
	std::ranges::sort(m_missing, [](const auto& iA, const auto& iB) -> bool { return iA.first < iB.first; });
	for (const auto& missing: m_missing) {
		if (budget == 0)
			break;
		requestBuild(missing.second, ioScheduler, budget);
	}
	for (const uint64_t packed: m_drawnKeys) {
		auto* chunk = drawChunkOf(packed);
		if (chunk == nullptr || hasDrawnAncestor(m_cache, m_frame, chunk->mesh.key))
			continue;
		chunk->lastUsed = m_frame;
		m_drawList.push_back({.mesh = chunk->gpuMesh, .center = chunk->mesh.center, .key = chunk->mesh.key});
	}
	std::erase_if(m_cache, [this](const auto& iEntry) -> bool {
		return iEntry.second.mesh.key.level > 0 && m_frame - iEntry.second.lastUsed > g_cacheFrames;
	});
	m_stats.selected = static_cast<uint32_t>(m_selection.size());
	m_stats.drawn = static_cast<uint32_t>(m_drawList.size());
	m_stats.cached = static_cast<uint32_t>(m_cache.size());
	m_stats.pending = static_cast<uint32_t>(m_pending.size());
}

void PlanetTerrain::waitForBuilds(core::task::Scheduler* ioScheduler) {
	if (ioScheduler != nullptr)
		ioScheduler->waitEmptyQueue();
	collectBuilds();
	m_stats.pending = static_cast<uint32_t>(m_pending.size());
}

}// namespace owl::renderer
