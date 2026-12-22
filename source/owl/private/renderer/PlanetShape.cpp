/**
 * @file PlanetShape.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */
#include "owlpch.h"

#include "renderer/PlanetShape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace owl::renderer {

namespace {

auto clampFinite(const float iValue, const float iMin, const float iMax, const float iFallback) -> float {
	return std::isfinite(iValue) ? std::clamp(iValue, iMin, iMax) : iFallback;
}

auto toDouble(const math::vec3& iVector) -> math::vec3d {
	return {static_cast<double>(iVector.x()), static_cast<double>(iVector.y()), static_cast<double>(iVector.z())};
}

// Polynomial smooth minimum of two distances over a width.
auto smoothMin(const double iA, const double iB, const double iWidth) -> double {
	if (iWidth <= 0.0)
		return std::min(iA, iB);
	const double h = std::max(iWidth - std::abs(iA - iB), 0.0) / iWidth;
	return std::min(iA, iB) - h * h * iWidth * 0.25;
}

// Largest distance from the origin to a sphere of a shape, in radii.
auto spheresReach(const PlanetShape& iShape) -> double {
	double reach = 0.0;
	for (const auto& sphere: iShape.spheres)
		reach = std::max(reach, toDouble(sphere.centre).norm() + static_cast<double>(sphere.radius));
	return reach;
}

// Face basis of the gnomonic cube map: normal, right, up (the faces of the cube sphere).
struct MapFace {
	math::vec3d normal;
	math::vec3d right;
	math::vec3d up;
};

constexpr std::array<MapFace, 6> g_mapFaces{
		MapFace{.normal = {1.0, 0.0, 0.0}, .right = {0.0, 0.0, -1.0}, .up = {0.0, 1.0, 0.0}},
		MapFace{.normal = {-1.0, 0.0, 0.0}, .right = {0.0, 0.0, 1.0}, .up = {0.0, 1.0, 0.0}},
		MapFace{.normal = {0.0, 1.0, 0.0}, .right = {1.0, 0.0, 0.0}, .up = {0.0, 0.0, -1.0}},
		MapFace{.normal = {0.0, -1.0, 0.0}, .right = {1.0, 0.0, 0.0}, .up = {0.0, 0.0, 1.0}},
		MapFace{.normal = {0.0, 0.0, 1.0}, .right = {1.0, 0.0, 0.0}, .up = {0.0, 1.0, 0.0}},
		MapFace{.normal = {0.0, 0.0, -1.0}, .right = {-1.0, 0.0, 0.0}, .up = {0.0, 1.0, 0.0}},
};

auto faceOf(const math::vec3d& iDirection) -> uint8_t {
	const double ax = std::abs(iDirection.x());
	const double ay = std::abs(iDirection.y());
	const double az = std::abs(iDirection.z());
	if (ax >= ay && ax >= az)
		return iDirection.x() >= 0.0 ? 0 : 1;
	if (ay >= az)
		return iDirection.y() >= 0.0 ? 2 : 3;
	return iDirection.z() >= 0.0 ? 4 : 5;
}

// Distance along a ray to a triangle (Moeller-Trumbore), negative when missed or behind.
auto rayTriangle(const math::vec3d& iOrigin, const math::vec3d& iDirection, const math::vec3d& iA,
				 const math::vec3d& iB, const math::vec3d& iC) -> double {
	const math::vec3d edge1 = iB - iA;
	const math::vec3d edge2 = iC - iA;
	const math::vec3d p = iDirection ^ edge2;
	const double determinant = edge1 * p;
	if (std::abs(determinant) < 1e-14)
		return -1.0;
	const double inverse = 1.0 / determinant;
	const math::vec3d s = iOrigin - iA;
	const double u = (s * p) * inverse;
	if (u < -1e-9 || u > 1.0 + 1e-9)
		return -1.0;
	const math::vec3d q = s ^ edge1;
	const double v = (iDirection * q) * inverse;
	if (v < -1e-9 || u + v > 1.0 + 1e-9)
		return -1.0;
	return (edge2 * q) * inverse;
}

}// namespace

auto PlanetShape::clamped() const -> PlanetShape {
	PlanetShape out = *this;
	const PlanetShape defaults;
	out.axes = {clampFinite(axes.x(), 0.05f, 1.f, 1.f), clampFinite(axes.y(), 0.05f, 1.f, 1.f),
				clampFinite(axes.z(), 0.05f, 1.f, 1.f)};
	if (out.spheres.size() > g_planetMaxShapeSpheres)
		out.spheres.resize(g_planetMaxShapeSpheres);
	for (auto& sphere: out.spheres) {
		sphere.centre = {clampFinite(sphere.centre.x(), -1.f, 1.f, 0.f), clampFinite(sphere.centre.y(), -1.f, 1.f, 0.f),
						 clampFinite(sphere.centre.z(), -1.f, 1.f, 0.f)};
		sphere.radius = clampFinite(sphere.radius, 0.01f, 1.f, 1.f);
	}
	out.smoothness = clampFinite(smoothness, 0.f, 1.f, defaults.smoothness);
	out.noiseAmplitude = clampFinite(noiseAmplitude, 0.f, 0.5f, 0.f);
	out.noiseFrequency = clampFinite(noiseFrequency, 0.f, 1000.f, defaults.noiseFrequency);
	return out;
}

