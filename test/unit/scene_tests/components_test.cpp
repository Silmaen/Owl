/**
 * @file components_test.cpp
 * @author Silmaen
 * @date 07/01/2025
 * Copyright (c) 2025 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <renderer/Renderer.h>

#include <app/Application.h>
#include <scene/Entity.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/components.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

TEST(SceneComponent, key) {
	EXPECT_STREQ(owl::scene::component::AnimatedSpriteRenderer::key(), "AnimatedSpriteRenderer");
	EXPECT_STREQ(owl::scene::component::Camera::key(), "Camera");
	EXPECT_STREQ(owl::scene::component::CircleRenderer::key(), "CircleRenderer");
	EXPECT_STREQ(owl::scene::component::EntityLink::key(), "EntityLink");
	EXPECT_STREQ(owl::scene::component::PhysicBody::key(), "PhysicBody");
	EXPECT_STREQ(owl::scene::component::Player::key(), "Player");
	EXPECT_STREQ(owl::scene::component::SpriteRenderer::key(), "SpriteRenderer");
	EXPECT_STREQ(owl::scene::component::Tag::key(), "Tag");
	EXPECT_STREQ(owl::scene::component::Text::key(), "TextRenderer");
	EXPECT_STREQ(owl::scene::component::Transform::key(), "Transform");
	EXPECT_STREQ(owl::scene::component::Trigger::key(), "Trigger");
	EXPECT_STREQ(owl::scene::component::Visibility::key(), "Visibility");
}

TEST(SceneComponent, name) {
	EXPECT_STREQ(owl::scene::component::AnimatedSpriteRenderer::name(), "Animated Sprite");
	EXPECT_STREQ(owl::scene::component::Camera::name(), "Camera");
	EXPECT_STREQ(owl::scene::component::CircleRenderer::name(), "Circle Renderer");
	EXPECT_STREQ(owl::scene::component::EntityLink::name(), "Entity Link");
	EXPECT_STREQ(owl::scene::component::PhysicBody::name(), "Physical body");
	EXPECT_STREQ(owl::scene::component::Player::name(), "Player");
	EXPECT_STREQ(owl::scene::component::SpriteRenderer::name(), "Sprite Renderer");
	EXPECT_STREQ(owl::scene::component::Text::name(), "Text Renderer");
	EXPECT_STREQ(owl::scene::component::Transform::name(), "Transform");
	EXPECT_STREQ(owl::scene::component::Trigger::name(), "Trigger");
	EXPECT_STREQ(owl::scene::component::Visibility::name(), "Visibility");
}

TEST(SceneComponent, TextSerializeDeserializeRoundTrip) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	auto app = owl::mkShared<owl::app::Application>(
			owl::app::AppParams{.args = nullptr,
								.frameLogFrequency = 0,
								.name = "textRoundTrip",
								.assetsPattern = "",
								.icon = "",
								.width = 0,
								.height = 0,
								.argCount = 0,
								.renderer = owl::renderer::gpu::RenderAPI::Type::Null,
								.hasGui = false,
								.useDebugging = false,
								.isDummy = true});
	const auto sc = owl::mkShared<owl::scene::Scene>();
	auto ent = sc->createEntityWithUUID(100, "TextEntity");
	auto& text = ent.addOrReplaceComponent<owl::scene::component::Text>();
	text.text = "Hello World";
	text.color = {0.5f, 0.25f, 0.75f, 1.0f};
	text.kerning = 1.5f;
	text.lineSpacing = 2.0f;
	text.font = app->getFontLibrary().getDefaultFont();

	const owl::scene::SceneSerializer saver(sc);
	const auto fs = std::filesystem::temp_directory_path() / "tempTextRoundTrip.yml";
	EXPECT_TRUE(saver.serialize(fs));
	ASSERT_TRUE(exists(fs));

	const auto sc2 = owl::mkShared<owl::scene::Scene>();
	const owl::scene::SceneSerializer loader(sc2);
	EXPECT_TRUE(loader.deserialize(fs));

	const auto entities = sc2->getAllEntities();
	ASSERT_EQ(entities.size(), 1u);
	const auto& text2 = entities[0].getComponent<owl::scene::component::Text>();
	EXPECT_EQ(text2.text, "Hello World");
	EXPECT_NEAR(text2.color.x(), 0.5f, 0.01f);
	EXPECT_NEAR(text2.color.y(), 0.25f, 0.01f);
	EXPECT_NEAR(text2.color.z(), 0.75f, 0.01f);
	EXPECT_NEAR(text2.color.w(), 1.0f, 0.01f);
	EXPECT_NEAR(text2.kerning, 1.5f, 0.01f);
	EXPECT_NEAR(text2.lineSpacing, 2.0f, 0.01f);

	remove(fs);
	owl::app::Application::invalidate();
	app.reset();
	owl::core::Log::invalidate();
}

TEST(SceneComponent, TextSerializeWithFont) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	auto app = owl::mkShared<owl::app::Application>(
			owl::app::AppParams{.args = nullptr,
								.frameLogFrequency = 0,
								.name = "fontTextTest",
								.assetsPattern = "",
								.icon = "",
								.width = 0,
								.height = 0,
								.argCount = 0,
								.renderer = owl::renderer::gpu::RenderAPI::Type::Null,
								.hasGui = false,
								.useDebugging = false,
								.isDummy = true});

	auto& fontLibrary = app->getFontLibrary();
	const auto defaultFont = fontLibrary.getDefaultFont();
	ASSERT_NE(defaultFont, nullptr);

	// Create a scene with a Text component that has the default font.
	const auto sc = owl::mkShared<owl::scene::Scene>();
	auto ent = sc->createEntityWithUUID(101, "FontTextEntity");
	auto& text = ent.addOrReplaceComponent<owl::scene::component::Text>();
	text.text = "Font test";
	text.font = defaultFont;
	// Default font is default, so serialize should NOT emit font key.

	const owl::scene::SceneSerializer saver(sc);
	const auto fs = std::filesystem::temp_directory_path() / "tempTextFontComponent.yml";
	EXPECT_TRUE(saver.serialize(fs));
	ASSERT_TRUE(exists(fs));

	// Deserialize — with Application active, font should be resolved.
	const auto sc2 = owl::mkShared<owl::scene::Scene>();
	const owl::scene::SceneSerializer loader(sc2);
	EXPECT_TRUE(loader.deserialize(fs));

	const auto entities = sc2->getAllEntities();
	ASSERT_EQ(entities.size(), 1u);
	const auto& text2 = entities[0].getComponent<owl::scene::component::Text>();
	EXPECT_EQ(text2.text, "Font test");
	// When no font key is serialized, deserialize uses default font.
	EXPECT_NE(text2.font, nullptr);
	EXPECT_TRUE(text2.font->isDefault());

	remove(fs);
	owl::app::Application::invalidate();
	app.reset();
	owl::core::Log::invalidate();
}

TEST(SceneComponent, TextEmptyString) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	auto app = owl::mkShared<owl::app::Application>(
			owl::app::AppParams{.args = nullptr,
								.frameLogFrequency = 0,
								.name = "textEmpty",
								.assetsPattern = "",
								.icon = "",
								.width = 0,
								.height = 0,
								.argCount = 0,
								.renderer = owl::renderer::gpu::RenderAPI::Type::Null,
								.hasGui = false,
								.useDebugging = false,
								.isDummy = true});
	const auto sc = owl::mkShared<owl::scene::Scene>();
	auto ent = sc->createEntityWithUUID(102, "EmptyTextEntity");
	auto& text = ent.addOrReplaceComponent<owl::scene::component::Text>();
	text.text = "";
	text.color = {1.0f, 1.0f, 1.0f, 1.0f};
	text.kerning = 0.0f;
	text.lineSpacing = 0.0f;

	const owl::scene::SceneSerializer saver(sc);
	const auto fs = std::filesystem::temp_directory_path() / "tempTextEmpty.yml";
	EXPECT_TRUE(saver.serialize(fs));
	ASSERT_TRUE(exists(fs));

	const auto sc2 = owl::mkShared<owl::scene::Scene>();
	const owl::scene::SceneSerializer loader(sc2);
	EXPECT_TRUE(loader.deserialize(fs));

	const auto entities = sc2->getAllEntities();
	ASSERT_EQ(entities.size(), 1u);
	const auto& text2 = entities[0].getComponent<owl::scene::component::Text>();
	EXPECT_TRUE(text2.text.empty());
	EXPECT_NEAR(text2.kerning, 0.0f, 0.001f);
	EXPECT_NEAR(text2.lineSpacing, 0.0f, 0.001f);

	remove(fs);
	owl::app::Application::invalidate();
	app.reset();
	owl::core::Log::invalidate();
}

namespace {
auto makeAppForAnimRoundTrip(const char* iName) -> owl::shared<owl::app::Application> {
	return owl::mkShared<owl::app::Application>(
			owl::app::AppParams{.args = nullptr,
								.frameLogFrequency = 0,
								.name = iName,
								.assetsPattern = "",
								.icon = "",
								.width = 0,
								.height = 0,
								.argCount = 0,
								.renderer = owl::renderer::gpu::RenderAPI::Type::Null,
								.hasGui = false,
								.useDebugging = false,
								.isDummy = true});
}
}// namespace

TEST(SceneComponent, AnimatedSpriteRendererSerializesSpeedCurve) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	auto app = makeAppForAnimRoundTrip("animSpeedCurve");

	const auto sc = owl::mkShared<owl::scene::Scene>();
	auto ent = sc->createEntityWithUUID(200, "AnimEntity");
	auto& anim = ent.addOrReplaceComponent<owl::scene::component::AnimatedSpriteRenderer>();
	anim.columns = 4;
	anim.rows = 2;
	anim.firstFrame = 0;
	anim.lastFrame = 7;
	anim.frameDuration = 0.05f;
	anim.speedCurve.setInterpolation(owl::math::CurveInterpolation::Smooth);
	anim.speedCurve.addKey({0.f, 0.5f});
	anim.speedCurve.addKey({0.5f, 2.f});
	anim.speedCurve.addKey({1.f, 1.f});

	const owl::scene::SceneSerializer saver(sc);
	const auto fs = std::filesystem::temp_directory_path() / "tempAnimSpeedCurve.yml";
	EXPECT_TRUE(saver.serialize(fs));
	ASSERT_TRUE(exists(fs));

	const auto sc2 = owl::mkShared<owl::scene::Scene>();
	const owl::scene::SceneSerializer loader(sc2);
	EXPECT_TRUE(loader.deserialize(fs));

	const auto entities = sc2->getAllEntities();
	ASSERT_EQ(entities.size(), 1u);
	const auto& anim2 = entities[0].getComponent<owl::scene::component::AnimatedSpriteRenderer>();
	ASSERT_EQ(anim2.speedCurve.keyCount(), 3u);
	EXPECT_FLOAT_EQ(anim2.speedCurve.key(0).time, 0.f);
	EXPECT_FLOAT_EQ(anim2.speedCurve.key(0).value, 0.5f);
	EXPECT_FLOAT_EQ(anim2.speedCurve.key(1).time, 0.5f);
	EXPECT_FLOAT_EQ(anim2.speedCurve.key(1).value, 2.f);
	EXPECT_FLOAT_EQ(anim2.speedCurve.key(2).time, 1.f);
	EXPECT_FLOAT_EQ(anim2.speedCurve.key(2).value, 1.f);
	EXPECT_EQ(anim2.speedCurve.getInterpolation(), owl::math::CurveInterpolation::Smooth);

	remove(fs);
	owl::app::Application::invalidate();
	app.reset();
	owl::core::Log::invalidate();
}

TEST(SceneComponent, AnimatedSpriteRendererKeepsItsLitFlag) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	auto app = makeAppForAnimRoundTrip("animLit");
	const auto sc = owl::mkShared<owl::scene::Scene>();
	auto ent = sc->createEntityWithUUID(202, "AnimEntityUnlit");
	auto& anim = ent.addOrReplaceComponent<owl::scene::component::AnimatedSpriteRenderer>();
	EXPECT_TRUE(anim.lit);
	anim.lit = false;
	const auto fs = std::filesystem::temp_directory_path() / "tempAnimLit.yml";
	EXPECT_TRUE(owl::scene::SceneSerializer(sc).serialize(fs));
	const auto loaded = owl::mkShared<owl::scene::Scene>();
	EXPECT_TRUE(owl::scene::SceneSerializer(loaded).deserialize(fs).has_value());
	const auto back = loaded->findEntityByUUID(owl::core::UUID{202});
	ASSERT_TRUE(back);
	EXPECT_FALSE(back.getComponent<owl::scene::component::AnimatedSpriteRenderer>().lit);
	remove(fs);
	owl::app::Application::invalidate();
	app.reset();
	owl::core::Log::invalidate();
}

TEST(SceneComponent, AnimatedSpriteRendererDefaultEmptyCurveOmitsKey) {
	owl::core::Log::init(owl::core::Log::Level::Off);
	auto app = makeAppForAnimRoundTrip("animDefaultCurve");

	const auto sc = owl::mkShared<owl::scene::Scene>();
	auto ent = sc->createEntityWithUUID(201, "AnimEntityDefault");
	auto& anim = ent.addOrReplaceComponent<owl::scene::component::AnimatedSpriteRenderer>();
	anim.columns = 2;
	anim.rows = 1;
	anim.firstFrame = 0;
	anim.lastFrame = 1;
	// speedCurve left empty by default.
	ASSERT_TRUE(anim.speedCurve.empty());

	const owl::scene::SceneSerializer saver(sc);
	const auto fs = std::filesystem::temp_directory_path() / "tempAnimDefaultCurve.yml";
	EXPECT_TRUE(saver.serialize(fs));
	ASSERT_TRUE(exists(fs));

	std::string content;
	{
		std::ifstream input(fs);
		content.assign((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	}// ifstream destructor releases the Windows file handle before `remove`.
	EXPECT_EQ(content.find("speedCurve"), std::string::npos)
			<< "Default empty speedCurve must not emit YAML to keep existing scenes byte-identical";

	remove(fs);
	owl::app::Application::invalidate();
	app.reset();
	owl::core::Log::invalidate();
}
