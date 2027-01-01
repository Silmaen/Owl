/**
 * @file ShadowCache_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <math/linAlgebra.h>
#include <math/matrixCreation.h>
#include <renderer/ClipSpace.h>
#include <renderer/QualitySettings.h>
#include <renderer/ShadowCache.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <tuple>

using namespace owl;
using namespace owl::renderer;

namespace {

auto cameraAt(const math::vec3& iPosition) -> Camera {
	Camera camera{math::perspectiveReversedZ(0.8f, 16.f / 9.f, 0.1f, 500.f)};
	camera.setTransform(math::translate(math::identity<float, 4>(), iPosition));
	return camera;
}

const math::vec3 g_down{0.f, -1.f, 0.f};
constexpr uint32_t g_size = 1024;
const ShadowCachePolicy g_policy{.refreshFrames = 4, .maxLightTurn = 0.005f, .coverageMargin = 0.1f};

auto fit(const Camera& iCamera, const ShadowCachePolicy& iPolicy = g_policy) -> ShadowCascades {
	return computeShadowCascades(iCamera, {.lightDirection = g_down,
										   .shadowDistance = 200.f,
										   .cascadeCount = 4,
										   .resolution = g_size,
										   .coverageMargin = iPolicy.isEnabled() ? iPolicy.coverageMargin : 0.f});
}

auto project(const Camera& iCamera, const math::vec3& iPoint) -> math::vec3 {
	const math::vec4 clip = iCamera.getViewProjection() * math::vec4{iPoint.x(), iPoint.y(), iPoint.z(), 1.f};
	return {clip.x() / clip.w(), clip.y() / clip.w(), clip.z() / clip.w()};
}

// A planet of a hundred kilometres under the origin, turned about the z axis.
auto spinningPlanet(const double iAngle) -> ShadowBody {
	return {.id = 5,
			.pose = {.centre = {0.0, -1e5, 0.0},
					 .axisX = {std::cos(iAngle), std::sin(iAngle), 0.0},
					 .axisY = {-std::sin(iAngle), std::cos(iAngle), 0.0}},
			.radius = 1e5};
}

// No map is drawn for its age within a test.
const ShadowCachePolicy g_patient{.refreshFrames = 30};
// A box in front of the camera that only the last cascade covers.
const math::box3f g_ahead{{-1.f, 0.f, -151.f}, {1.f, 2.f, -149.f}};
constexpr uint32_t g_rocket = 7;

// A cache whose cascades were drawn, updated with changes a frame at a time under a still camera.
struct StillView {
	ShadowCascadeCache cache;
	ShadowCascades cascades = fit(cameraAt({0.f, 2.f, 0.f}));

	StillView() { std::ignore = update({}); }

	auto update(const ShadowChanges& iChanges) -> ShadowRedraw {
		return cache.update(cascades, g_down, g_size, {}, iChanges, g_patient)[3];
	}
};

}// namespace

TEST(ShadowCache, aDisabledPolicyDrawsEveryCascade) {
	ShadowCascadeCache cache;
	const ShadowCachePolicy off{};
	EXPECT_FALSE(off.isEnabled());
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}), off);
	for (int frame = 0; frame < 3; ++frame) {
		const auto decision = cache.update(cascades, g_down, g_size, {}, {}, off);
		for (uint32_t index = 0; index < cascades.count; ++index) EXPECT_EQ(decision[index], ShadowRedraw::EveryFrame);
	}
}

TEST(ShadowCache, aStillCameraKeepsTheFarCascades) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	const auto first = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
	EXPECT_EQ(first[0], ShadowRedraw::EveryFrame);
	EXPECT_EQ(first[1], ShadowRedraw::Missing);
	EXPECT_EQ(first[3], ShadowRedraw::Missing);
	const auto second = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
	EXPECT_EQ(second[0], ShadowRedraw::EveryFrame);
	EXPECT_EQ(second[1], ShadowRedraw::Kept);
	EXPECT_EQ(second[2], ShadowRedraw::Kept);
	EXPECT_EQ(second[3], ShadowRedraw::Kept);
}

TEST(ShadowCache, oldCascadesAreDrawnAgainOneAFrame) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
	uint32_t expired = 0;
	for (uint32_t frame = 1; frame < 12; ++frame) {
		const auto decision = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
		uint32_t thisFrame = 0;
		for (uint32_t index = 1; index < cascades.count; ++index)
			thisFrame += decision[index] == ShadowRedraw::Expired ? 1 : 0;
		EXPECT_LE(thisFrame, g_policy.refreshBudget);
		expired += thisFrame;
	}
	// Three far cascades, each drawn again about every four frames over eleven frames.
	EXPECT_GE(expired, 6u);
}

TEST(ShadowCache, aTurnedLightDrawsTheCascadesAgain) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
	const math::vec3 slightly = math::vec3{0.001f, -1.f, 0.f}.normalized();
	EXPECT_EQ(cache.update(cascades, slightly, g_size, {}, {}, g_policy)[2], ShadowRedraw::Kept);
	const math::vec3 turned = math::vec3{0.1f, -1.f, 0.f}.normalized();
	EXPECT_EQ(cache.update(cascades, turned, g_size, {}, {}, g_policy)[2], ShadowRedraw::LightTurned);
}

TEST(ShadowCache, anotherSizeDrawsTheCascadesAgain) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
	EXPECT_EQ(cache.update(cascades, g_down, g_size / 2, {}, {}, g_policy)[1], ShadowRedraw::Settings);
}

TEST(ShadowCache, aKeptCascadeHoldsWhileTheSliceStaysInsideItsMargin) {
	ShadowCascadeCache cache;
	std::ignore = cache.update(fit(cameraAt({0.f, 2.f, 0.f})), g_down, g_size, {}, {}, g_policy);
	// A step of a few centimetres stays well inside the margin of the far cascades.
	const auto stepped = fit(cameraAt({0.05f, 2.f, 0.f}));
	EXPECT_EQ(cache.update(stepped, g_down, g_size, {}, {}, g_policy)[3], ShadowRedraw::Kept);
	// A walk of a hundred metres leaves the coverage of every far cascade.
	const auto walked = fit(cameraAt({100.f, 2.f, 0.f}));
	const auto decision = cache.update(walked, g_down, g_size, {}, {}, g_policy);
	EXPECT_EQ(decision[1], ShadowRedraw::FitMoved);
	EXPECT_EQ(decision[3], ShadowRedraw::FitMoved);
}

TEST(ShadowCache, aMovedCasterDrawsTheCascadesItTouches) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
	// A box beyond every cascade touches none.
	const std::array farAway{ShadowChange{.box = math::box3f{{5000.f, 0.f, 5000.f}, {5001.f, 1.f, 5001.f}}}};
	const auto untouched = cache.update(cascades, g_down, g_size, {}, {.boxes = farAway}, g_policy);
	EXPECT_EQ(untouched[1], ShadowRedraw::Kept);
	EXPECT_EQ(untouched[3], ShadowRedraw::Kept);
	// A box in front of the camera, 150 m away, lies in the last cascade.
	const std::array ahead{ShadowChange{.box = math::box3f{{-1.f, 0.f, -151.f}, {1.f, 2.f, -149.f}}}};
	const auto touched = cache.update(cascades, g_down, g_size, {}, {.boxes = ahead}, g_policy);
	EXPECT_EQ(touched[3], ShadowRedraw::CastersChanged);
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.everything = true}, g_policy)[2],
			  ShadowRedraw::CastersChanged);
}

TEST(ShadowCache, boxesRelativeToAnotherOriginAreMovedFirst) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, g_policy);
	// The same box seen from a floating origin 10 km away no longer lies in front of the camera.
	const std::array ahead{ShadowChange{.box = math::box3f{{-1.f, 0.f, -151.f}, {1.f, 2.f, -149.f}}}};
	const auto decision =
			cache.update(cascades, g_down, g_size, {}, {.boxes = ahead, .boxOrigin = {10000.0, 0.0, 0.0}}, g_policy);
	EXPECT_EQ(decision[3], ShadowRedraw::Kept);
}

TEST(ShadowCache, aKeptCascadeFollowsTheOriginOfTheView) {
	ShadowCascadeCache cache;
	std::ignore = cache.update(fit(cameraAt({0.f, 2.f, 0.f})), g_down, g_size, {}, {}, g_policy);
	const auto here = cache.getCascade(2, {0.0, 0.0, 0.0});
	const auto moved = cache.getCascade(2, {100.0, 0.0, 0.0});
	const math::vec3 a = project(here.camera, {10.f, 0.f, -40.f});
	const math::vec3 b = project(moved.camera, {-90.f, 0.f, -40.f});
	EXPECT_NEAR(a.x(), b.x(), 1e-4f);
	EXPECT_NEAR(a.y(), b.y(), 1e-4f);
	EXPECT_NEAR(a.z(), b.z(), 1e-4f);
}

TEST(ShadowCache, theMarginGrowsTheFarCascadesOnly) {
	const auto camera = cameraAt({0.f, 2.f, 0.f});
	const auto tight = fit(camera, {});
	const auto grown = fit(camera);
	EXPECT_FLOAT_EQ(grown.cascades[0].coverRadius, tight.cascades[0].coverRadius);
	EXPECT_FLOAT_EQ(tight.cascades[2].coverRadius, tight.cascades[2].sliceRadius);
	EXPECT_GE(grown.cascades[2].coverRadius, grown.cascades[2].sliceRadius * 1.1f);
}

TEST(ShadowCache, aStillLocalLightKeepsItsMap) {
	LocalShadowCache cache;
	const LocalShadowView view{.position = {0.0, 3.0, 0.0}, .range = 10.f, .resolution = 512, .point = true};
	uint32_t budget = 1;
	EXPECT_EQ(cache.update(view, {}, g_policy, budget), ShadowRedraw::Missing);
	EXPECT_EQ(cache.update(view, {}, g_policy, budget), ShadowRedraw::Kept);
	auto moved = view;
	moved.position = {0.0, 3.5, 0.0};
	EXPECT_EQ(cache.update(moved, {}, g_policy, budget), ShadowRedraw::Settings);
	const std::array near{ShadowChange{.box = math::box3f{{2.f, 0.f, 0.f}, {3.f, 1.f, 1.f}}}};
	EXPECT_EQ(cache.update(moved, {.boxes = near}, g_policy, budget), ShadowRedraw::CastersChanged);
	const std::array far{ShadowChange{.box = math::box3f{{50.f, 0.f, 0.f}, {51.f, 1.f, 1.f}}}};
	EXPECT_EQ(cache.update(moved, {.boxes = far}, g_policy, budget), ShadowRedraw::Kept);
	EXPECT_EQ(cache.update(moved, {}, ShadowCachePolicy{}, budget), ShadowRedraw::EveryFrame);
}

TEST(ShadowCache, anOldLocalMapWaitsForTheBudget) {
	LocalShadowCache cache;
	const LocalShadowView view{.position = {0.0, 3.0, 0.0}, .range = 10.f, .resolution = 512};
	uint32_t budget = 0;
	std::ignore = cache.update(view, {}, g_policy, budget);
	for (uint32_t frame = 0; frame < 8; ++frame)
		EXPECT_EQ(cache.update(view, {}, g_policy, budget), ShadowRedraw::Kept);
	budget = 1;
	EXPECT_EQ(cache.update(view, {}, g_policy, budget), ShadowRedraw::Expired);
	EXPECT_EQ(budget, 0u);
}

TEST(ShadowCache, theStatsCountDrawnAndKeptMaps) {
	ShadowCacheStats stats;
	stats.count(ShadowRedraw::EveryFrame, false);
	stats.count(ShadowRedraw::Kept, false);
	stats.count(ShadowRedraw::Kept, false);
	stats.count(ShadowRedraw::Missing, true);
	stats.count(ShadowRedraw::Kept, true);
	stats.count(ShadowRedraw::EveryFrame, true, 3);
	EXPECT_EQ(stats, (ShadowCacheStats{.cascadesDrawn = 1,
									   .cascadesReused = 2,
									   .localDrawn = 4,
									   .localReused = 1,
									   .reasons = {3, 4, 1, 0, 0, 0, 0, 0}}));
	EXPECT_STREQ(getShadowRedrawName(ShadowRedraw::Kept), "kept");
	EXPECT_STREQ(getShadowRedrawName(ShadowRedraw::Expired), "expired");
}

TEST(ShadowCache, theLowerPresetsKeepTheirMaps) {
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::Low).shadowCacheFrames, 8u);
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::Medium).shadowCacheFrames, 4u);
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::High).shadowCacheFrames, 1u);
	EXPECT_EQ(QualitySettings::fromPreset(QualityPreset::Ultra).shadowCacheFrames, 1u);
	EXPECT_EQ((QualitySettings{.shadowCacheFrames = 0}).clamped().shadowCacheFrames, 1u);
	EXPECT_EQ((QualitySettings{.shadowCacheFrames = 99}).clamped().shadowCacheFrames, 30u);
}

TEST(ShadowCache, aSlowDriftAddsUpToARedraw) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	const ShadowCachePolicy patient{.refreshFrames = 30, .maxDriftTexels = 0.5f};
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, patient);
	const float texel = cascades.cascades[3].texelWorldSize;
	const math::box3f ahead{{-1.f, 0.f, -151.f}, {1.f, 2.f, -149.f}};
	const std::array slow{ShadowChange{.box = ahead, .shift = 0.2f * texel}};
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.boxes = slow}, patient)[3], ShadowRedraw::Kept);
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.boxes = slow}, patient)[3], ShadowRedraw::Kept);
	// The third step brings the drift to 0.6 texel.
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.boxes = slow}, patient)[3], ShadowRedraw::CastersChanged);
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.boxes = slow}, patient)[3], ShadowRedraw::Kept);
	const std::array fast{ShadowChange{.box = ahead, .shift = 1.f}};
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.boxes = fast}, patient)[3], ShadowRedraw::CastersChanged);
}

TEST(ShadowCache, aSlowDriftAddsUpForALocalLight) {
	LocalShadowCache cache;
	const LocalShadowView view{.position = {0.0, 3.0, 0.0}, .range = 10.f, .resolution = 512, .point = true};
	uint32_t budget = 0;
	std::ignore = cache.update(view, {}, g_policy, budget);
	const std::array slow{ShadowChange{.box = math::box3f{{2.f, 0.f, 0.f}, {3.f, 1.f, 1.f}}, .shift = 0.008f}};
	EXPECT_EQ(cache.update(view, {.boxes = slow}, g_policy, budget), ShadowRedraw::Kept);
	EXPECT_EQ(cache.update(view, {.boxes = slow}, g_policy, budget), ShadowRedraw::Kept);
	EXPECT_EQ(cache.update(view, {.boxes = slow}, g_policy, budget), ShadowRedraw::CastersChanged);
}

TEST(ShadowCache, aSpinningPlanetDrawsTheCascadesOfAStillWorldAgain) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	const std::array drawn{spinningPlanet(0.0)};
	std::ignore = cache.update(cascades, g_down, g_size, {}, {.bodies = drawn}, g_policy);
	const std::array still{spinningPlanet(0.0)};
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.bodies = still}, g_policy)[3], ShadowRedraw::Kept);
	// A micro-radian moves the ground by a tenth of a metre, under half a texel of the last cascade, not of the second.
	const std::array slow{spinningPlanet(1e-6)};
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.bodies = slow}, g_policy)[3], ShadowRedraw::Kept);
	const std::array turned{spinningPlanet(1e-4)};
	const auto decision = cache.update(cascades, g_down, g_size, {}, {.bodies = turned}, g_policy);
	EXPECT_EQ(decision[1], ShadowRedraw::CastersChanged);
	EXPECT_EQ(decision[3], ShadowRedraw::CastersChanged);
	// A planet the map never saw is drawn.
	const std::array another{spinningPlanet(1e-4), ShadowBody{.id = 9, .radius = 10.0}};
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.bodies = another}, g_policy)[3],
			  ShadowRedraw::CastersChanged);
}

TEST(ShadowCache, theCascadesRideTheSpinningPlanetTheEyeStandsOn) {
	ShadowCascadeCache cache;
	const math::vec3d ground{0.0, 0.0, -40.0};
	const auto start = spinningPlanet(0.0);
	math::vec3 projected{};
	for (int frame = 0; frame < 3; ++frame) {
		// The ground carries the eye, ten metres a frame.
		const std::array bodies{spinningPlanet(1e-4 * frame)};
		const math::vec3d eye = start.pose.carry(bodies[0].pose, {0.0, 2.0, 0.0});
		const auto cascades = fit(cameraAt({static_cast<float>(eye.x()), static_cast<float>(eye.y()), 0.f}));
		const auto decision =
				cache.update(cascades, g_down, g_size, {},
							 {.bodies = bodies, .anchor = {.id = bodies[0].id, .pose = bodies[0].pose}}, g_policy);
		EXPECT_EQ(decision[2], frame == 0 ? ShadowRedraw::Missing : ShadowRedraw::Kept);
		EXPECT_EQ(decision[3], frame == 0 ? ShadowRedraw::Missing : ShadowRedraw::Kept);
		// A point of the ground keeps its texel in the map.
		const math::vec3d now = start.pose.carry(bodies[0].pose, ground);
		const auto here =
				project(cache.getCascade(2, {0.0, 0.0, 0.0}).camera,
						{static_cast<float>(now.x()), static_cast<float>(now.y()), static_cast<float>(now.z())});
		if (frame == 0)
			projected = here;
		EXPECT_NEAR(here.x(), projected.x(), 1.f / g_size);
		EXPECT_NEAR(here.y(), projected.y(), 1.f / g_size);
	}
}

TEST(ShadowCache, theLightTurnsInTheFrameOfTheAnchor) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	ShadowAnchor anchor{.id = 5};
	std::ignore = cache.update(cascades, g_down, g_size, {}, {.anchor = anchor}, g_policy);
	anchor.pose.axisX = {std::cos(0.01), std::sin(0.01), 0.0};
	anchor.pose.axisY = {-std::sin(0.01), std::cos(0.01), 0.0};
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {.anchor = anchor}, g_policy)[3], ShadowRedraw::LightTurned);
	EXPECT_EQ(cache.update(cascades, g_down, g_size, {}, {}, g_policy)[3], ShadowRedraw::FitMoved);
}

TEST(ShadowCache, anOrbitingAssemblyDriftsFromTheWorldNotFromItsAnchor) {
	const auto at = [](const float iX) -> math::mat4 {
		return math::translate(math::identity<float, 4>(), math::vec3{iX, 1.f, -150.f});
	};
	const ShadowMove move{.before = at(0.f),
						  .after = at(8.f),
						  .local = math::box3f{{-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f}},
						  .moved = true};
	const ShadowPose here{};
	const ShadowPose there{.centre = {8.0, 0.0, 0.0}};
	const auto free = measureShadowMove(move, {}, {}, {}, {});
	EXPECT_NEAR(free.shift, 8.f, 1e-5f);
	EXPECT_NEAR(free.box.min().x(), -1.f, 1e-5f);
	EXPECT_NEAR(free.box.max().x(), 9.f, 1e-5f);
	const auto ridden = measureShadowMove(move, {}, {}, here, there);
	EXPECT_NEAR(ridden.shift, 0.f, 1e-5f);
	EXPECT_NEAR(ridden.box.min().x(), 7.f, 1e-5f);
	// The floating origin followed the craft: the same place about another origin.
	auto followed = move;
	followed.after = move.before;
	EXPECT_NEAR(measureShadowMove(followed, {}, {8.0, 0.0, 0.0}, here, there).shift, 0.f, 1e-5f);
	ShadowCascadeCache cache;
	std::ignore = cache.update(fit(cameraAt({0.f, 2.f, 0.f})), g_down, g_size, {}, {.anchor = {.id = 3, .pose = here}},
							   g_policy);
	const std::array boxes{ridden};
	const auto decision = cache.update(fit(cameraAt({8.f, 2.f, 0.f})), g_down, g_size, {},
									   {.boxes = boxes, .anchor = {.id = 3, .pose = there}}, g_policy);
	EXPECT_EQ(decision[1], ShadowRedraw::Kept);
	EXPECT_EQ(decision[3], ShadowRedraw::Kept);
}

TEST(ShadowCache, aTurnInPlaceIsADrift) {
	// A cube turned by a tenth of a radian about its centre: its corners move, its centre does not.
	const ShadowMove move{.after = math::rotate(math::identity<float, 4>(), 0.1f, math::vec3{0.f, 1.f, 0.f}),
						  .local = math::box3f{{-1.f, -1.f, -1.f}, {1.f, 1.f, 1.f}},
						  .moved = true};
	const auto change = measureShadowMove(move, {}, {}, {}, {});
	EXPECT_GE(change.shift, 0.1f * std::sqrt(2.f) * 0.99f);
	EXPECT_LE(change.shift, 0.25f);
	// A caster that appeared tells no drift.
	EXPECT_LT(measureShadowMove({.local = move.local}, {}, {}, {}, {}).shift, 0.f);
}

TEST(ShadowCache, aMovingCasterIsDrawnOverTheKeptMap) {
	StillView view;
	EXPECT_EQ(view.cache.getOverlay(0), ShadowOverlay::Merged);
	const std::array fast{ShadowChange{.box = g_ahead, .shift = 5.f, .caster = g_rocket}};
	// It leaves the map once, then the map stands while it moves.
	EXPECT_EQ(view.update({.boxes = fast}), ShadowRedraw::CastersChanged);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::Drawn);
	EXPECT_TRUE(view.cache.isDrawnOver(g_rocket, 3));
	EXPECT_FALSE(view.cache.isDrawnOver(g_rocket + 1, 3));
	EXPECT_EQ(view.update({.boxes = fast}), ShadowRedraw::Kept);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::Drawn);
	EXPECT_EQ(view.cache.getOverlay(1), ShadowOverlay::None);
	// Standing still it costs no copy, then the map takes it back.
	EXPECT_EQ(view.update({}), ShadowRedraw::Kept);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::Kept);
	uint32_t rest = 1;
	while (rest < 29 && view.update({}) == ShadowRedraw::Kept) ++rest;
	EXPECT_GT(rest, 10u);
	EXPECT_LT(rest, 29u);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::None);
	EXPECT_FALSE(view.cache.isDrawnOver(g_rocket, 3));
}

TEST(ShadowCache, aCasterThatArrivesAndLeavesDrawsNoMapAgain) {
	StillView view;
	const std::array arrival{ShadowChange{.box = g_ahead, .caster = g_rocket, .kind = ShadowChangeKind::Arrived}};
	EXPECT_EQ(view.update({.boxes = arrival}), ShadowRedraw::Kept);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::Drawn);
	const std::array leaving{ShadowChange{.box = g_ahead, .caster = g_rocket, .kind = ShadowChangeKind::Left}};
	EXPECT_EQ(view.update({.boxes = leaving}), ShadowRedraw::Kept);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::None);
	// One the map holds takes its shadow along.
	EXPECT_EQ(view.update({.boxes = leaving}), ShadowRedraw::CastersChanged);
	// One that stays gets its place in the map.
	EXPECT_EQ(view.update({.boxes = arrival}), ShadowRedraw::Kept);
	EXPECT_EQ(view.update({}), ShadowRedraw::CastersChanged);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::None);
}

TEST(ShadowCache, aMapIsDrawnWholeWhenNothingRestsOrWhenItDoesNotLast) {
	StillView moving;
	const std::array fast{ShadowChange{.box = g_ahead, .shift = 5.f, .caster = g_rocket}};
	for (int frame = 0; frame < 3; ++frame) {
		EXPECT_EQ(moving.update({.boxes = fast, .casterCount = 1}), ShadowRedraw::CastersChanged);
		EXPECT_EQ(moving.cache.getOverlay(3), ShadowOverlay::Merged);
	}
	// The ground changes every frame beside the rocket.
	StillView unstable;
	const std::array both{fast[0], ShadowChange{.box = g_ahead}};
	for (int frame = 0; frame < 3; ++frame) {
		EXPECT_EQ(unstable.update({.boxes = both}), ShadowRedraw::CastersChanged);
		EXPECT_EQ(unstable.cache.getOverlay(3), ShadowOverlay::Merged);
	}
	// The ground rests again: the rocket leaves the map.
	EXPECT_EQ(unstable.update({.boxes = fast}), ShadowRedraw::CastersChanged);
	EXPECT_EQ(unstable.cache.getOverlay(3), ShadowOverlay::Drawn);
}

TEST(ShadowCache, animatedCastersAreDrawnOverTheKeptMap) {
	StillView view;
	const std::array smoke{ShadowChange{.box = g_ahead, .kind = ShadowChangeKind::Animated}};
	for (int frame = 0; frame < 2; ++frame) {
		EXPECT_EQ(view.update({.boxes = smoke}), ShadowRedraw::Kept);
		EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::Drawn);
	}
	EXPECT_EQ(view.update({}), ShadowRedraw::Kept);
	EXPECT_EQ(view.cache.getOverlay(3), ShadowOverlay::None);
}

TEST(ShadowCache, aSmallTurnOfTheLightDrawsTheFarCascadesInTurn) {
	ShadowCascadeCache cache;
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, g_patient);
	const math::vec3 turned{std::sin(0.006f), -std::cos(0.006f), 0.f};
	const auto stepped = fit(cameraAt({0.5f, 2.f, 0.f}));
	for (uint32_t frame = 1; frame < 4; ++frame) {
		const auto decision = cache.update(stepped, turned, g_size, {}, {}, g_patient);
		for (uint32_t index = 1; index < 4; ++index) {
			EXPECT_EQ(decision[index], index == frame ? ShadowRedraw::LightTurned : ShadowRedraw::Kept);
			// A cascade that waits is sampled with the fit its map was drawn with.
			const auto& drawn = (index <= frame ? stepped : cascades).cascades[index];
			EXPECT_LT((cache.getCascade(index, {}).center - drawn.center).norm(), 1e-4f);
		}
	}
}

TEST(ShadowCache, twoFramesKeepOneFarRedrawAFrame) {
	ShadowCascadeCache cache;
	const ShadowCachePolicy high{.refreshFrames = 2};
	const auto cascades = fit(cameraAt({0.f, 2.f, 0.f}));
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, high);
	std::ignore = cache.update(cascades, g_down, g_size, {}, {}, high);
	std::array<uint32_t, 4> redraws{};
	for (uint32_t frame = 0; frame < 9; ++frame) {
		const auto decision = cache.update(cascades, g_down, g_size, {}, {}, high);
		uint32_t far = 0;
		for (uint32_t index = 1; index < 4; ++index)
			if (decision[index] != ShadowRedraw::Kept) {
				++far;
				++redraws[index];
			}
		EXPECT_EQ(far, 1u);
	}
	EXPECT_EQ(redraws, (std::array<uint32_t, 4>{0, 3, 3, 3}));
}

TEST(ShadowCache, aCasterOfSeveralPartsIsFollowedAsOne) {
	StillView view;
	// The far part turns fast out of every map, the near one slowly in the last.
	const float texel = view.cascades.cascades[3].texelWorldSize;
	const math::box3f outside{{5000.f, 0.f, 5000.f}, {5001.f, 1.f, 5001.f}};
	const std::array parts{ShadowChange{.box = g_ahead, .shift = 0.001f * texel, .caster = g_rocket},
						   ShadowChange{.box = outside, .shift = 5.f, .caster = g_rocket}};
	EXPECT_EQ(view.update({.boxes = parts}), ShadowRedraw::Kept);
	// The map holds the near part: it is not drawn over it too.
	EXPECT_FALSE(view.cache.isDrawnOver(g_rocket, 3));
	EXPECT_TRUE(view.cache.isDrawnOver(g_rocket, 1));
}