auto PlanetShape::isSphere() const -> bool {
	return (kind == PlanetShapeKind::Sphere || (kind == PlanetShapeKind::Spheres && spheres.empty())) &&
		   !(noiseAmplitude > 0.f);
}

auto PlanetShape::getMaxExtent() const -> float {
	float extent = 1.f;
	if (kind == PlanetShapeKind::Ellipsoid)
		extent = std::max({axes.x(), axes.y(), axes.z()});
	else if (kind == PlanetShapeKind::Spheres && !spheres.empty())
		extent = static_cast<float>(2.0 * spheresReach(*this)) + smoothness;
	return extent + std::max(noiseAmplitude, 0.f);
}

auto getPlanetShapeDistance(const PlanetShape& iShape, const math::vec3d& iPoint) -> double {
	if (iShape.spheres.empty())
		return iPoint.norm() - 1.0;
	double distance = std::numeric_limits<double>::max();
	const auto width = static_cast<double>(iShape.smoothness);
	bool first = true;
	for (const auto& sphere: iShape.spheres) {
		const double own = (iPoint - toDouble(sphere.centre)).norm() - static_cast<double>(sphere.radius);
		distance = first ? own : smoothMin(distance, own, width);
		first = false;
	}
	return distance;
}

auto getPlanetShapeCentre(const PlanetShape& iShape) -> math::vec3d {
	if (iShape.kind != PlanetShapeKind::Spheres || iShape.spheres.empty())
		return {0.0, 0.0, 0.0};
	// The volume inside the distance function on a grid over the box holding it.
	constexpr int32_t cells = 40;
	const double reach = spheresReach(iShape) + static_cast<double>(iShape.smoothness);
	const double step = 2.0 * reach / cells;
	math::vec3d sum{0.0, 0.0, 0.0};
	double count = 0.0;
	for (int32_t k = 0; k < cells; ++k)
		for (int32_t j = 0; j < cells; ++j)
			for (int32_t i = 0; i < cells; ++i) {
				const math::vec3d point{-reach + (static_cast<double>(i) + 0.5) * step,
										-reach + (static_cast<double>(j) + 0.5) * step,
										-reach + (static_cast<double>(k) + 0.5) * step};
				if (getPlanetShapeDistance(iShape, point) < 0.0) {
					sum = sum + point;
					count += 1.0;
				}
			}
	return count > 0.0 ? sum * (1.0 / count) : math::vec3d{0.0, 0.0, 0.0};
}

auto getPlanetShapeRadius(const PlanetShape& iShape, const math::vec3d& iCentre, const math::vec3d& iDirection)
		-> double {
	switch (iShape.kind) {
		case PlanetShapeKind::Ellipsoid:
			{
				const double x = iDirection.x() / static_cast<double>(iShape.axes.x());
				const double y = iDirection.y() / static_cast<double>(iShape.axes.y());
				const double z = iDirection.z() / static_cast<double>(iShape.axes.z());
				const double inverse = std::sqrt(x * x + y * y + z * z);
				return inverse > 0.0 ? 1.0 / inverse : 1.0;
			}
		case PlanetShapeKind::Spheres:
			{
				if (iShape.spheres.empty())
					return 1.0;
				// From outside the shape inward: the distance never overshoots the outermost surface.
				const double outer =
						2.0 * spheresReach(iShape) + static_cast<double>(iShape.smoothness) + iCentre.norm();
				const auto distanceAt = [&](const double iT) -> double {
					return getPlanetShapeDistance(iShape, iCentre + iDirection * iT);
				};
				double t = outer;
				constexpr uint32_t marchSteps = 96;
				constexpr double epsilon = 1e-6;
				for (uint32_t step = 0; step < marchSteps && t > 0.0; ++step) {
					const double distance = distanceAt(t);
					if (distance < epsilon)
						break;
					t -= std::max(distance, epsilon);
				}
				if (t <= 0.0)
					return 0.01;
				// A few halvings across the crossing: the smooth joint makes the distance a bound only.
				double inside = t;
				double outside = t + 0.05;
				while (distanceAt(outside) < 0.0 && outside < outer) outside += 0.05;
				for (uint32_t halving = 0; halving < 24; ++halving) {
					const double middle = (inside + outside) * 0.5;
					if (distanceAt(middle) < 0.0)
						inside = middle;
					else
						outside = middle;
				}
				return std::max((inside + outside) * 0.5, 0.01);
			}
		case PlanetShapeKind::Sphere:
		case PlanetShapeKind::Mesh:
			break;
	}
	return 1.0;
}

