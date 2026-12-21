/**
 * @file LuaDragDrop_test.cpp
 * @author Silmaen
 * @date 21/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>
#include <script/ScriptInstance.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <variant>
#include <vector>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiDragDrop;
using scene::component::UiList;
using scene::component::UiRect;

namespace {

constexpr math::vec2ui g_viewport{800u, 600u};

class LuaDragDropTest : public testing::Test {
protected:
	void SetUp() override {
		core::Log::init(core::Log::Level::Off);
		m_scene = mkShared<scene::Scene>();
		m_canvas = m_scene->createEntity("Canvas");
		m_canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
	}

	void TearDown() override { core::Log::invalidate(); }

	auto addWidget(const std::string& iName, const math::vec2& iPosition, const math::vec2& iSize) -> scene::Entity {
		auto widget = m_scene->createEntity(iName);
		auto& rect = widget.addComponent<UiRect>();
		rect.setAnchor(UiRect::Anchor::TopLeft);
		rect.pivot = {0.f, 0.f};
		rect.size = iSize;
		rect.anchorOffset = iPosition;
		m_scene->setParent(widget, m_canvas);
		return widget;
	}

	void play(const math::vec2& iPoint, const bool iPressed) const {
		scene::UiInputSystem::update(m_scene.get(), g_viewport, iPoint, iPressed, 0.f, {0.f, 0.f});
	}

	[[nodiscard]] auto getInt(const std::string& iKey) const -> int64_t {
		const auto value = m_scene->getGameState().get(iKey);
		return value ? std::get<int64_t>(*value) : -1;
	}

	shared<scene::Scene> m_scene;
	scene::Entity m_canvas;
};

}// namespace

TEST_F(LuaDragDropTest, ADropReachesTheScriptOfTheTarget) {
	const auto dir = std::filesystem::temp_directory_path() / "owl_lua_dragdrop";
	std::filesystem::create_directories(dir);
	const auto path = dir / "scene.lua";
	{
		std::ofstream file(path);
		file << "function on_bin()\n"
				"  gamestate.set('payload', _drop_payload)\n"
				"  gamestate.set('drag_row', _drag_row)\n"
				"  gamestate.set('drop_row', _drop_row)\n"
				"  gamestate.set('source_ok', _drop_source ~= 0 and _drop_target ~= 0)\n"
				"end\n"
				"function on_moved()\n"
				"  gamestate.set('from', _from_index)\n"
				"  gamestate.set('to', _to_index)\n"
				"end\n";
	}
	m_scene->getSceneScript().scriptPath = path.string();
	auto queue = addWidget("Queue", {100.f, 100.f}, {200.f, 160.f});
	auto& list = queue.addComponent<UiList>();
	list.rowHeight = 20.f;
	list.rowSpacing = 4.f;
	list.setCount(5);
	list.reorderable = true;
	list.onReorderCallback = "on_moved";
	auto& source = queue.addComponent<UiDragDrop>();
	source.dragSource = true;
	source.payload = "job";
	auto bin = addWidget("Bin", {400.f, 100.f}, {100.f, 100.f});
	auto& target = bin.addComponent<UiDragDrop>();
	target.dropTarget = true;
	target.accepts = "job";
	target.onDropCallback = "on_bin";
	auto wrong = addWidget("Wrong", {400.f, 300.f}, {100.f, 100.f});
	auto& other = wrong.addComponent<UiDragDrop>();
	other.dropTarget = true;
	other.accepts = "gem";
	other.onDropCallback = "on_bin";
	m_scene->status = scene::Scene::Status::Playing;
	m_scene->onStartRuntime();

	// Rows are 20 pixels high, 4 apart, from y = 100: y = 160 is the third row, y = 210 the fifth. Dropped on a target that
	// does not take a job, nothing happens.
	play({120.f, 160.f}, false);
	play({120.f, 160.f}, true);
	play({450.f, 330.f}, true);
	play({450.f, 350.f}, true);
	play({450.f, 350.f}, false);
	EXPECT_FALSE(m_scene->getGameState().get("payload").has_value());

	play({120.f, 160.f}, false);
	play({120.f, 160.f}, true);
	play({300.f, 150.f}, true);
	play({450.f, 150.f}, true);
	play({450.f, 150.f}, false);
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("payload")), "job");
	EXPECT_EQ(getInt("drag_row"), 3);
	EXPECT_EQ(getInt("drop_row"), 0);
	EXPECT_TRUE(std::get<bool>(*m_scene->getGameState().get("source_ok")));

	// Dropped on a row of its own list, the row is moved and the script told.
	play({120.f, 160.f}, false);
	play({120.f, 160.f}, true);
	play({120.f, 190.f}, true);
	play({120.f, 210.f}, true);
	play({120.f, 210.f}, false);
	EXPECT_EQ(getInt("from"), 3);
	EXPECT_EQ(getInt("to"), 5);
	EXPECT_EQ(list.selectedIndex, 4);
	m_scene->onEndRuntime();
	std::filesystem::remove_all(dir);
}

TEST_F(LuaDragDropTest, AScriptReadsAndCancelsTheDrag) {
	auto chip = addWidget("Chip", {400.f, 100.f}, {60.f, 60.f});
	auto& drop = chip.addComponent<UiDragDrop>();
	drop.dragSource = true;
	drop.payload = "token";
	m_scene->status = scene::Scene::Status::Playing;
	play({420.f, 120.f}, false);
	play({420.f, 120.f}, true);
	play({480.f, 220.f}, true);
	const std::string source = "function on_create()\n"
							   "  local dragging, payload = ui.is_dragging()\n"
							   "  gamestate.set('dragging', dragging)\n"
							   "  gamestate.set('seen', payload)\n"
							   "  ui.drag_cancel()\n"
							   "  local after = ui.is_dragging()\n"
							   "  gamestate.set('after', after)\n"
							   "end\n";
	const script::ScriptInstance instance;
	instance.setScene(m_scene.get());
	const std::vector<uint8_t> data{source.begin(), source.end()};
	ASSERT_TRUE(instance.createFromBuffer(data, "drag", 1));
	instance.onCreate();
	EXPECT_TRUE(std::get<bool>(*m_scene->getGameState().get("dragging")));
	EXPECT_EQ(std::get<std::string>(*m_scene->getGameState().get("seen")), "token");
	EXPECT_FALSE(std::get<bool>(*m_scene->getGameState().get("after")));
}
