/**
 * @file UiLine_test.cpp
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
#include <scene/ui/HudLayout.h>
#include <scene/ui/HudLine.h>

#include <cmath>
#include <optional>
#include <string>
#include <vector>

using namespace owl;
using scene::component::UiLine;
using scene::component::UiLineEnd;
using scene::component::UiRect;

namespace {

auto length(const math::vec2& iFrom, const math::vec2& iTo) -> float {
	const math::vec2 delta = iTo - iFrom;
	return std::sqrt(delta * delta);
}

}// namespace

TEST(UiLine, pointsFollowTheRectangleInPixelsOrFractions) {
	UiLine line;
	line.points = {{0.f, 0.f}, {10.f, 20.f}};
	const UiRect::Bounds bounds{.position = {100.f, 50.f}, .size = {200.f, 100.f}};
	auto points = line.getPoints(bounds, 2.f);
	ASSERT_EQ(points.size(), 2u);
	EXPECT_FLOAT_EQ(points[1].x(), 120.f);
	EXPECT_FLOAT_EQ(points[1].y(), 90.f);
	line.normalized = true;
	line.points = {{0.5f, 1.f}};
	points = line.getPoints(bounds, 2.f);
	ASSERT_EQ(points.size(), 1u);
	EXPECT_FLOAT_EQ(points[0].x(), 200.f);
	EXPECT_FLOAT_EQ(points[0].y(), 150.f);
}

TEST(UiLine, attachedEndsReplaceOrCompleteThePath) {
	std::vector<math::vec2> path{{0.f, 0.f}, {5.f, 5.f}, {10.f, 0.f}};
	UiLine::attachEnds(path, math::vec2{-1.f, -1.f}, math::vec2{20.f, 20.f});
	ASSERT_EQ(path.size(), 3u);
	EXPECT_FLOAT_EQ(path.front().x(), -1.f);
	EXPECT_FLOAT_EQ(path.back().x(), 20.f);
	std::vector<math::vec2> empty;
	UiLine::attachEnds(empty, math::vec2{1.f, 2.f}, math::vec2{3.f, 4.f});
	ASSERT_EQ(empty.size(), 2u);
	EXPECT_FLOAT_EQ(empty[1].y(), 4.f);
	std::vector<math::vec2> one{{7.f, 7.f}};
	UiLine::attachEnds(one, std::nullopt, math::vec2{3.f, 4.f});
	ASSERT_EQ(one.size(), 2u);
	EXPECT_FLOAT_EQ(one[0].x(), 7.f);
}

TEST(UiLine, solidAndClosedSegments) {
	const std::vector<math::vec2> path{{0.f, 0.f}, {10.f, 0.f}, {10.f, 10.f}};
	EXPECT_EQ(UiLine::getSegments(path, false, 0.f, 0.f).size(), 2u);
	EXPECT_EQ(UiLine::getSegments(path, true, 0.f, 0.f).size(), 3u);
	EXPECT_TRUE(UiLine::getSegments(std::vector<math::vec2>{{1.f, 1.f}}, false, 0.f, 0.f).empty());
}

TEST(UiLine, dashesRunAlongThePathAcrossCorners) {
	const std::vector<math::vec2> path{{0.f, 0.f}, {10.f, 0.f}, {10.f, 10.f}};
	const auto dashes = UiLine::getSegments(path, false, 4.f, 2.f);
	float drawn = 0.f;
	for (const auto& [from, to]: dashes) {
		EXPECT_LE(length(from, to), 4.f + 1e-3f);
		drawn += length(from, to);
	}
	// 20 units of path, a period of 6 going on past the corner: 4 + 4 on the first side, 4 + 2 on the second.
	EXPECT_NEAR(drawn, 14.f, 1e-3f);
	EXPECT_FLOAT_EQ(dashes.front().first.x(), 0.f);
	EXPECT_NEAR(dashes.front().second.x(), 4.f, 1e-4f);
}

TEST(UiLine, arrowBarbsPointBackAlongTheLine) {
	const auto barbs = UiLine::getArrowBarbs({10.f, 0.f}, {0.f, 0.f}, 5.f);
	for (const auto& barb: barbs) {
		EXPECT_LT(barb.x(), 10.f);
		EXPECT_NEAR(length(barb, {10.f, 0.f}), 5.f, 1e-3f);
	}
	EXPECT_NEAR(barbs[0].y(), -barbs[1].y(), 1e-4f);
	const auto flat = UiLine::getArrowBarbs({1.f, 1.f}, {1.f, 1.f}, 5.f);
	EXPECT_FLOAT_EQ(flat[0].x(), 1.f);
}

TEST(UiLine, roundTripsWithItsEnds) {
	core::Log::init(core::Log::Level::Off);
	scene::Scene scn;
	auto entity = scn.createEntity("Line");
	auto& line = entity.addComponent<UiLine>();
	line.points = {{1.f, 2.f}, {3.f, 4.f}};
	line.dashLength = 5.f;
	line.endArrow = true;
	line.start = {.attach = UiLineEnd::Attach::Widget, .target = core::UUID{77}, .anchor = {1.f, 0.f}};
	line.end = {.attach = UiLineEnd::Attach::Entity, .target = core::UUID{88}, .offset = {0.f, 1.f, 0.f}};
	const UiLine saved = line;
	const std::string text = scene::SceneSerializer::serializeEntityToString(entity);
	entity.getComponent<UiLine>() = UiLine{};
	ASSERT_TRUE(scene::SceneSerializer::applyEntityFromString(entity, text));
	const auto& loaded = entity.getComponent<UiLine>();
	EXPECT_EQ(loaded.points.size(), 2u);
	EXPECT_FLOAT_EQ(loaded.points[1].y(), 4.f);
	EXPECT_FLOAT_EQ(loaded.dashLength, 5.f);
	EXPECT_TRUE(loaded.endArrow);
	EXPECT_EQ(loaded.start.attach, saved.start.attach);
	EXPECT_EQ(loaded.start.target, saved.start.target);
	EXPECT_FLOAT_EQ(loaded.start.anchor.x(), 1.f);
	EXPECT_EQ(loaded.end.attach, saved.end.attach);
	EXPECT_EQ(loaded.end.target, saved.end.target);
	EXPECT_FLOAT_EQ(loaded.end.offset.y(), 1.f);
	core::Log::invalidate();
}

TEST(UiLine, aPathReachesTheWidgetItsEndIsAttachedTo) {
	core::Log::init(core::Log::Level::Off);
	scene::Scene scn;
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<scene::component::Canvas>().scaleMode = scene::component::Canvas::ScaleMode::ConstantPixels;
	const auto place = [&](const math::vec2& iCorner, const math::vec2& iSize) -> scene::Entity {
		auto widget = scn.createEntity("Widget");
		auto& rect = widget.addComponent<UiRect>();
		rect.setAnchor(UiRect::Anchor::TopLeft);
		rect.pivot = {0.f, 0.f};
		rect.anchorOffset = iCorner;
		rect.size = iSize;
		scn.setParent(widget, canvas);
		return widget;
	};
	auto card = place({300.f, 200.f}, {100.f, 40.f});
	auto holder = place({10.f, 20.f}, {50.f, 50.f});
	auto& line = holder.addComponent<UiLine>();
	line.points = {{0.f, 0.f}, {5.f, 5.f}};
	line.end = {.attach = UiLineEnd::Attach::Widget, .target = card.getUUID(), .anchor = {1.f, 0.5f}};
	auto& layout = scn.getHudLayout();
	const auto path = [&]() -> std::optional<std::vector<math::vec2>> {
		layout.compute(scn, {800u, 600u}, false);
		const auto* node = layout.findNode(static_cast<entt::entity>(holder));
		return node != nullptr ? scene::ui::getLinePath(line, *node, scn, scn, layout) : std::nullopt;
	};
	const auto shown = path();
	ASSERT_TRUE(shown.has_value());
	ASSERT_EQ(shown->size(), 2u);
	EXPECT_NEAR(shown->front().x(), 10.f, 1e-3f);
	EXPECT_NEAR(shown->back().x(), 400.f, 1e-3f);
	EXPECT_NEAR(shown->back().y(), 220.f, 1e-3f);
	// A line to a hidden widget is not drawn.
	scn.setVisible(card, false, false);
	EXPECT_FALSE(path().has_value());
	core::Log::invalidate();
}
