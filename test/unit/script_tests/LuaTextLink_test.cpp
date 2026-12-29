/**
 * @file LuaTextLink_test.cpp
 * @author Silmaen
 * @date 29/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/UiInputSystem.h>
#include <scene/component/components.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <variant>

using namespace owl;
using scene::component::Canvas;
using scene::component::UiRect;
using scene::component::UiText;

TEST(LuaTextLink, AClickOnALinkCallsTheScript) {
	core::Log::init(core::Log::Level::Off);
	const auto dir = std::filesystem::temp_directory_path() / "owl_lua_text_link";
	std::filesystem::create_directories(dir);
	const auto path = dir / "scene.lua";
	{
		std::ofstream file(path);
		file << "function on_text_link(id, key)\n"
				"  gamestate.set('link', key)\n"
				"  gamestate.set('has_id', id ~= 0)\n"
				"end\n";
	}
	scene::Scene scn;
	scn.getSceneScript().scriptPath = path.string();
	auto canvas = scn.createEntity("Canvas");
	canvas.addComponent<Canvas>().scaleMode = Canvas::ScaleMode::ConstantPixels;
	auto label = scn.createEntity("Label");
	auto& rect = label.addComponent<UiRect>();
	rect.setAnchor(UiRect::Anchor::TopLeft);
	rect.pivot = {0.f, 0.f};
	rect.size = {200.f, 40.f};
	rect.anchorOffset = {100.f, 100.f};
	scn.setParent(label, canvas);
	auto& text = label.addComponent<UiText>();
	text.text = "see <link=help>the help</link>";
	text.markup = true;
	text.m_links.push_back({.key = "help", .min = {0.5f, 0.f}, .max = {1.f, 1.f}});
	scn.status = scene::Scene::Status::Playing;
	scn.onStartRuntime();
	const auto click = [&scn](const math::vec2& iPoint) -> void {
		scene::UiInputSystem::update(&scn, {800u, 600u}, iPoint, false, 0.f, {0.f, 0.f});
		scene::UiInputSystem::update(&scn, {800u, 600u}, iPoint, true, 0.f, {0.f, 0.f});
		scene::UiInputSystem::update(&scn, {800u, 600u}, iPoint, false, 0.f, {0.f, 0.f});
	};

	click({120.f, 120.f});
	EXPECT_FALSE(scn.getGameState().get("link").has_value());
	click({250.f, 120.f});
	ASSERT_TRUE(scn.getGameState().get("link").has_value());
	EXPECT_EQ(std::get<std::string>(*scn.getGameState().get("link")), "help");
	EXPECT_TRUE(std::get<bool>(*scn.getGameState().get("has_id")));
	scn.onEndRuntime();
	std::filesystem::remove_all(dir);
	core::Log::invalidate();
}
