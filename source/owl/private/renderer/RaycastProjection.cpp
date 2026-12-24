/**
 * @file RaycastProjection.cpp
 * @author Silmaen
 * @date 24/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "owlpch.h"

#include "renderer/RaycastProjection.h"

#include "math/matrixCreation.h"
#include "math/trigonometry.h"

#include <cmath>

namespace owl::renderer::raycast {

namespace {

auto planar(const math::vec4& iDirection, const math::vec2& iFallback) -> math::vec2 {
	constexpr float epsilon = 1e-5f;
	math::vec2 result{iDirection.x(), iDirection.y()};
	if (result.normSq() < epsilon)
		return iFallback;
	result.normalize();
	return result;
}

}// namespace

auto makeCamera(const Camera& iCamera, const float iFovDegrees) -> Camera {
	const math::mat4 toWorld = inverse(iCamera.getView());
	const math::vec4 eye = toWorld * math::vec4{0.f, 0.f, 0.f, 1.f};
	const math::vec2 forward = planar(toWorld * math::vec4{0.f, 1.f, 0.f, 0.f}, {0.f, 1.f});
	const math::vec2 right = planar(toWorld * math::vec4{1.f, 0.f, 0.f, 0.f}, {1.f, 0.f});
	const float halfTan = std::tan(math::radians(iFovDegrees) * 0.5f);
	// A wall one unit high at one unit fills the screen height: the vertical half-angle has a tangent of 0.5.
	Camera camera{math::perspectiveReversedZ(2.f * std::atan(0.5f), 2.f * halfTan, g_near, g_far)};
	math::mat4 transform = math::identity<float, 4>();
	transform(0, 0) = right.x();
	transform(1, 0) = right.y();
	transform(2, 0) = 0.f;
	transform(0, 1) = 0.f;
	transform(1, 1) = 0.f;
	transform(2, 1) = 1.f;
	transform(0, 2) = -forward.x();
	transform(1, 2) = -forward.y();
	transform(2, 2) = 0.f;
	transform(0, 3) = eye.x();
	transform(1, 3) = eye.y();
	transform(2, 3) = 0.f;
	camera.setTransform(transform);
	return camera;
}

}// namespace owl::renderer::raycast
