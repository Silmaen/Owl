/**
 * @file HudCanvasOrder_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/component/components.h>
#include <scene/ui/HudLayout.h>
#include <scene/ui/HudPass.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiRect;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};

auto makeCanvas(scene::Scene& ioScene, const int32_t iOrder) -> scene::Entity {
	auto canvas = ioScene.createEntity("Canvas");
	auto& data = canvas.addComponent<Canvas>();
	data.scaleMode = Canvas::ScaleMode::ConstantPixels;
	data.sortOrder = iOrder;
	return canvas;
}

auto makeWidget(scene::Scene& ioScene, const scene::Entity& iParent) -> scene::Entity {
	auto widget = ioScene.createEntity("Widget");
	auto& rect = widget.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.f, 0.f};
	rect.size = {400.f, 300.f};
	rect.anchorOffset = {50.f, 50.f};
	ioScene.setParent(widget, iParent);
	return widget;
}

// A full menu: a panel with a label and an image over it, the same rectangle for every canvas.
void fillCanvas(scene::Scene& ioScene, const scene::Entity& iCanvas, const bool iWindowed) {
	auto panel = makeWidget(ioScene, iCanvas);
	panel.addComponent<scene::component::UiPanel>();
	if (iWindowed)
		panel.addComponent<scene::component::UiWindow>();
	makeWidget(ioScene, panel).addComponent<scene::component::UiText>().text = "Label";
	makeWidget(ioScene, panel).addComponent<scene::component::UiImage>();
	makeWidget(ioScene, iCanvas).addComponent<scene::component::UiText>().text = "Readout";
}

struct RankSpan {
	float low = std::numeric_limits<float>::max();
	float high = 0.f;
};

auto rankSpanOf(const scene::ui::HudLayout& iLayout, const std::vector<float>& iRanks, const entt::entity iCanvas)
		-> RankSpan {
	RankSpan span;
	const auto nodes = iLayout.getNodes();
	for (size_t index = 0; index < nodes.size(); ++index) {
		if (nodes[index].canvas != iCanvas)
			continue;
		span.low = std::min(span.low, iRanks[index]);
		span.high = std::max(span.high, iRanks[index]);
	}
	return span;
}

void expectAbove(const bool iWindowed) {
	scene::Scene scn;
	// The canvas of the higher order is created first: the order, not the hierarchy, puts it on top.
	const auto loading = makeCanvas(scn, 10);
	const auto menu = makeCanvas(scn, 0);
	fillCanvas(scn, loading, iWindowed);
	fillCanvas(scn, menu, iWindowed);
	auto& layout = scn.getHudLayout();
	layout.compute(scn, g_viewport, false);
	const auto ranks = scene::ui::hudRanks(layout.getNodes());
	ASSERT_EQ(ranks.size(), layout.getNodes().size());
	const auto below = rankSpanOf(layout, ranks, static_cast<entt::entity>(menu));
	const auto above = rankSpanOf(layout, ranks, static_cast<entt::entity>(loading));
	ASSERT_LE(below.low, below.high);
	ASSERT_LE(above.low, above.high);
	EXPECT_GT(above.low, below.high);
}

class HudCanvasOrder : public ::testing::Test {
protected:
	void SetUp() override { core::Log::init(core::Log::Level::Off); }
	void TearDown() override { core::Log::invalidate(); }
};

}// namespace

TEST_F(HudCanvasOrder, aHigherCanvasCoversTheTextsAndImagesOfALowerOne) { expectAbove(false); }

TEST_F(HudCanvasOrder, aHigherCanvasCoversTheWindowsOfALowerOne) { expectAbove(true); }

TEST_F(HudCanvasOrder, oneCanvasWithoutWindowIsOneRank) {
	scene::Scene scn;
	fillCanvas(scn, makeCanvas(scn, 0), false);
	auto& layout = scn.getHudLayout();
	layout.compute(scn, g_viewport, false);
	const auto ranks = scene::ui::hudRanks(layout.getNodes());
	ASSERT_FALSE(ranks.empty());
	EXPECT_TRUE(std::ranges::all_of(ranks, [](const float iRank) -> bool { return std::abs(iRank - 1.f) < 1e-6f; }));
	EXPECT_TRUE(scene::ui::hudRanks({}).empty());
}
