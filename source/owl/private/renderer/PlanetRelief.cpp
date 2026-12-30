/**
 * @file PlanetRelief.cpp
 * @author Silmaen
 * @date 28/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/PlanetRelief.h"

#include "renderer/PlanetTerrain.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <span>
#include <vector>

namespace owl::renderer {

namespace {

auto toByte(const double iComponent) -> uint8_t {
	return static_cast<uint8_t>(std::lround(std::clamp(iComponent * 0.5 + 0.5, 0.0, 1.0) * 255.0));
}

}// namespace

auto getPlanetReliefBytes(const uint32_t iSide) -> uint64_t {
	const uint64_t side = iSide;
	// The mip chain adds a third of the top level.
	return side * side * g_planetReliefFaces * 4 * 4 / 3;
}

auto getPlanetReliefSide(const PlanetSurface& iSurface) -> uint32_t {
	const auto& settings = iSurface.getSettings();
	double wanted = 0.75 * static_cast<double>(iSurface.getHeights().size.x());
	if (settings.detailAmplitude > 0.f && settings.detailOctaves > 0) {
		const double finest = static_cast<double>(settings.detailFrequency) *
							  std::pow(static_cast<double>(settings.detailLacunarity),
									   static_cast<double>(settings.detailOctaves - 1));
		wanted = std::max(wanted, finest);
	}
	if (wanted <= 0.0)
		return 0;
	const auto side = static_cast<uint32_t>(std::ceil(wanted / 32.0)) * 32u;
	// The widest side follows the size of the body: 512 texels a face, more once a texel spans more than 500 m.
	const double face = settings.radius * std::numbers::pi / 2.0 / g_planetReliefTexel;
	const auto largest = static_cast<uint32_t>(std::clamp(std::ceil(face / 32.0) * 32.0,
														  static_cast<double>(g_planetReliefSmallSide),
														  static_cast<double>(g_planetReliefMaxSide)));
	return std::clamp(side, g_planetReliefMinSide, largest);
}

auto getPlanetReliefDirection(const uint8_t iFace, const double iU, const double iV) -> math::vec3d {
	const auto axis = static_cast<uint8_t>((iFace % g_planetReliefFaces) / 2u);
	const double major = (iFace % 2u) == 0 ? 1.0 : -1.0;
	math::vec3d direction;
	if (axis == 0)
		direction = {major, iU, iV};
	else if (axis == 1)
		direction = {iU, major, iV};
	else
		direction = {iU, iV, major};
	return direction.normalized();
}

auto buildPlanetReliefFace(const PlanetSurface& iSurface, const uint8_t iFace, const uint32_t iSide)
		-> std::vector<uint8_t> {
	OWL_PROFILE_FUNCTION()

	if (iSide == 0)
		return {};
	// One texel of border on every side, so the edge normals see across the face.
	const uint32_t padded = iSide + 2;
	const double step = 2.0 / static_cast<double>(iSide);
	std::vector<math::vec3d> points(static_cast<size_t>(padded) * padded);
	for (uint32_t j = 0; j < padded; ++j) {
		for (uint32_t i = 0; i < padded; ++i) {
			const double u = -1.0 + step * (static_cast<double>(i) - 0.5);
			const double v = -1.0 + step * (static_cast<double>(j) - 0.5);
			const math::vec3d direction = getPlanetReliefDirection(iFace, u, v);
			points[static_cast<size_t>(j) * padded + i] =
					direction *
					(iSurface.getBaseRadius(direction) + iSurface.getHeightOf(iSurface.getValue(direction)));
		}
	}
	const auto at = [&points, padded](const uint32_t iX, const uint32_t iY) -> const math::vec3d& {
		return points[static_cast<size_t>(iY) * padded + iX];
	};
	std::vector<uint8_t> texels(static_cast<size_t>(iSide) * iSide * 4);
	for (uint32_t j = 0; j < iSide; ++j) {
		for (uint32_t i = 0; i < iSide; ++i) {
			const math::vec3d& point = at(i + 1, j + 1);
			const math::vec3d up = point.normalized();
			const auto stencil = [](const math::vec3d& iLeft, const math::vec3d& iRight, const math::vec3d& iDown,
									const math::vec3d& iTop, const math::vec3d& iUp) -> math::vec3d {
				math::vec3d cross = (iRight - iLeft) ^ (iTop - iDown);
				if (cross * iUp < 0.0)
					cross = cross * -1.0;
				const double length = cross.norm();
				return length > 0.0 ? cross * (1.0 / length) : iUp;
			};
			const math::vec3d ground = stencil(at(i, j + 1), at(i + 2, j + 1), at(i + 1, j), at(i + 1, j + 2), up);
			// The tilt the uneven grid gives a sphere through the texel, taken off the ground normal.
			const auto sphereAt = [&at](const uint32_t iX, const uint32_t iY) -> math::vec3d {
				return at(iX, iY).normalized();
			};
			const math::vec3d sphere =
					stencil(sphereAt(i, j + 1), sphereAt(i + 2, j + 1), sphereAt(i + 1, j), sphereAt(i + 1, j + 2), up);
			math::vec3d normal = ground - sphere + up;
			const double length = normal.norm();
			normal = length > 0.0 ? normal * (1.0 / length) : up;
			const size_t index = (static_cast<size_t>(j) * iSide + i) * 4;
			texels[index] = toByte(normal.x());
			texels[index + 1] = toByte(normal.y());
			texels[index + 2] = toByte(normal.z());
			texels[index + 3] = 255;
		}
	}
	return texels;
}

auto assemblePlanetReliefAtlas(const std::span<const std::vector<uint8_t>, g_planetReliefFaces> iFaces,
							   const uint32_t iSide) -> std::vector<uint8_t> {
	const size_t width = size_t{3} * iSide;
	const size_t row = static_cast<size_t>(iSide) * 4;
	std::vector<uint8_t> atlas(width * 2 * iSide * 4);
	for (uint32_t face = 0; face < g_planetReliefFaces; ++face) {
		const auto& texels = iFaces[face];
		if (texels.size() != row * iSide)
			continue;
		const size_t column = face % 3;
		const size_t line = face / 3;
		for (uint32_t j = 0; j < iSide; ++j) {
			const size_t target = ((line * iSide + j) * width + column * iSide) * 4;
			std::memcpy(atlas.data() + target, texels.data() + static_cast<size_t>(j) * row, row);
		}
	}
	return atlas;
}

auto getPlanetReliefDistance(const PlanetSettings& iSettings, const uint32_t iSide) -> float {
	if (iSide == 0)
		return 0.f;
	// The widest texel of a face, at its centre.
	const double texel = 2.0 * iSettings.radius / static_cast<double>(iSide);
	const double resolution = std::max(iSettings.chunkResolution, 1u);
	const double finestCell = iSettings.radius * std::numbers::pi / 2.0 /
							  std::ldexp(1.0, static_cast<int>(iSettings.maxLevel)) / resolution;
	if (finestCell >= texel)
		return 0.f;
	return static_cast<float>(static_cast<double>(iSettings.lodFactor) * resolution * texel);
}

}// namespace owl::renderer
