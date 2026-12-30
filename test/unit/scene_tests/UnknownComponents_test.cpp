/**
 * @file UnknownComponents_test.cpp
 * @author Silmaen
 * @date 22/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

#include "testHelper.h"

#include <core/Log.h>
#include <core/Serializer.h>
#include <core/SerializerImpl.h>
#include <core/YamlNode.h>
#include <scene/ComponentRegistry.h>
#include <scene/Entity.h>
#include <scene/PrefabSerializer.h>
#include <scene/Scene.h>
#include <scene/SceneSerializer.h>
#include <scene/component/SpriteRenderer.h>
#include <scene/component/UnknownComponents.h>
#include <script/ScriptInstance.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

using namespace owl;
using namespace owl::scene;

namespace {

constexpr uint64_t g_Knight = 9100000000000000001;

constexpr auto g_Scene = R"(Scene: Unknown
FormatVersion: 7
Entities:
- Entity: 9100000000000000001
  Tag: {tag: Knight}
  Transform:
    translation: [1, 2, 3]
    rotation: [0, 0, 0]
    scale: [1, 1, 1]
  Visibility: {gameVisible: true}
  Hierarchy: {parentId: 0}
  absent.pack.Bounty:
    gold: 12
    loot: [sword, 'shield: old']
    note: '007'
  absent.pack.Flag: true
- Entity: 9100000000000000002
  Tag: {tag: Plain}
  Transform:
    translation: [0, 0, 0]
    rotation: [0, 0, 0]
    scale: [1, 1, 1]
  Visibility: {gameVisible: true}
  Hierarchy: {parentId: 0}
)";

auto loadScene(const std::string& iText) -> shared<Scene> {
	auto scene = mkShared<Scene>();
	const SceneSerializer serializer(scene);
	EXPECT_TRUE(serializer.deserializeFromBuffer({iText.begin(), iText.end()}).has_value());
	return scene;
}

auto keysOf(const Entity& iEntity) -> std::vector<std::string> {
	std::vector<std::string> keys;
	if (iEntity.hasComponent<component::UnknownComponents>())
		for (const auto& entry: iEntity.getComponent<component::UnknownComponents>().entries) keys.push_back(entry.key);
	return keys;
}

}// namespace

TEST(UnknownComponents, keptReadAndWrittenBackUnchanged) {
	core::Log::init(core::Log::Level::Off);
	const auto scene = loadScene(g_Scene);
	const auto knight = scene->findEntityByUUID(core::UUID{g_Knight});
	ASSERT_TRUE(knight);
	EXPECT_EQ(keysOf(knight), (std::vector<std::string>{"absent.pack.Bounty", "absent.pack.Flag"}));
	EXPECT_FALSE(scene->findEntityByUUID(core::UUID{9100000000000000002}).hasComponent<component::UnknownComponents>());
	const auto uses = scene->getUnknownComponents();
	ASSERT_EQ(uses.size(), 2u);
	EXPECT_EQ(uses.front().entity, core::UUID{g_Knight});
	EXPECT_EQ(uses.front().key, "absent.pack.Bounty");
	const auto& unknown = knight.getComponent<component::UnknownComponents>();
	ASSERT_NE(unknown.find("absent.pack.Flag"), nullptr);
	EXPECT_EQ(unknown.find("absent.other"), nullptr);
	EXPECT_EQ(ComponentRegistry::find("absent.pack.Bounty"), nullptr);

	const auto text = SceneSerializer(scene).serializeToString();
	EXPECT_EQ(text.find("UnknownComponents"), std::string::npos);
	const auto again = loadScene(text);
	const auto reread = again->findEntityByUUID(core::UUID{g_Knight});
	ASSERT_TRUE(reread);
	EXPECT_EQ(reread.getComponent<component::UnknownComponents>().entries, unknown.entries);
	const core::YamlDocument document{text};
	const auto bounty = document.getRoot()["Entities"][0]["absent.pack.Bounty"];
	ASSERT_TRUE(bounty.isMap());
	EXPECT_EQ(bounty["gold"].as<int>(), 12);
	EXPECT_EQ(bounty["loot"][1].as<std::string>(), "shield: old");
	EXPECT_EQ(bounty["note"].as<std::string>(), "007");
	EXPECT_TRUE(document.getRoot()["Entities"][0]["absent.pack.Flag"].as<bool>());
	core::Log::invalidate();
}

TEST(UnknownComponents, copiedWithTheEntity) {
	core::Log::init(core::Log::Level::Off);
	const auto scene = loadScene(g_Scene);
	const auto knight = scene->findEntityByUUID(core::UUID{g_Knight});
	const auto duplicate = scene->duplicateEntity(knight);
	EXPECT_EQ(keysOf(duplicate).size(), 2u);
	const auto playCopy = Scene::copy(scene);
	EXPECT_EQ(keysOf(playCopy->findEntityByUUID(core::UUID{g_Knight})).size(), 2u);

	// An entity rewritten from its text (undo, saves of HUD widgets) keeps or drops them as the text says.
	const auto entityText = SceneSerializer::serializeEntityToString(knight);
	EXPECT_NE(entityText.find("absent.pack.Bounty"), std::string::npos);
	EXPECT_TRUE(SceneSerializer::applyEntityFromString(knight, entityText));
	EXPECT_EQ(keysOf(knight).size(), 2u);
	const auto stripped = SceneSerializer::replaceComponentInString(entityText, "absent.pack.Flag", "");
	EXPECT_TRUE(SceneSerializer::applyEntityFromString(knight, stripped));
	EXPECT_EQ(keysOf(knight), (std::vector<std::string>{"absent.pack.Bounty"}));
	const auto bare = SceneSerializer::replaceComponentInString(stripped, "absent.pack.Bounty", "");
	EXPECT_TRUE(SceneSerializer::applyEntityFromString(knight, bare));
	EXPECT_FALSE(knight.hasComponent<component::UnknownComponents>());

	// A prefab keeps them through its file.
	const auto prefab = PrefabSerializer::serializeToString(duplicate, *scene, "Kept");
	EXPECT_NE(prefab.find("absent.pack.Bounty"), std::string::npos);
	const auto target = mkShared<Scene>();
	const auto instance = PrefabSerializer::instantiateFromString(prefab, *target, "prefabs/kept.owlprefab");
	ASSERT_TRUE(instance);
	EXPECT_EQ(keysOf(instance).size(), 2u);
	core::Log::invalidate();
}

TEST(UnknownComponents, aComponentTheEntityNowHasIsNotWrittenTwice) {
	core::Log::init(core::Log::Level::Off);
	const auto scene = loadScene(R"(Scene: Twice
FormatVersion: 7
Entities:
- Entity: 9100000000000000001
  Tag: {tag: Knight}
  Transform:
    translation: [0, 0, 0]
    rotation: [0, 0, 0]
    scale: [1, 1, 1]
  Visibility: {gameVisible: true}
  Hierarchy: {parentId: 0}
)");
	auto knight = scene->findEntityByUUID(core::UUID{g_Knight});
	knight.addComponent<component::SpriteRenderer>();
	knight.addComponent<component::UnknownComponents>().entries.push_back(
			{.key = component::SpriteRenderer::key(), .yaml = "SpriteRenderer: {tilingFactor: 9}\n"});
	const auto text = SceneSerializer::serializeEntityToString(knight);
	EXPECT_EQ(text.find("tilingFactor: 9"), std::string::npos);
	const core::Serializer out;
	out.getImpl()->emitter << core::yaml::BeginMap;
	knight.getComponent<component::UnknownComponents>().serialize(out);
	out.getImpl()->emitter << core::yaml::EndMap;
	EXPECT_NE(out.getImpl()->emitter.str().find("tilingFactor: 9"), std::string::npos);
	core::Log::invalidate();
}

TEST(UnknownComponents, listedFromLua) {
	OWL_REQUIRE_MODULE(SCRIPT);
	core::Log::init(core::Log::Level::Off);
	const auto scene = loadScene(g_Scene);
	const script::ScriptInstance instance;
	instance.setScene(scene.get());
	const std::string source = R"(
local all = scene.get_unknown_components()
count = #all
first_key = all[1].key
first_entity = all[1].entity
knight = scene.find_entity("Knight")
first_is_knight = first_entity == knight
of_plain = #scene.get_unknown_components(scene.find_entity("Plain"))
of_knight = #scene.get_unknown_components(scene.find_entity("Knight"))
)";
	ASSERT_TRUE(instance.createFromBuffer({source.begin(), source.end()}, "unknown", 0));
	EXPECT_EQ(instance.getPropertyInt("count"), 2);
	EXPECT_EQ(instance.getPropertyString("first_key"), "absent.pack.Bounty");
	EXPECT_EQ(instance.getPropertyBool("first_is_knight"), true)
			<< instance.getPropertyInt("first_entity").value_or(-1) << " "
			<< instance.getPropertyInt("knight").value_or(-1);
	EXPECT_EQ(instance.getPropertyInt("of_plain"), 0);
	EXPECT_EQ(instance.getPropertyInt("of_knight"), 2);
	core::Log::invalidate();
}
