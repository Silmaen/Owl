/**
 * @file ShadowCascades.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/ShadowCascades.h"

#include "math/linAlgebra.h"
#include "math/matrixCreation.h"
#include "renderer/ClipSpace.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace owl::renderer {

namespace {
// Distance the light camera is pulled back behind each cascade, so off-screen casters still cast.
constexpr float g_minCasterPullBack = 20.f;

auto toVec3(const math::vec4& iPoint) -> math::vec3 {
	return {iPoint.x() / iPoint.w(), iPoint.y() / iPoint.w(), iPoint.z() / iPoint.w()};
}

auto lightProjection(const float iRadius, const float iFar) -> math::mat4 {
	return math::orthoReversedZ(-iRadius, iRadius, -iRadius, iRadius, 0.f, iFar);
}

}// namespace

auto computeShadowCascades(const Camera& iCamera, const ShadowCascadeSettings& iSettings) -> ShadowCascades {
	ShadowCascades result;
	if (iSettings.lightDirection.normSq() < 1e-8f)
		return result;
	const math::vec3 forward = iSettings.lightDirection.normalized();
	const math::vec3 worldUp = std::abs(forward.y()) > 0.99f ? math::vec3{1.f, 0.f, 0.f} : math::vec3{0.f, 1.f, 0.f};
	const math::vec3 right = (forward ^ worldUp).normalized();
	const math::vec3 up = right ^ forward;

	// Corners on the near plane and halfway in depth, relative to the eye: precise far away, finite at any far.
	const math::vec4 eye4 = inverse(iCamera.getView()) * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec3 eye{eye4.x(), eye4.y(), eye4.z()};
	const math::mat4 relativeView = cameraRelativeView(iCamera.getView());
	const math::mat4 inverseViewProjection = inverse(iCamera.getProjection() * relativeView);
	std::array<math::vec3, 4> nearCorners{};
	std::array<math::vec3, 4> midCorners{};
	for (uint32_t corner = 0; corner < 4; ++corner) {
		const float x = (corner & 1u) != 0 ? 1.f : -1.f;
		const float y = (corner & 2u) != 0 ? 1.f : -1.f;
		nearCorners[corner] = toVec3(inverseViewProjection * math::vec4{x, y, g_nearDepth, 1.f});
		midCorners[corner] = toVec3(inverseViewProjection * math::vec4{x, y, 0.5f * (g_nearDepth + g_farDepth), 1.f});
	}
	const math::vec4 viewAxis = relativeView.row(2);
	const auto viewDepth = [&viewAxis](const math::vec3& iPoint) -> float {
		return -(viewAxis.x() * iPoint.x() + viewAxis.y() * iPoint.y() + viewAxis.z() * iPoint.z() + viewAxis.w());
	};
	const float nearDepth = viewDepth(nearCorners[0]);
	const float midDepth = viewDepth(midCorners[0]);
	if (midDepth <= nearDepth)
		return result;
	const math::vec4 farPoint = inverseViewProjection * math::vec4{0.f, 0.f, g_farDepth, 1.f};
	const float farDepth =
			std::abs(farPoint.w()) > 1e-12f ? viewDepth(toVec3(farPoint)) : std::numeric_limits<float>::infinity();
	const float maxDepth = std::clamp(iSettings.shadowDistance, nearDepth + 0.01f, farDepth);
	const uint32_t count = std::clamp(iSettings.cascadeCount, 1u, g_maxShadowCascades);
	const float safeNear = std::max(nearDepth, 0.01f);
	const auto resolution = static_cast<float>(std::max(iSettings.resolution, 1u));

	// Explicit splits end the first cascades; the others share the rest of the distance by the blend.
	const uint32_t explicitCount = std::min(static_cast<uint32_t>(iSettings.splits.size()), count);
	std::array<float, g_maxShadowCascades> ends{};
	float explicitEnd = nearDepth;
	for (uint32_t index = 0; index < explicitCount; ++index) {
		explicitEnd = std::clamp(iSettings.splits[index], explicitEnd + 0.01f, std::max(maxDepth, explicitEnd + 0.01f));
		ends[index] = explicitEnd;
	}
	const auto remainingCount = static_cast<float>(count - explicitCount);
	const float blendNear = std::max(explicitEnd, safeNear);
	for (uint32_t index = explicitCount; index < count; ++index) {
		const float fraction = static_cast<float>(index + 1 - explicitCount) / remainingCount;
		const float uniformSplit = explicitEnd + (maxDepth - explicitEnd) * fraction;
		const float logSplit = blendNear * std::pow(std::max(maxDepth, blendNear) / blendNear, fraction);
		ends[index] = iSettings.splitBlend * logSplit + (1.f - iSettings.splitBlend) * uniformSplit;
	}

	float sliceStart = nearDepth;
	for (uint32_t index = 0; index < count; ++index) {
		const float sliceEnd = ends[index];

		// Slice corners: the depth is linear along each corner ray.
		std::array<math::vec3, 8> slice{};
		const float startT = (sliceStart - nearDepth) / (midDepth - nearDepth);
		const float endT = (sliceEnd - nearDepth) / (midDepth - nearDepth);
		math::vec3 centre{0.f, 0.f, 0.f};
		for (uint32_t corner = 0; corner < 4; ++corner) {
			const math::vec3 ray = midCorners[corner] - nearCorners[corner];
			slice[corner] = nearCorners[corner] + ray * startT;
			slice[corner + 4] = nearCorners[corner] + ray * endT;
		}
		for (const auto& point: slice) centre += point;
		centre = centre * (1.f / 8.f);
		float radius = 0.f;
		for (const auto& point: slice) radius = std::max(radius, (point - centre).norm());
		centre += eye;
		radius = std::ceil(radius * 16.f) / 16.f;
		const float sliceRadius = radius;
		if (index > 0 && iSettings.coverageMargin > 0.f)
			radius = std::ceil(radius * (1.f + iSettings.coverageMargin) * 16.f) / 16.f;

		// Snap the centre to the texel grid of the light view, the grid going through the snap origin.
		const float texel = 2.f * radius / resolution;
		const math::vec3 fromSnap = centre - iSettings.snapOrigin;
		const float alongRight = fromSnap * right;
		const float alongUp = fromSnap * up;
		centre += right * (std::floor(alongRight / texel) * texel - alongRight) +
				  up * (std::floor(alongUp / texel) * texel - alongUp);

		const float pullBack = std::max(radius, g_minCasterPullBack);
		const math::vec3 lightEye = centre - forward * (radius + pullBack);
		math::mat4 lightWorld = math::identity<float, 4>();
		for (uint32_t row = 0; row < 3; ++row) {
			lightWorld(row, 0) = right[row];
			lightWorld(row, 1) = up[row];
			lightWorld(row, 2) = -forward[row];
			lightWorld(row, 3) = lightEye[row];
		}
		auto& cascade = result.cascades[index];
		cascade.camera = Camera{lightProjection(radius, 2.f * radius + pullBack)};
		cascade.camera.setTransform(lightWorld);
		cascade.splitDepth = sliceEnd;
		cascade.texelWorldSize = texel;
		cascade.depthRange = 2.f * radius + pullBack;
		cascade.center = centre;
		cascade.sliceRadius = sliceRadius;
		cascade.coverRadius = radius;
		sliceStart = sliceEnd;
	}
	result.count = count;
	return result;
}

}// namespace owl::renderer