auto PlanetShapeMap::getDirection(const uint8_t iFace, const uint32_t iI, const uint32_t iJ) const -> math::vec3d {
	const auto& [normal, right, up] = g_mapFaces[iFace % 6];
	const double last = resolution > 1 ? static_cast<double>(resolution - 1) : 1.0;
	const double u = -1.0 + 2.0 * static_cast<double>(iI) / last;
	const double v = -1.0 + 2.0 * static_cast<double>(iJ) / last;
	return (normal + right * u + up * v).normalized();
}

auto PlanetShapeMap::sample(const math::vec3d& iDirection) const -> double {
	if (resolution < 2 || radii.size() < size_t{6} * resolution * resolution)
		return 1.0;
	const uint8_t face = faceOf(iDirection);
	const auto& [normal, right, up] = g_mapFaces[face];
	const double along = iDirection * normal;
	if (!(along > 0.0))
		return 1.0;
	const double last = static_cast<double>(resolution - 1);
	const double fu = std::clamp(((iDirection * right) / along + 1.0) * 0.5 * last, 0.0, last);
	const double fv = std::clamp(((iDirection * up) / along + 1.0) * 0.5 * last, 0.0, last);
	const auto i0 = std::min(static_cast<uint32_t>(fu), resolution - 2);
	const auto j0 = std::min(static_cast<uint32_t>(fv), resolution - 2);
	const double tu = fu - static_cast<double>(i0);
	const double tv = fv - static_cast<double>(j0);
	const size_t base = size_t{face} * resolution * resolution;
	const auto at = [&](const uint32_t iI, const uint32_t iJ) -> double {
		return static_cast<double>(radii[base + size_t{iJ} * resolution + iI]);
	};
	const double bottom = at(i0, j0) + (at(i0 + 1, j0) - at(i0, j0)) * tu;
	const double top = at(i0, j0 + 1) + (at(i0 + 1, j0 + 1) - at(i0, j0 + 1)) * tu;
	return bottom + (top - bottom) * tv;
}

auto buildPlanetShapeMap(const std::span<const math::vec3> iPositions, const std::span<const uint32_t> iIndices,
						 const uint32_t iResolution) -> PlanetShapeMap {
	PlanetShapeMap map;
	const size_t triangles = iIndices.size() / 3;
	if (triangles == 0 || iPositions.empty() || iResolution < 2)
		return map;
	std::vector<math::vec3d> points;
	points.reserve(iPositions.size());
	for (const auto& position: iPositions) points.push_back(toDouble(position));
	const auto vertex = [&](const size_t iTriangle, const size_t iCorner) -> const math::vec3d& {
		return points[std::min<size_t>(iIndices[iTriangle * 3 + iCorner], points.size() - 1)];
	};
	// Centre of mass of the enclosed volume: the signed tetrahedra from the origin.
	math::vec3d moment{0.0, 0.0, 0.0};
	double volume = 0.0;
	for (size_t triangle = 0; triangle < triangles; ++triangle) {
		const auto& a = vertex(triangle, 0);
		const auto& b = vertex(triangle, 1);
		const auto& c = vertex(triangle, 2);
		const double signedVolume = (a * (b ^ c)) / 6.0;
		volume += signedVolume;
		moment = moment + (a + b + c) * (signedVolume / 4.0);
	}
	math::vec3d centre{0.0, 0.0, 0.0};
	if (std::abs(volume) > 1e-12) {
		centre = moment * (1.0 / volume);
	} else {
		for (const auto& point: points) centre = centre + point;
		centre = centre * (1.0 / static_cast<double>(points.size()));
	}
	map.resolution = iResolution;
	map.radii.assign(size_t{6} * iResolution * iResolution, -1.f);
	double farthest = 0.0;
	for (uint8_t face = 0; face < 6; ++face) {
		double faceSum = 0.0;
		size_t faceHits = 0;
		const size_t base = size_t{face} * iResolution * iResolution;
		for (uint32_t j = 0; j < iResolution; ++j)
			for (uint32_t i = 0; i < iResolution; ++i) {
				const math::vec3d direction = map.getDirection(face, i, j);
				double hit = -1.0;
				for (size_t triangle = 0; triangle < triangles; ++triangle)
					hit = std::max(hit, rayTriangle(centre, direction, vertex(triangle, 0), vertex(triangle, 1),
													vertex(triangle, 2)));
				if (hit > 0.0) {
					map.radii[base + size_t{j} * iResolution + i] = static_cast<float>(hit);
					faceSum += hit;
					++faceHits;
					farthest = std::max(farthest, hit);
				}
			}
		const auto fill = static_cast<float>(faceHits > 0 ? faceSum / static_cast<double>(faceHits) : 0.0);
		for (size_t index = base; index < base + size_t{iResolution} * iResolution; ++index)
			if (map.radii[index] < 0.f)
				map.radii[index] = fill;
	}
	if (!(farthest > 0.0))
		return {};
	for (auto& radius: map.radii) radius = std::max(static_cast<float>(static_cast<double>(radius) / farthest), 0.01f);
	return map;
}

}// namespace owl::renderer
