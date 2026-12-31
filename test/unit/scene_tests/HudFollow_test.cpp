/**
 * @file HudFollow_test.cpp
 * @author Silmaen
 * @date 30/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>
#include <scene/ui/HudFollow.h>
#include <scene/ui/HudLayout.h>

#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <utility>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiRect;
using Follow = scene::component::UiRect::Follow;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};
constexpr math::vec2 g_screen{800.f, 600.f};

class HudFollowTest : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

// A perspective camera at `iEye` looking down -Z, primary, the scene sized to the viewport.
auto makeCamera(scene::Scene& ioScene, const math::vec3& iEye) -> scene::Entity {
	auto camera = ioScene.createEntity("Camera");
	camera.getComponent<scene::component::Transform>().transform.translation() = iEye;
	auto& component = camera.addComponent<scene::component::Camera>();
	component.primary = true;
	component.camera.setPerspective(std::numbers::pi_v<float> / 2.f, 0.1f, 1000.f);
	ioScene.onViewportResize(g_viewport);
	return camera;
}

auto point(const math::vec2& iPosition, const bool iAhead = true) -> std::optional<renderer::ViewportPoint> {
	return renderer::ViewportPoint{.position = iPosition, .ahead = iAhead, .depth = iAhead ? 5.f : -5.f};
}

}// namespace

TEST_F(HudFollowTest, placesThePivotOnThePointPlusTheScaledScreenOffset) {
	const Follow follow{.target = Follow::Target::Point, .screenOffset = {10.f, -4.f}};
	const auto placement = scene::ui::placeFollower(point({100.f, 200.f}), follow, g_screen, 2.f);
	EXPECT_TRUE(placement.visible);
	EXPECT_FALSE(placement.onEdge);
	EXPECT_NEAR(placement.position.x(), 120.f, 1e-4f);
	EXPECT_NEAR(placement.position.y(), 192.f, 1e-4f);
}

TEST_F(HudFollowTest, hidesWithoutPointBehindTheCameraOrOffScreenAsAsked) {
	Follow follow{.target = Follow::Target::Point};
	EXPECT_FALSE(scene::ui::placeFollower(std::nullopt, follow, g_screen, 1.f).visible);
	EXPECT_FALSE(scene::ui::placeFollower(point({100.f, 100.f}, false), follow, g_screen, 1.f).visible);
	follow.hideBehind = false;
	EXPECT_TRUE(scene::ui::placeFollower(point({100.f, 100.f}, false), follow, g_screen, 1.f).visible);
	EXPECT_TRUE(scene::ui::placeFollower(point({-50.f, 100.f}), follow, g_screen, 1.f).visible);
	follow.hideOffscreen = true;
	EXPECT_FALSE(scene::ui::placeFollower(point({-50.f, 100.f}), follow, g_screen, 1.f).visible);
	EXPECT_TRUE(scene::ui::placeFollower(point({50.f, 100.f}), follow, g_screen, 1.f).visible);
}

TEST_F(HudFollowTest, clampedWidgetStaysOnTheScreenEdge) {
	const Follow follow{.target = Follow::Target::Point, .clampToEdge = true, .edgeMargin = 10.f};
	const auto right = scene::ui::placeFollower(point({2000.f, 300.f}), follow, g_screen, 1.f);
	EXPECT_TRUE(right.visible);
	EXPECT_TRUE(right.onEdge);
	EXPECT_NEAR(right.position.x(), 790.f, 1e-3f);
	EXPECT_NEAR(right.position.y(), 300.f, 1e-3f);
	const auto behind = scene::ui::placeFollower(point({400.f, 300.f}, false), follow, g_screen, 1.f);
	EXPECT_TRUE(behind.visible);
	EXPECT_TRUE(behind.onEdge);
	const auto inside = scene::ui::placeFollower(point({400.f, 300.f}), follow, g_screen, 1.f);
	EXPECT_FALSE(inside.onEdge);
}

TEST_F(HudFollowTest, worldPointProjectsThroughThePrimaryCamera) {
	scene::Scene scn;
	makeCamera(scn, {0.f, 0.f, 10.f});
	const auto centre = scn.worldToViewport({0.f, 0.f, 0.f});
	ASSERT_TRUE(centre.has_value());
	EXPECT_TRUE(centre->ahead);
	EXPECT_NEAR(centre->position.x(), 400.f, 1e-2f);
	EXPECT_NEAR(centre->position.y(), 300.f, 1e-2f);
	EXPECT_NEAR(centre->depth, 10.f, 1e-3f);
	// 90 degrees of vertical field: at 10 units, 10 units up is the top border.
	const auto top = scn.worldToViewport({0.f, 10.f, 0.f});
	ASSERT_TRUE(top.has_value());
	EXPECT_NEAR(top->position.y(), 0.f, 1e-2f);
	const auto behind = scn.worldToViewport({0.f, 0.f, 20.f});
	ASSERT_TRUE(behind.has_value());
	EXPECT_FALSE(behind->ahead);
	EXPECT_LT(behind->depth, 0.f);
}

TEST_F(HudFollowTest, nothingIsProjectedWithoutCamera) {
	scene::Scene scn;
	scn.onViewportResize(g_viewport);
	EXPECT_FALSE(scn.worldToViewport({0.f, 0.f, 0.f}).has_value());
}

TEST_F(HudFollowTest, entityPointIsInTheFrameOfTheEntity) {
	scene::Scene scn;
	makeCamera(scn, {0.f, 0.f, 10.f});
	auto parent = scn.createEntity("Parent");
	parent.getComponent<scene::component::Transform>().transform.translation() = {2.f, 0.f, 0.f};
	auto child = scn.createEntity("Child");
	// setParent keeps the world transform, so the local transform is set once the child is parented.
	scn.setParent(child, parent);
	auto& local = child.getComponent<scene::component::Transform>().transform;
	local.translation() = {0.f, 1.f, 0.f};
	// A quarter turn about Z: the local +X of the child points up.
	local.rotation() = {0.f, 0.f, std::numbers::pi_v<float> / 2.f};
	const auto origin = scn.entityToViewport(child);
	const auto expected = scn.worldToViewport({2.f, 1.f, 0.f});
	ASSERT_TRUE(origin.has_value());
	ASSERT_TRUE(expected.has_value());
	EXPECT_NEAR(origin->position.x(), expected->position.x(), 1e-2f);
	EXPECT_NEAR(origin->position.y(), expected->position.y(), 1e-2f);
	const auto turned = scn.entityToViewport(child, {1.f, 0.f, 0.f});
	const auto above = scn.worldToViewport({2.f, 2.f, 0.f});
	ASSERT_TRUE(turned.has_value());
	ASSERT_TRUE(above.has_value());
	EXPECT_NEAR(turned->position.x(), above->position.x(), 1e-2f);
	EXPECT_NEAR(turned->position.y(), above->position.y(), 1e-2f);
}

TEST_F(HudFollowTest, farRenderTargetCameraProjectsRelativeToItsEye) {
	scene::Scene scn;
	makeCamera(scn, {0.f, 0.f, 10.f});
	constexpr double far = 3.0e7;
	auto camera = scn.createEntity("Far Camera");
	camera.addComponent<scene::component::WorldPosition>().position = {far, 0.0, 10.0};
	auto& component = camera.addComponent<scene::component::Camera>();
	component.camera.setPerspective(std::numbers::pi_v<float> / 2.f, 0.1f, 1000.f);
	camera.addComponent<scene::component::RenderTarget>().size = {200u, 100u};
	auto body = scn.createEntity("Body");
	body.addComponent<scene::component::WorldPosition>().position = {far + 0.25, 0.0, 0.0};
	scn.syncWorldPositions();
	const auto projected = scn.entityToViewport(body, {0.f, 0.f, 0.f}, camera);
	ASSERT_TRUE(projected.has_value());
	EXPECT_TRUE(projected->ahead);
	// 0.25 unit right of the axis at 10 units with a vertical half-height of 10: 2.5 % of the 50 px half-height.
	EXPECT_NEAR(projected->position.x(), 100.f + 0.25f / 10.f * 50.f, 0.05f);
	EXPECT_NEAR(projected->position.y(), 50.f, 0.05f);
}

TEST_F(HudFollowTest, layoutPutsTheFollowerPivotOnTheEntityInGameOnly) {
	scene::Scene scn;
	makeCamera(scn, {0.f, 0.f, 10.f});
	auto target = scn.createEntity("Target");
	target.getComponent<scene::component::Transform>().transform.translation() = {5.f, 0.f, 0.f};
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
	auto label = scn.createEntity("Label");
	auto& rect = label.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.5f, 1.f};
	rect.size = {40.f, 20.f};
	rect.follow = {.target = Follow::Target::Entity, .entity = target.getUUID(), .screenOffset = {0.f, -6.f}};
	scn.setParent(label, canvas);
	auto& layout = scn.getHudLayout();
	layout.compute(scn, g_viewport, false);
	const auto expected = scn.entityToViewport(target);
	ASSERT_TRUE(expected.has_value());
	const auto* node = layout.findNode(static_cast<entt::entity>(label));
	ASSERT_NE(node, nullptr);
	EXPECT_NEAR(node->bounds.position.x() + 20.f, expected->position.x(), 1e-2f);
	EXPECT_NEAR(node->bounds.position.y() + 20.f, expected->position.y() - 6.f, 1e-2f);
	// The editor shows the anchored place: the pivot stays on the top-left anchor, half the width left of it.
	layout.compute(scn, g_viewport, true);
	node = layout.findNode(static_cast<entt::entity>(label));
	ASSERT_NE(node, nullptr);
	EXPECT_NEAR(node->bounds.position.x(), -20.f, 1e-3f);
	// Behind the camera, the label and its subtree are hidden.
	target.getComponent<scene::component::Transform>().transform.translation() = {0.f, 0.f, 30.f};
	layout.compute(scn, g_viewport, false);
	EXPECT_EQ(layout.findNode(static_cast<entt::entity>(label)), nullptr);
}

TEST_F(HudFollowTest, followRoundTripsAndIsLeftOutWhenUnused) {
	UiRect rect;
	rect.follow = {.target = Follow::Target::Entity,
				   .entity = core::UUID{1234},
				   .offset = {1.f, 2.f, 3.f},
				   .screenOffset = {4.f, 5.f},
				   .hideBehind = false,
				   .hideOffscreen = true,
				   .clampToEdge = true,
				   .edgeMargin = 12.f};
	scene::Scene scn;
	auto entity = scn.createEntity("Widget");
	entity.addComponent<UiRect>() = rect;
	const std::string text = scene::SceneSerializer::serializeEntityToString(entity);
	EXPECT_NE(text.find("follow"), std::string::npos);
	entity.getComponent<UiRect>() = UiRect{};
	ASSERT_TRUE(scene::SceneSerializer::applyEntityFromString(entity, text));
	const auto& loaded = entity.getComponent<UiRect>().follow;
	EXPECT_EQ(loaded.target, rect.follow.target);
	EXPECT_EQ(loaded.entity, rect.follow.entity);
	EXPECT_FLOAT_EQ(loaded.offset.z(), 3.f);
	EXPECT_FLOAT_EQ(loaded.screenOffset.y(), 5.f);
	EXPECT_EQ(loaded.hideBehind, rect.follow.hideBehind);
	EXPECT_EQ(loaded.hideOffscreen, rect.follow.hideOffscreen);
	EXPECT_EQ(loaded.clampToEdge, rect.follow.clampToEdge);
	EXPECT_FLOAT_EQ(loaded.edgeMargin, 12.f);
	entity.getComponent<UiRect>() = UiRect{};
	const std::string plain = scene::SceneSerializer::serializeComponentToString(entity, UiRect::key());
	EXPECT_EQ(plain.find("follow"), std::string::npos);
}

TEST_F(HudFollowTest, aWorldPositionFarFromTheZeroIsProjectedInDouble) {
	scene::Scene scn;
	auto camera = makeCamera(scn, {0.f, 0.f, 0.f});
	constexpr double far = 3e10;
	camera.addComponent<scene::component::WorldPosition>().position = {far, 0.0, 10.0};
	scn.shiftWorldOrigin({far, 0.0, 0.0});
	const auto seen = scn.worldPositionToViewport({far + 5.0, 0.0, 0.0}, {});
	ASSERT_TRUE(seen.has_value());
	EXPECT_NEAR(seen->depth, 10.f, 1e-3f);
	EXPECT_NEAR(seen->position.x(), 550.f, 1e-1f);
	EXPECT_NEAR(scn.worldToViewport({5.f, 0.f, 0.f})->position.x(), seen->position.x(), 1e-2f);
}

TEST_F(HudFollowTest, aCameraCarriedByATurningPlanetSeesItsGroundSteady) {
	constexpr float radius = 600'000.f;
	scene::Scene scn;
	auto planet = scn.createEntity("Planet");
	planet.addComponent<scene::component::WorldPosition>().position = {0.0, -static_cast<double>(radius), 0.0};
	auto& spin = planet.addComponent<scene::component::Spin>();
	spin.axis = {0.3f, 0.2f, 1.f};
	scn.syncWorldPositions();
	auto camera = makeCamera(scn, {0.f, 0.f, 0.f});
	auto building = scn.createEntity("Building");
	// The site stands by the origin of the scene, wherever the tilted pole puts it on the planet.
	const auto site = scene::component::getPlanetFrame(scn, planet).toLocal({0.0, 0.0, 0.0});
	for (const auto& [child, offset]:
		 {std::pair{camera, math::vec3d{0.0, 0.0, 0.0}}, std::pair{building, math::vec3d{6.0, 0.0, -20.0}}}) {
		auto carried = child;
		scn.setParent(carried, planet);
		auto& local = carried.getComponent<scene::component::Transform>().transform;
		const auto place = site + offset;
		local.translation() = {static_cast<float>(place.x()), static_cast<float>(place.y()),
							   static_cast<float>(place.z())};
		local.rotation() = {0.f, 0.f, 0.f};
	}
	std::optional<math::vec2> first;
	for (int frame = 0; frame < 60; ++frame) {
		spin.angle = 1e-3 * frame;
		planet.getComponent<scene::component::Transform>().transform.rotation() = spin.getEulerAngles();
		const auto seen = scn.entityToViewport(building);
		ASSERT_TRUE(seen.has_value());
		if (!first)
			first = seen->position;
		EXPECT_NEAR(seen->position.x(), first->x(), 0.02f) << frame;
		EXPECT_NEAR(seen->position.y(), first->y(), 0.02f) << frame;
	}
}
