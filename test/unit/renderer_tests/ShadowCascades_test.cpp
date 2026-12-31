/**
 * @file ShadowCascades_test.cpp
 * @author Silmaen
 * @date 21/10/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <math/linAlgebra.h>
#include <math/matrixCreation.h>
#include <renderer/ClipSpace.h>
#include <renderer/ShadowCascades.h>
#include <renderer/gpu/RenderDevice.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

using namespace owl;
using namespace owl::renderer;

namespace {
class ShadowCascadesTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		mp_renderer = owl::mkUniq<owl::renderer::Renderer>(owl::renderer::gpu::RenderAPI::Type::Null);
	}

	void TearDown() override {
		mp_renderer.reset();
		core::Log::invalidate();
	}
	/// The renderer of the test, created in SetUp.
	owl::uniq<owl::renderer::Renderer> mp_renderer;
};

auto viewCamera() -> Camera {
	Camera camera{math::perspectiveReversedZ(0.8f, 16.f / 9.f, 0.1f, 100.f)};
	camera.setTransform(math::translate(math::identity<float, 4>(), math::vec3{0.f, 2.f, 0.f}));
	return camera;
}

auto project(const Camera& iCamera, const math::vec3& iPoint) -> math::vec3 {
	const math::vec4 clip = iCamera.getViewProjection() * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	return {clip.x() / clip.w(), clip.y() / clip.w(), clip.z() / clip.w()};
}

}// namespace

TEST_F(ShadowCascadesTest, explicitSplitsEndTheFirstCascades) {
	const std::array<float, 2> splits{5.f, 12.f};
	const auto cascades = computeShadowCascades(
			viewCamera(),
			{.lightDirection = {0.3f, -1.f, -0.2f}, .shadowDistance = 40.f, .cascadeCount = 4, .splits = splits});
	ASSERT_EQ(cascades.count, 4u);
	EXPECT_NEAR(cascades.cascades[0].splitDepth, 5.f, 1e-3f);
	EXPECT_NEAR(cascades.cascades[1].splitDepth, 12.f, 1e-3f);
	EXPECT_GT(cascades.cascades[2].splitDepth, 12.f);
	EXPECT_GT(cascades.cascades[3].splitDepth, cascades.cascades[2].splitDepth);
	EXPECT_NEAR(cascades.cascades[3].splitDepth, 40.f, 1e-2f);
}

TEST_F(ShadowCascadesTest, explicitSplitsStayIncreasingAndWithinTheDistance) {
	const std::array<float, 3> splits{30.f, 10.f, 500.f};
	const auto cascades = computeShadowCascades(
			viewCamera(),
			{.lightDirection = {0.3f, -1.f, -0.2f}, .shadowDistance = 40.f, .cascadeCount = 3, .splits = splits});
	ASSERT_EQ(cascades.count, 3u);
	EXPECT_LT(cascades.cascades[0].splitDepth, cascades.cascades[1].splitDepth);
	EXPECT_LT(cascades.cascades[1].splitDepth, cascades.cascades[2].splitDepth);
	EXPECT_LE(cascades.cascades[2].splitDepth, 40.01f);
}

TEST_F(ShadowCascadesTest, aUniformBlendSplitsEvenly) {
	const auto cascades = computeShadowCascades(
			viewCamera(),
			{.lightDirection = {0.3f, -1.f, -0.2f}, .shadowDistance = 40.1f, .cascadeCount = 2, .splitBlend = 0.f});
	ASSERT_EQ(cascades.count, 2u);
	EXPECT_NEAR(cascades.cascades[0].splitDepth, 0.5f * (0.1f + 40.1f), 1e-2f);
}

TEST_F(ShadowCascadesTest, splitsTheShadowDistanceNearestFirst) {
	const auto cascades = computeShadowCascades(
			viewCamera(), {.lightDirection = {0.3f, -1.f, -0.2f}, .shadowDistance = 40.f, .cascadeCount = 4});
	ASSERT_EQ(cascades.count, 4u);
	float previous = 0.f;
	for (uint32_t index = 0; index < cascades.count; ++index) {
		EXPECT_GT(cascades.cascades[index].splitDepth, previous);
		EXPECT_GT(cascades.cascades[index].texelWorldSize, 0.f);
		previous = cascades.cascades[index].splitDepth;
	}
	EXPECT_NEAR(previous, 40.f, 1e-3f);
}

TEST_F(ShadowCascadesTest, aVisiblePointFallsInsideItsCascade) {
	const auto cascades = computeShadowCascades(
			viewCamera(), {.lightDirection = {0.3f, -1.f, -0.2f}, .shadowDistance = 40.f, .cascadeCount = 2});
	ASSERT_EQ(cascades.count, 2u);
	// 5 units in front of the camera, on the ground: inside the first cascade.
	const math::vec3 ndc = project(cascades.cascades[0].camera, {0.5f, 0.f, -5.f});
	EXPECT_LT(std::abs(ndc.x()), 1.f);
	EXPECT_LT(std::abs(ndc.y()), 1.f);
	EXPECT_GT(ndc.z(), renderer::g_farDepth);
	EXPECT_LT(ndc.z(), renderer::g_nearDepth);
	// A caster above it, towards the light, is nearer to the light: a larger reversed-Z depth.
	const math::vec3 caster =
			project(cascades.cascades[0].camera, math::vec3{0.5f, 0.f, -5.f} + math::vec3{-0.3f, 1.f, 0.2f});
	EXPECT_GT(caster.z(), ndc.z());
}

TEST_F(ShadowCascadesTest, theDepthRangeTurnsAStoredDepthIntoADistance) {
	const math::vec3 direction = math::vec3{0.3f, -1.f, -0.2f}.normalized();
	const auto cascades = computeShadowCascades(
			viewCamera(), {.lightDirection = direction, .shadowDistance = 40.f, .cascadeCount = 2});
	ASSERT_EQ(cascades.count, 2u);
	const auto& cascade = cascades.cascades[1];
	ASSERT_GT(cascade.depthRange, 0.f);
	const math::vec3 point{0.5f, 0.f, -12.f};
	const math::vec3 casterAbove = point - direction * 2.f;
	const float receiver = (1.f - project(cascade.camera, point).z()) * cascade.depthRange;
	const float caster = (1.f - project(cascade.camera, casterAbove).z()) * cascade.depthRange;
	EXPECT_NEAR(receiver - caster, 2.f, 1e-3f);
}

TEST_F(ShadowCascadesTest, aNullDirectionGivesNoCascade) {
	EXPECT_EQ(computeShadowCascades(viewCamera(), {.lightDirection = {0.f, 0.f, 0.f}}).count, 0u);
}

TEST_F(ShadowCascadesTest, theCascadesDoNotMoveWithASubTexelCameraShift) {
	Camera moved{math::perspectiveReversedZ(0.8f, 16.f / 9.f, 0.1f, 100.f)};
	moved.setTransform(math::translate(math::identity<float, 4>(), math::vec3{0.0001f, 2.f, 0.f}));
	const ShadowCascadeSettings settings{.lightDirection = {0.f, -1.f, 0.f}, .shadowDistance = 30.f, .cascadeCount = 1};
	const auto reference = computeShadowCascades(viewCamera(), settings);
	const auto shifted = computeShadowCascades(moved, settings);
	const math::vec3 a = project(reference.cascades[0].camera, {1.f, 0.f, -3.f});
	const math::vec3 b = project(shifted.cascades[0].camera, {1.f, 0.f, -3.f});
	EXPECT_NEAR(a.x(), b.x(), 1e-5f);
	EXPECT_NEAR(a.y(), b.y(), 1e-5f);
}

namespace {

// The light of these tests points down the y axis: its right axis is z and its up axis is x.
auto texelsBetween(const float iCentre, const float iPoint, const float iTexel) -> double {
	return (static_cast<double>(iCentre) - static_cast<double>(iPoint)) / static_cast<double>(iTexel);
}

auto fractionOf(const double iTexels) -> double { return iTexels - std::floor(iTexels); }

// Distance between two fractions of a texel, across the wrap at a whole texel.
auto wrappedDistance(const double iFirst, const double iSecond) -> double {
	const double difference = iFirst - iSecond;
	return std::abs(difference - std::round(difference));
}

}// namespace

TEST_F(ShadowCascadesTest, aZeroSnapOriginLeavesTheGridOfTheOrigin) {
	const ShadowCascadeSettings settings{.lightDirection = {0.f, -1.f, 0.f}, .shadowDistance = 30.f, .cascadeCount = 2};
	ShadowCascadeSettings explicitZero = settings;
	explicitZero.snapOrigin = math::vec3{0.f, 0.f, 0.f};
	const auto defaulted = computeShadowCascades(viewCamera(), settings);
	const auto zero = computeShadowCascades(viewCamera(), explicitZero);
	ASSERT_EQ(zero.count, 2u);
	for (uint32_t index = 0; index < zero.count; ++index) {
		const auto& cascade = zero.cascades[index];
		EXPECT_EQ(cascade.center.x(), defaulted.cascades[index].center.x());
		EXPECT_EQ(cascade.center.y(), defaulted.cascades[index].center.y());
		EXPECT_EQ(cascade.center.z(), defaulted.cascades[index].center.z());
		const double alongRight = texelsBetween(cascade.center.z(), 0.f, cascade.texelWorldSize);
		EXPECT_NEAR(alongRight, std::round(alongRight), 1e-3);
	}
}

TEST_F(ShadowCascadesTest, theGridGoesThroughTheGroundThatMoves) {
	const math::vec3 ground{0.f, 0.f, -5.f};
	const std::array<math::vec3, 3> offsets{math::vec3{0.37f, 0.f, -0.81f}, math::vec3{1.13f, 0.2f, 0.44f},
											math::vec3{-0.62f, 0.f, 2.07f}};
	ShadowCascadeSettings settings{.lightDirection = {0.f, -1.f, 0.f}, .shadowDistance = 30.f, .cascadeCount = 1};
	std::array<double, offsets.size()> fractions{};
	for (size_t index = 0; index < offsets.size(); ++index) {
		const math::vec3& offset = offsets[index];
		Camera camera{math::perspectiveReversedZ(0.8f, 16.f / 9.f, 0.1f, 100.f)};
		camera.setTransform(math::translate(math::identity<float, 4>(), math::vec3{0.f, 2.f, 0.f} + offset));
		const math::vec3 moved = ground + offset;
		settings.snapOrigin = moved;
		const auto snapped = computeShadowCascades(camera, settings);
		const auto& cascade = snapped.cascades[0];
		const double alongRight = texelsBetween(cascade.center.z(), moved.z(), cascade.texelWorldSize);
		const double alongUp = texelsBetween(cascade.center.x(), moved.x(), cascade.texelWorldSize);
		EXPECT_NEAR(alongRight, std::round(alongRight), 1e-3);
		EXPECT_NEAR(alongUp, std::round(alongUp), 1e-3);
		// Without the snap origin, the same ground point sits at a different place of its texel at each step.
		settings.snapOrigin = math::vec3{0.f, 0.f, 0.f};
		fractions[index] = fractionOf(texelsBetween(moved.z(), 0.f, cascade.texelWorldSize));
	}
	double maxDrift = 0.0;
	for (const double fraction: fractions) maxDrift = std::max(maxDrift, wrappedDistance(fraction, fractions[0]));
	EXPECT_GT(maxDrift, 0.1);
}

TEST_F(ShadowCascadesTest, aTurningPlanetKeepsItsGroundOnTheGrid) {
	using Point = std::array<double, 3>;
	constexpr double radius = 600000.0;
	const double pi = std::acos(-1.0);
	// A point of the planet at (0, R + 2, along) about its centre (0, -R, 0), turned about the x axis by the angle.
	const auto onPlanet = [](const double iAngle, const double iAlong) -> Point {
		const double up = radius + 2.0;
		return {0.0, -radius + up * std::cos(iAngle) - iAlong * std::sin(iAngle),
				up * std::sin(iAngle) + iAlong * std::cos(iAngle)};
	};
	const Point origin = onPlanet(0.0, 0.0);
	const auto relative = [&origin](const Point& iPoint) -> math::vec3 {
		return math::vec3{static_cast<float>(iPoint[0] - origin[0]), static_cast<float>(iPoint[1] - origin[1]),
						  static_cast<float>(iPoint[2] - origin[2])};
	};
	// A tenth of a degree in total, in ten steps; the camera rides the ground and the snap origin is the camera.
	const double step = 0.1 * pi / 180.0 / 10.0;
	const ShadowCascadeSettings settings{.lightDirection = {0.f, -1.f, 0.f}, .shadowDistance = 30.f, .cascadeCount = 1};
	double previous = 0.0;
	double firstWithoutSnap = 0.0;
	double maxDriftWithoutSnap = 0.0;
	for (int frame = 0; frame <= 10; ++frame) {
		const double angle = step * frame;
		const math::vec3 eye = relative(onPlanet(angle, 0.0));
		const math::vec3 ground = relative(onPlanet(angle, 3.0));
		Camera camera{math::perspectiveReversedZ(0.8f, 16.f / 9.f, 0.1f, 100.f)};
		camera.setTransform(math::translate(math::identity<float, 4>(), eye));
		ShadowCascadeSettings snapped = settings;
		snapped.snapOrigin = eye;
		const auto cascades = computeShadowCascades(camera, snapped);
		ASSERT_EQ(cascades.count, 1u);
		const auto& cascade = cascades.cascades[0];
		const double fraction = fractionOf(texelsBetween(ground.z(), cascade.center.z(), cascade.texelWorldSize));
		if (frame > 0) {
			EXPECT_LT(wrappedDistance(fraction, previous), 0.02);
		}
		previous = fraction;
		// The same frame without the snap origin: the ground drifts across the texels of the fixed grid.
		const auto fixed = computeShadowCascades(camera, settings);
		const double fixedFraction = fractionOf(texelsBetween(ground.z(), 0.f, fixed.cascades[0].texelWorldSize));
		if (frame == 0)
			firstWithoutSnap = fixedFraction;
		maxDriftWithoutSnap = std::max(maxDriftWithoutSnap, wrappedDistance(fixedFraction, firstWithoutSnap));
	}
	EXPECT_GT(maxDriftWithoutSnap, 0.1);
}
